#pragma once
#include <stdbool.h>
#define AUDIO_RATE 16000
// I2S full duplex, 16 kHz, 16-bit stereo, shared by the microphone (ES7210)
// and the speaker (ES8311). Safe to call more than once.
bool audio_i2s_init(void);
