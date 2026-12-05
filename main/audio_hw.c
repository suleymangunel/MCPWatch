// Speaker / microphone over I2S, set up on demand and freed after use (audio_hw.h).
// Replaces bsp_audio_init() / bsp_audio_codec_*_init(): the BSP keeps both I2S
// channels with their DMA buffers (~12.7 KB of internal RAM) for ever after the first
// sound, and after a failed init it keeps stale channel handles and asserts on the
// next try (a crash). Pins and codec settings are the BSP's.
#include "audio_hw.h"

#include "bsp/esp-bsp.h"
#include "driver/i2s_std.h"
#include "esp_codec_dev_defaults.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "audio";

#define I2S_PORT     CONFIG_BSP_I2S_NUM
#define DMA_DESC     4    // BSP default 6
#define DMA_FRAMES   240  // 15 ms per buffer at 16 kHz

static SemaphoreHandle_t s_lock;
static int s_spk_users, s_mic_users;
static i2s_chan_handle_t s_tx, s_rx;
static const audio_codec_data_if_t *s_data;
// per codec: its control (I2C), gpio and codec interfaces, then the device
static const audio_codec_ctrl_if_t *s_spk_ctrl, *s_mic_ctrl;
static const audio_codec_gpio_if_t *s_spk_gpio;
static const audio_codec_if_t *s_spk_if, *s_mic_if;
static esp_codec_dev_handle_t s_spk, s_mic;

static void lock(void)
{
    if (!s_lock) {  // first use is from one task (UI / alert)
        s_lock = xSemaphoreCreateMutex();
        // the amplifier pin (GPIO46) is set up again for every sound: "conflict found"
        esp_log_level_set("gpio", ESP_LOG_ERROR);
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
}
static void unlock(void) { xSemaphoreGive(s_lock); }

static void spk_down(void)
{
    if (s_spk) esp_codec_dev_delete(s_spk);
    if (s_spk_if) audio_codec_delete_codec_if(s_spk_if);
    if (s_spk_ctrl) audio_codec_delete_ctrl_if(s_spk_ctrl);
    if (s_spk_gpio) audio_codec_delete_gpio_if(s_spk_gpio);
    s_spk = NULL, s_spk_if = NULL, s_spk_ctrl = NULL, s_spk_gpio = NULL;
}

static void mic_down(void)
{
    if (s_mic) esp_codec_dev_delete(s_mic);
    if (s_mic_if) audio_codec_delete_codec_if(s_mic_if);
    if (s_mic_ctrl) audio_codec_delete_ctrl_if(s_mic_ctrl);
    s_mic = NULL, s_mic_if = NULL, s_mic_ctrl = NULL;
}

static void bus_down(void)
{
    if (s_data) audio_codec_delete_data_if(s_data);
    s_data = NULL;
    // the codec layer enables / disables the channels on open / close: normally they are
    // disabled here already; disable only when deleting fails (still enabled)
    if (s_tx && i2s_del_channel(s_tx) != ESP_OK) {
        i2s_channel_disable(s_tx);
        i2s_del_channel(s_tx);
    }
    if (s_rx && i2s_del_channel(s_rx) != ESP_OK) {
        i2s_channel_disable(s_rx);
        i2s_del_channel(s_rx);
    }
    s_tx = NULL, s_rx = NULL;  // the BSP forgot this
}

// the I2S channels + data interface; with_rx for the microphone
static bool bus_up(bool with_rx)
{
    if (s_data && (!with_rx || s_rx)) return true;
    bus_down();
    i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_PORT, I2S_ROLE_MASTER);
    cc.dma_desc_num = DMA_DESC;
    cc.dma_frame_num = DMA_FRAMES;
    cc.auto_clear = true;
    i2s_std_config_t sc = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(AUDIO_RATE),
        .slot_cfg = I2S_STD_PHILIP_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {.mclk = BSP_I2S_MCLK, .bclk = BSP_I2S_SCLK, .ws = BSP_I2S_LCLK,
                     .dout = BSP_I2S_DOUT, .din = BSP_I2S_DSIN},
    };
    if (i2s_new_channel(&cc, &s_tx, with_rx ? &s_rx : NULL) != ESP_OK) goto fail;
    // not enabled here: esp_codec_dev_open() does it (and _close() disables again)
    if (i2s_channel_init_std_mode(s_tx, &sc) != ESP_OK) goto fail;
    if (s_rx && i2s_channel_init_std_mode(s_rx, &sc) != ESP_OK) goto fail;
    audio_codec_i2s_cfg_t ic = {.port = I2S_PORT, .rx_handle = s_rx, .tx_handle = s_tx};
    s_data = audio_codec_new_i2s_data(&ic);
    if (!s_data) goto fail;
    return true;
