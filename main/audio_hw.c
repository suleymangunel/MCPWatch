#include "audio_hw.h"

#include "bsp/esp-bsp.h"
#include "driver/i2s_std.h"
#include "esp_log.h"

static bool s_ready;

bool audio_i2s_init(void)
{
    if (s_ready) return true;
    i2s_std_config_t cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(AUDIO_RATE),
        .slot_cfg = I2S_STD_PHILIP_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = BSP_I2S_MCLK,
            .bclk = BSP_I2S_SCLK,
            .ws = BSP_I2S_LCLK,
            .dout = BSP_I2S_DOUT,
            .din = BSP_I2S_DSIN,
        },
    };
    if (bsp_audio_init(&cfg) != ESP_OK) {
        ESP_LOGE("audio", "I2S init failed");
        return false;
    }
    s_ready = true;
    return true;
}
