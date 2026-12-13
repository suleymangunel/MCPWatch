# MCPWatch — Progress Log

Last updated: 2026-12-12 · Firmware version: `v1.2.1` (the first public release will be `v1.2.2`) (`PROJECT_VER` in `CMakeLists.txt`; `main/version.h` reads it)

## 1. Project goal

Custom firmware for the Waveshare **ESP32-S3-Touch-AMOLED-2.06** smart watch. The core idea is
**"approval on the wrist"**: when Claude (Claude Code / Claude Desktop) needs a decision or a short answer,
it reaches the user through the watch on their wrist. The watch runs an **MCP (Model Context Protocol) server**
that offers tools to Claude; the user sees the question on the watch and answers with buttons or the keyboard.

The project is also being developed as an example for an article (diagram: `docs/mcpwatch_diagram.png`).

Core constraint: **nothing gets installed on the computer (apart from Apple's Command Line Tools on a Mac, or Python
on Windows); everything lives in the watch.** The helpers use only built-in tools (the Python standard library,
Swift, caffeinate; on Windows the Startup folder, PowerShell, winmm).

### Core components of the system
1. **MCP server** (on the watch) — `POST /mcp`, JSON-RPC 2.0 over HTTP, signed requests (`MCPW-HMAC`; a `Bearer`
   token only with Direct HTTP on, since 2026-12-11).
2. **Tools** — `ask_choice` (message + 1–4 buttons), `ask_text` (message + Turkish keyboard),
   `live_listen_start(minutes)` / `live_listen_stop` (switch the microphone on/off silently),
   `screenshot` (JPEG of the screen, silent, nothing saved), `notify` (a message, no answer), `motion` (the
   accelerometer as numbers), `battery`.
3. **User interface** — question screen, buttons, keyboard; vibration, chime, Morse sound; watch-face line and tower animation.
4. **Queue (Mac or PC)** — `common/watch_queue.py`; holds questions while the watch is asleep (the watch looks at
   every queue on the network, up to 4).
5. **Clients** — Claude Code, Claude Desktop and Codex, all through the `common/watch_mcp_bridge.py` stdio bridge
   (direct HTTP MCP stays possible); Codex permission prompts through `common/codex_permission.py` (developed by Codex).
6. **Network and security** — home Wi-Fi not exposed to the internet, a token handed over by pairing and then only
   used to sign, PIN for live listening and files.
7. **Bluetooth** — Claude Desktop's Hardware Buddy protocol (`main/ble.c`, `main/buddy.c`): permission prompts,
   session state, folder push to the SD card.

## 2. Hardware and pin settings

| Part | Chip | Note |
|---|---|---|
| MCU | ESP32-S3, 32 MB flash on the board (the firmware uses 16 MB, QIO), Octal PSRAM 80 MHz | 240 MHz; no 32 kHz crystal on the ESP32 (XTAL_32K pins are GPIO15/16) |
| Display | 410×502 AMOLED, CO5300 / SH8601 driver, QSPI | corners ~100 px radius (measured) |
| Touch | FT3168 (ft5x06 driver) | |
| PMIC | AXP2101 | via XPowersLib |
| RTC | PCF85063A | |
| IMU | QMI8658 | wrist raise, spirit level |
| Audio out | ES8311 codec + amplifier | |
| Microphone | ES7210 ADC | Walkie / live listening |
| Vibration motor | through an NPN transistor | |

| Function | GPIO |
|---|---|
| I2C SCL / SDA | 14 / 15 |
| I2S MCLK / SCLK / LCLK | 16 / 41 / 45 |
| I2S DOUT / DSIN | 40 / 42 |
| Power amplifier (PA) | 46 |
| LCD CS / PCLK | 12 / 11 |
| LCD DATA0–3 | 4, 5, 6, 7 |
| LCD RST | 8 |
| Touch RST / INT | 9 / 38 |
| IMU INT1 (wake on motion, ext0) | 21 |
| RTC INT (PCF85063) | 39 |
| PMIC IRQ (AXP2101) | not connected to the ESP32 (10 kΩ pull-up only, net `EXIO5`) |
| SD D0 / CMD / CLK | 3 / 1 / 2 |
| Vibration motor | 18 (high = on) |
| BOOT button | 0 |
| LCD backlight | none (AMOLED, brightness by command) |

**Partitions** (`partitions.csv`): `nvs` 0x9000 (24 KB), `phy_init` 4 KB, `factory` 8 MB, `storage` (FAT) 7 MB, `coredump` 64 KB (the last crash, `watch://crash`).

Original factory flash backup: a 32 MB dump in `backup/` (not in the repository, `.gitignore`).

## 3. Libraries and versions

| Component | Version |
|---|---|
| ESP-IDF | 6.1.0 |
| LVGL (`lvgl/lvgl`) | 9.5.0 |
| `espressif/esp_lvgl_port` | 2.9.0 |
| `waveshare/esp32_s3_touch_amoled_2_06` (BSP) | 2.0.0 |
| `waveshare/pcf85063a` | 2.x |
| `espressif/esp_codec_dev` | 1.5.11 |
| `espressif/esp_lcd_touch` | 1.2.1 |
| `espressif/esp_io_expander` | 1.2.1 |
| `espressif/usb` | 1.6.1 |
| `espressif/mdns` | 1.15.1 |
| `espressif/cjson` | 1.7.19~2 |
| `espressif/esp_new_jpeg` | 1.0.2 — JPEG encoder for the `screenshot` MCP tool, decoder for the Files preview |
| `components/XPowersLib` | local copy in the repository (AXP2101) |
| `components/wrist_wake` | 1.0.0 — our own library: deep sleep, wrist raise, button/timer wake (depends on `waveshare/qmi8658` 2.0.1). Host tests: `components/wrist_wake/test/host/run_tests.sh` |
| Font | TeX Gyre Adventor Bold (GUST licence, full Turkish) + Montserrat symbol fallback, LVGL Tiny TTF |

Exact versions are in `dependencies.lock`.

Important `sdkconfig` options: `CONFIG_SPIRAM=y` (Octal), `CONFIG_LV_USE_CUSTOM_MALLOC=y` (LVGL in PSRAM),
`CONFIG_LV_USE_SNAPSHOT=y` (screenshots), `CONFIG_LWIP_DHCP_RESTORE_LAST_IP=y` (fast reconnect),
`CONFIG_HTTPD_WS_SUPPORT=y` (Walkie WebSocket), `CONFIG_BOOTLOADER_SKIP_VALIDATE_IN_DEEP_SLEEP=y`, NimBLE on.
For the internal RAM and the battery: `CONFIG_PM_ENABLE` + `CONFIG_FREERTOS_USE_TICKLESS_IDLE` (80-240 MHz, light
sleep), `CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=512`, `CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY`, Bluetooth trimmed to
a peripheral (`CONFIG_BT_CTRL_BLE_MAX_ACT=2`, no central / observer role, no GATT client, no scanning; BLE 5.0 on),
`CONFIG_BT_CTRL_MODEM_SLEEP` with the main XTAL, `CONFIG_USJ_NO_AUTO_LS_ON_CONNECTION`.

## 4. Features (current state)

- **Watch face "STATION LOG"** (`directives_face.c`): name/value columns; a grey drawing of the Wardenclyffe
  tower in the background (`TeslaTower.jpeg` since 2026-12-11; a navy blueprint before) (`face_bg565.c`, `face_bg_lit565.c`), with a state-driven animation on top (`tower_anim.c`).
- **The tower animation** shows the real state:
  - question arrived → lightning, rings, red dots run down the ladder
  - awaiting a reply → the dome pulses red
  - reply sent → the dots climb up, rings fly out
  - checking the queue → sparks
  - live listening → a steady stream of rings
  - real connection problem → dark dome, weak sparks (NO LINK)
  - idle → a beacon ring every 15 s (two on the hour), sparks every 3–7 s, a blue charge every 20 s,
    a scan band (6 s sweep + 8 s rest); 18:00–06:00 stars and far-off sheet lightning
- **Desktop apps**: Time (alarm, stopwatch, countdown, reminders; HH:MM:ss on top), Info, Settings,
  Files (SD + flash browser, BMP and JPEG preview decoded in the background, PIN-protected web file server), Walkie (watch microphone → browser),
  Level (blue-glass spirit level), MCP.
- **Icons**: natural-colour ARGB8888; translucent glass circle + top-left glare; no shadow.
- **MCP menu**: Server, Connection, Tools, Recent calls, Check messages (interval 1/3/5/10/15/30/60 min),
  Check messages now, Sleep between checks, Set timer / Cancel timer, New token.
- **Timed silent wake**: wakes from deep sleep on a timer with the screen dark, checks the queue,
  and goes straight back to sleep if there is no message (~5.6 s awake, Wi-Fi in ~4.1 s).
- **System Sounds**: master volume, system sounds, screenshot sound, MCP sounds (Morse "CQ" while checking,
  a chime when a message arrives), Morse on timed checks (off by default), Test.
- **Claude Desktop Hardware Buddy (Bluetooth, 2026-11-28)**: `main/ble.c` (Nordic UART Service, LE Secure
  Connections bonding with a passkey shown on the watch, bonds in NVS, name `Claude-MCPWatch-XXXX`) and
  `main/buddy.c` (newline JSON: heartbeat snapshots, permission prompts → question screen Allow / Deny → `once` /
  `deny`, `status`, `name`, `owner`, `unpair`; folder push to `/sdcard/ClaudeBuddyFolder/<name>` since
  2026-11-28). Tested with Claude Code Desktop: Allow and Deny both
  reached the session. Velocity = median seconds to answer (last 16); display name, Approved / Denied and the
  answer times are kept in NVS (`bd_*` keys).
- **Folder push (Hardware Buddy, 2026-11-28)**: a folder dropped on the Hardware Buddy window is written to
  `/sdcard/ClaudeBuddyFolder/<name>` (`char_begin` / `file` / `chunk` / `file_end` / `char_end`, every ack carries the
  byte count). Claude Desktop's limits: 1.8 MB, files only. ~2.3–3.7 KB/s with a 30 ms connection interval during
  the transfer (first measured ~1.4 KB/s); 1.37 MB (7 photos) in 6–10 min, all files identical by SHA-256. A folder
  with the same name is emptied first.
- **Low-battery warning (2026-11-28)**: a card with sound (60 s) on reaching 20 % and 10 % (the number on the face,
  only at a level number, see section 6); Developer mode: threshold 10–90 % and every further 10 % step. The same text goes to the Mac (`POST /notice` on the queue → macOS notification),
  sent by the queue task and retried when Wi-Fi is back (up to 30 min). `battery` MCP tool.
- **Audio on demand (2026-11-28)**: `main/audio_hw.c` replaces the BSP's audio set-up; the I2S channels and their
  DMA buffers exist only while a sound plays or the microphone runs (see section 6).
- **Saved Wi-Fi networks (2026-11-29)**: up to 10 networks in one NVS blob (`wifi_known`, 104 bytes each, most
  recent first; the network esp_wifi already had is taken over on the first start). Network list with security
  type, ✓ for saved ones, "Saved, not in range"; a details screen with Connect (saved password), Auto-join, Forget.
  After three failed tries the watch scans once and joins the strongest saved network with Auto-join on (a network
  chosen by hand is not switched away from). Measured: hotspot off → back on the home network in ~20 s; internal
  RAM −0.5 KB, NVS +3 entries per network, firmware +5 KB.