fail:
    ESP_LOGW(TAG, "I2S not available (internal RAM free %u, DMA free %u)",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
    bus_down();
    return false;
}

static bool spk_up(void)
{
    if (s_spk) return true;
    if (bsp_i2c_init() != ESP_OK) return false;
    audio_codec_i2c_cfg_t i2c = {.port = BSP_I2C_NUM, .addr = ES8311_CODEC_DEFAULT_ADDR,
                                 .bus_handle = bsp_i2c_get_handle()};
    s_spk_ctrl = audio_codec_new_i2c_ctrl(&i2c);
    s_spk_gpio = audio_codec_new_gpio();
    es8311_codec_cfg_t ec = {
        .ctrl_if = s_spk_ctrl,
        .gpio_if = s_spk_gpio,
        .codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC,
        .pa_pin = BSP_POWER_AMP_IO,
        .pa_reverted = false,
        .master_mode = false,
        .use_mclk = true,
        .digital_mic = false,
        .invert_mclk = false,
        .invert_sclk = false,
        .hw_gain = {.pa_voltage = 5.0, .codec_dac_voltage = 3.3},
    };
    if (s_spk_ctrl && s_spk_gpio) s_spk_if = es8311_codec_new(&ec);
    if (s_spk_if) {
        esp_codec_dev_cfg_t dc = {.dev_type = ESP_CODEC_DEV_TYPE_OUT, .codec_if = s_spk_if, .data_if = s_data};
        s_spk = esp_codec_dev_new(&dc);
    }
    if (!s_spk) spk_down();
    return s_spk != NULL;
}

static bool mic_up(void)
{
    if (s_mic) return true;
    if (bsp_i2c_init() != ESP_OK) return false;
    audio_codec_i2c_cfg_t i2c = {.port = BSP_I2C_NUM, .addr = ES7210_CODEC_DEFAULT_ADDR,
                                 .bus_handle = bsp_i2c_get_handle()};
    s_mic_ctrl = audio_codec_new_i2c_ctrl(&i2c);
    es7210_codec_cfg_t ec = {.ctrl_if = s_mic_ctrl};
    if (s_mic_ctrl) s_mic_if = es7210_codec_new(&ec);
    if (s_mic_if) {
        esp_codec_dev_cfg_t dc = {.dev_type = ESP_CODEC_DEV_TYPE_IN, .codec_if = s_mic_if, .data_if = s_data};
        s_mic = esp_codec_dev_new(&dc);
    }
    if (!s_mic) mic_down();
    return s_mic != NULL;
}

static void maybe_free(void)  // lock held
{
    if (!s_spk_users && s_spk) spk_down();
    if (!s_mic_users && s_mic) mic_down();
    if (!s_spk_users && !s_mic_users) bus_down();
}

esp_codec_dev_handle_t audio_spk_acquire(void)
{
    lock();
    esp_codec_dev_handle_t h = NULL;
    if (bus_up(s_mic_users > 0) && spk_up()) {  // with the microphone on, the bus has RX already
        s_spk_users++;
        h = s_spk;
    } else {
        maybe_free();
    }
    unlock();
    return h;
}

void audio_spk_release(void)
{
    lock();
    if (s_spk_users > 0 && --s_spk_users == 0) maybe_free();
    unlock();
}

esp_codec_dev_handle_t audio_mic_acquire(void)
{
    // a speaker-only bus (TX) must be rebuilt with RX: wait for that sound to end (at most 1 s). The lock
    // is held whenever the state is looked at: after 50 failed looks it was not, and was released anyway
    lock();
    for (int i = 0; i < 50 && s_spk_users > 0 && !s_rx; i++) {
        unlock();
        vTaskDelay(pdMS_TO_TICKS(20));
        lock();
    }
    if (s_spk_users > 0 && !s_rx) {
        unlock();
        ESP_LOGW(TAG, "microphone: the speaker is busy");
        return NULL;
    }
    esp_codec_dev_handle_t h = NULL;
    if (bus_up(true) && mic_up()) {
        s_mic_users++;
        h = s_mic;
    } else {
        maybe_free();
    }
    unlock();
    return h;
}

void audio_mic_release(void)
{
    lock();
    if (s_mic_users > 0 && --s_mic_users == 0) maybe_free();
    unlock();
}
