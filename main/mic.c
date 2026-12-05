#include "esp_attr.h"
#include "mic.h"

#include <math.h>
#include <string.h>

#include "audio_hw.h"
#include "esp_codec_dev.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "file_server.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "mic";

#define FRAME_SAMPLES (AUDIO_RATE / 50)   // 20 ms
#define MIC_GAIN_DB   30.0f               // factory uses 24 dB; at 24 dB the browser found it too quiet

static esp_codec_dev_handle_t s_mic;
static TaskHandle_t s_task;
static volatile bool s_run, s_stream;
static volatile float s_db = -120;
static int s_users;

static void mic_task(void *arg)
{
    (void)arg;
    static EXT_RAM_BSS_ATTR int16_t st[FRAME_SAMPLES * 2], mono[FRAME_SAMPLES];  // PSRAM: I2S copies into it
    uint32_t errors = 0;
    while (s_run) {
        int r = esp_codec_dev_read(s_mic, st, sizeof(st));
        if (r != ESP_CODEC_DEV_OK) {
            if (errors++ % 200 == 0) ESP_LOGW(TAG, "read error %d", r);
            vTaskDelay(pdMS_TO_TICKS(5));
            continue;
        }
        int64_t sum = 0;
        for (int i = 0; i < FRAME_SAMPLES; i++) {
            int32_t m = ((int32_t)st[2 * i] + st[2 * i + 1]) / 2;  // both mics
            mono[i] = (int16_t)m;
            sum += (int64_t)m * m;
        }
        float rms = sqrtf((float)sum / FRAME_SAMPLES) / 32768.0f;
        s_db = rms > 1e-6f ? 20.0f * log10f(rms) : -120.0f;
        if (s_stream) file_server_ws_broadcast(mono, sizeof(mono));
    }
    s_task = NULL;
    vTaskDelete(NULL);
}

bool mic_acquire(void)
{
    if (s_users++ > 0) return true;
    if (!(s_mic = audio_mic_acquire())) {  // no memory, or the speaker is busy
        ESP_LOGE(TAG, "microphone not available");
        goto fail;
    }
    esp_codec_dev_sample_info_t fs = {.sample_rate = AUDIO_RATE, .channel = 2, .bits_per_sample = 16};
    if (esp_codec_dev_open(s_mic, &fs) != ESP_CODEC_DEV_OK) {
        ESP_LOGE(TAG, "open failed");
        s_mic = NULL;
        audio_mic_release();
        goto fail;
    }
    esp_codec_dev_set_in_gain(s_mic, MIC_GAIN_DB);
    s_run = true;
    if (xTaskCreatePinnedToCore(mic_task, "mic", 4096, NULL, 6, &s_task, 1) != pdPASS) {
        ESP_LOGE(TAG, "no memory for the microphone task");
        s_run = false;
        s_task = NULL;
        esp_codec_dev_close(s_mic);
        s_mic = NULL;
        audio_mic_release();
        goto fail;
    }
    ESP_LOGI(TAG, "on, free internal RAM %u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    return true;
fail:
    s_users--;
    return false;
}

void mic_release(void)
{
    if (s_users <= 0 || --s_users > 0) return;
    s_run = false;
    s_stream = false;
    // a read takes 20 ms: wait for the task to end before the device is closed under it (was 0.5 s, then closed anyway)
    for (int i = 0; i < 200 && s_task; i++) vTaskDelay(pdMS_TO_TICKS(10));
    if (s_task) ESP_LOGW(TAG, "the microphone task did not end in 2 s");
    esp_codec_dev_close(s_mic);
    s_mic = NULL;
    audio_mic_release();  // frees the I2S channels unless the speaker plays
    s_db = -120;
    ESP_LOGI(TAG, "off");
}

bool mic_running(void) { return s_run; }
float mic_db(void) { return s_db; }
int mic_level(void)
{
    int lv = (int)((s_db + 60.0f) * 100.0f / 60.0f);
    return lv < 0 ? 0 : lv > 100 ? 100 : lv;
}
void mic_set_stream(bool on) { s_stream = on; }