- **Animations** (Settings, 2026-11-29): Full (20 frames/s, idle life), Reduced (10 frames/s, only the states:
  lightning, red pulse, sparks, rings), Off (2 updates/s, nothing moves; the dome's colour shows the state). NVS
  `anim`. The face no longer refreshes while the screen is dark (it did 4x/s with Bluetooth keeping the watch awake).
- **Charge** (Settings): Normal (100 %), Limit (stops at 4.0 V, ~80 %, for battery life), Off (runs from USB);
  stored in NVS and applied at boot; battery percentage computed from the voltage.
- **Screenshot**: hold BOOT for 2 s → `/sdcard/screenshots/DDMMYYYYHHMMSS.bmp` (24-bit), flash + shutter sound.
  MCP `screenshot` tool (2026-11-26): the same capture (`screenshot_capture()`), JPEG in memory, sent to Claude;
  no sound, no flash, nothing saved.
- **Developer mode** (Settings): allows timed checks below 15 min and a low-battery threshold other than 20 %.
- **Restart** (Settings, 2026-12-02): a full restart after a Yes / No question; the SD card and the flash disk are
  unmounted first.
- **Bluetooth sleep** (Settings → Bluetooth, 2026-11-30): "Sleep without Claude Desktop" 1 / 2 / 5 / 10 min / Never.
- **Computer helpers** (`common/` shared Python, `mac/` macOS only, `windows/` Windows only; since 2026-12-12):
  - `common/watch_queue.py` — queue server, HTTP 8765 (`/ask`, `/pending`, `/answer`, `/state`, `/notice`), UDP 8766
    discovery (`MCPWATCH-QUEUE?`), token `~/.mcpwatch_token`, store `~/.mcpwatch_queue.json`, log
    `~/.mcpwatch_queue.log`. Usage: `watch_queue.py serve | ask "msg" B1 [B2 ...] | notify "msg" | status |
    permission` (the PermissionRequest hook) `| hook` (older, queue only) `| pair [ip] [--claude-code] | autopair | event`. Requests to the watch are signed (2026-12-11).
  - `mac/watch_event.sh` (Claude Code hooks; hands the event to `watch_queue.py event`, which signs it for
    `/hook/event`) and `mac/watch_permission.sh` (the PermissionRequest hook; runs `watch_queue.py permission`). On
    Windows the hooks run `python.exe -I common\watch_queue.py hook-event` / `permission` directly.
  - `common/watch_mcp_bridge.py` — stdio↔HTTP bridge for Claude Desktop, Claude Code and Codex (server name `watch`; a
    sleeping watch → the queue); finds the watch on the network (`~/.mcpwatch_ip`), caches the tool list
    (`~/.mcpwatch_tools.json`), plays live sound on the computer.
  - `common/codex_permission.py` (developed by Codex) — Codex's permission hook; `common/mcpwatch_setup.py` — the
    set-up behind `mac/install.sh` and `windows\install.cmd`; `common/battery_log.py` — battery measurements.
  - `mac/watch_listen.swift` — live listening player on macOS: `MCPWATCH_PIN=<pin> watch_listen <ip> [--gain 3] [--record f.wav]`
    (build: `swiftc -O watch_listen.swift -o watch_listen`; the binary is not in the repository);
    `windows/watch_listen.py` — the same on Windows (winmm through ctypes).
- **Archive** (`archive/`): the Wardenclyffe background generators (`theme_wardenclyffe_generators/`), the home guard (`home_guard/`,
  Wi-Fi CSI motion detection), the MCP spirit-level service (`mcp_level_tool/`), a ruler (`ruler/`), UI sources
  no longer built (`unused_ui/`) and fonts the firmware does not embed (`unused_fonts/`).

## 5. Decisions and reasons

| Decision | Reason |
|---|---|
| MCP server inside the watch, HTTP JSON-RPC | Nothing to install on the Mac; Claude Code connects directly |
| Bearer token, generated on the watch (NVS); since 2026-12-11 only the key that signs the requests (`Bearer` only with Direct HTTP) | No other device on the network can query or listen to the watch; no secret in the code |
| Wi-Fi credentials entered on the watch (NVS) | No password in the repository; no `secrets.h` needed (`main/secrets.example.h` is only a template) |
| Queue server on the Mac | The watch is in deep sleep most of the time; questions wait so they are not lost |
| Mac discovery by UDP broadcast | The router does not forward mDNS |
| Local stdio bridge for Claude Desktop | Desktop custom connectors require public HTTPS on port 443; we did not want to expose the watch to the internet |
| Live listening without confirmation, silent, screen off | The microphone may be used outdoors / in a forest; sound or light would scare animals |
| Live listening played on the Mac with Swift | No browser needed; a built-in tool that needs no install |
| Timed sleep below 15 min only in Developer mode | Frequent wakes drain the battery; an open door for testing |
| Confirmation with a Set timer button | Choices stay pending, and it is clear when the timer was set (toast + log) |
| No queue check on a spontaneous (alarm) wake | No needless Wi-Fi/sound if the user did not wake the watch |
| BMP screenshots | No conversion/compression needed, easy to preview on the watch |
| Hardware Buddy BLE next to MCP (not instead) | Official, but Claude Desktop only (developer mode): permission prompts, session state and folder push; MCP keeps Claude Code CLI and the watch's own tools |
| Bluetooth name `Claude-MCPWatch-XXXX`, everything else stays MCPWatch | The desktop's picker lists only names starting with "Claude" |
| Bluetooth on keeps the watch awake (screen dark) — *until 2026-11-30, see "Sleep without Claude Desktop" below* | Deep sleep turns the radio off; the desktop could not reach the watch for a prompt |
| Charge modes Normal / Limit (4.0 V, ~80 %) / Off (Settings → Charge) | A lithium battery wears fastest when held full at 4.2 V; the watch often sits on USB. 4.0 V is about 80 % and restarts below ~3.9 V |
| Battery percentage from the voltage, not the PMIC gauge | The gauge jumps to 100 % when the charger reports done, which with Limit happens at 4.0 V |
| MCP screenshot as JPEG, silent and unsaved | MCP clients need PNG/JPEG (BMP is ~600 KB); one capture function for BOOT and MCP; the user asked for no sound, flash or file |
| Own audio layer (`audio_hw.c`) instead of `bsp_audio_*` | The BSP keeps both I2S channels and ~12.7 KB of internal DMA RAM after the first sound and asserts after a failed init; we need that RAM for the SD card |
| Sound only while it plays; the speaker alone opens TX only, 4 DMA buffers | Idle DMA use 0 instead of 12.7 KB; ~30–50 ms set-up per sound is not noticeable |
| Task stacks sized from measured high-water marks, not moved to PSRAM — *superseded 2026-12-02: tested, PSRAM stacks are safe here (see below)* | Every task that reads a setting touches flash (NVS), and a PSRAM stack must not run while the flash cache is off; smaller internal stacks are safe |
| Display buffer stays at 50 lines | 20 lines would free ~48 KB (82 → 33 KB; first written as ~64 KB, a miscalculation) but animations were visibly slower and the screen tore (2026-11-28, reverted) |
| `CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL` 4096 → 512 (2026-11-29) | Allocations above 512 bytes go to PSRAM; +~4 KB internal (less than expected: Wi-Fi, lwIP and NimBLE already prefer PSRAM) |
| Our static buffers in PSRAM (`EXT_RAM_BSS_ATTR`, `CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY`, 2026-11-29) | ~20 KB of sound, text, Wi-Fi scan and log buffers; none goes to DMA directly or is touched by an interrupt. The option also moves Espressif's Wi-Fi / lwIP static data (~14 KB, supported by IDF). Kept internal: the tower's line points (read every frame) and the reminders (written to flash) |
| Saved networks in our own NVS blob, written from the esp_timer task | esp_wifi's storage keeps only one network; the Wi-Fi event task has a 2.3 KB stack, too small for NVS writes |
| One auto-join scan per failure round, not a constant search | No extra scans while connected; a wrong password on one network does not make the watch hop between networks |
| Power management on: 80-240 MHz and automatic light sleep, full speed held while the screen is lit (2026-11-29) | With Bluetooth or MCP on the watch never deep-sleeps; the CPU ran at 240 MHz all the time. No 32 kHz crystal on the ESP32 (XTAL_32K pins are GPIO15/16; the board's 32.768 kHz crystal belongs to the PCF85063), so BLE keeps the main XTAL in light sleep. No light sleep while USB is connected. Cost: ~14 KB internal RAM (CPU retention), an MCP screenshot with a dark screen 1.9 s instead of 0.9 s. Tested on battery: Buddy prompts, CLI hooks, animations, the battery warning with a dark screen |
| Wi-Fi stays at full power (`WIFI_PS_NONE`) while the web / MCP server runs (re-tested 2026-11-29) | With modem sleep (`WIFI_PS_MIN_MODEM`) and Bluetooth on, 48 of 60 MCP requests from the Mac failed (median 3.0 s, max 4.7 s) against 0 of 60 at full power (median 67 ms, max 173 ms), on USB (no light sleep). Same as the old note (missed beacons, no answer at -71 dBm). Not re-tested with Bluetooth off |
| Bluetooth no longer keeps the watch awake for good: Settings → Bluetooth → "Sleep without Claude Desktop" 1 / 2 / 5 / 10 min / Never (NVS `bt_idle`, default 2) (2026-11-30) | The watch stayed awake (screen dark) whenever Bluetooth was on, even with the Mac off. Now only while Claude Desktop is linked (a BLE connection or a Buddy heartbeat) plus the chosen grace time; 2 min covers a Desktop restart or a short drop (reconnect ~7-15 s). Tested: Desktop quit -> deep sleep ~1.5-2 min later (1 min set); Desktop linked for 8 min -> awake. Seen in the same test: a 1.37 MB folder push took 6 min 13 s (~3.7 KB/s, was ~1.4 KB/s) |
| Bluetooth trimmed to a peripheral (2026-12-01): no central / observer role, no GATT client, no scanning or duplicate-scan cache, `BT_CTRL_BLE_MAX_ACT` 6 → 2 (the watch advertises, or has one connection, never both); BLE 5.0 kept | +~45 KB free internal RAM (~65 → ~110 KB right after a start; under load the lowest point ~20 → ~40 KB) [re-measured 2026-12-05, v1.2.1: ~89 KB free with Claude Desktop linked, ~122 KB with Bluetooth off; the 110 was without the desktop link; 2026-12-13: ~82 / ~115 KB], mostly the controller's per-activity memory. Folder push 8-10.5 min with and without it - the spread between runs (Wi-Fi on or off, the Mac) is as large as any difference; BLE 5.0 (2M PHY) showed no gain but was kept on request |
| Short-lived tasks on a PSRAM stack (2026-12-02): `files_job`, `web_format` via `psram_task.c` | Their 5-8 KB internal stack blocks could not always be found (fragmentation: "Not enough memory") and left holes. Test: a PSRAM-stack task did 1500 NVS writes + 60 SD + 60 flash-disk files with Wi-Fi, BLE, MCP screenshot, live listening and permission prompts running: all passed, no assert. Static TCB + PSRAM stack reused; the task suspends itself and the next start deletes it (not `vTaskDeleteWithCaps(NULL)`: that creates a helper task with an internal stack and aborts when it cannot). After file jobs and a format the largest free internal block stayed the same |
| Previews decoded in the background with a PSRAM reserve (2026-12-02) | The decode ran in the LVGL task with the display locked (UI frozen up to ~0.8 s), and a big file read whole into PSRAM could leave Wi-Fi, lwIP or LVGL without memory for that second. Now a `psram_task` decodes, "Loading..." shows meanwhile, a newer request makes the result stale; JPEG files at most 3 MB, and a preview runs only if the largest free PSRAM block holds file + output + 1 MB |
| Persistent task stacks in PSRAM (2026-12-02): web server (`task_caps`), `bootbtn`, `queue`, `buddy_rx`, `buddy_ask` via `xTaskCreateWithCaps`; `hook_watch` and `q_withdraw` via `psram_task` | After the PSRAM-stack test (1500 NVS writes under load) these ~26 KB moved too: free internal RAM right after a start 66.5 → 92.5 KB, the lowest point 39.8 → 59.7 KB; the MCP screenshot 0.73-0.83 s (was ~0.9 s). Kept internal: LVGL and its draw tasks (drawing speed), the sound tasks, IDF's own tasks |
| **Rule: no flash mmap** (`esp_partition_mmap`, `spi_flash_mmap`, `esp_mmu_map`) | With `SPIRAM_FETCH_INSTRUCTIONS` + `SPIRAM_RODATA` the flash driver keeps the cache on for reads and for writes while no mmap page is left (`spi_flash_os_func_app.c`, `MMAP_EXECUTABLES_FROM_FLASH` = 0); that is what makes PSRAM stacks safe. An mmap page left open makes flash writes disable the cache and a PSRAM-stack task asserts (`esp_task_stack_is_sane_cache_disabled`). If mmap is ever needed: move those stacks back to internal RAM, or add `esp_flash_dispatcher` |
| Watch → queue requests signed with HMAC-SHA256 instead of the Bearer token (2026-12-03) | The watch finds the queue by a UDP broadcast and sent its token to whoever answered: a device on the network could pose as the queue and get the token (and with it the microphone). Now `Authorization: MCPW-HMAC <time> <hex>` over time, method, path and body; the Mac accepts 2 minutes either way and each signature once, and sends `X-MCPWatch-Time` with a 401 so a watch with a wrong clock retries once with the Mac's time. Built on plain SHA-256 (mbedTLS 4 keeps its HMAC functions private). Old `Bearer` still accepted by the Mac (2026-12-11: no longer). Not encryption: until 2026-12-11 the Mac → watch MCP requests carried the token in plain HTTP (now signed; README, Security) |
| A single font, TeX Gyre Adventor Bold | Closest to the wanted logo style (Avant Garde), full Turkish characters, open licence |
| No shadow/glow on the icon circles | Blurred shadows caused tearing while scrolling |
| Background fixed on the LVGL bottom layer | The background stays put while scrolling; the icons slide over it like glass |
| STATION LOG / Wardenclyffe theme | Tesla's wireless transmission tower fits the MCP concept; the animation tells the real state |
| The old theme was removed from the repository (and its history) | It was a personal experiment; the Wardenclyffe theme is the only one |
| File Server and Walkie are independent | Turning one on does not turn the other on; no prompt on exit when it is off |
| English names everywhere (2026-11-25) | The project is published on GitHub / LinkedIn for an international audience |
| NVS namespace `"mcpwatch"` (`SETTINGS_NVS_NS` in `settings.h`) | English names everywhere; a one-time migration (since removed from the code) kept the stored token, settings and alarms and erased the legacy `"saat"` namespace |
| `wrist_wake` as a separate component, in the repository under `components/` | The repository builds on its own (moved in from a shared folder outside the repository on 2026-11-25; a backup of the old copy is kept locally). If a second project needs it: separate repository + submodule |

## 6. Important bugs fixed

- **Claude Code through the bridge, messages for a sleeping watch (2026-12-06):** Claude Code is now added like
  Claude Desktop, through the local stdio bridge (`claude mcp add --scope user watch -- /usr/bin/python3 -I
  mac/watch_mcp_bridge.py`; `pair --claude-code`, autopair and `install.sh` do it): no token in `~/.claude.json` or
  on a command line (this also closes review 23's B3). When the watch cannot be reached (asleep, MCP off), the
  bridge sends `notify`, `ask_choice` and `ask_text` to the Mac queue, where they wait up to 24 hours (the user's
  choice): `notify` returns `status: queued` at once (60 s on the screen by default), a question waits for its
  answer and is withdrawn when the bridge ends. A call the watch may already have got (sent, answer lost) is never
  queued again. The bridge no longer scans the network again within 30 s of a scan that found nothing (a call to a
  sleeping watch took ~16 s, now at once). The direct HTTP set-up stays documented as an alternative. Tested with the
  watch asleep (S2 running): notify queued in 24 h; battery answered "not reachable" at once.

- **Battery measurement, stage 1 (2026-12-05, ROADMAP 9; plan in the collab's 10):** `main/battery_log.c` keeps
  the last 96 battery readings in NVS (one ~770-byte blob: time, mV, percent from the voltage, USB / charging /
  timed-wake flags), once ~2 s into every wake-up and every 15 min while awake, so a watch on timed checks records
  itself while it sleeps; MCP resource `watch://battery-log`. `mac/battery_log.py`: `watch` (the battery tool every
  5 min into a CSV while awake), `dump` (the watch's log into a CSV), `rate` (% per hour on battery between 100
  and 20 %, and the full run time).

- **The rest of the collab's 25 (2026-12-05):** C4 a Claude Desktop (Bluetooth) permission prompt left Wi-Fi at
  full power (no power save) until the next queue check or deep sleep: `buddy.c` switches it back after the answer
  unless the web server or a queue round needs it. C5 the folder push's file could be closed by the NimBLE task
  (link lost) while the rx task wrote to it: a mutex now. C6 the alarm and the system sounds shared the speaker
  without one lock: a chime or Morse call ending during an alarm closed the alarm's speaker (it only vibrated);
  one speaker semaphore now, made at boot (`alert_init`), the alarm waits up to 3 s for a sound playing. C7
  `audio_mic_acquire` could release a lock it did not hold. C8 `watch_event.sh` sends only the fields the watch
  shows (a Write event carried the whole file over plain HTTP; 300 KB -> 99 bytes). C9 the text answer box is
  limited to 255 characters (511 could be 1022 bytes and was cut mid-letter). C10 `mic_release` waits up to 2 s
  for the task. C11 a pairing code that could not be hidden (display lock busy) is hidden by the UI later. C12
  `power.cpp` checks the -1 of a failed register read. C13 task creation checked (alarm: else every system sound
  stayed silent; microphone; BOOT button). C14, C15 stale comments. C16 `alert_beeps` (unused) removed.

- **From the collab's 25, the second review pass (2026-12-05):** C1 a one-time alarm that was snoozed and then
  dismissed stayed on and rang again the next day at the same time (only the alarm's own ring switched it off, not
  its snoozed ring); `tk_event_done` now switches it off for the snooze too; `test/time_test.c` covers snooze +
  dismiss (once and daily; it failed before the fix). C3 the Files BMP preview: a huge width made `w * bpp` wrap,
  so a 62-byte file passed the size check and was read megabytes beyond its end (crash); the header check moved
  to `main/bmp_check.h` (sides at most 16384, sizes in 64 bits) with `test/bmp_check_test.c` (19 checks, in CI).
  C2 the web file manager's breadcrumb put folder names into `onclick="go('...')"`: a name such as
  `x&#39;);alert(1);go(&#39;` (legal on FAT; also from a Claude Desktop folder push) ran as script after the
  browser decoded the attribute; the breadcrumb is now built from elements with `textContent` and listeners.

- **From the collab's 23, the pre-release review (2026-12-05):** B2 a path whose URL-encoded form did not fit the
  256-byte buffer (~45 Turkish letters: 6 bytes each) was taken as missing, i.e. as the volume's root - list and
  search showed the root, upload / download failed with a misleading message. Now `query_ex` tells "too long" from
  "missing", `req_path` refuses it (400), and the buffers fit an encoded path (static, in PSRAM: web server task
  only). The 400 says why: "path too long", "a path must not contain ..", "unknown volume", "no SD card in the
  watch" (was a fixed "bad path" / "volume not available"). Tested on the watch with curl. B4 README "Timer" as on the watch (was "Countdown"). B9-B11 three stale comments (queue clock reply,
  permission hook, pairing quiet times). B3, B6 README Security: `pair --claude-code` shows the token in `ps` for a
  moment; an open pairing question holds the web server.

- **From the collab's 21 (2026-12-05):** D1 host test of `storage_full_path` (`test/storage_path_test.c`, 22
  checks: volume roots, leading / trailing slashes, `..` refused, the exact length limit, the web API's volume
  names; it fails when the `..` check or the length check is broken on purpose); the pure path code moved from
  `storage.c` to `main/storage_path.c` so the test can build it. D2 `shellcheck` on the shell scripts in CI (on the
  runner, nothing installed). D5 ROADMAP brought up to date (order, item 2 pairing instead of a QR code, 8, 18).
  D6 the RAM numbers in ROADMAP and PROGRESS. D7 (draw units, `IO_BUF`) and D8 (CHANGELOG) closed: not needed.

- **From a review (2026-12-05):** `watch://screen` that cannot be made (display busy past 2 s, no memory) now
  answers `-32603` "the screen was busy or out of memory - try again" instead of `-32002 resource not found` (which
  a client takes as "no such resource" and does not retry); `-32002` stays for a switched-off Screenshot. On the Mac,
  the Claude Desktop bridge logs requests over 3 s, and the permission hook logs how long it held the watch's web
  server, to match the watch's own slow-request log. Tested: screenshots normal, an unknown resource still -32002,
  the bridge log with a fake slow request.

- **From a review (2026-12-05):** (1) `screenshot_capture` waited for the display lock for ever; now at most
  2 s, then an error ("the screen was busy... try again") instead of holding the web server; MCP requests over 3 s are
  logged with their method and tool / resource (to tell the next 20 s wait apart: late arrival or waiting inside).
  (2) Pairing question: **Deny** first and highlighted, Allow second; "Not expecting this? Deny"; after Deny / no
  answer in a row the watch stays quiet 60 s, then 10 min, then 1 h (Allow or a restart resets). (3) README Security:
  wrong PINs from the network can keep the web pages locked for a while. Tested on the watch: screenshots normal;
  Deny left / Allow right; Allow paired (token unchanged); Deny refused, the next request at once got 429.

- **Timer after a restart, and REPLY SENT (2026-12-05):** (1) after a restart (flash, USB reset) the "Set timer"
  check never ran while the watch stayed awake: `s_last_check` (RTC memory) was 0 and `timed_due()` returned false
  until some other check happened - on USB, where the watch does not deep-sleep, for ever. Now it counts from the
  first look. Tested: first check ~1 min after the flash. (2) `8:MCP SRV REPLY SENT` was practically never seen: it
  needed the round still running, and the round ends a moment after the answer. Now it shows for 4 s after the answer
  reaches the Mac. Tested: 4 s in MCP screenshots (`face_reply_sent.jpg`).

- **Small items from a review (2026-12-05):** K1 Buddy page lines without markdown (`**`, backticks, list
  markers, links -> text; `_`/`*` alone kept); K2 the queue answers 400 to a non-number field or a non-object body
  instead of dropping the connection, and refuses an empty message (such a body had queued an empty question);
  K3 RAM re-measured (above); K5 `watch_listen` takes the PIN from `MCPWATCH_PIN` (not in `ps`), the bridge starts it
  so; K6 `psram_task_start` returns ESP_ERR_INVALID_STATE (previous run still ending) or ESP_ERR_NO_MEM, the format
  and preview messages say which, and asserts the TCB is in internal RAM; K7 a chime task that cannot start is
  logged.

- **One-command Mac set-up (2026-12-05, ROADMAP 3):** `mac/install.sh` / `mac/uninstall.sh` around
  `mac/mcpwatch_setup.py` (standard library; launchctl, osascript, swiftc): pairing, Claude Code MCP server, the
  seven hooks (other hooks kept; older MCPWatch entries from another clone or without the timeout corrected), the
  Claude Desktop bridge (other servers kept), LaunchAgent `com.mcpwatch.queue` (the queue at login), the player, a
  check. Every change shown and asked, every file backed up, `--dry-run`, `--yes`. Tested in a fake home folder: a
  second run changes nothing; uninstall leaves only the user's own entries.
  2026-12-10: a Codex step (5): `codex mcp add watch` through the bridge and the `PermissionRequest` hook in
  `~/.codex/hooks.json`, run from the clone (no more copies in `~/.codex/mcpwatch-hook/`); `uninstall.sh` takes both
  out. Tested in a fake home folder (dry run, set, again = skipped, MCP add, uninstall).
  Applied on the user's Mac the same day; end-to-end check: a real Codex `Bash` request (write a test file to the
  Desktop) queued 06:16:25, fetched by the watch 06:16:55, **Allow** 06:17:01, the file was written at 06:17. This
  closes the open test from Codex's notes; the 24-hour wait is still untested.

- **Pairing (2026-12-05, a review, the user's choice over a QR code):** `POST /pair` on the watch (no
  token; Allow / Deny with the Mac's name, address and a 6-digit code; Origin refused; 60 s quiet after Deny / no
  answer) and `watch_queue.py pair [ip] [--claude-code]`; finding the watch: the saved address, else a token-free
  /24 scan, else the address given. Then, on request ("no manual step"), **autopair**: the hooks and the Desktop
  bridge start it in the background when `~/.mcpwatch_token` is missing or the watch answers 401; the code comes as
  a macOS notification, a dialog offers to update Claude Code; a lock file, 2 min / 10 min back-off. The New token
  page shows the token big and grouped. Without Allow nothing is handed over, so a device on the network cannot
  take the token this way.

- **Releases and the install page (2026-12-05, a review):**
  - `.github/workflows/release.yml`: a `v*` tag builds the firmware, checks the tag against `PROJECT_VER`, puts the
    three `.bin` on a GitHub Release and publishes `docs/` (with the install page) to GitHub Pages
    (Settings → Pages → Source "GitHub Actions", once public).
  - The version is written only in `PROJECT_VER` (CMakeLists.txt): `version.h` reads it from
    `esp_app_get_description()`, the page from `manifest.json`; CI fails on a version number anywhere else.
  - `docs/install/make.sh` writes the versioned `.bin` and `manifest.json` from a build (offsets from
    `build/flash_args`); they are no longer kept in git (each release used to add ~3.8 MB).
  - ESP Web Tools 10.1.0 (Apache-2.0, 27 files, ~440 KB) copied into `docs/install/esp-web-tools/`: the page loads
    no script from another site.
  - README: CI badge, the release flow, ESP Web Tools in the licences.

- **Signature test (2026-12-05, a review):** the watch's signing code moved to `main/mcpw_sign.c`
  (mbedTLS SHA-256 on the watch, a built-in FIPS 180-4 SHA-256 with `-DMCPW_HOST_TEST`); `watch_queue.py` has
  `request_sig` / `answer_sig`. `test/sign_test.c` + `test/sign_test.py` run both on the same vectors (old and new
  token lengths, Turkish UTF-8, an 8 KB body, the signed 401) and check that a changed body, status, signature or
  key is refused: 123 checks; the built-in SHA-256 is checked against FIPS 180-2 values first. In CI. A copy with
  one changed byte in the answer format fails 30 of them.

- **A review (2026-12-05), found in the group 3 code by Claude (chat):**
  - **PIN lock-out could be bypassed with 9+ addresses:** the 8-slot table gave the oldest slot away even when it
    was locked, so addresses taking turns were never locked. Now a slot that is locked or failed in the last 30 s is
    never given away (a full table of those makes a new address wait too), plus a global budget: 20 wrong PINs from
    all addresses in 60 s lock everybody for 30 s. Checked on the Mac with the same code: 12 rotating addresses, 600
    tries in 5 min -> 140 processed (before: 600).
  - **The clock reply was not signed:** the queue now signs its 401 `{"error":"clock","time":N}` bound to the
    request; the watch uses the time only then. Tested: an unsigned +600 s reply is ignored; a signed one from the
    real queue code with its clock 600 s ahead is used, and the real queue sets it back.
  - **Token generation vs the radio starting:** `radio_guard.c`, one lock around Wi-Fi start/stop, the Bluetooth
    controller start/stop and making the token; the token reads the Bluetooth controller's own state.

- **Review 05, group 3 (2026-12-05)** — the security items that needed a decision:
  - **Token 130 bits:** 26 characters of base32 (`abcdefghijkmnpqrstuvwxyz23456789`), from `esp_fill_random`
    (with `bootloader_random_enable` when neither Wi-Fi nor Bluetooth is on). An existing 12-character token is kept
    until **New token** (changing it by itself would cut off the Mac without warning); **MCP → Connection** warns.
  - **The queue signs its answers:** `X-MCPWatch-Sig` = HMAC(token, request signature + status + body); the watch
    ignores unsigned answers ("Queue: answer not signed"). Bound to the request, so no replay and no clock.
  - **Found while doing it:** the clock correction of 2026-12-03 never worked. `esp_http_client_get_header()` reads
    the *request* headers; the Mac's `X-MCPWatch-Time` was never seen. Response headers now come through the
    client's event handler (both headers). Not tested at the time: a watch clock off by more than 2 minutes would
    have been refused by the queue.
  - **Token only to the watch:** the address in `~/.mcpwatch_ip` is asked without the token first (`POST /mcp` →
    `401 token required`) by the bridge, the permission hook and `watch_event.sh` (in the background).
  - **PIN 6 digits**, the lock-out per client address (8 slots): a device trying PINs no longer locks out the owner.

- **Review 05, group 2 (2026-12-05)** — fixes from the pre-release review:
  - Time zone: was fixed at UTC+3 (`CLOCK_TZ`). Now **Settings → Time zone**, 21 POSIX zones with daylight saving
    (`CLOCK_ZONES` in `clock.c`, NVS `tz` = index, append-only; default 0 = UTC+3). The one-time "RTC held local time"
    conversion is gone: on a fresh install (empty NVS) it shifted a correct RTC by 3 h until NTP. The build time
    (RTC invalid) now counts as UTC.
  - `watch://screen` ignored the Screenshot switch: now hidden from `resources/list` and refused by `resources/read`
    while Screenshot is off.
  - Upload over an existing file: the old file was deleted before the rename; a failed rename lost both. The old
    file now steps aside as `.old` and comes back on failure.
  - Desktop bridge: a tool call whose answer was lost was sent again after a re-scan (a second notify, the same
    question asked twice). Now only when the request never reached the watch; `ping` / lists / reads may repeat.
  - Permission hook: with its own tool call not found in the transcript, any `tool_result` withdrew the question
    (a parallel tool or a sub-agent). Now only its own result, an interrupted request, or Claude Code ending.
  - `live_listen_start` with negative minutes became 0 = "until stopped": now an error.
  - Captions and messages are cut at a UTF-8 character boundary (`utf8_cut`; `utf8_copy`'s second cut too).
  - Log out renews the session cookie on the watch; a fifth WebSocket listener is refused instead of hearing nothing.
  - Instructions sent at `initialize` (firmware and bridge) name all eight tools.
  - `-Wno-format` removed from the whole build: it hid six possible truncations (`file_server.c`, `ui_files.c`,
    `buddy.c`, the face's date). Paths that would not fit are now refused instead of cut; text buffers were made
    large enough. `cmake_minimum_required` 3.16; a stale `Kconfig.projbuild` note removed from `partitions.csv`.
    Our sources build with no warnings.
  - `TOOLS[]` now says that switches are stored by position (append only).

- **README depth (2026-12-05, a review)** — new "Using the watch" section (watch face lines and tower
  states, questions and notifications, sounds, Time, Level, Files and the web file server, Walkie, MCP menu,
  Settings, Developer mode) and "The queue" section, each checked against the code; Features now links to them.
  New screenshots: files_watch, walkie_watch, notify, permission, buddy_push_watch (watch), files_browser,
  walkie_browser, buddy_window, buddy_pair, walkie_claude_desktop (Mac). A `demo/` folder on the SD card holds
  the example files. Found while writing: the face's `8:MCP SRV` has ten values, not the few the docs named; the
  "MCP: live listening on" text is a log line only, nothing on the screen.

- **Pre-release code review (2026-12-03)** — found by reading every network-facing part:
  - The PIN lock-out (5 wrong, 30 s) was on `/api/login` only; the `Basic watch:PIN` header on the file API,
    `/api/auth` and the microphone WebSocket could try PINs without limit (4 digits: minutes). One shared counter now.
  - A browser that stopped sending in the middle of an upload kept the single web server busy for ever (timeouts
    were retried endlessly): MCP and permission prompts stalled. Now it gives up after four 15 s timeouts.
  - `esp_http_client_init` was not checked in `queue_client.c` (a crash when there is no memory).
  - The Desktop bridge's /24 scan sent the Bearer token to every address; now only to one that answers
    `401 token required` without it.
  - Any web page open on the Mac could post to the queue's `/ask` (localhost) and put questions on the watch; it now
    refuses requests with an `Origin` header or without `Content-Type: application/json`.
  - The token was on `curl`'s command line in `watch_event.sh` (visible in `ps`); it now goes through a file descriptor.

- **Boot loop in Wi-Fi init** — internal RAM ran out → LVGL and mbedTLS allocations moved to PSRAM (`lv_mem_psram.c`).
- **LVGL `wait_for_flushing` deadlock** — the esp_lcd SPI transaction counter is not thread-safe → panel commands
  (brightness, DISPON/OFF, SLPIN) are sent only while holding the LVGL lock.
- **The handler was not called during the WebSocket handshake (IDF v6)** → `ws_pre/post_handshake_cb`.
- **Calling `file_server_stop` from inside an MCP request locked up the server** → start/stop in the main loop.
- **XPowersLib bug** — `setChargerTerminationCurr()` writes to REG 62 (charge current) instead of REG 63 →
  REG 62/63 are written directly (200 mA charge, 25 mA termination). Battery percentage is computed from voltage.
- **Pressing the button counted as a motion wake** → `wrist_wake` also reads the button during the gesture check.
- **The screen flashed on a timer wake** — the BSP init turned the panel on → `display_start(dark)` sends
  brightness 0 + DISPOFF right after init.
- **A silent wake went back to sleep before fetching messages** → `s_round` busy flag; `!s_now` condition in the first wait.
- **The Morse sound was cut off by deep sleep** → wait until `alert_sys_busy()` is done.
- **The shutter sound was inaudible** → 120 ms of silence to warm up the amplifier, a longer sound, a higher level.
- **The periodic check never ran with Wi-Fi off** → Wi-Fi is turned on when the interval is up.
- **Timed sleep did not start with "Check on every wake-up" off** → timed checks made independent.
- **NO LINK showed while Wi-Fi was off on purpose** → only on a real connection problem.
- **Walkie went silent after the file server was split off** (`/api/info` 503) → `/api/auth`.
- **The eye-blink patch was empty** — the generator writes decimal numbers, the parser expected 0x.
- **Settings page overflow** — in `page()`, `pad_all` came after `pad_bottom` and reset it.
- **Stored settings used the Turkish NVS namespace `saat`** → moved to `mcpwatch` by a one-time migration in `settings_load()` (typed copy, `migrated` flag written last, legacy namespace erased); the migration code was removed after it ran.
- **The repository did not build on its own** — `wrist_wake` was outside the repository → moved to `components/wrist_wake`.
- **The watch IP changed (DHCP)** → the Claude Code MCP URL updated; the bridge finds the IP by itself.
- **Tests and docs used Turkish names** → files, folders, comments, messages and Mac helpers renamed to English (`git mv`, history kept).
- **Screenshot** — `lv_obj_get_ext_draw_size` is a private API → the offset is computed from the snapshot size.
- **Hardware Buddy "No response" (2026-11-28)** — Claude Desktop validates every `status` field (`bat.mA`,
  `stats.vel/nap/lvl` too, although REFERENCE.md says fields may be omitted); found in `~/Library/Logs/Claude/main.log`
  ("deviceStatus failed to pass validation") and the app's validator. Also: notifications capped at 180 bytes (macOS
  drops longer ones), the TX CCCD needs encryption and the watch initiates security on connect (writes without
  response to an encrypted-only characteristic are dropped silently and never start pairing).
- **Wi-Fi fails while Bluetooth is on (2026-11-28)** — not airtime but internal RAM: ~8 KB free, DMA-capable
  67-503 bytes, Wi-Fi could not allocate frames (`wifi:m f probe req`, `bcn_timeout`, reasons 2/4/200). Fixed by
  static Wi-Fi buffers 10 RX / 8 TX (was 16 / 16) and the buddy receive buffer in PSRAM, smaller buddy stacks:
  ~44 KB internal free, ~30 KB with Bluetooth connected. Also: Bluetooth starts after Wi-Fi joined, slow
  advertising, a relaxed connection interval, and the Wi-Fi disconnect reason is logged.
  Tried and reverted: LVGL draw buffers in PSRAM with `psram_dma_direct` on our own panel setup: the first
  transfer failed (`recycle spi transactions failed`) and LVGL hung (task watchdog).
- **Hardware Buddy phase 3 (2026-11-28)** — face line `5:BT` (OFF / ON / PAIRING / DESKTOP / WORKING / APPROVE),
  the tower crackles while a desktop session works, Buddy > Claude Desktop page (sessions, now, tokens today,
  recent lines, decisions, answer time).
- **Browser install wiped the settings (2026-11-28)** — the first install page flashed one merged image
  (`idf.py merge-bin`); merge_bin fills 0x9000-0xF000 (the NVS partition) with 0xFF, so Wi-Fi, the MCP token, the
  Bluetooth bond and all settings were lost although "keep" was chosen. The manifest now lists three parts
  (bootloader 0x0, partition table 0x8000, app 0x10000) and NVS is untouched; verified by reinstalling with "keep".
- **Battery number jumped on USB plug / unplug, early and confusing warnings (2026-11-29)** — the percentage comes
  from the voltage; unplugging puts the load on the battery (measured ~60 mV within seconds, ~110 mV after minutes
  at ~50 %), so the face fell 58 → 44 % in seconds and rose again on USB with charging off; the warning fired at a
  "37 %" that was ~52 % at rest, and a level passed in deep sleep was only seen at the next wake-up (75 % for the
  80 % threshold). Now: the PMIC is read at most every 2 s and shared (the face read it 4x/s, plus the charge mode
  from NVS 4x/s); load compensation +60 mV with the screen on, +30 mV dark (was +37 mV fading below 50 %); the shown
  number is held 30 s after a USB change, then moves 1 point per 30 s and never up on battery; the warning uses that
  same number (checked every 5 s) "on reaching" each level, like a phone. `battery` reports `percent_now` too.
  Then a strict rule: unplugged at 21 % the watch warned "21 %" at once (USB had reset the levels, so it caught up
  on the 30 % level). Now the levels above the number count as passed after an unplug and after a wake-up; a
  warning comes only at a level number. Exception: a cold start below the threshold warns once.
  Researched: the AXP2101 IRQ pin goes only to a 10 kΩ pull-up (net `EXIO5`), not to the ESP32, so the PMIC cannot
  wake the watch from deep sleep; a ULP poll over I2C would be the way.
- **Permission prompts: watch or queue, withdrawn when answered in the terminal (2026-11-29)** — with the watch
  asleep or MCP off, `watch_permission.sh` printed nothing and only the terminal asked. Claude Code shows its prompt
  in the terminal *while* the hook runs (the first answer wins), so a waiting hook costs nothing: the hook
  (`watch_queue.py permission`) now tries the watch directly, else the queue, with no time limit (hook timeout
  86400 s). Found while testing: **Claude Code does not end the hook when the prompt is answered in the terminal**
  (the process kept waiting), so the queued question still showed up on the watch. The hook now finds its tool call
  in the transcript (`transcript_path`, same name + input -> `tool_use` id) and ends as soon as a `tool_result` for it
  appears (allowed and run, or denied) or the request is interrupted. The queue withdraws a question when the hook
  process is gone (`/state?id=` says "withdrawn"); the watch asks that every 3 s while a queue question is on the
  screen, and watches the hook's connection (peek = closed) for a direct question, and closes it.
- **A grayscale JPEG showed up garbled in Files (2026-12-02)** — Faraday.jpg is one-channel (gray) with a sampling
  factor of 2x2 in its frame header; with one component the picture is decoded in 8x8 blocks whatever that field
  says, but `esp_new_jpeg` followed it. Before decoding, our in-memory copy of a one-channel JPEG gets 1x1 there
  (`fix_gray_sampling()` in `main/ui_files.c`); the file on the card is not touched.
- **Deep-sleep wake broken by automatic light sleep (2026-11-29)** — after power management came in, BOOT needed
  several presses to wake the watch from deep sleep and movement never woke it. Bisected: the firmware before power
  management woke at once; with frequency scaling but no light sleep (tickless idle off) it woke at once too; so the
  automatic light sleep left its wake-up / pad set-up behind (`CONFIG_PM_SLP_DISABLE_GPIO` is forced on by the S3
  GPIO-reset workaround). `gpio_sleep_sel_dis()` and an explicit sleep set-up for GPIO0 / GPIO21 did not help on
  their own. Fix: `before_sleep()` in `main.c` switches light sleep off (`esp_pm_configure`, 240 MHz) and clears all
  wake sources (`esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL)`); `wrist_wake` then arms only button,
  motion and timer. One short press and a shake wake the watch again.
- **Level bubble went to the low side (2026-11-29)** — a minus sign added on 2026-11-19 compensated an axis map
  that had been learned with the wrong left/right sign. The browser install of 2026-11-28 reset NVS, the level fell
  back to the default map (which is right: the `motion` tool reads the same map and was checked by hand), and the
  old minus now sent the bubble to the low side, in both the flat and the edge mode. Both minus signs removed
  (`main/ui_level.c`); the calibration offsets were reset by the same NVS wipe (run Calibrate once).
- **`5:BT` fell back to ON during a folder push (2026-11-29)** — the watch counts the Claude Desktop link as alive
  while a heartbeat snapshot came in the last 30 s (`buddy_linked()`). Claude Desktop sends no heartbeat while it
  pushes a folder, so after 30 s of transfer the face showed `ON` instead of `DESKTOP` (and the link looked gone),
  then `DESKTOP` again when the push ended. Every folder-push command (`char_begin` … `char_end`) now counts as link
  activity too (`push_cmd()` in `main/buddy.c`).
- **Speaker kept the DMA memory, SD writes failed (2026-11-28)** — after the first sound the BSP kept both I2S
  channels with their DMA buffers (~12.7 KB of internal DMA RAM, free DMA fell to ~1 KB). The SD driver then could
  not get a DMA bounce buffer: screenshots were "NOT saved" (`sdmmc_cmd: allocate_dma_buf: not enough mem`). Fixed
  by `main/audio_hw.c` (channels only while a sound plays, freed afterwards; TX only for the speaker).
- **Crash during a folder push + MCP + a permission prompt (2026-11-28)** — with internal RAM exhausted the I2S
  init failed (`i2s_alloc_dma_desc: allocate DMA buffer failed`); the BSP deleted the channels but kept the stale
  handles, so the next sound "succeeded" without a data interface and asserted (`bsp_audio_codec_speaker_init …
  (i2s_data_if)`), and the watch restarted. `audio_hw.c` clears everything after a failure; that sound is skipped
  (vibration only). Reproduced the same load afterwards: no crash.
- **Vibration kept running after a crash (2026-11-28)** — GPIO18 (motor, high = on) keeps its level through a
  software reset and nothing switched it off at boot. `app_main()` now sets it low first thing.
- **Delete / format stuck on "Deleting…" / "0 %" (2026-11-28)** — not the SD card: the 8 KB `files_job` task could
  not be created (largest free internal block 7.7 KB) and the result was never checked. Now 5 KB (since 2026-12-02
  on a PSRAM stack), and a failed start shows "Not enough memory right now" (web format: `503`). An early-boot audio init that reserved the I2S
  DMA memory for good made the format hang every time and was reverted.
- **Internal RAM (2026-11-28/29)** — task stacks from measured high-water marks (LVGL draw threads 8 → 4.5 KB ×2,
  bootbtn 12 → 7, queue 6 → 4.5, buddy_rx 6 → 4, buddy_ask 4 → 3, web server 8 → 7.5 KB; 6 KB was too little for the
  MCP screenshot: 436 bytes left), `ALWAYSINTERNAL` 512 (~43 KB) and our static buffers in PSRAM: idle free
  internal RAM ~10 KB → **~79 KB**, DMA ~3 → ~71 KB; MCP response times unchanged (~80 ms, screenshot ~0.9 s).
  `watch://status` reports `memory` and `last_reset`. Later (2026-12-01/02) Bluetooth trimmed and the task stacks in
  PSRAM: ~92 KB (see section 5; re-measured 2026-12-05: ~89 KB with Claude Desktop linked, ~122 KB Bluetooth off; 2026-12-13: ~82 / ~115 KB).
- **White screen on wake-up (2026-11-26)** — LVGL's first, empty screen uses the light default theme and was
  drawn while `ui_init()` was still building the UI. `display_start()` now makes that screen black under the LVGL
  lock, and clears the panel memory to black before it is shown.
- **Question keyboard (2026-11-26)** — the "1#" / "ABC" captions overflowed their keys: the theme's 30 px keyboard
  inset came on top of the question screen's 20 px. The keyboard now spans the screen (6 px edge), only the bottom
  row is kept away from the round corners (an invisible key at each end), the mode keys are wider and drawn in a
  smaller font ("1#" 20 px, "ABC"/"abc" 16 px), centred in the box LVGL sized for the 22 px font. The "1#" page uses a copy of LVGL's symbol layout with the same bottom row.

## 7. Known issues

- **Tearing when switching to the Level screen** (partial 50-line buffer + expensive shadows).
- **Scrolling does not follow the finger**; the page jumps once the gesture ends.
- **Queue delivery stops while the computer sleeps** (Mac: `sleep 1`, `womp 0`; `caffeinate` was used for tests).
- **Claude Desktop for Windows** sends no Bluetooth prompt for Write / Edit: the watch learns it and asks through
  the hook, but the first such question (and every one from a Cowork session) shows on the computer only.
- **The watch IP can change via DHCP**; the bridge and the hooks find it again (`~/.mcpwatch_ip`, then a /24 scan);
  only the optional direct HTTP set-up keeps a fixed IP.
- Battery measured only for the S1–S6 settings (README "Battery life (measured)"); no full 0 % discharge (a Bluetooth
  folder push with Wi-Fi on and the screen awake: ~45–50 % per hour).
- **BOOT and movement do not light a dark screen while the watch stays awake** (Bluetooth or MCP on): they only
  wake it from deep sleep; touch does. Not added yet (2026-11-29).
- **Internal RAM**: ~82 KB free with Wi-Fi, MCP, Bluetooth (Claude Desktop linked) and the SD card running, ~115 KB
  with Bluetooth off (re-measured 2026-12-13 on the launch firmware; 89 / 122 KB on 2026-12-05), ~55-60 KB at the
  busiest moment on 2026-12-05 and 49 KB the lowest seen since start-up on 2026-12-13 (was ~10 KB). The last big item is the display buffer (82 KB at 50 lines); fewer lines would free
  more but slows the animations. Running the BLE controller from flash (+~20 KB) was not needed.
- **Claude Desktop prompts during a folder push** can reach the watch late (no heartbeat while it pushes).
- **Progressive JPEGs** are not previewed in Files.
- The double-shake gesture is experimental (needs the FIFO + gyroscope).

## 8. Renamed names (2026-11-25)

| Old | New |
|---|---|
| `arsiv/` (`gozcu`, `mcp_su_terazisi`, `olcum`, `tema_wardenclyffe_uretec`) | `archive/` (`home_guard`, `mcp_level_tool`, `ruler`, `theme_wardenclyffe_generators`) |
| `mac/saat_kuyruk.py`, `saat_mcp_kopru.py`, `saat_dinle.swift` | `mac/watch_queue.py`, `watch_mcp_bridge.py`, `watch_listen.swift` |
| `~/.saat_kuyruk_token`, `~/.saat_kuyruk.json/.log`, `~/.saat_mcp_ip`, `~/.saat_mcp_tools.json`, `~/.saat_dinle.log` | `~/.mcpwatch_token`, `~/.mcpwatch_queue.json/.log`, `~/.mcpwatch_ip`, `~/.mcpwatch_tools.json`, `~/.mcpwatch_listen.log` (copied over once on 2026-11-25) |
| MCP server name `saat` (Claude Code, Claude Desktop) | `watch` (tools `mcp__watch__*`) |
| UDP discovery `SAAT-KUYRUK?` | `MCPWATCH-QUEUE?` |
| NVS namespace `saat` | `mcpwatch` (migrated once on first boot, legacy namespace erased) |
| mDNS `amoled-saat`, BLE `AMOLED-Saat` | `mcpwatch`, `MCPWatch` (BLE later `Claude-MCPWatch-XXXX`, for Hardware Buddy) |
| `project(amoled_saat)` → `amoled_saat.bin` | `project(mcpwatch)` → `mcpwatch.bin` |
| Local folder `~/esp/projeler/amoled_saat` | `~/esp/projeler/mcpwatch` (Claude Desktop bridge path updated) |

Kept on purpose: the Turkish letters of the on-watch keyboard (`ui_ask.c`, a feature).

Verified on the watch after flashing (2026-11-25): Wi-Fi reconnected and the stored token was accepted
(settings kept), MCP initialize / tools/list and 401 on a wrong token, a question through the Mac queue
(found via `MCPWATCH-QUEUE?`), a direct `ask_choice` from Claude Code, a question from Claude Desktop through
`watch_mcp_bridge.py`, and live listening on the Mac with `watch_listen`.

NVS migration verified on the watch (2026-11-25): the first boot logged `NVS migration "saat" -> "mcpwatch":
33 entries` and `legacy NVS namespace "saat" erased`; the stored token, settings and alarms were kept, and the
queue, direct MCP, the Claude Desktop bridge and live listening worked again. Older firmware would now find
no settings (Wi-Fi is not affected).

Cleanup (2026-11-25): with the watch migrated, the migration code (`settings.c`), the Mac helpers' copy of the
legacy `~/.saat_*` files and the queue's reply to the legacy discovery query were removed.

## 9. Maybe someday

Ideas, not promises. Some of these will happen, some will quietly stay on this list forever,
and the watch has no opinion either way. Please don't set an alarm for them.

- [ ] Router-less walkie-talkie over ESP-NOW
- [x] LaunchAgent: start the queue server at login (`mac/install.sh`)
- [ ] Fix the tearing on the Level transition (remove shadows, pause updates during the transition)
- [ ] Finger-following scrolling (tileview)
- [ ] Night / field red mode
- [ ] Measure battery capacity and consumption (consumption: S1–S6 done; capacity / full discharge still open)

## Dated log (newest first)

The entries below are in order, newest first; the battery runs S1–S6 (2026-12-05 … 12-10) are together at the end.

## 2026-12-13 — Claude Code status events on the Mac; Codex's approval policy

- **The Claude Code page stayed still (Mac):** `mac/watch_event.sh` started its sender as `( cmd & )` behind a pipe;
  sh without job control gives such a command `/dev/null` as input, so from 2026-12-11 (980644a) every event reached
  it empty. The whole pipe now goes to the background (f68a7cf); an event shows on the watch within seconds.
- **Codex asked nothing:** started with no options, Codex's default policy let commands run in its sandbox or fail
  outside it without a question (`sandbox_approval` false), and started in `~` the Desktop was inside the sandbox.
  With `approval_policy = "on-request"` in `~/.codex/config.toml` and Codex started in the project folder, a delete
  and a write on the Desktop asked on the watch (one through the queue: answered after 4.5 minutes, Codex waited).
  Step 5 of the installer now offers the line (backup first; a policy set by the user stays; uninstall removes only
  its own line). The hook's waits stay 60 s on the screen and 90 s in the queue (the user's choice).
- **Permission hook log:** when the watch does not answer, the reason of each try goes to the log (f63a9bd). On a
  freshly flashed watch the Mac marked it down after unanswered ARP queries (`host_down_time` 20 s) until its first
  queue check; the user chose no change for this.

## 2026-12-13 — Fixes from a full review before the launch

A full read of the repository by Claude (chat) found four code issues and eight document ones; all fixed the same day.

- **UTF-8 on Windows (H1):** Windows' Python (before 3.15) reads pipes and files in the ANSI code page (cp1254 on a
  Turkish system), so an "Ş" or an emoji in an MCP or hook message could stop the bridge, the hooks or the queue.
  Every entry point now switches stdin / stdout / stderr to UTF-8 (`watch_queue.utf8_stdio()`), every text file is
  opened as UTF-8 (configs as `utf-8-sig`: a BOM from Notepad is fine), subprocess output is read as UTF-8, and the
  Startup `.cmd` switches cmd.exe to UTF-8 first (`chcp 65001`) for a user name with Turkish letters.
  `platform_test.py` sends Turkish letters and an emoji through stdin / stdout, the queue file and the set-up's JSON.
