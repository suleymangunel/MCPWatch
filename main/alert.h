#pragma once
#include <stdbool.h>
// Ringing: vibration motor (GPIO18) + beeps from the speaker until
// alert_stop() or ALERT_MAX_S seconds.
#define ALERT_MAX_S 60
// at boot, before any sound (the speaker semaphore)
void alert_init(void);
void alert_start(void);
void alert_stop(void);
bool alert_active(void);
// short vibration (blocks for ms)
void alert_buzz(int ms);
// System sounds (Settings > System Sounds: on/off each, one volume "snd_vol" 0..100):
// camera shutter (~0.3 s, blocks; "snd_shot") and Morse code played in the
// background while the watch checks for messages ("snd_morse"); skipped while ringing.
void alert_shutter(void);
void alert_morse_async(const char *text);  // text must stay valid (string literal)
void alert_message_async(void);            // chime: a message arrived (same "snd_morse" switch)
bool alert_sys_busy(void);     // a Morse call still playing (do not sleep yet)
int alert_sys_volume(void);     // "snd_vol" 0..100, a share of the master
int alert_master_volume(void);  // "snd_master" 0..100: every sound (alarms, beeps, system)
