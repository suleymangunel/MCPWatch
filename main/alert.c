#include "esp_attr.h"
#include "alert.h"

#include <math.h>
#include <string.h>

#include "audio_hw.h"
#include "driver/gpio.h"
#include "esp_codec_dev.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "settings.h"

static const char *TAG = "alert";

#define MOTOR_GPIO   GPIO_NUM_18   // schematic: GPIO18 -> MOTOR via NPN (high = on)
#define BEEP_HZ      2000

static volatile bool s_run;
static TaskHandle_t s_task;
static esp_codec_dev_handle_t s_spk;

int alert_sys_volume(void) { return settings_get_i32("snd_vol", 70); }
int alert_master_volume(void) { return settings_get_i32("snd_master", 80); }

// percent of full loudness -> codec volume (below ~40 the speaker is silent)
static int codec_vol(int pct) { return pct <= 0 ? 0 : 40 + pct * 55 / 100; }

static void motor(bool on) { gpio_set_level(MOTOR_GPIO, on); }

// the speaker exists only while a sound plays (audio_hw.c frees it, and its DMA
// memory, afterwards)
static bool spk_open(int vol_pct)
{
    s_spk = audio_spk_acquire();
    if (!s_spk) return false;
    esp_codec_dev_sample_info_t fs = {.sample_rate = AUDIO_RATE, .channel = 2, .bits_per_sample = 16};
    if (esp_codec_dev_open(s_spk, &fs) != ESP_CODEC_DEV_OK) {
        s_spk = NULL;
        audio_spk_release();
        return false;
    }
    esp_codec_dev_set_out_vol(s_spk, codec_vol(vol_pct));
    return true;
}

static void spk_close(void)
{
    if (!s_spk) return;
    esp_codec_dev_close(s_spk);  // also switches the amplifier off
    s_spk = NULL;
    audio_spk_release();
}

static void beep(int ms)
{
    if (!s_spk) {
        vTaskDelay(pdMS_TO_TICKS(ms));
        return;
    }
    static EXT_RAM_BSS_ATTR int16_t buf[AUDIO_RATE / 50 * 2];  // 20 ms stereo (PSRAM: the codec copies it)
    static uint32_t phase;
    int frames = ms / 20;
    for (int f = 0; f < frames && s_run; f++) {
        for (int i = 0; i < AUDIO_RATE / 50; i++, phase++) {
            int16_t v = (int16_t)(12000 * sinf(2.0f * 3.14159265f * BEEP_HZ * phase / AUDIO_RATE));
            buf[2 * i] = buf[2 * i + 1] = v;
        }
        esp_codec_dev_write(s_spk, buf, sizeof(buf));
    }
}

static void silence(int ms)
{
    if (!s_spk) {
        vTaskDelay(pdMS_TO_TICKS(ms));
        return;
    }
    static EXT_RAM_BSS_ATTR int16_t z[AUDIO_RATE / 50 * 2];
    for (int f = 0; f < ms / 20 && s_run; f++) esp_codec_dev_write(s_spk, z, sizeof(z));
}

// One sound at a time on the speaker: the alarm and the system sounds (chime, Morse, shutter) share the
// codec and s_spk. A binary semaphore, not a mutex: the alarm takes it in its own task.
static SemaphoreHandle_t s_spk_sem;
static SemaphoreHandle_t spk_sem(void)
{
    if (!s_spk_sem) {  // made by alert_init() at boot, before any task can play a sound
        s_spk_sem = xSemaphoreCreateBinary();
        if (s_spk_sem) xSemaphoreGive(s_spk_sem);
    }
    return s_spk_sem;
}

void alert_init(void) { spk_sem(); }

static void alert_task(void *arg)
{
    (void)arg;
    // a chime or a Morse call still playing ends first (at most ~2 s); its spk_close() used to close the
    // alarm's speaker in the middle (the alarm then only vibrated)
    bool have = spk_sem() && xSemaphoreTake(s_spk_sem, pdMS_TO_TICKS(3000)) == pdTRUE;
    if (!have || !spk_open(alert_master_volume())) ESP_LOGW(TAG, "speaker not available - vibration only");
    // pattern per second: beep-beep with vibration, then a pause
    for (int sec = 0; sec < ALERT_MAX_S && s_run; sec++) {
        motor(true);
        beep(150);
        silence(100);
        beep(150);
        motor(false);
        silence(600);
    }
    motor(false);
    spk_close();
    if (have) xSemaphoreGive(s_spk_sem);
    s_run = false;
    s_task = NULL;
    ESP_LOGI(TAG, "stopped");
    vTaskDelete(NULL);
}