- **Replayed signatures (H2, `mcp_server.c`):** the watch kept the last 64 signatures in a ring, so after 64 other
  requests a captured one could be sent again within its 2-minute window. Now 1024 entries (the first 64 bits of each
  signature, 12 KB in PSRAM), each kept for 2 windows; when all are that fresh a new request gets 503 (not 401, so
  the computer does not start pairing) until the oldest is old enough.
- **An older watch (H3):** a watch from before 2026-12-11 refuses signed requests, and the helpers kept pairing again.
  Pairing now says "The watch's firmware is older than these helpers" when `/pair` is missing (404) or the fresh
  token is still refused (401), and waits an hour before trying again. README "Install from the browser": keep the
  watch and the helpers on the same release.
- **Discovery (H4, `queue_client.c`):** a device answering the broadcast from four addresses could keep the real
  queue out of the four the watch looks at. Queues that have given a signed answer are remembered (RTC) and go first.
- **Documents:** the Security item about sending the token to an address that answered like the watch (now: never
  sent, except at pairing and with Direct HTTP); "claude-collab NN" references in code and documents replaced (the
  collab is private); "not yet tried on a Windows PC" notes updated; the pairing question says **Pair this
  computer?**; file permissions on Windows; an ESP-IDF option that no longer exists dropped from `sdkconfig.defaults`;
  `platform_test.py` says it is for macOS and Windows only.

