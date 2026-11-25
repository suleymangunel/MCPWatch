// Walkie: the watch microphone streamed live to browsers (ws://<ip>/ws/audio).
#include "walkie.h"

#include "file_server.h"
#include "mic.h"

static bool s_on;

bool walkie_start(void)
{
    if (s_on) return true;
    if (!mic_acquire()) return false;
    mic_set_stream(true);
    s_on = true;
    return true;
}

void walkie_stop(void)
{
    if (!s_on) return;
    mic_set_stream(false);
    mic_release();
    s_on = false;
}

bool walkie_is_active(void) { return s_on; }
int walkie_level(void) { return mic_level(); }
int walkie_listeners(void) { return file_server_ws_clients(); }
