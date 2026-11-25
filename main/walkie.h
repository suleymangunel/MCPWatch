#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Walkie-talkie, step 1: while active the watch microphone is streamed live
// (16 kHz, 16-bit, mono PCM) to every browser listening on ws://<ip>/ws/audio.
#define WALKIE_RATE        16000
#define WALKIE_FRAME_MS    20
#define WALKIE_FRAME_SAMPLES (WALKIE_RATE * WALKIE_FRAME_MS / 1000)   // 320

bool walkie_start(void);       // opens the mic and starts streaming
void walkie_stop(void);
bool walkie_is_active(void);
int walkie_level(void);        // last mic level 0..100 (for a meter)
int walkie_listeners(void);    // browsers connected