- **A second review, of the documents against the code (same day):** the PIN, the login form and the session cookie of
  the file manager and live listening also go in plain HTTP - now said in README Security and SECURITY.md (switch
  File server / Walkie off when done); the install page names `windows\install.cmd` and no longer the Connection
  screen's command; the "current state" parts of this file (watch face drawing, the helpers' folders, Bearer)
  brought up to date, and the dated entries put in order, newest first; ROADMAP 7 and 11; the folder push limits
  said the same way twice; `platform_test.py` in the repository layout; the font comment in `ui.c`. The watch's own
  texts say "computer" instead of "Mac" (pairing, Connection, the queue line "Queue: <host>:8765", the low-battery
  note, New token: the computer pairs again by itself). Internal RAM measured again on this firmware: ~82 KB free with
  Claude Desktop linked, ~115 KB with Bluetooth off (89 / 122 KB on 2026-12-05), 49 KB the lowest since start-up.

## 2026-12-12 — Windows on a real PC, two computers, Claude Desktop over Bluetooth

**Windows on a real PC (2026-12-12, ROADMAP 4):** a Windows 11 PC reached over SSH; Python 3.12, Git, Claude Code
installed with the official installers. `install.cmd --yes`: hooks, Startup-folder queue; Claude Desktop (Store
install) got the bridge in the package folder. Pairing first failed: the watch did not answer the PC's first tries
(ARP missed during the watch's Wi-Fi power save; measured: an answer after 3 tries of 2 s, or none within 12 s), so
`find_watch_host` now tries the known address 5 times. Tried by the user: permission questions Allow and Deny from
Claude Code (in its default permission mode: in "auto" nothing is asked), live listening, Hardware Buddy and folder
push. New `mac/watch_listen.py`: live listening on Windows without a browser (WebSocket by hand, winmm waveOut via
ctypes; checked from the Mac with `--no-play --record`: 5.8 s recorded, ends when the watch stops). The Walkie-page
fallback in the bridge is gone. The PC's Wi-Fi was a Public network: noted in README.

**Signed requests over ~330 bytes were refused (2026-12-12, `mcpw_sign.c`):** a Claude Desktop file question from
the PC got 401 and went to the queue (so it showed on the watch after it was answered on the computer). Replayed
from the Mac: 314 bytes passed, 364 failed, whatever the text. ESP-IDF's SHA driver sends an update longer than
256 bytes (`SHA_DMA_MODE_THRESHOLD`) to the hardware by DMA, and with the request body in PSRAM the hash came out
wrong. The HMAC now feeds the hash 64 bytes at a time through a buffer on the stack (block mode). Tried: 264-1014
bytes and the PC's real request all accepted. Very likely also the cause of the "answer not signed by the queue"
seen now and then with long notices (the same code checks the queue's answers).

**Claude Desktop for Windows sends no Bluetooth prompt for its file tools (2026-12-12, `buddy.c`):** with Hardware
Buddy linked, a Code-tab permission hook is left to Bluetooth (one question, not two). On Windows the heartbeats
then said `waiting 1` but carried no `prompt` for Write and Edit (Bash prompts did come), so those questions showed
only on the computer. The watch now notes the tool of the hook it left to Bluetooth; when a waiting session sends
no prompt within 6 s, that tool goes on a list (up to 6, kept over deep sleep), and the hook asks on the watch over
Wi-Fi for it from then on; a prompt for that tool takes it off again. The first question for such a tool still
shows on the computer only. Tried on the PC: Write and Edit learned, then asked on the watch over Wi-Fi, Bash still
over Bluetooth, a Write after a Bash still on the watch. A per-minute log line says what the heartbeats carry.

**Two computers with Claude Desktop, Bluetooth linked to one (2026-12-12, `buddy.c`, `mcp_server.c`):** a Desktop
hook was left to Bluetooth whenever Bluetooth was linked, also when it came from the other computer, so the Mac's
question showed nowhere on the watch while the PC was linked (seen 05:21 and 05:38), and once the wait of the PC's
open question made the watch note the Mac's Bash for the PC. The linked computer's IP address is now learned (a
hook and a Bluetooth prompt for the same tool within 3 s, or a hook whose wait starts in the heartbeats) and kept
with its entry (+4 bytes, 220 bytes of RTC SLOW in all); a Desktop hook from another address is asked over Wi-Fi.
A tool is noted only when the wait began with that hook. Tried: PC linked, its Bash over Bluetooth taught
192.168.0.184; the Mac's Bash then came over Wi-Fi, once, and ran.

**Per computer, and one card (2026-12-12, `buddy.c`):** the list of tools whose prompts do not come over Bluetooth
was one for the watch, so a Mac after the PC first asked twice (the hook over Wi-Fi, then the Bluetooth card that
closed at once) and the PC after the Mac had to learn again. It is now kept for each linked computer (its Bluetooth
identity address, up to 4, 10 bytes each in RTC memory: 196 bytes of RTC SLOW used in all), and a Bluetooth prompt
for the tool whose hook question is open on the watch (or answered in the last 5 s) is not shown again; a prompt
that comes before the hook keeps the hook from asking. Only Claude Desktop's hooks count, not a terminal's. Tried:
PC learned Write, Mac asked once over Bluetooth, back on the PC the first Write was asked on the watch at once.

**The first message after a computer restart (2026-12-12):** after a Windows restart the first question went to
the queue although the watch was awake with MCP on. The PC had forgotten the watch's hardware address, and its
broadcast ARP queries were often missed while the watch's Wi-Fi was in power save (measured: no answer within 15 s
in 3 of 6 tries; with the file server on, i.e. no power save, all 6 answered). Two changes: the watch sends a direct
ARP request to every queue computer once a minute while the MCP server is on (`arp_tick()` in `queue_client.c`; a
computer asked for its own address records the sender, RFC 826), and `common/` checks a saved address with longer
waits (`REACH_TIMEOUTS` 1.5 / 2 / 3 s, `watch_reachable()`). Tried: the PC's entry deleted three times came back by
itself after 31, 61 and 60 s; after a restart the first question went straight to the watch. Battery: at most about
0.3 mAh an hour with two computers (the radio awake ~100 ms per packet), under a thousandth of the MCP-on drain; S1,
S2 and S4 run no such code (MCP or Wi-Fi off).

**Windows notifications (2026-12-12):** the queue started over SSH ran in session 0 (no desktop), so it was
restarted by a log-in (Startup folder, session 1); a signed `POST /notice` from the Mac, like the watch's low
battery notice, then showed as a Windows notification (PowerShell NotifyIcon).

**Codex permission through the queue: 90 s (2026-12-12):** with the watch asleep, Codex's agent polled the
waiting command every 30 s and ended it after 124-196 s (three tries on Windows, also seen on macOS); the hook kept
waiting, so its question stayed in the queue for a Codex that had given up, and on Windows (where Codex does not end
the hook process) blocked later questions. `common/codex_permission.py` (developed by Codex, changed by Claude Code):
`QUEUE_WAIT_S = 90`, then no decision and Codex asks in its terminal. Codex's own review (asked by the user) pointed
to its app-server approval flow as the lasting way; `features.code_mode=false` was tried and did not take effect.

**Queue fixes from the two-computer tests (2026-12-12, `queue_client.c`):** (1) now and then the watch refused
a Windows PC queue's answer as "not signed" (the same answer passed a moment later; the signature itself checked out
in Python and in `mcpw_sign.c` built on the Mac): it now logs the lengths read and the signature header's length
when that happens, and asks once more for a GET (`/pending`, `/state`; never an `/answer` twice). (2) The same request
twice within a second had the same signature and the queue refused the replay (401): `sign()` waits into the next
second when the signature would repeat. (3) Notifications came within a second and each replaced the one before:
the next one waits until the card is gone (OK or its time; `ui_ask_notice_open()`). Tried: four long notices from
the PC's queue in a row, all shown one after the other, no 401, no unsigned answer.