void alert_start(void)
{
    if (s_run) return;
    gpio_reset_pin(MOTOR_GPIO);
    gpio_set_direction(MOTOR_GPIO, GPIO_MODE_OUTPUT);
    motor(false);
    s_run = true;  // before the task: system sounds see it at once and do not start
    if (xTaskCreatePinnedToCore(alert_task, "alert", 4096, NULL, 5, &s_task, 1) != pdPASS) {
        s_run = false;  // else every system sound stayed silent for good
        s_task = NULL;
        ESP_LOGE(TAG, "no memory for the alarm task");
        return;
    }
    ESP_LOGI(TAG, "ringing");
}

void alert_stop(void)
{
    s_run = false;
    for (int i = 0; i < 100 && s_task; i++) vTaskDelay(pdMS_TO_TICKS(10));
    motor(false);
}

bool alert_active(void) { return s_run; }

void alert_buzz(int ms)
{
    gpio_reset_pin(MOTOR_GPIO);
    gpio_set_direction(MOTOR_GPIO, GPIO_MODE_OUTPUT);
    motor(true);
    vTaskDelay(pdMS_TO_TICKS(ms));
    motor(false);
}

/* ---------- system sounds (Settings > System Sounds) ---------- */

static volatile bool s_morse_on;      // a Morse call is queued or playing



// open the speaker at the system-sound volume; false = muted / busy / no speaker
static bool sys_open(TickType_t wait)
{
    int pct = alert_master_volume() * alert_sys_volume() / 100;
    if (s_run || pct <= 0) return false;  // muted, or the alarm owns the speaker
    if (!spk_sem() || xSemaphoreTake(s_spk_sem, wait) != pdTRUE) return false;
    if (!spk_open(pct)) goto fail;
    static EXT_RAM_BSS_ATTR int16_t z[AUDIO_RATE / 50 * 2];  // the amplifier needs a moment after opening
    for (int i = 0; i < 6; i++) esp_codec_dev_write(s_spk, z, sizeof(z));
    return true;
fail:
    xSemaphoreGive(s_spk_sem);
    return false;
}

static void sys_close(void)
{
    static EXT_RAM_BSS_ATTR int16_t z[AUDIO_RATE / 50 * 2];
    for (int i = 0; i < 3; i++) esp_codec_dev_write(s_spk, z, sizeof(z));  // let the end play out
    spk_close();
    xSemaphoreGive(s_spk_sem);
}

// Morse: a soft 700 Hz tone, 60 ms per dot, with short fades (no clicks)
static void morse_tone(int units, int16_t *buf)
{
    const int unit = AUDIO_RATE * 60 / 1000, n = unit * units, fade = AUDIO_RATE / 200;
    for (int i = 0; i < n; i++) {
        float env = 1.0f;
        if (i < fade) env = i / (float)fade;
        if (n - i < fade) env = (n - i) / (float)fade;
        int16_t v = (int16_t)(14000 * env * sinf(2 * 3.14159265f * 700 * i / AUDIO_RATE));
        buf[2 * i] = buf[2 * i + 1] = v;
    }
    esp_codec_dev_write(s_spk, buf, n * 2 * sizeof(int16_t));
}

static void morse_gap(int units, int16_t *buf)
{
    const int n = AUDIO_RATE * 60 / 1000 * units;
    memset(buf, 0, n * 2 * sizeof(int16_t));
    esp_codec_dev_write(s_spk, buf, n * 2 * sizeof(int16_t));
}

static const char *morse_of(char c)
{
    static const char *const L[26] = {".-", "-...", "-.-.", "-..", ".", "..-.", "--.", "....", "..", ".---", "-.-",
                                      ".-..", "--", "-.", "---", ".--.", "--.-", ".-.", "...", "-", "..-", "...-",
                                      ".--", "-..-", "-.--", "--.."};
    if (c >= 'a' && c <= 'z') c -= 32;
    return (c >= 'A' && c <= 'Z') ? L[c - 'A'] : NULL;
}

