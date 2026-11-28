#pragma once
#include <stdbool.h>

#include "esp_codec_dev.h"

#define AUDIO_RATE 16000

// The speaker (ES8311) and the microphones (ES7210) share one I2S port, 16 kHz,
// 16-bit stereo. The I2S channels and their DMA buffers (internal RAM, which is
// scarce with Wi-Fi + Bluetooth) exist only while someone uses them: the last
// release frees everything. The speaker alone opens only the TX channel; the
// microphone needs TX + RX (full duplex: RX takes its clocks from TX).
//
// acquire: NULL when there is no memory (play nothing, vibrate only) or, for the
// microphone, while a speaker-only sound is playing (it gives up after ~1 s).
// The handle is not opened: esp_codec_dev_open() / _close() as before, then release.
esp_codec_dev_handle_t audio_spk_acquire(void);
void audio_spk_release(void);
esp_codec_dev_handle_t audio_mic_acquire(void);
void audio_mic_release(void);
