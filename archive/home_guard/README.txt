Home guard - removed from the watch on 2026-11-18 at the user's request.
Wi-Fi CSI motion (pattern correlation, 5 s average) + microphone sound level,
separate on/off switches and a calibration with beeps (median/MAD). To add it back,
move the files to main/ (guard_test.c -> test/), add them to CMakeLists SRCS,
add CONFIG_ESP_WIFI_CSI_ENABLED=y to sdkconfig.defaults, the icon + build/tick to ui.c,
and guard_init/guard_tick to main.c. mcp_server_guard.c is the MCP server version with the guard tools.