**Codex on Windows (2026-12-12):** Codex 0.177.1 from its GitHub release (SHA-256 checked, signed by OpenAI)
in `%LOCALAPPDATA%\Programs\Codex`; the set-up added the watch MCP server and the permission hook. With
`--ask-for-approval on-request --sandbox read-only` (this Codex has no `untrusted`) creating and deleting
`Desktop\codex.txt` were asked on the watch; Allow went back and Codex ran them.

**The watch looks at every queue (2026-12-12, ROADMAP 4):** with the queue on the Mac and on the PC, the watch
used only the queue that answered its UDP broadcast first and kept that address across deep sleep, so the PC's
questions never came. `queue_client.c`: every check broadcasts again and collects every answer (two rounds of 400 ms
once one answered, up to 4 queues), looks at each queue in turn; notices go to all; the last found list (RTC) and
then NVS `q_ip` when nobody answers; the status "Mac not found" is now "No queue found". Tried: the watch asleep
with a 1-minute timer, a permission question from Claude Code on the Mac and one on the PC at the same time; on
waking the watch found 192.168.0.154 and 192.168.0.184, showed both, and both answers (Allow) were applied.

## 2026-12-11 — The Mac signs its requests to the watch: the token stays on the Mac (a review)

Claude's 33/F1: the signed permission reply (2026-12-10) did not stop a device that captures the traffic, because
the same request carried the token as `Bearer` - it could sign an "Allow" itself. F2: a leaked token also opens the
queue's questions. First (af216a4) the queue stopped taking a plain Bearer and the README said what the signature
does not stop. Then, at the user's request, the lasting fix the same night:
- The Mac scripts sign every request to the watch like the watch signs its requests to the queue:
  `Authorization: MCPW-HMAC <ts> <HMAC(token, "<ts>\nPOST\n<path>\n<body>")>` (`watch_queue.py` watch_auth /
  watch_post, the bridge's `post_once` - Claude Code, Claude Desktop and Codex -, the permission hook, the status
  hook through the new `watch_queue.py event`, token_works, `battery_log.py`). The path carries a random `?r=`: the
  watch takes each signature once, and two equal requests in the same second (seen in the first test) had the same
  one.
