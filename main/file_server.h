#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Web file manager for the SD card and the watch's own flash.
// Browser: http://<watch ip>/  user "watch", password = PIN shown on the watch.
bool file_server_start(void);
void file_server_stop(void);
bool file_server_running(void);       // the shared web server (Files, Walkie, MCP)
void file_server_set_files(bool on);  // Files app: file manager page and /api/ on or off
bool file_server_files_on(void);      // the file manager is serving
bool file_server_transferring(void);  // receiving / sending a file now
const char *file_server_pin(void);
// one line for the watch screen, e.g. "Uploading photo.jpg 42%"
void file_server_activity(char *out, int len);
uint32_t file_server_last_activity_ms(void);
// Live audio to browsers (WebSocket /ws/audio, binary 16-bit PCM frames).
void file_server_ws_broadcast(const void *data, size_t len);
int file_server_ws_clients(void);
