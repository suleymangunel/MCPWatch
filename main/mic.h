#pragma once
#include <stdbool.h>
// Shared microphone (ES7210, 16 kHz mono). Users acquire/release it; while
// anyone holds it, a task reads 20 ms frames and keeps the level. The walkie
// additionally streams the frames to browsers.
bool mic_acquire(void);
void mic_release(void);
bool mic_running(void);
float mic_db(void);        // last frame RMS in dBFS (-120..0)
int mic_level(void);       // same as 0..100 for meters
void mic_set_stream(bool on);