- The watch (`/mcp`, `/hook/permission`, `/hook/event`; `mcp_auth_start` / `mcp_auth_body` / `mcp_auth_refuse`)
  checks the signature over the body, a 2-minute window around its clock and a list of the last 64 signatures. When
  the clocks differ it answers 401 `{"error":"clock","time":N}` signed for that request (as the queue does for the
  watch); the Mac checks it and signs again with the watch's time. A permission reply ("buddy" too) is signed only
  after the request was checked. `Bearer <token>` still works for the direct HTTP set-up.
- The token now crosses the network only at pairing (and with the direct HTTP set-up). Captured traffic shows the
  questions and answers but gives nothing to sign with.
Tested: `test/sign_test.py` 165 checks (the watch's C code checks the Mac's Python signatures; changed path, body,
time, upper-case hex, Bearer and a cut signature refused; the clock answer signed the same on both sides). On the
watch: a signed request; five equal requests in one second; a replay, a wrong signature, a changed body, path or
query refused; Bearer still accepted, a wrong one refused; a Mac clock 15 min behind and 1 h ahead recovered through
the signed clock answer; the bridge (tools/list, battery, screenshot), token_works, the status hook, battery_log
dump (96 records); a Claude Code and a Codex permission question answered directly with Deny -> deny.

**Windows next to macOS (2026-12-11 night, ROADMAP 4):** the helpers in `mac/` branch per platform:
`watch_queue.py` (PY, spawn_bg, notifications and the update question through PowerShell, `hook-event`, queue
start), `mcpwatch_setup.py` (exec-form hooks, Claude Desktop config path, Startup-folder queue, no player),
`watch_mcp_bridge.py` (Walkie page in the browser), `battery_log.py` (keeps the PC awake); `mac\install.cmd` /
`uninstall.cmd`; `.gitattributes` keeps CRLF for `.cmd`. Tested on the Mac: `test/platform_test.py` 21 checks,
`bridge_test.py`, sign tests; macOS behaviour unchanged. Windows: CI job "Helpers on Windows"; not yet tried on a PC.

## 2026-12-11 (continued)