static void morse_play(const char *text)
{
    if (!settings_get_i32("snd_morse", 1) || !sys_open(0)) return;
    int16_t *buf = heap_caps_malloc(AUDIO_RATE * 60 / 1000 * 7 * 2 * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    if (buf) {
        for (const char *p = text; *p; p++) {
            if (*p == ' ') { morse_gap(4, buf); continue; }  // word gap (7 with the letter gap)
            const char *m = morse_of(*p);
            if (!m) continue;
            for (const char *q = m; *q; q++) {
                morse_tone(*q == '-' ? 3 : 1, buf);
                if (q[1]) morse_gap(1, buf);
            }
            morse_gap(3, buf);  // letter gap
        }
        free(buf);
    }
    sys_close();
}

static void morse_task(void *arg)
{
    morse_play((const char *)arg);
    s_morse_on = false;
    vTaskDelete(NULL);
}

bool alert_sys_busy(void) { return s_morse_on; }

// a message arrived: a soft two-note chime (bell-like decay), in the background
static void chime_task(void *arg)
{
    (void)arg;
    if (sys_open(pdMS_TO_TICKS(2000))) {  // waits for a Morse call still playing
        const int n = AUDIO_RATE * 55 / 100;  // 0.55 s
        int16_t *buf = heap_caps_malloc(n * 2 * sizeof(int16_t), MALLOC_CAP_SPIRAM);
        if (buf) {
            for (int i = 0; i < n; i++) {
                float t = i / (float)AUDIO_RATE, v = 0;
                v += sinf(2 * 3.14159265f * 988 * t) * expf(-t * 9.0f);                 // B5
                if (t > 0.16f) v += sinf(2 * 3.14159265f * 1319 * (t - 0.16f)) * expf(-(t - 0.16f) * 8.0f);  // E6
                float att = t < 0.004f ? t / 0.004f : 1.0f;
                buf[2 * i] = buf[2 * i + 1] = (int16_t)(v * att * 11000);
            }
            esp_codec_dev_write(s_spk, buf, n * 2 * sizeof(int16_t));
            free(buf);
        }
        sys_close();
    }
    vTaskDelete(NULL);
}

void alert_message_async(void)
{
    if (!settings_get_i32("snd_morse", 1) || alert_master_volume() * alert_sys_volume() <= 0 || s_run) return;
    if (xTaskCreatePinnedToCore(chime_task, "chime", 3072, NULL, 4, NULL, 1) != pdPASS)
        ESP_LOGW(TAG, "no memory for the chime - vibration only");
}

void alert_morse_async(const char *text)
{
    if (!settings_get_i32("snd_morse", 1) || alert_master_volume() * alert_sys_volume() <= 0 || s_run) return;
    s_morse_on = true;
    if (xTaskCreatePinnedToCore(morse_task, "morse", 3072, (void *)text, 4, NULL, 1) != pdPASS) s_morse_on = false;
}

// camera shutter: two short mechanical clicks (decaying noise bursts, the second
// lower), ~0.2 s; skipped while ringing
void alert_shutter(void)
{
    if (!settings_get_i32("snd_shot", 1) || !sys_open(pdMS_TO_TICKS(300))) return;
    const int n = AUDIO_RATE * 3 / 10;  // 300 ms
    int16_t *buf = heap_caps_malloc(n * 2 * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    if (buf) {
        uint32_t seed = 0x1234567;
        float lp = 0, lp2 = 0;
        for (int i = 0; i < n; i++) {
            seed = seed * 1664525u + 1013904223u;
            float noise = ((int32_t)(seed >> 8) - (1 << 23)) / (float)(1 << 23);
            lp += (noise - lp) * 0.45f;    // the speaker is small: keep the body of the
            lp2 += (noise - lp2) * 0.18f;  // sound in its range, not only hiss
            float t1 = i / (float)AUDIO_RATE, t2 = t1 - 0.11f;
            float v = (0.55f * lp + 0.45f * noise) * expf(-t1 * 55.0f);  // shutter opens: bright click
            v += 0.35f * sinf(2 * 3.14159265f * 1800 * t1) * expf(-t1 * 80.0f);
            if (t2 > 0) v += lp2 * 1.6f * expf(-t2 * 45.0f);             // and closes: duller clack
            if (v > 1) v = 1;
            if (v < -1) v = -1;
            buf[2 * i] = buf[2 * i + 1] = (int16_t)(v * 30000);
        }
        esp_codec_dev_write(s_spk, buf, n * 2 * sizeof(int16_t));
        free(buf);
    }
    sys_close();
}