**New watch-face background (2026-12-11, the user's choice):** `TeslaTower.jpeg` (generated with Google Gemini from
the author's prompt and edited by the author; same 788 x 1505 size and fit as `wtower2.png`) as grey #808080 lines on
black (`archive/theme_wardenclyffe_generators/tesla_bg.py`; lit variant #E0E0E0 for the scan band). Estimated from
the pixels: mean light 0.72 % of the screen against 1.14 % for the navy blueprint (white lines would have been
3.28 %); CPU and animation speed unchanged (the background was already a pre-drawn image). The animations keep their
old dome geometry: the red "waiting for you" dome was looked at on the watch and kept as it is. The screenshots in
`docs/screenshots/` were taken again the same evening: `watch_face`, `face_waiting`, `face_working`,
`face_reply_sent`, `desktop` and `buddy_push_watch` (a real folder push from Claude Desktop over Bluetooth).

**Settings → Brightness: a 50% button (2026-12-11, the user's wish):** left of the slider, on one line with it;
a tap sets 50 % at once (slider, screen, saved). Tested on the watch: the button works, its label is centred, and
the slider leaves room for its knob at 100 %.

**Direct HTTP switch (same night, the user's decision after 34):** **MCP → Connection → Direct HTTP (token)**, off by
default and remembered (NVS `mcp_direct`). Off: a correct `Bearer` gets 401 "Direct HTTP is off on the watch (MCP >
Connection > Direct HTTP)" and the page shows the pairing hint instead of the `claude mcp add` command; on: Bearer is
accepted and the page shows the command with a warning that it sends the token with every request. The default is
the simple promise (the token crosses the network only at pairing); a computer without the bridge (today: Windows)
can still connect by choice. Tested on the watch: off -> Bearer 401 with that text, a wrong Bearer "token required",
signed 200, an unauthenticated probe still "token required" (the bridge's discovery); on -> Bearer 200; kept across a
restart; off again -> Bearer 401. A one-hour test of signed long answers (tools/list, screenshot ~64-77 KB, 6 KB ping,
every 30 s, 2026-12-10 23:55 - 12-11 00:56) gave 348 calls, 0 wrong signatures (ROADMAP 22 still not reproduced).

## 2026-12-10 — The user's README findings (BenimTespitlerim-1)

- The watch face showed `79% FULL`: FULL appeared as soon as the charger stopped (Normal mode), while the number
  shown still climbs 1 point per 30 s. Now the lightning stays until the number reaches 100, then `FULL`
  (`main/directives_face.c`).
- Battery table: drops over 100 % per hour read as impossible. The column now says it is points of a full battery
  per hour (over 100 % = less than an hour), and the times follow the numbers (S3 50-65 min, S5 55-65 min, was 1 h).
- "If the watch crashes" begins with the user's introduction (translated).
- Seen on the watch (2026-12-10, 23:54): on USB, Normal mode, the charger stopped at 100 % -> `100% FULL`. The other
  case (the charger stops while the number is still below 100 -> lightning) has not been seen on the watch yet.

## 2026-12-10 — Small security fixes (a review)

- E5: an upload went through `<name>.part` and moved an existing file aside as `<name>.old`, deleting the user's own
  files of those names. Now `<name>.mcpw-part` / `<name>.mcpw-old` (long names are on).
- E6: the web PIN was written to the serial log at every start; logs get shared. No longer: the PIN is on the screen.
- E7: `POST /api/logout` needed no login, so anyone on the network could end the browser's session. Now only a
  logged-in browser can.
- E8: `~/.mcpwatch_queue.json` and `~/.mcpwatch_queue.log` were written with the default mode (644) although they
  hold commands, paths and answers typed on the watch. Now 600; an older log is set to 600 at the next line.
- Tested on the watch (2026-12-10): E5 - in a test folder next to `a.txt.part` and `a.txt.old`, replacing `a.txt`
  left both untouched and no `.mcpw-*` file behind; E6 - the boot log no longer shows the PIN; E7 - a logout
  without login got 401 and the session kept working, a logout with it worked and the old cookie then got 401;
  E8 - after a restart of the queue both files are 600.

## 2026-12-10 — The watch's permission reply is signed (a review)

Claude's E1 finding: the queue was signed both ways, but the direct permission question was not - the Mac
wrote whatever came back from the watch's address to Claude Code. A device that took that address (DHCP, ARP
spoofing) could answer "allow". The user chose the lasting fix: the Mac sends `X-MCPWatch-Nonce` (16 random bytes,
hex, new for every question), the watch answers with `X-MCPWatch-Sig` = HMAC-SHA256(token, "hook\n<nonce>\n<reason>
\n<body>") (`main/mcpw_sign.c` mcpw_hook_sig, `mac/watch_queue.py` hook_sig). The Mac acts only on a reply that
carries it; an unsigned one is logged ("not signed - ignored") and the question goes to the signed queue. The Mac
writes the decision itself (allow / deny, its own deny text) instead of passing on the watch's body. A request
without a nonce (a Mac script from before this) gets 400 from the watch and goes to the queue as well.
Tested: `test/sign_test.py` (the watch's C code and the Python side give the same signature; a changed body,
reason, nonce or a missing signature is refused; a nonce that is not 32 hex digits is refused) - 141 checks
passed. On the watch: a direct question answered with the signed reply; then a fake "watch" on the Mac answered
an unsigned allow - ignored, the question went to the queue and the watch's own answer decided.
Codex's direct path (codex_permission.py -> bridge.forward -> MCP `ask_choice`) was still unsigned; the same
evening: `/mcp` signs its answer when the request carries `X-MCPWatch-Nonce` (mcpw_hook_sig with the reason "mcp",
which no permission reply uses; other MCP clients send no nonce and see no change). The Codex hook asks for it
(`forward(..., signed=True)`); an unsigned answer is not used and the question goes to the signed queue. Tested on
the watch: a Codex question directly, Deny -> deny; a fake "watch" answering an unsigned Allow -> ignored, the
question came through the queue, Deny -> deny.

**Open (2026-12-11): two wrong signatures, not reproduced.** While trying to sign every MCP answer (dropped at the
user's request: only Codex's permission questions ask for a signature), the watch's signature did not match for
`tools/list` (5.7 KB) and a screenshot (76 KB) - twice each, the same evening, while short answers matched. After a
restart with the same firmware: answers from 37 bytes to 8 KB (a long JSON-RPC `id` echoed back), Turkish, escapes,
emoji, and 100 calls of `tools/list`, screenshot (~64 KB), a 6 KB ping and battery all matched. So not the size
(allocations over 512 bytes are in PSRAM in both cases). Guess, not shown: the SHA hardware reads long inputs by DMA
and may see stale PSRAM when the cache has not been written back. A fix that hashes through a small internal buffer
was written and taken back (not proven while the fault does not show). A one-hour test (a signed `tools/list`,
screenshot and 6 KB ping every 30 s) runs to catch it. The signed messages in use (permission answers, queue
questions up to ~1.5 KB, the watch's answers up to 512 bytes) matched in every test.

## 2026-12-10 — The 1 KB rule for question and permission cards (a review)

The user's decision after Claude's E2 finding (cards cut a command at 160 bytes, a URL at 120, a file to its name,
and still offered Allow): every card is limited to **1 KB**; a longer message shows its first and last ~0.5 KB
(`(1024 - 5) / 2` = 509 bytes, cut at character boundaries) with `\n...\n` between, and **Allow is always offered** -
also for Codex, whose adapter used to take Allow away from a request that did not fit (Codex's rule, changed at the
user's request). The limit was 2 KB first; on the watch 2 KB was a long way to scroll and the scrolling wavered
(the display's known tearing, below), so the user settled on 1 KB after trying it. One function on the watch
(`main/ui_ask.c` fit_message, `UI_ASK_MSG_MAX` in `ui_ask.h`) serves every path: MCP tools, the Claude Code hook,
the queue, Bluetooth (the Desktop hint is now kept whole, was cut at 199 bytes without "..."). The card's text is
built from labels of 6 lines each, broken where one label would break them: LVGL lays a label's whole text out again
for every band it redraws, so one long label made scrolling crawl. The Mac does the same (`watch_queue.py`
fit_message: the queue's 600-character cut is gone, permission_message, codex_permission.py), so the queue never
sends the watch more than its 8 KB read limit. The card now shows the whole command, the file's full path (was only
its name) and other tools' input as JSON. E4: the permission hook sends the watch only the fields its card shows
(`watch_request`), each already fitted - no longer a Write's whole file in plain HTTP. Tested: on the Mac, Python
and C give the same text for short, exactly-at-the-limit, limit + 1, Turkish, emoji and mixed input, never over the
limit, and fitting twice changes nothing; on the watch, a 3 KB Bash request through the queue and directly, Allow
answered both times.

*The sections from here to "S3 — 2026-12-05" (sender logos, Codex permission routing and the S1–S6 battery
measurements) were written by Codex (OpenAI's coding agent), which did this work with the user.*

## 2026-12-10 — Crash report: watch://crash and the start-up log

The coredump partition keeps the last crash, but reading it needed USB and ESP-IDF. `main/crash_report.c` gives a short
summary of it (`esp_core_dump_get_summary` + `esp_core_dump_get_panic_reason`): task, reason, backtrace addresses,
firmware ELF SHA; no registers, no memory, safe to share. At the first start after a crash (reset reason panic or
watchdog) the time and the running version are saved in NVS (`crash_meta`, matched to the dump by pc and the first
backtrace address); the dump itself has no time. MCP resource `watch://crash`; on every non-silent start while a dump is
kept, three `crash:` lines in the serial log (~20 ms; timed silent wake-ups skip it). Release assets now include
`mcpwatch.elf` (56f7163) to decode the addresses.

Tested with a temporary build (not committed) that called `abort()` once 20 s after start: the start-up lines and the
decoded backtrace pointed to the right line. The first `watch://crash` read then crashed the watch itself: reading
flash freezes the cache, and the web server task's stack is in PSRAM (`assert failed:
esp_cache_freeze_caches_disable_interrupts ... s_task_stack_is_sane_when_cache_frozen()`). The new report caught and
named its own bug: decoded, the backtrace ran from `resource_read` through `crash_report_json` and
`esp_core_dump_get_summary` to `esp_partition_mmap`. Fix: the partition is read by a short helper task (FreeRTOS takes
its stack from internal RAM) into an internal-RAM buffer. After the fix: three reads ~0.05 s each, no restart; the
start-up lines told the old dump came from "an older firmware". Real build flashed, partition erased:
`{"crash": false}`.

## 2026-12-09 — Double wake-up after timed checks: a panic reboot, fixed

On the Dec 8 S2 run every timed wake-up on battery was followed 16–18 s later by a second, ordinary boot. The battery
log now records what woke the watch and why the chip last reset (commit 2a2655c); on battery at a 10-min interval
the second boots showed up as `wake power_on, reset panic` (5 of 6 wake-ups). Not seen on USB, nor at a 1-min interval.
A coredump partition (64 KB at 0xF10000) caught the crash: `esp_lvgl_port`'s `ESP_ERROR_CHECK` on
`esp_lcd_touch_read_data` returned `ESP_ERR_INVALID_RESPONSE` and aborted. `display_sleep()` hibernated the FT3168
after `lvgl_port_stop()`, which only sets a flag; the LVGL task could still read the sleeping chip. The touch input is
now removed from LVGL before the chip hibernates (commit 6d85650). Re-test at 23:12–23:37: two timed wake-ups, no
panic, coredump partition empty.

The S2 rate of the Dec 8 run (~7.25 points/hour) includes these reboots (screen and Wi-Fi each time); the Dec 6 rate
(~5.35 points/hour) is the better estimate until S2 is repeated on the fixed firmware.

## 2026-12-07 — Sender logos, Codex permission routing and S2 sample

The watch now centers the Claude and OpenAI symbols (36 px each, 20 px apart) and pulses the sender's logo. The firmware was flashed and verified. During the Dec 6 permission tests the Mac received an Allow from the watch at 18:58:25 and an Ask in terminal at 19:03:41. These tests exercised the queue. One earlier request was withdrawn when the calling agent terminated its pending tool call.

The 68-row battery log contained seven consecutive USB-free timed wake-ups on Dec 6 from 08:20:03 to 09:49:51 at approximately 15-minute intervals. The voltage-derived reading fell from 83% to 75% (8 percentage points in 89 min 48 s, about 5.35 points/hour). The watch also delivered messages during this interval. At 09:53:51 an ordinary wake read 77%; the next recorded sample was on USB. This short mixed-use interval does not establish full-charge runtime.

## S2 overnight battery run — 2026-12-07 00:49 Istanbul

User reported start at 78%. Planned conditions: USB disconnected, MCP server and Bluetooth off, 15-minute checks with deep sleep between checks. Start time is the Mac timestamp of the report. User-confirmed target: 24 timed wake-ups, expected around 06:49 Istanbul after six hours. Verify actual wake intervals and USB status from the watch log after the run.

S2 evaluation: the 96-row on-watch log exported to ~/mcpwatch_battery_log_20261207_225924.csv retained 92 consecutive USB-free timed wake-ups from 03:06:56 to 04:53:46 on Dec 7. The 91 intervals were 69–72 seconds (median 70), versus the intended 900 seconds. Over that segment the gauge fell from 55% (3747 mV) to 23% (3635 mV), about 18 percentage points/hour. Earlier records from the 00:49 start were no longer retained. No samples cover the long gap until 22:55:56 (0%, 3295 mV, USB off); the first USB charging record is 22:56:54. The user reported seeing 0% and plugging in at 23:58; the timestamps disagree. Actual depletion time and battery life at a 15-minute cadence remain unverified. Check the configured interval and actual spacing of early timed wakes before repeating the six-hour run.

## S2 timer validation — 2026-12-07 23:11 Istanbul

User reported pressing Set timer at 23:11 with 24% battery for the 15-minute S2 run. First three expected timed wakes: 23:26, 23:41 and 23:56. The 24th would be at approximately 05:11 on Dec 8 if the schedule continues uninterrupted. On battery, firmware skips scheduling a timed queue wake when the gauge is below 20%; verify wake timestamps, USB flags and gauge readings before treating a shortened run as a timing fault.

## S2 six-wake run — 2026-12-07 23:25 Istanbul

User reported the test started at 23:25 with 41% battery, USB disconnected and a 15-minute interval. This is a separate run from the 23:11 attempt at 24%. Target: six automatic wake-ups, expected Dec 7 at 23:40 and 23:55, then Dec 8 at 00:10, 00:25, 00:40 and 00:55. These are projections; use the on-watch battery log to verify timestamps, USB status and battery change after the run.

Result from ~/mcpwatch_battery_log_20261208_010001.csv: one of six planned timer wakes was recorded, at 23:40:03 (18%, 3622 mV, USB off), about 15 minutes after Set timer. Ordinary wake/awake records followed at 23:40:19 (16%, 3608 mV) and 00:59:24 (16%, 3596 mV); neither counts as a timed wake. The last pre-test device sample was on USB and charging at 23:24:29 (40%, 3795 mV). The user observed 41% at the start and 16% at the end. The first timed sample was already below the 20% guard for scheduling another queue wake. The stop is consistent with that guard. The run confirms the first scheduled wake only and cannot establish consumption across six 15-minute cycles.

## S2 six-wake run — 2026-12-08 01:36 Istanbul

User reported 77% at 01:36 and requested the start of a new run. Target: six automatic checks at 15-minute intervals. Expected local times if Set timer was pressed at 01:36: 01:51, 02:06, 02:21, 02:36, 02:51 and 03:06. USB disconnection, timer activation and MCP/Bluetooth state were not independently verified at the start. Use the on-watch battery log after the sixth wake to check actual times, USB flags and gauge readings.

Result: the 05:15 export (~/mcpwatch_battery_log_20261208_051528.csv) shows 14 USB-free timer wakes. The first six ran from 01:51:14 (81%, 3889 mV) to 03:07:30 (72%, 3844 mV); all 13 intervals through 05:09:48 (57%, 3768 mV) were 15:04–15:19. Ordinary wake records often followed a timed wake by 16–18 seconds; their cause was not established. At 05:14:31 the watch recorded 58%, USB off, consistent with the user's reading just before plugging in. The 01:36:06 sample (77%) was still on USB. Comparing timer wakes only, the gauge fell 24 points over 3 h 18 min 34 s, approximately 7.25 points/hour. A linear full-scale extrapolation is about 13.8 hours, not a measured runtime.

## S2 closed — 2026-12-08

The six-wake target was met at 03:07:30. Across 14 USB-free timed wakes, the 13 intervals averaged 15 min 16 s (range 15:04–15:19). From first to last timed wake the gauge fell from 81% to 57% (3889 to 3768 mV) in 3:18:34: 7.25 percentage points per hour. Linear full-scale estimate: 13 h 47 min, not a full discharge measurement. The final observation just before USB reconnection was 58% at 05:14:31.

### S2 timestamps and battery readings

December 8, 2026, Istanbul local time.

| Time | Battery | Record | USB | mV |
|---|---:|---|---|---:|
| 01:36:06 | 77% | Wake-up / awake | Connected | 3984 |
| 01:51:14 | 81% | Timed wake 1 | Disconnected | 3889 |
| 02:06:18 | 77% | Timed wake 2 | Disconnected | 3877 |
| 02:06:36 | 75% | Wake-up / awake | Disconnected | 3868 |
| 02:21:36 | 77% | Timed wake 3 | Disconnected | 3869 |
| 02:21:52 | 73% | Wake-up / awake | Disconnected | 3855 |
| 02:36:53 | 75% | Timed wake 4 | Disconnected | 3859 |
| 02:37:10 | 71% | Wake-up / awake | Disconnected | 3846 |
| 02:52:11 | 76% | Timed wake 5 | Disconnected | 3850 |
| 02:52:29 | 70% | Wake-up / awake | Disconnected | 3835 |
| 03:07:30 | 72% | Timed wake 6 | Disconnected | 3844 |
| 03:07:46 | 70% | Wake-up / awake | Disconnected | 3827 |
| 03:22:46 | 70% | Timed wake 7 | Disconnected | 3833 |
| 03:23:04 | 68% | Wake-up / awake | Disconnected | 3817 |
| 03:38:04 | 68% | Timed wake 8 | Disconnected | 3821 |
| 03:38:21 | 67% | Wake-up / awake | Disconnected | 3808 |
| 03:53:22 | 67% | Timed wake 9 | Disconnected | 3814 |
| 03:53:38 | 65% | Wake-up / awake | Disconnected | 3800 |
| 04:08:38 | 65% | Timed wake 10 | Disconnected | 3803 |
| 04:08:56 | 64% | Wake-up / awake | Disconnected | 3790 |
| 04:23:57 | 65% | Timed wake 11 | Disconnected | 3794 |
| 04:24:14 | 62% | Wake-up / awake | Disconnected | 3780 |
| 04:39:15 | 63% | Timed wake 12 | Disconnected | 3787 |
| 04:39:31 | 58% | Wake-up / awake | Disconnected | 3772 |
| 04:54:31 | 59% | Timed wake 13 | Disconnected | 3776 |
| 04:54:49 | 57% | Wake-up / awake | Disconnected | 3761 |
| 05:09:48 | 57% | Timed wake 14 | Disconnected | 3768 |
| 05:10:05 | 53% | Wake-up / awake | Disconnected | 3753 |
| 05:14:31 | 58% | Wake-up / awake | Disconnected | 3760 |

Source — `mcpwatch_battery_log_20261208_051528.csv`.

## S5 completed — 2026-12-08

05:36:01–06:01:01 Istanbul, MCP on, Bluetooth on and Desktop link verified at start. All 26 samples show USB off and charging off. The gauge fell 98% to 51% (4059 to 3772 mV) over 25 minutes. The first minute alone accounted for 10 points; the remaining 24 minutes accounted for 37. The slopes are 112.8 and 92.5 percentage points/hour respectively. Neither is a full-discharge measurement. Source: mcpwatch_battery_S5_20261208_053601.csv.

| Time | Gauge | mV | USB | Charging | Record type |
|---|---:|---:|---|---|---|
| 05:36:01 | 98% | 4059 | No | No | S5 battery tool |
| 05:37:01 | 88% | 4001 | No | No | S5 battery tool |
| 05:38:02 | 86% | 3982 | No | No | S5 battery tool |
| 05:39:01 | 84% | 3967 | No | No | S5 battery tool |
| 05:40:01 | 82% | 3957 | No | No | S5 battery tool |
| 05:41:01 | 81% | 3945 | No | No | S5 battery tool |
| 05:42:01 | 80% | 3937 | No | No | S5 battery tool |
| 05:43:01 | 78% | 3928 | No | No | S5 battery tool |
| 05:44:02 | 77% | 3919 | No | No | S5 battery tool |
| 05:45:01 | 76% | 3908 | No | No | S5 battery tool |
| 05:46:01 | 74% | 3898 | No | No | S5 battery tool |
| 05:47:01 | 73% | 3889 | No | No | S5 battery tool |
| 05:48:01 | 72% | 3881 | No | No | S5 battery tool |
| 05:49:02 | 70% | 3873 | No | No | S5 battery tool |
| 05:50:01 | 69% | 3862 | No | No | S5 battery tool |
| 05:51:01 | 67% | 3852 | No | No | S5 battery tool |
| 05:52:01 | 66% | 3847 | No | No | S5 battery tool |
| 05:53:01 | 64% | 3837 | No | No | S5 battery tool |
| 05:54:02 | 62% | 3828 | No | No | S5 battery tool |
| 05:55:02 | 60% | 3819 | No | No | S5 battery tool |
| 05:56:01 | 59% | 3812 | No | No | S5 battery tool |
| 05:57:01 | 57% | 3802 | No | No | S5 battery tool |
| 05:58:01 | 55% | 3794 | No | No | S5 battery tool |
| 05:59:02 | 54% | 3788 | No | No | S5 battery tool |
| 06:00:01 | 52% | 3778 | No | No | S5 battery tool |
| 06:01:01 | 51% | 3772 | No | No | S5 battery tool |

## S6 — 2026-12-08

Live listening with MCP and Bluetooth on; Desktop linked at start. 06:20:07–06:45:07: 94% to 40%, 4037 to 3721 mV. User observed 44% on screen at the end. The Mac player stopped and the stop call completed.

CSV: mcpwatch_battery_S6_20261208_062007.csv

| Time | Gauge | mV | USB | Charging | Source |
|---|---:|---:|---|---|---|
| 06:20:07 | 94% | 4037 | 0 | 0 | S6 live listening |
| 06:21:07 | 87% | 3990 | 0 | 0 | S6 live listening |
| 06:22:07 | 84% | 3968 | 0 | 0 | S6 live listening |
| 06:23:07 | 82% | 3956 | 0 | 0 | S6 live listening |
| 06:24:07 | 81% | 3945 | 0 | 0 | S6 live listening |
| 06:25:07 | 79% | 3930 | 0 | 0 | S6 live listening |
| 06:26:07 | 78% | 3918 | 0 | 0 | S6 live listening |
| 06:27:07 | 76% | 3908 | 0 | 0 | S6 live listening |
| 06:28:07 | 74% | 3900 | 0 | 0 | S6 live listening |
| 06:29:07 | 73% | 3887 | 0 | 0 | S6 live listening |
| 06:30:07 | 71% | 3876 | 0 | 0 | S6 live listening |
| 06:31:07 | 70% | 3868 | 0 | 0 | S6 live listening |
| 06:32:07 | 68% | 3852 | 0 | 0 | S6 live listening |
| 06:33:07 | 65% | 3846 | 0 | 0 | S6 live listening |
| 06:34:07 | 63% | 3835 | 0 | 0 | S6 live listening |
| 06:35:07 | 61% | 3822 | 0 | 0 | S6 live listening |
| 06:36:07 | 59% | 3815 | 0 | 0 | S6 live listening |
| 06:37:07 | 57% | 3806 | 0 | 0 | S6 live listening |
| 06:38:07 | 55% | 3792 | 0 | 0 | S6 live listening |
| 06:39:07 | 53% | 3777 | 0 | 0 | S6 live listening |
| 06:40:07 | 51% | 3774 | 0 | 0 | S6 live listening |
| 06:41:07 | 49% | 3767 | 0 | 0 | S6 live listening |
| 06:42:07 | 47% | 3754 | 0 | 0 | S6 live listening |
| 06:43:07 | 44% | 3744 | 0 | 0 | S6 live listening |
| 06:44:07 | 42% | 3736 | 0 | 0 | S6 live listening |
| 06:45:07 | 40% | 3721 | 0 | 0 | S6 live listening |

## S4 — 2026-12-08 20:17 Istanbul

User reported 75% battery, USB disconnected and Claude Desktop connected over Bluetooth. Keep the screen untouched. The user reported an interim 40% (report recorded at 20:40 Istanbul). The 30-minute checkpoint is 20:47; the run may continue until 21:02 (45 minutes) if charge permits. Record the percentage visible in Claude Desktop at that time; its sampling timestamp is unavailable. MCP and Wi-Fi off, live listening off and queue timer cancelled are the intended conditions; radio settings were not independently checked. Use the on-watch battery log after the run.

S4 interim observation: user reported 27% in Claude Desktop at 20:59 Istanbul. Desktop does not show the sample timestamp.

S4: user reported 25% at 21:02 Istanbul, down 50 percentage points from 75% at 20:17. This is the observed Desktop display value; device sample time is unavailable.

## S4 — verified watch readings (2026-12-08)

Desktop observations (report times): 20:17 75%, 20:40 40%, 20:59 27%, 21:02 25%. Drop: 50 points in 45 minutes. The three on-watch samples cover 30 min 01 s and a 24-point drop (~48 points/hour). No device sample at 21:02.

CSV: mcpwatch_battery_S4_20261208_210304.csv

| Time | Gauge | mV | USB | Charging | Source |
|---|---:|---:|---|---|---|
| 20:25:46 | 53% | 3781 | 0 | 0 | wake-up / awake |
| 20:40:47 | 40% | 3728 | 0 | 0 | wake-up / awake |
| 20:55:47 | 29% | 3685 | 0 | 0 | wake-up / awake |

## S1 deep-sleep baseline — USB disconnected

At 2026-12-08 21:38 Istanbul (report time), the user reported 100% and USB disconnected. This is the unplug reading. Record the settled gauge and actual sleep entry separately if they differ. Target: about eight hours of undisturbed deep sleep; no scheduled queue wake, Wi-Fi, Bluetooth or MCP. Sleep entry and settings were not independently observed.

### S1 interim reading — 2026-12-09 06:37 Istanbul

User-reported readings: Dec 8 21:38 (USB-disconnect report), 100%; Dec 9 06:37, 68%. Elapsed from the unplug report: 8 h 59 min; displayed drop: 32 percentage points. The user extended S1 until battery depletion. This is an interim reading; exact sleep entry and uninterrupted sleep were not verified.

## S1 closed — 2026-12-09

At the user’s request, the 06:37 observation is the final endpoint. From the Dec 8 21:38 unplug report (100%) to Dec 9 06:37 (68%): 539 minutes, 32 percentage points, 3.56 points/hour. Linear full-scale equivalent: about 28 h 04 min; full discharge and uninterrupted deep sleep were not measured.

## S3 — 2026-12-05

MCP on, Bluetooth off. On-battery samples from 22:49:07 to 23:50:54. No samples between 23:03:08 and 23:32:52 (29 min 44 s). Subsequent USB samples are excluded.

CSV: S3_mcp.csv

| Time | Gauge | mV | USB | Charging | Record type |
|---|---:|---:|---|---|---|
| 22:49:07 | 96% | 4050 | 0 | 0 | battery tool |
| 22:50:07 | 88% | 4001 | 0 | 0 | battery tool |
| 22:51:07 | 85% | 3980 | 0 | 0 | battery tool |
| 22:52:07 | 84% | 3967 | 0 | 0 | battery tool |
| 22:53:07 | 82% | 3956 | 0 | 0 | battery tool |
| 22:54:07 | 81% | 3945 | 0 | 0 | battery tool |
| 22:55:07 | 80% | 3936 | 0 | 0 | battery tool |
| 22:56:07 | 79% | 3928 | 0 | 0 | battery tool |
| 22:57:07 | 77% | 3917 | 0 | 0 | battery tool |
| 22:58:07 | 76% | 3911 | 0 | 0 | battery tool |
| 22:59:08 | 75% | 3901 | 0 | 0 | battery tool |
| 23:00:08 | 73% | 3892 | 0 | 0 | battery tool |
| 23:01:08 | 72% | 3883 | 0 | 0 | battery tool |
| 23:02:08 | 71% | 3874 | 0 | 0 | battery tool |
| 23:03:08 | 69% | 3865 | 0 | 0 | battery tool |
| 23:32:52 | 17% | 3621 | 0 | 0 | battery tool |
| 23:33:53 | 16% | 3632 | 0 | 0 | battery tool |
| 23:34:53 | 16% | 3631 | 0 | 0 | battery tool |
| 23:35:53 | 16% | 3628 | 0 | 0 | battery tool |
| 23:36:53 | 15% | 3621 | 0 | 0 | battery tool |
| 23:37:54 | 14% | 3617 | 0 | 0 | battery tool |
| 23:38:54 | 13% | 3613 | 0 | 0 | battery tool |
| 23:39:54 | 13% | 3608 | 0 | 0 | battery tool |
| 23:40:54 | 12% | 3602 | 0 | 0 | battery tool |
| 23:41:54 | 11% | 3597 | 0 | 0 | battery tool |
| 23:42:54 | 10% | 3581 | 0 | 0 | battery tool |
| 23:43:54 | 10% | 3587 | 0 | 0 | battery tool |
| 23:44:54 | 10% | 3581 | 0 | 0 | battery tool |
| 23:45:54 | 10% | 3578 | 0 | 0 | battery tool |
| 23:46:54 | 9% | 3572 | 0 | 0 | battery tool |
| 23:47:54 | 9% | 3570 | 0 | 0 | battery tool |
| 23:48:54 | 9% | 3567 | 0 | 0 | battery tool |
| 23:49:54 | 9% | 3563 | 0 | 0 | battery tool |
| 23:50:54 | 9% | 3559 | 0 | 0 | battery tool |

## S2 overnight battery run on the fixed firmware — 2026-12-10 01:00 Istanbul

User reported start at 01:00 with 100% (watch read 100%, 4151 mV, on USB just before). Firmware v1.2.1 = 630a43b (panic
fix 6d85650 included), `watch://crash` was `{"crash": false}` before the start. Planned conditions: USB disconnected,
MCP server and Bluetooth off, 15-minute timed checks with deep sleep between them (settings not independently verified;
the log will show). Expected timed wakes from 01:15, then every ~15 min. In the morning: `mac/battery_log.py dump` (look for
`reset panic`: none expected) and `watch://crash`; compare the rate with Dec 6 (~5.35 points/hour).

Result from ~/mcpwatch_battery_log_20261210_0530.csv: 17 consecutive USB-free timed wakes from 01:15:02 to 05:16:03,
every 15:02–15:05, each `wake timer, reset deep_sleep`. No second boot after any timed wake and no `reset panic`;
`watch://crash` read `{"crash": false}` at 05:30. The panic fix 6d85650 holds on battery. Gauge 100% (4110 mV) ->
89% (3959 mV) in 4 h 01 min: 2.74 points/hour (`battery_log.py rate`), linear estimate ~37 h. The voltage-based
percent stays at 100% down to ~4060 mV, so that figure is flattered; from the first reading below 100% (02:45:23, 99%,
4048 mV) to 05:16:03 (89%) it is 10 points in 2 h 31 min, ~3.98 points/hour, ~25 h. Both are below Dec 6 (~5.35) and
the Dec 8 run with the panic reboots (~7.25). Voltage fell ~38 mV/hour. The user ended the run with a button wake at
05:29:46 (86%, 3948 mV). Not a full-discharge measurement.
