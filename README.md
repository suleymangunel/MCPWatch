<div class="sag">
    <th><a href="LICENSE"><img alt="License: MIT" src="https://img.shields.io/badge/License-MIT-green?style=plastic"></a></th>
    <th><img alt="Static Badge" src="https://img.shields.io/badge/Type-Firmware-gold?style=plastic"></th>
    <th><img alt="Static Badge" src="https://img.shields.io/badge/Language-C-red?style=plastic"></th>
    <th><img alt="Static Badge" src="https://img.shields.io/badge/Platform-ESP32%2FS3-blue?style=plastic"></th>
    <th><img alt="Static Badge" src="https://img.shields.io/badge/Framework-ESP%E2%94%80IDF-white?style=plastic"></th>
    <th><img alt="Static Badge" src="https://img.shields.io/badge/OS-FreeRTOS-black?style=plastic"></th>
</div>

# MCPWatch

**Approval on the wrist.** MCPWatch is firmware for the Waveshare **ESP32-S3-Touch-AMOLED-2.06** smart watch
that runs a **Model Context Protocol (MCP) server on the watch itself**. When Claude (Claude Code or Claude
Desktop) needs a decision or a short answer, it asks you on your wrist: the watch vibrates, shows the question,
and you answer with a button or the on-screen keyboard.

The watch can also lend its hardware to the computer: `live_listen_start` turns the watch microphone into a
silent, remote live microphone that plays on the Mac.

> Core rule of the project: **nothing gets installed on the computer.** Everything lives in the watch; the Mac
> helpers use only built-in macOS tools (the Python standard library and Swift).

---

## Contents

- [Screenshots](#screenshots)
- [How it works](#how-it-works)
- [Features](#features)
- [Hardware](#hardware)
- [Repository layout](#repository-layout)
- [Install from the browser](#install-from-the-browser)
- [Building and flashing](#building-and-flashing)
- [First-time setup](#first-time-setup)
- [MCP tools](#mcp-tools)
- [Claude Desktop over Bluetooth (Hardware Buddy)](#claude-desktop-over-bluetooth-hardware-buddy)
- [The Mac helpers](#the-mac-helpers)
- [Power and wake behaviour](#power-and-wake-behaviour)
- [Security](#security)
- [HTTP endpoints](#http-endpoints)
- [Tests](#tests)
- [Troubleshooting](#troubleshooting)
- [Known issues and roadmap](#known-issues-and-roadmap)
- [Third-party components and licences](#third-party-components-and-licences)
- [License](#license)

---

## Screenshots

<table>
  <tr>
    <td align="center"><img src="docs/screenshots/watch_face.jpg" width="205" alt="Watch face: the station log"><br><sub>Watch face: the station log</sub></td>
    <td align="center"><img src="docs/screenshots/desktop.jpg" width="205" alt="Desktop"><br><sub>Desktop</sub></td>
    <td align="center"><img src="docs/screenshots/ask_choice.jpg" width="205" alt="ask_choice: a question with buttons"><br><sub><code>ask_choice</code>: a question with buttons</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="docs/screenshots/ask_text.jpg" width="205" alt="ask_text: Turkish keyboard"><br><sub><code>ask_text</code>: Turkish keyboard</sub></td>
    <td align="center"><img src="docs/screenshots/mcp_menu.jpg" width="205" alt="MCP menu"><br><sub>MCP menu</sub></td>
    <td align="center"><img src="docs/screenshots/mcp_tools.jpg" width="205" alt="MCP tools, each can be switched off"><br><sub>MCP tools, each can be switched off</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="docs/screenshots/level.jpg" width="205" alt="Level (spirit level)"><br><sub>Level (spirit level)</sub></td>
    <td align="center"><img src="docs/screenshots/time.jpg" width="205" alt="Time: alarms, stopwatch, timer, reminders"><br><sub>Time: alarms, stopwatch, timer, reminders</sub></td>
    <td align="center"><img src="docs/screenshots/settings.jpg" width="205" alt="Settings: Bluetooth sleep without Claude Desktop"><br><sub>Settings: Bluetooth sleep without Claude Desktop</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="docs/screenshots/charge.jpg" width="205" alt="Charge: Limit keeps the battery at about 80 %"><br><sub>Charge: Limit keeps the battery at about 80 %</sub></td>
    <td align="center"><img src="docs/screenshots/claude_desktop.jpg" width="205" alt="Buddy: Claude Desktop over Bluetooth"><br><sub>Buddy: Claude Desktop over Bluetooth</sub></td>
    <td align="center"><img src="docs/screenshots/claude_code.jpg" width="205" alt="Buddy: Claude Code in the terminal, through its hooks"><br><sub>Buddy: Claude Code in the terminal, through its hooks</sub></td>
  </tr>
</table>

*Taken with the watch's own `screenshot` MCP tool (410×502 JPEG, straight from the display memory).*

---

## How it works

![MCPWatch core components](docs/mcpwatch_diagram.png)

*Core components of the system ([SVG version](docs/mcpwatch_diagram.svg)).*

```
                         home Wi-Fi (not exposed to the internet)
 ┌──────────────┐  HTTP MCP (JSON-RPC, Bearer token)  ┌──────────────────────────────┐
 │ Claude Code  │ ───────────────────────────────────►│            WATCH             │
 │  + hooks     │  /hook/event, /hook/permission      │  ESP32-S3 · AMOLED · touch   │
 └──────────────┘ ───────────────────────────────────►│                              │
 ┌──────────────┐  stdio  ┌─────────────────────┐     │  1 MCP server   POST /mcp    │
 │Claude Desktop│ ──────► │ watch_mcp_bridge.py │ ───►│                 /hook/*      │
 │              │         │  (Mac, stdlib only) │     │  2 Tools        ask_choice   │
 │              │         └─────────────────────┘     │                 ask_text     │
 │              │                                     │                 notify       │
 │              │                                     │                 live_listen_*│
 │              │                                     │                 screenshot   │
 │              │                                     │                 motion       │
 │              │  Bluetooth LE (Hardware Buddy)      │                 battery      │
 │              │ ═══════════════════════════════════►│  7 Buddy        permission   │
 └──────────────┘  passkey pairing, encrypted         │                 prompts,     │
 ┌──────────────┐  POST /ask ┌─────────────────┐ poll │                 session      │
 │ Claude / you │ ─────────► │ watch_queue.py  │◄─────│                 state, push  │
 │ (shell, hook)│            │ (Mac queue)     │signed│  3 UI           question     │
 └──────────────┘            └─────────────────┘ GET  │                 screen,      │
                                                      │                 vibration,   │
                                                      │                 chime, Morse │
                                                      └──────────────────────────────┘
```

There are three ways to reach the watch:

1. **Directly (MCP).** Claude Code talks HTTP MCP to the watch. Claude Desktop starts the local stdio bridge
   `mac/watch_mcp_bridge.py`, which forwards to the watch. The answer comes back immediately, as long as the watch
   is awake and on Wi-Fi.
2. **Through the queue.** The watch spends most of its time in deep sleep. `mac/watch_queue.py` keeps questions on
   the Mac; the watch picks them up whenever it wakes (wrist raise, BOOT button, or a timed silent wake), shows
   them and posts the answer back.
3. **Over Bluetooth (Hardware Buddy).** Claude Desktop's own Bluetooth API sends its permission prompts to the
   watch, which shows Allow / Deny and sends the decision back
   (see [Claude Desktop over Bluetooth](#claude-desktop-over-bluetooth-hardware-buddy)).

**Which link for which Claude**

| | Claude Desktop (Cowork, Code tab) | Claude Code (terminal) |
|---|---|---|
| Permission prompts (Allow / Deny) | **Bluetooth** (Hardware Buddy) | **Wi-Fi + MCP server** (`watch_permission.sh` hook), or the **queue** while the watch sleeps |
| What Claude is doing (face, Buddy pages) | **Bluetooth** (Hardware Buddy) | **Wi-Fi + MCP server** (`watch_event.sh` hook) |
| The watch's tools (`ask_choice`, `notify`, `screenshot`, …) | **Wi-Fi + MCP server** (through the bridge) | **Wi-Fi + MCP server** (direct) |
| The queue (questions while the watch sleeps) | — | **Wi-Fi** (the watch looks when it wakes; no MCP server needed) |

Hardware Buddy is Claude Desktop's own Bluetooth feature; the terminal Claude Code has no Bluetooth link, so Wi-Fi is
its only way. Both can be on at the same time. For permission prompts in Claude Desktop alone, Bluetooth is enough;
for the terminal, or for Claude to use the watch's tools, turn on Wi-Fi and **MCP → Server**.

The seven building blocks of the system:

| # | Component | Where |
|---|---|---|
| 1 | **MCP server** — JSON-RPC 2.0 over HTTP, `Authorization: Bearer <token>` | `main/mcp_server.c` |
| 2 | **Tools** — `ask_choice`, `ask_text`, `live_listen_start`, `live_listen_stop`, `screenshot`, `notify`, `motion`, `battery` | `main/mcp_server.c` |
| 3 | **User interface** — question screen, buttons, Turkish keyboard, vibration, chime, Morse sound, tower animation | `main/ui_ask.c`, `main/tower_anim.c` |
| 4 | **Queue** — holds questions and Claude Code permission prompts while the watch sleeps, passes the watch's battery notices to the Mac; the watch signs its requests | `mac/watch_queue.py`, `main/queue_client.c` |
| 5 | **Clients** — Claude Code (direct, plus its hooks: what it is doing, permission prompts), Claude Desktop (bridge) | `mac/watch_mcp_bridge.py`, `mac/watch_event.sh`, `mac/watch_permission.sh` |
| 6 | **Network and security** — home Wi-Fi, Bearer token, signed queue requests, PIN with a lock-out for listening and files | `main/file_server.c`, `main/queue_client.c` |
| 7 | **Bluetooth** — Claude Desktop's Hardware Buddy protocol: permission prompts on the watch, session state on the face, folder push to the SD card | `main/ble.c`, `main/buddy.c` |

---

## Features

**MCP and messaging**
- MCP server on the watch with eight tools (see [MCP tools](#mcp-tools)), including `notify` for messages that need
  no answer ("build done, 3 tests failed"), `motion`, the accelerometer as numbers, and `battery`.
- **Claude Desktop over Bluetooth:** the watch also speaks Anthropic's Hardware Buddy BLE protocol, so permission
  prompts from Claude Desktop (Cowork, Claude Code Desktop) are approved or denied on the wrist
  (see [below](#claude-desktop-over-bluetooth-hardware-buddy)). A folder dropped on the Hardware Buddy window is
  copied to the watch's SD card (`ClaudeBuddyFolder/<name>`).
- Question screen with 1–4 buttons or an on-screen keyboard with full Turkish letters.
- Optional Mac queue with UDP discovery (`MCPWATCH-QUEUE?` on port 8766), so questions reach a sleeping watch.
- **Check messages** on every wake or on a timer (1/3/5/10/15/30/60 min), **Check messages now**, and
  **Sleep between checks**: the watch wakes from deep sleep on a timer with the screen dark, checks the queue and
  goes straight back to sleep (about 5.6 s awake).
- **Claude Code hooks** (part of the set-up): permission prompts on the watch (Allow / Deny / Ask in terminal) - at
  once when the watch is awake, through the queue when it sleeps, and withdrawn from the watch when answered in the
  terminal - and what Claude is doing in the terminal on the face, the tower and the **Buddy → Claude Code** page.

**Watch face "STATION LOG"**
- A blueprint of Tesla's Wardenclyffe tower with an animation that shows the real state:
  lightning when a question arrives, a red pulsing dome while it waits for you, charge climbing up and rings flying
  out when the reply is sent, sparks while checking, a dark dome only on a real connection problem.
- Idle life: a beacon ring every 15 s, flickering static sparks, a blue charge every 20 s, a slow scan band, and
  stars with far-off sheet lightning between 18:00 and 06:00.

**Apps**
- **Time** — alarms, stopwatch, countdown, reminders.
- **Files** — SD card and flash browser with BMP and JPEG preview (baseline JPEG up to 3 MB, scaled while decoding:
  a 1460×1984 photo shows in ~0.8 s, decoded in the background while the screen stays usable; progressive JPEGs are
  not previewed), and a PIN-protected web file server.
- **Walkie** — the watch microphone in a browser or on the Mac.
- **Level** — two-axis spirit level with calibration.
- **Settings** — Wi-Fi (saved networks, see below), brightness, **Animations** (Full; Reduced: only the states,
  10 frames/s; Off: nothing moves, the dome's colour shows the state), Bluetooth (with **Sleep without Claude
  Desktop**: 1 / 2 / 5 / 10 min or Never), sleep time, wake-up (BOOT button, movement: raise wrist or double
  shake), **System Sounds** (master volume, system sounds, screenshot sound, MCP sounds), **Charge** (see below),
  **Developer mode**, **Sleep now** and **Restart** (with a Yes / No question; settings are kept).
- **Saved Wi-Fi networks** — every network the watch joined is remembered (up to 10, with its password), so going
  back to one asks for nothing. **Settings → Wi-Fi → Connect…** shows each network's security (Open, WPA2,
  WPA2/WPA3, WPA3, Enterprise…), a ✓ on saved ones and, below, the saved networks that are not in range. Tap a saved
  one for **Connect**, **Auto-join** on / off and **Forget**. When the current network is gone (three tries), the
  watch scans once and joins the strongest saved network with Auto-join on: leaving home for a phone hotspot and
  coming back needs no taps (measured: back on the home network ~20 s after the hotspot went off). Cost: ~0.5 KB of
  internal RAM, 104 bytes of NVS per network, +5 KB of firmware.
- **Info** and **MCP** (server, connection, tools, recent calls, check messages, new token).
- **Buddy** — what Claude is doing, from the desktop: **Claude Code** (the terminal, through its hooks: now, recent
  steps, waiting / done) and **Claude Desktop** (Hardware Buddy over Bluetooth: link, sessions, tokens today, recent
  lines, your approve / deny counts). Its icon is Clawd, Claude Code's pixel character.

**Battery care: Settings → Charge**
- **Normal (100 %)** — charges to full (4.2 V) on USB.
- **Limit (~80 %)** — stops at 4.0 V. A lithium battery ages fastest when it is kept full at high voltage, so a
  watch that often sits on USB is never held at 4.2 V; it stays between about 70 and 80 % (charging restarts
  only below ~3.9 V). This is the setting that extends the battery's life.
- **Off** — no charging: the watch runs from USB and the battery stays where it is (it will run down if forgotten).
- The choice is stored on the watch and applied again at every boot. The percentage is computed from the battery
  voltage, because the PMIC's own gauge jumps to 100 % when the charger stops at the limit.

**Low-battery warning**
- When the battery shown on the watch reaches **20 %**, the watch shows a "Battery" card with a sound and vibration
  (60 s), and again at **10 %**. The warning uses the same number as the watch face, like a phone, and only ever at a
  level number: unplugged at 21 % it stays quiet and warns at 20 %; a level passed in deep sleep is not caught up
  (asleep at 82 %, awake at 75 % → the next warning at 70 %). Only a cold start below the threshold (power back after
  an empty battery) warns at once.
- With **Developer mode** on, **Settings → Charge → Warn below** picks the first threshold, 10–90 % in steps of 10;
  the watch then warns at that level and at every further 10 % step (80 % → 80, 70, 60 … 10). With Developer mode
  off the setting is fixed at 20 % and greyed out.
- The same message goes to the Mac as a notification when the queue runs (`watch_queue.py serve`, `POST /notice`).
  Without Wi-Fi at that moment it is sent when Wi-Fi is back, if it is less than 30 minutes old.
- Plugging in USB, or the battery climbing 5 % above the threshold, starts the warnings again. Claude can read the
  same state with the `battery` tool (`warned_below`).
- In deep sleep nothing is measured (the processor is off, and the PMIC's interrupt line is not wired to the ESP32
  on this board).

**The battery number**
- It comes from the battery voltage (the PMIC's own gauge jumps to 100 % when the charger stops at the Limit). The
  voltage moves with the load: on USB with charging off the battery rests, on battery the screen, Wi-Fi and
  Bluetooth pull it down by ~60 mV (half that with the screen dark), which the watch adds back.
- So that it reads like a phone, the number on the screen is held for 30 s after USB is plugged in or out, then
  follows the measurement by one point per 30 s, and never goes up while on battery. The PMIC is read at most every
  2 s, and everything (face, Charge page, Bluetooth, MCP) shares that reading.

**Other**
- Screenshot: hold BOOT for 2 s → 24-bit BMP in `/sdcard/screenshots/`, with a flash and a shutter sound.
  Claude can also look at the screen with the `screenshot` MCP tool (silent, nothing saved).
- One font everywhere (TeX Gyre Adventor Bold, also served to the web pages as `/font.otf`).
- Deep sleep with raise-to-wake (`components/wrist_wake`).

---

## Hardware

**Board:** [Waveshare ESP32-S3-Touch-AMOLED-2.06](https://www.waveshare.com/esp32-s3-touch-amoled-2.06.htm)

| Part | Chip | Notes |
|---|---|---|
| MCU | ESP32-S3, 240 MHz | 32 MB flash on the board (the firmware uses 16 MB, QIO), 8 MB Octal PSRAM at 80 MHz; no 32 kHz crystal on the ESP32 |
| Display | 410×502 AMOLED, CO5300 / SH8601 driver, QSPI | rounded corners (~100 px radius) |
| Touch | FT3168 (ft5x06 driver) | |
| Power | AXP2101 PMIC | via XPowersLib |
| RTC | PCF85063A | |
| IMU | QMI8658 | wrist raise, spirit level |
| Audio out | ES8311 codec + amplifier | |
| Microphone | ES7210 ADC | |
| Vibration motor | NPN-driven | |

| Function | GPIO |
|---|---|
| I2C SCL / SDA | 14 / 15 |
| I2S MCLK / SCLK / LCLK | 16 / 41 / 45 |
| I2S DOUT / DSIN | 40 / 42 |
| Power amplifier enable | 46 |
| LCD CS / PCLK | 12 / 11 |
| LCD DATA0–3 | 4, 5, 6, 7 |
| LCD RST | 8 |
| Touch RST / INT | 9 / 38 |
| IMU INT1 (wake on motion) | 21 |
| RTC INT (PCF85063) | 39 |
| PMIC IRQ (AXP2101) | not connected to the ESP32 (only a pull-up) |
| SD D0 / CMD / CLK | 3 / 1 / 2 |
| Vibration motor | 18 (high = on) |
| BOOT button | 0 |

**Partition table** (`partitions.csv`): `nvs` 24 KB at 0x9000, `phy_init` 4 KB, `factory` app 8 MB,
`storage` FAT 7 MB.

---

## Repository layout

```
mcpwatch/
├── main/                     firmware (ESP-IDF component "main")
│   ├── main.c                boot, wake handling, BOOT button, sleep scheduling, power management
│   ├── version.h             firmware version (with PROJECT_VER in CMakeLists.txt)
│   ├── display.c             AMOLED panel and LVGL set-up, brightness, display on/off
│   ├── lv_mem_psram.c        LVGL's allocations in PSRAM
│   ├── mcp_server.c          MCP server, tools, resources, prompts, the permission hook endpoint
│   ├── ble.c, buddy.c        Bluetooth: Claude Desktop Hardware Buddy protocol
│   ├── cli_status.c          Claude Code (terminal) status from its hooks
│   ├── queue_client.c        Mac queue client, timed checks, UDP discovery, Mac notices
│   ├── power.cpp             PMIC (AXP2101): battery number, charge modes
│   ├── battery_warn.c        low-battery warning (watch card + Mac notice)
│   ├── psram_task.c          short-lived tasks with their stack in PSRAM
│   ├── ui*.c                 screens (desktop, ask, files, level, time, walkie, MCP, sounds, charge)
│   ├── glass_theme.c         the glass look: colours, font, icon circles, LVGL theme
│   ├── directives_face.c     the "STATION LOG" watch face
│   ├── tower_anim.c          state-driven Wardenclyffe animation
│   ├── file_server.c         HTTP server: web files, Walkie, MCP endpoints
│   ├── walkie.c, mic.c       microphone streaming (WebSocket)
│   ├── alert.c, audio_hw.c   vibration, chime, Morse, shutter sound
│   ├── wifi_mgr.c            Wi-Fi: fast reconnect, saved networks, auto-join, time sync
│   ├── storage.c             SD card and flash disk: mount, list, search, format
│   ├── clock.c, timekeeper.c RTC (PCF85063), alarms, reminders, countdown
│   ├── level_math.c          spirit level maths (shared with the host test)
│   ├── settings.c            persistent settings (NVS namespace "mcpwatch")
│   ├── screenshot.c          screen capture: BOOT-hold BMP on SD, MCP screenshot as JPEG
│   ├── *_icon.c, *565.c      generated images (icons, backgrounds; *_logo.c: the MCP and Claude logos)
│   ├── secrets.example.h     empty template (no secrets in the source: everything is set on the watch)
│   ├── idf_component.yml     component manager dependencies (LVGL, board package, …)
│   ├── fonts/                TeX Gyre Adventor Bold + licence
│   └── www/                  web pages (file manager, Walkie)
├── components/
│   ├── wrist_wake/           deep sleep + raise-to-wake library (own README, host tests)
│   └── XPowersLib/           AXP2101 driver (MIT)
├── mac/
│   ├── watch_queue.py        question queue server, CLI and the permission hook
│   ├── watch_mcp_bridge.py   Claude Desktop stdio ↔ HTTP bridge
│   ├── watch_event.sh        Claude Code hook: what Claude is doing → the watch
│   ├── watch_permission.sh   Claude Code hook: permission prompts on the watch (or via the queue)
│   └── watch_listen.swift    live listening player
├── docs/                     diagrams, screenshots, install page (GitHub Pages)
├── .github/workflows/        CI: firmware build, host tests, Mac helper syntax check
├── test/                     host tests (timekeeper, level math)
├── archive/                  retired themes and features (see the READMEs inside)
├── PROGRESS.md               detailed progress log, decisions and fixed bugs
├── ROADMAP.md                the plan ahead, with the status of each item
├── LICENSE                   MIT
├── CMakeLists.txt            project (PROJECT_VER)
├── dependencies.lock         exact component versions
├── partitions.csv
└── sdkconfig.defaults
```

---

## Install from the browser

No ESP-IDF needed: open **[the install page](https://suleymangunel.github.io/MCPWatch/install/)** in Chrome or Edge on a
computer, connect the watch with a USB-C data cable and press **Install** (ESP Web Tools over Web Serial). Choose
**erase** for a first install and **keep** when updating: the page writes only the bootloader (0x0), the partition
table (0x8000) and the app (0x10000), so the settings in NVS (0x9000: Wi-Fi, MCP token, Bluetooth bond, alarms) stay.
The page and its files live in [`docs/install/`](docs/install/); to try it locally, run
`python3 -m http.server 8000` in `docs/` and open `http://localhost:8000/install/` (Web Serial needs HTTPS or localhost).

> Do not offer a single merged image (`idf.py merge-bin`) for updates: it fills the gap between the partition table and
> the app with `0xFF`, which wipes the NVS partition even when "keep" is chosen.

## Building and flashing

**Requirements:**
- [ESP-IDF v6.1](https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/get-started/) (the component manager
  fetches LVGL 9.5 and the board support package on the first build).
- On the Mac: Apple's Command Line Tools (`xcode-select --install`). They provide `git`, `python3`
  (`/usr/bin/python3`) and `swiftc`; the Mac helpers need nothing else.

```bash
git clone https://github.com/suleymangunel/MCPWatch.git mcpwatch
cd mcpwatch
. $IDF_PATH/export.sh          # or your ESP-IDF export script
idf.py set-target esp32s3      # only on the first build
idf.py build                   # output: build/mcpwatch.bin
idf.py -p /dev/cu.usbmodem* flash monitor
```

> While the watch is in deep sleep its USB port disappears. Press **BOOT** to wake it before flashing.

Key `sdkconfig.defaults` options: Octal PSRAM with LVGL allocations in PSRAM (`CONFIG_LV_USE_CUSTOM_MALLOC`),
`CONFIG_LV_USE_SNAPSHOT` (screenshots), `CONFIG_LWIP_DHCP_RESTORE_LAST_IP` (fast reconnect),
`CONFIG_HTTPD_WS_SUPPORT` (Walkie), `CONFIG_BOOTLOADER_SKIP_VALIDATE_IN_DEEP_SLEEP` (fast wake), and for the
internal RAM: `CONFIG_PM_ENABLE` + tickless idle (80-240 MHz, light sleep), `CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=512`,
`CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY`, Bluetooth trimmed to a peripheral (`CONFIG_BT_CTRL_BLE_MAX_ACT=2`, no
central / observer role, no GATT client, no scanning), static Wi-Fi buffers 10 RX / 8 TX.

Exact dependency versions are pinned in `dependencies.lock`.

---

## First-time setup

### Let Claude Code do it

Each step below can be handed to Claude Code as a prompt. Run Claude Code in your clone of this repository, paste
the prompt, and check what it proposes before you approve. Steps marked **on the watch** are done with your finger.

| Step | Prompt for Claude Code |
|---|---|
| Build and flash | *Build this MCPWatch firmware with ESP-IDF v6.1 (README, "Building and flashing") and flash it to the watch on `/dev/cu.usbmodem*`. Do not erase the flash (my settings stay), and do not install anything else on my Mac.* |
| — or install from the browser | **on the computer:** open the [install page](https://suleymangunel.github.io/MCPWatch/install/) in Chrome or Edge. |
| 1. Wi-Fi, 2. MCP server | **on the watch:** Settings → Wi-Fi, then MCP → Server on; MCP → Connection shows the IP and the token. |
| Token and address files | *Create `~/.mcpwatch_token` with permissions 600 and open it in TextEdit so I can paste the token from my watch; write `<watch-ip>` to `~/.mcpwatch_ip`. Never print the token.* |
| 3. Claude Code | *Add the MCPWatch MCP server to Claude Code for all my projects (user scope) as `watch` at `http://<watch-ip>/mcp`, with the Bearer token read from `~/.mcpwatch_token`. Do not print the token.* |
| 4. Claude Code hooks | *Set up the MCPWatch Claude Code hooks as in the README section "Claude Code hooks": back up `~/.claude/settings.json`, merge the hooks with any I already have, use the full path of this clone, and give the `PermissionRequest` hook a timeout of 86400.* |
| 5. Claude Desktop | *Add the MCPWatch bridge to Claude Desktop: back up `~/Library/Application Support/Claude/claude_desktop_config.json`, add a server `watch` that runs `/usr/bin/python3 -I <this clone>/mac/watch_mcp_bridge.py`, and tell me to restart Claude Desktop.* |
| Live listening on the Mac | *Build `mac/watch_listen.swift` with `swiftc -O` into `mac/watch_listen`.* |
| 6. The queue | *Start the MCPWatch queue in the background with `/usr/bin/python3 -I mac/watch_queue.py serve` and show me `watch_queue.py status`.* (It brings questions and permission prompts to a sleeping watch and shows the watch's battery notices on the Mac. The hooks and `watch_queue.py ask` start it by themselves when it is not running; start it after a Mac restart for the battery notices.) |
| — on the watch | **on the watch:** MCP → Check messages on, an interval, and **Sleep between checks** for the longest battery life. |
| Bluetooth (Claude Desktop) | **on the watch:** Settings → Bluetooth on; **in Claude Desktop:** Help → Troubleshooting → Enable Developer Mode, then Developer → Open Hardware Buddy → Connect, and type the code from the watch within ~30 s. |
| Check that it works | *Use the `watch` MCP server: show me `watch://status`, then ask me on the watch with `ask_choice` "Is MCPWatch set up?" with the buttons Yes and No, and send a `notify` "Set-up done".* |
| Turn the hooks off | *Remove the MCPWatch hooks from `~/.claude/settings.json` (back it up first) and keep my other settings.* |

Claude Code will ask before it writes files or runs commands; the prompts above tell it not to install packages and
not to show the token, in line with the project rule that nothing gets installed on the computer.

**Or step by step:**

### 1. Wi-Fi
On the watch: **Settings → Wi-Fi**, pick your network and type the password. Credentials are stored on the watch
(ESP-IDF NVS); there are **no secrets in the source code**. `main/secrets.example.h` is only an empty template.

### 2. Turn on the MCP server
On the watch: **MCP → Server** on. **MCP → Connection** shows the watch IP, the token and the exact command for
Claude Code. A new token can be generated with **MCP → New token**.

### 3. Claude Code
```bash
claude mcp add --scope user --transport http watch http://<watch-ip>/mcp \
  --header "Authorization: Bearer <token>"
```
The tools then appear as `mcp__watch__ask_choice`, `mcp__watch__ask_text`, and so on. Ask Claude something like
*"ask me on the watch whether to continue"*.

### 4. Claude Code hooks: what Claude is doing, and permission prompts
Two small scripts connect Claude Code's [hooks](https://code.claude.com/docs/en/hooks) to the watch
(`watch_event.sh`: built-in `sh` and `curl`; `watch_permission.sh` hands over to `watch_queue.py permission`, Python
standard library):

- `mac/watch_event.sh` posts every prompt, tool call, "waiting for you" and "done" to the watch, in the background.
  The face line `8:MCP SRV` shows **WORKING** / **WAITING**, the tower reacts, and **Buddy → Claude Code** lists what
  Claude is doing.
- `mac/watch_permission.sh` asks permission prompts on the watch: **Allow / Deny / Ask in terminal**. Claude Code
  shows its own prompt in the terminal at the same time; **the first answer wins and the other one goes away**:
  - watch awake with the MCP server on: the question appears on the watch at once;
  - watch asleep or MCP off (or no answer on the watch within 150 s): the question goes to the **queue** and the
    watch brings it on its next check (`watch_queue.py serve` must run);
  - answered in the terminal: the hook sees the tool's result in Claude Code's transcript, ends, and the question is
    withdrawn - closed on the watch within a second or two, or never shown;
  - no time limit (the terminal waits anyway): give the hook a timeout of **86400** s.

Both read the watch address from `~/.mcpwatch_ip` (one line; the Desktop bridge keeps it up to date) and the token
from `~/.mcpwatch_token`, so no secret goes into the settings file:

```bash
echo 192.168.1.50 > ~/.mcpwatch_ip        # your watch's IP (MCP → Connection)
echo <token> > ~/.mcpwatch_token && chmod 600 ~/.mcpwatch_token
```

Add to `~/.claude/settings.json` (merge with any `hooks` you already have; use the full path to your clone):

```json
{
  "hooks": {
    "PermissionRequest": [{ "matcher": "*", "hooks": [{ "type": "command", "timeout": 86400,
                            "command": "/path/to/mcpwatch/mac/watch_permission.sh" }] }],
    "PreToolUse":        [{ "matcher": "*", "hooks": [{ "type": "command", "command": "/path/to/mcpwatch/mac/watch_event.sh" }] }],
    "UserPromptSubmit":  [{ "hooks": [{ "type": "command", "command": "/path/to/mcpwatch/mac/watch_event.sh" }] }],
    "Notification":      [{ "hooks": [{ "type": "command", "command": "/path/to/mcpwatch/mac/watch_event.sh" }] }],
    "Stop":              [{ "hooks": [{ "type": "command", "command": "/path/to/mcpwatch/mac/watch_event.sh" }] }],
    "SessionStart":      [{ "hooks": [{ "type": "command", "command": "/path/to/mcpwatch/mac/watch_event.sh" }] }],
    "SessionEnd":        [{ "hooks": [{ "type": "command", "command": "/path/to/mcpwatch/mac/watch_event.sh" }] }]
  }
}
```

Claude Desktop's Code tab runs the same hooks. The scripts pass along `CLAUDE_CODE_ENTRYPOINT` (`cli` in the
terminal, `claude-desktop` in the app), and while Hardware Buddy is linked over Bluetooth the watch leaves the
Desktop sessions to it: one question per permission (Allow / Deny over Bluetooth) and no double status. Without the
Bluetooth link the hooks serve Claude Desktop too.

New Claude Code sessions pick the hooks up. This is the terminal counterpart of Claude Desktop's Hardware Buddy:
whichever Claude you use, the watch shows what it is doing and lets you approve from the wrist.

**Turning it off.** The set-up only adds a `hooks` block to `~/.claude/settings.json`; nothing else is installed and
the scripts stay in your clone. To remove it for good, delete those entries (or use `/hooks` inside Claude Code).
Leaving the hooks installed never blocks Claude Code: the terminal prompt always comes up as well, and the first
answer wins. With the watch asleep or **MCP → Server** off, `watch_event.sh` exits quietly and `watch_permission.sh`
passes the question to the queue (it starts `watch_queue.py serve` itself if it is not running). To keep permission
questions off the watch for a while, switch **MCP → Server** and **MCP → Check messages** off: the questions then
wait in the queue, nobody fetches them, and the terminal prompt decides.

### 5. Claude Desktop (optional)
Claude Desktop's custom connectors require public HTTPS, so the watch is reached through a local stdio bridge
instead. Save the token in `~/.mcpwatch_token` (one line, `chmod 600`) and add this to
`~/Library/Application Support/Claude/claude_desktop_config.json`:

```json
{
  "mcpServers": {
    "watch": {
      "command": "/usr/bin/python3",
      "args": ["-I", "/path/to/mcpwatch/mac/watch_mcp_bridge.py"]
    }
  }
}
```

Restart Claude Desktop. The bridge finds the watch on the local /24 network by itself, answers `initialize`
even while the watch sleeps, and plays live listening on the Mac speaker.

### 6. The queue (optional)
The queue uses the same token file as the bridge: `~/.mcpwatch_token` (one line, `chmod 600`).
```bash
python3 mac/watch_queue.py serve      # keep running on the Mac
```
On the watch: **MCP → Check messages** on, and pick an interval. Optionally enable **Sleep between checks** and
press **Set timer** (intervals below 15 min need **Settings → Developer mode**).

---

## MCP tools

| Tool | Arguments | Result |
|---|---|---|
| `ask_choice` | `message`, `buttons` (1–4 captions), `timeout_seconds` (5–600, default 120) | `{"status":"answered","button":"Yes","index":0}`, or `timeout`, `busy` (another question is on the screen), `cancelled` |
| `ask_text` | `message`, `placeholder`, `timeout_seconds` (5–600, default 300) | `{"status":"answered","text":"..."}`, or `timeout`, `busy`, `cancelled` |
| `live_listen_start` | `minutes` (default 30, at most 720, `0` = until stopped) | URL and PIN for the browser; the Mac bridge plays it directly |
| `live_listen_stop` | — | microphone off |
| `screenshot` | — | JPEG picture of the screen (410×502) plus the time it was taken |
| `notify` | `message`, `seconds` (3–300, default 15), `quiet` | `{"status":"shown"}` at once; the watch shows the message until OK or the time is up |
| `motion` | `window_ms` (100–3000, default 500) | accelerometer numbers in the screen's axes, silent — see [Reading the motion numbers](#reading-the-motion-numbers) |
| `battery` | — | `percent` (as on the face), `percent_now` (the estimate right now), `mV`, `usb`, `charging`, `charge_mode`, `warned_below` (the lowest low-battery threshold already shown, 0 = none) |

- A question waits at most 10 minutes for an answer (`timeout_seconds` up to 600).
- Live listening is **silent on purpose**: no prompt, no sound, no vibration, and the screen stays off, so it can be
  used outdoors (for example, near wildlife). It stops by itself after `minutes`.
- `screenshot` is silent too: no sound, no flash, nothing saved on the watch. It uses the same capture code as
  the BOOT-button screenshot (`main/screenshot.c`) and encodes it as JPEG (quality 80, about 40–70 KB, ~0.7–0.9 s;
  ~1.9 s while the screen is dark, as the CPU then runs at 80 MHz).
  The watch's HTTP server handles one request at a time, so while a direct `ask_choice` / `ask_text` call waits for
  an answer, `screenshot` waits too. A question from the queue does not block it (the watch fetches those itself).

Example request:

```bash
curl -s http://<watch-ip>/mcp \
  -H "Authorization: Bearer <token>" -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","id":1,"method":"tools/call",
       "params":{"name":"ask_choice","arguments":{"message":"Deploy now?","buttons":["Yes","No"]}}}'
```

### Reading the motion numbers

`motion` returns plain numbers and leaves the meaning to Claude. All of them are in the watch screen's axes, averaged
over `window_ms`:

![The motion tool: axes and five measured positions](docs/motion_axes.png)

*Axes and five positions measured on the watch ([SVG version](docs/motion_axes.svg)).*

| Field | Meaning |
|---|---|
| `gravity_g.right / up / out` | acceleration along the screen's right edge, top edge and out of the screen, in g. **+1 g on an axis = that axis points straight up**, away from the ground |
| `tilt_deg.right / up` | how far the right / top edge is above the horizontal (negative: below) |
| `tilt_deg.face` | the screen against the sky: **0** lying face up · **90** standing on an edge · **180** face down |
| `magnitude_g` | total acceleration, about **1.0** when still |
| `motion_g` | spread of the acceleration over the window: about **0.001** still, about **0.1** and more when it moves |

Example response (the watch flat on a desk):

```json
{"gravity_g":{"right":0.022,"up":-0.042,"out":1.053},"tilt_deg":{"right":1.2,"up":-2.3,"face":2.6},
 "magnitude_g":1.054,"motion_g":0.002,"window_ms":1000,"samples":50}
```

What Claude can do with them, and prompts to try:

| Question | How the numbers answer it | Try asking |
|---|---|---|
| Is the watch on the wrist or lying somewhere? | still (`motion_g` < 0.005) and flat (`face` < 10 or > 170) for a while: lying on a table; a worn watch is rarely that still | *"Check the watch's motion: if it is lying still on the desk, send a notification instead of asking."* |
| Is the user on the move? | `motion_g` above about 0.05 over a 2–3 s window | *"Read motion over 3 seconds and tell me whether I am walking."* |
| Is this surface level? | lay the watch on it: `tilt_deg.right` and `tilt_deg.up` are the slope along the two edges, `face` the total | *"I put the watch on the shelf. Is it level? Which side is low and by how much?"* |
| Is it standing on a stand or charger? | `face` near 70–90 and `up` close to +1 | *"Is the watch standing upright right now?"* |

The numbers are raw: the Level app's calibration is not applied, so a perfectly flat watch may read a degree or two.

### Resources and prompts

Besides tools, the watch offers **resources** (its state, read without calling a tool) and **prompts** (ready-made
instructions; Claude Code lists them as slash commands such as `/mcp__watch__away`):

| Resource | Type | Content |
|---|---|---|
| `watch://status` | JSON | battery, Wi-Fi, Bluetooth (and the Claude Desktop link), firmware, uptime, `last_reset` (power_on, panic, watchdog, brownout, …), `memory` (free internal / DMA / PSRAM bytes), local time |
| `watch://screen` | JPEG | the display now, taken silently |
| `watch://calls` | JSON | the last tool calls |
| `watch://claude-code` | JSON | what Claude Code in the terminal is doing (from its hooks) |

| Prompt | What it tells Claude |
|---|---|
| `away` | I am away: ask every question on the watch with short buttons, ask before anything destructive, notify at milestones and when done |
| `notify_when_done` | work as usual, then send a one-line summary to the watch |

**Specification.** The server follows MCP **2025-06-18** over Streamable HTTP with plain JSON responses (also
2025-03-26 and 2024-11-05 are accepted at `initialize`). Tools carry a title and annotations (`readOnlyHint`, …),
and results come both as JSON text and as `structuredContent`. Requests with an `Origin` header (a web page in a
browser) are refused with `403`, as the spec asks. Not implemented: server-to-client requests such as
**elicitation** (the watch itself is where the user answers, and it would need an SSE stream), resource
subscriptions and logging.

---

## Claude Desktop over Bluetooth (Hardware Buddy)

Claude Desktop for macOS and Windows can talk to maker devices over Bluetooth LE
([anthropics/claude-desktop-buddy](https://github.com/anthropics/claude-desktop-buddy), `REFERENCE.md`). MCPWatch
implements that protocol next to its MCP server: when a Claude Desktop session (Cowork or Claude Code Desktop)
needs a permission, the watch shows **"Claude Desktop: allow <tool>?"** with **Allow / Deny**, and the decision goes
back to the session. The two paths complement each other: MCP over Wi-Fi for Claude Code in the terminal and for
Claude's own tools, Bluetooth for Claude Desktop's permission prompts.

**Setup**
1. On the watch: **Settings → Bluetooth** on. It advertises as `Claude-MCPWatch-XXXX` (the desktop lists only names
   starting with `Claude`; everything else in the project stays "MCPWatch").
2. In Claude Desktop: **Help → Troubleshooting → Enable Developer Mode**, then **Developer → Open Hardware Buddy… →
   Connect** and pick the watch.
3. The watch shows a **6-digit code**; type it on the computer within about 30 seconds (LE Secure Connections,
   passkey, bonded: later connections reuse the key without a code).
4. The Hardware Buddy window then shows the watch's battery, uptime, free memory, the approve / deny counts and how
   fast you answer (Velocity).

> **Permission mode matters.** The watch can only answer a prompt that Claude Desktop actually raises. If the session
> runs in an automatic mode (auto-accept edits, auto, bypass permissions), tools run without asking and nothing
> appears on the watch. Choose **Ask permissions** (the default) in the session's permission-mode picker. Read-only
> commands such as `ls` are allowed without a prompt even then.

**Pairing again.** **Forget** in the Hardware Buddy window erases the bond on the watch, but macOS keeps its own copy:
also remove `Claude-MCPWatch-XXXX` in **System Settings → Bluetooth** (ⓘ → Forget This Device), otherwise the next
connection fails at encryption and no code is shown.

**What is implemented:** heartbeat snapshots and permission prompts (closed on the watch when they are answered on the
computer), `status` (battery, uptime, heap, decision counts), `name`, `owner`, `unpair`, the session state on the watch face and
the Buddy page, and **folder push**. Not implemented: the GIF desk pets.

**Folder push.** Drop a folder on **"Drop a data folder here or click to choose"** in the Hardware Buddy window (or
click and choose one). The watch writes it to the SD card as **`/sdcard/ClaudeBuddyFolder/<name>`** and shows
"Receiving <name>" and then "Saved: ClaudeBuddyFolder/<name> (N files)". The files can be opened in **Files** on the
watch or downloaded with the web file manager.
- Claude Desktop's own limits: at most **1.8 MB** per folder, **files only** (sub-folders and files starting with `.`
  are not sent). The folder name is the folder's own, or `name` from a `manifest.json` in it.
- It is slow: Claude Desktop sends 256-byte pieces and waits for each acknowledgement, about **2.3–3.7 KB/s** with
  the 30 ms connection interval the watch asks for during the transfer. A 1.37 MB folder (7 photos) takes about
  6–10 minutes (Wi-Fi traffic on the watch slows it down, as the two share the radio); every file arrived intact
  (checked with SHA-256).
- A folder with the same name is emptied first, so a transfer that was cut off leaves nothing half-written behind.
- Needs an SD card with room for the folder plus 64 KB; otherwise the watch refuses at the start ("no SD card in the
  watch", "the SD card is full") and the desktop shows the reason.
- MCP, the queue and permission prompts keep working during a transfer. One exception: Claude Desktop sends its
  permission prompts inside its heartbeat, and it sends no heartbeat while it pushes a folder, so **a Desktop prompt
  may reach the watch late** - at the next gap between files or when the push ends. It shows in the Claude Desktop
  window at once and can be answered there.

**Notes from the implementation**
- Claude Desktop validates every `status` field: `bat.pct/mV/mA/usb`, `sys.up/heap`, `stats.appr/deny/vel/nap/lvl`.
  One missing field and the whole reply is dropped ("No response" in the window). The watch sends 0 where it has no
  value (`mA`: the AXP2101 does not measure the battery current; `nap/lvl` belong to the reference desk pet).
- **Velocity** in the window is the median time (seconds) from a prompt on the watch to your answer, over the last
  16 answers. The display name, the Approved / Denied counts and these times are kept in NVS across restarts.
- Notifications are sent in pieces of at most 180 bytes: macOS drops longer ones even with a larger MTU.
- Bluetooth uses only a few milliamps. While Claude Desktop is linked the watch does not deep-sleep (the screen goes
  dark), so that the desktop can reach it. **Settings → Bluetooth → Sleep without Claude Desktop** (1 / 2 / 5 / 10
  min, default 2, or Never): with no link for that long the watch may deep-sleep; Claude Desktop reconnects after the
  next wake-up (~7-15 s). Measured: Desktop quit -> deep sleep about 1.5-2 min later with 1 min set (30 s to notice
  the link is gone, the minute, the screen timeout).
- **Wi-Fi and Bluetooth together** need internal RAM: with the default Wi-Fi buffers only ~8 KB was left and Wi-Fi
  could not even send a frame (`wifi:m f ...`, beacon timeouts). The static Wi-Fi buffers are 10 RX / 8 TX instead
  of 16 / 16 (`sdkconfig.defaults`), which left ~30 KB free with both running at the time (today: see below).
  Bluetooth starts only after Wi-Fi has joined (they share the radio), advertises slowly (400-500 ms) and asks for
  a 60-120 ms connection interval.
- **Sound shares that RAM too.** The speaker's I2S DMA buffers live in internal RAM. The board package kept them
  (~12.7 KB) for ever after the first sound, and the SD card then had no DMA memory left: screenshots were not saved,
  delete and format waited for ever, and a failed audio set-up crashed the watch on the next sound.
  `main/audio_hw.c` now opens the I2S channels only while a sound plays or the microphone runs (the speaker alone:
  TX only, 4 buffers) and frees them afterwards.
- **Free internal RAM today: ~92 KB** right after a start with Wi-Fi, the MCP server, Bluetooth (Claude Desktop
  linked) and the SD card running; the lowest point under load (folder push, MCP screenshot, live listening and
  permission prompts at once) stays around 60 KB. It was ~10 KB at the start of this work. What got it there:
  sound only while it plays, allocations above 512 bytes and our static buffers in PSRAM, Bluetooth trimmed to what a
  peripheral needs (no central / observer role, no GATT client, no scanning, 2 controller activities instead of 6:
  ~45 KB), and the task stacks in PSRAM (web server, BOOT button, queue, Buddy, file jobs: ~26 KB). Power management
  (light sleep) costs ~14 KB. `memory` in `watch://status` shows the numbers.
- **Power management:** the CPU runs at 80 MHz when idle and the chip light-sleeps between events while the screen
  is dark and the watch stays awake (MCP on, or Claude Desktop linked); while the screen is lit it stays at 240 MHz. No light
  sleep while USB is connected (flashing and the serial port keep working).
- During a folder push Claude Desktop sends no heartbeat, so the pieces of the transfer count as link activity
  (otherwise face line `5:BT` fell back to `ON` after 30 s).

**Timings (measured on this watch with a MacBook)**

| What | How long | Why |
|---|---|---|
| First pairing: from **Connect** to the code on the watch | 5–10 s | the desktop scans again, connects and discovers the services; macOS starts pairing only when it first touches an encrypted characteristic |
| Typing the code | within ~30 s | otherwise pairing times out (`encryption failed (13)`) and has to be repeated |
| Reconnect after the watch restarts (bonded, no code) | ~15 s | Bluetooth starts only after Wi-Fi has joined (~8–11 s), then finding and encrypting take ~3–5 s |
| Status in the Hardware Buddy window | every 2 s | the desktop polls `status` and waits 3 s; a rare **No response** is a poll delayed by the shared radio |
| Heartbeat from the desktop | every 10 s, or on any change | after 30 s without one the watch treats the link as gone (`5:BT` back to `ON`) |
| A permission prompt reaching the watch | under a second | connection interval 120 ms with latency 4 |
| Folder push | ~2.3–3.7 KB/s (1.37 MB in 6–10 min) | one 256-byte piece per acknowledgement; the watch asks for a 30 ms interval while it receives; Wi-Fi traffic slows it |

Starting Bluetooth before Wi-Fi with fast advertising cut the reconnect to ~7 s, but status polls then came 3–5 s
late more often (frequent **No response**), so the slower, Wi-Fi-first start was kept.

- If the Hardware Buddy window stops finding the watch and `~/Library/Logs/Claude/main.log` shows
  `renderer hung past 20s`, quit and reopen Claude Desktop (the watch is still advertising).

---

## The Mac helpers

All of them use only what ships with macOS: no `pip install`, no Homebrew packages.

### `mac/watch_queue.py` — question queue
```bash
watch_queue.py serve                       # run the queue (HTTP 8765, UDP discovery 8766, POST /notice);
                                           # ask, notify and the hooks start it themselves when it is not running
watch_queue.py notify "Build done" [--quiet] [--seconds N]   # a notification, returns at once
watch_queue.py ask "Deploy now?" Yes No    # ask from the shell; prints the answer as JSON
watch_queue.py status                      # list waiting questions
watch_queue.py permission                  # the PermissionRequest hook (watch_permission.sh runs it): the watch
                                           # directly, else the queue; withdrawn when answered in the terminal
watch_queue.py hook                        # older queue-only PermissionRequest hook (kept for compatibility)
```
Files: token `~/.mcpwatch_token`, questions `~/.mcpwatch_queue.json`, log `~/.mcpwatch_queue.log`.
The watch **signs** its requests to the queue instead of sending the token (`Authorization: MCPW-HMAC <time> <HMAC-SHA256>`,
valid for 2 minutes and only once; a watch clock that is off is corrected by the queue's time). A plain `Bearer`
token from older firmware is still accepted.
While it runs, the watch can also post **`POST /notice`** (signed, `{"title","text"}`) to it, which becomes a
macOS notification (used by the low-battery warning), and asks **`GET /state?id=`** while a queued question is on the
screen (`withdrawn` = answered in the terminal: the watch closes it).

### `mac/watch_mcp_bridge.py` — Claude Desktop bridge
stdio ↔ HTTP bridge. Remembers the last watch IP (`~/.mcpwatch_ip`); when the watch is not there it scans the local
/24 network, asking each address without the token first. Caches the tool list (`~/.mcpwatch_tools.json`) so Claude
Desktop connects even while the watch sleeps.

### `mac/watch_event.sh`, `mac/watch_permission.sh` — Claude Code hooks
See [Claude Code hooks](#4-claude-code-hooks-what-claude-is-doing-and-permission-prompts). `watch_event.sh` is `sh`
and `curl` only; `watch_permission.sh` hands over to `watch_queue.py permission` (Python standard library: the watch
directly, else the queue, withdrawn when answered in the terminal). The watch address from `$MCPWATCH_HOST` or
`~/.mcpwatch_ip`, the token from `~/.mcpwatch_token`.

### `mac/watch_listen.swift` — live listening player
```bash
swiftc -O mac/watch_listen.swift -o mac/watch_listen
mac/watch_listen <watch-ip> <pin> [--gain 3] [--record out.wav]
```
Plays the watch microphone (WebSocket `/ws/audio`) through AVAudioEngine with a soft limiter, and can record a WAV.

---

## Power and wake behaviour

| Wake reason | What happens |
|---|---|
| Wrist raise | IMU wake-on-motion, the gesture is checked with the screen off; rejected wakes go straight back to sleep |
| BOOT button | Wakes immediately. A short press while awake goes to sleep; holding for 2 s takes a screenshot |
| Timer (alarm / reminder) | Shows the alarm; no queue check, so a wake you did not cause stays quiet |
| Timer (timed check) | Silent: the screen stays dark, the queue is checked, and the watch sleeps again if there is nothing |

Fast reconnect keeps the BSSID, channel and last IP in RTC memory, so Wi-Fi is up about 4 s after a wake.
The Level screen keeps the watch awake while it moves and falls back to the normal sleep timer after one
minute of stillness.

With **MCP → Server** on, the watch never deep-sleeps (only the screen goes dark), so Claude can reach it at any
time; switch the server off for the longest battery life. With **Bluetooth** on it stays awake while Claude Desktop is
linked, and deep-sleeps after **Settings → Bluetooth → Sleep without Claude Desktop** (default 2 min) without a link.
While the screen is dark and the watch stays awake, the CPU slows to 80 MHz and light-sleeps between events.
**Sleep between checks** stops its timed wake-ups when the battery is below 20 % and the watch is not on USB. For a watch that lives on a charger, **Settings → Charge →
Limit** keeps the battery at about 80 % (see Features).

---

## Security

- The watch is meant for a **home network that is not exposed to the internet**.
- Every MCP call needs the **Bearer token** generated on the watch; a wrong token gets `401`.
- The web file server and live listening need a **PIN** shown on the watch. Five wrong PINs lock every PIN check
  for 30 s - the login page, the `Basic watch:PIN` header on the file API, `/api/auth` and the microphone
  WebSocket alike.
- The watch never sends its token to the queue: it signs each request (HMAC-SHA256, a time stamp, each signature
  accepted once), so a device that answers the queue's discovery broadcast learns nothing it can reuse.
- The Desktop bridge asks a possible watch without the token first (`401 token required`) and sends the token only
  to an address that answers like the watch, not to every device it scans.
- The queue's `/ask` accepts only local, non-browser requests (no `Origin` header, `Content-Type: application/json`),
  so a web page open on the Mac cannot put questions on the watch.
- `watch_event.sh` hands the token to `curl` through a file descriptor, so it does not show in `ps`.
- **Limits (plain HTTP on the home network):** the MCP and hook requests from the Mac to the watch carry the Bearer
  token unencrypted. A device on the same network that captures traffic (for example by ARP spoofing) can read it
  and then use the watch's tools, including the silent microphone. Keep the watch on a network you trust, and make
  a **New token** on the watch if you suspect it leaked.
- No credentials are in the repository: Wi-Fi, token and PIN live on the watch; `secrets.h` is git-ignored.
- The Claude Desktop bridge runs locally and never opens a port.
- `/mcp` refuses requests that carry an `Origin` header (a page in a browser trying to reach the watch).
- Bluetooth: the Hardware Buddy link carries transcript snippets and tool hints, so it requires **LE Secure
  Connections bonding** with a passkey shown on the watch; the watch sends nothing over an unencrypted link.

---

## HTTP endpoints

| Endpoint | Purpose | Auth |
|---|---|---|
| `POST /mcp` | MCP JSON-RPC | Bearer token |
| `POST /hook/permission` | Claude Code permission prompt on the watch | Bearer token |
| `POST /hook/event` | Claude Code hook events (status on the watch, no answer) | Bearer token |
| `GET /` and `/api/*` | web file manager (list, upload, download, rename, delete, search, format) | PIN cookie |
| `GET /walkie`, `GET /ws/audio` | Walkie page and microphone WebSocket | PIN (with the lock-out) |
| `GET /api/auth` | PIN check for the Walkie page | PIN (with the lock-out) |
| `GET /font.otf` | the UI font for the web pages | — |

On the Mac, the queue (`watch_queue.py serve`, port 8765): `POST /ask` (local, non-browser only), and from the
watch, signed: `GET /pending`, `GET /state?id=`, `POST /answer`, `POST /notice`.

---

## Tests

Every push and pull request runs [`.github/workflows/build.yml`](.github/workflows/build.yml) on GitHub: a clean
firmware build with ESP-IDF v6.1 (the `espressif/idf:v6.1` image; the binaries are kept for 30 days as an artifact)
and the host tests below, plus a syntax check of the Mac helpers. A push or pull request that changes only
documentation (Markdown, screenshots, diagrams, `claude-collab/`) is skipped; the workflow can still be started by
hand from the Actions tab. To run the tests locally:

```bash
# wrist_wake gesture detection: synthetic cases + 19 labelled real recordings
components/wrist_wake/test/host/run_tests.sh

# timekeeper (alarms, reminders, countdown) on the host
(cd test && cc -DTK_HOST_TEST -I../main time_test.c ../main/timekeeper.c -o /tmp/tt && /tmp/tt)

# spirit level maths
(cd test && cc -O2 -I../main level_test.c ../main/level_math.c -lm -o /tmp/lt && /tmp/lt)
```

---

## Troubleshooting

| Symptom | Cause / fix |
|---|---|
| Claude says the watch is not reachable | The watch is asleep, Wi-Fi is off, or **MCP → Server** is off. Wake it, or use the queue. |
| Claude Code cannot connect after a while | The watch IP changed (DHCP). Update the URL with `claude mcp add`, or reserve the IP on your router. The Desktop bridge finds the new IP by itself. |
| The queue never delivers | The Mac is asleep, or `watch_queue.py serve` is not running. Check with `watch_queue.py status`. |
| `401` from the watch | Wrong token: compare with **MCP → Connection**. |
| The watch shows "Queue: wrong token" | `~/.mcpwatch_token` on the Mac is not the watch's token (after **MCP → New token**, update the file). The queue checks the watch's signature with it. |
| MCP calls or `screenshot` hang while a permission question is on the watch | The watch's web server answers one request at a time and a direct permission question holds it until it is answered. Answer it (or **Ask in terminal**); questions from the queue do not block. |
| Flashing fails, port busy or missing | Close serial monitors; press BOOT to wake the watch. |
| Hardware Buddy: no prompt on the watch | The session's permission mode is automatic: choose **Ask permissions**. |
| Hardware Buddy: no pairing code after Forget | Also forget the watch in macOS **System Settings → Bluetooth**. |
| Hardware Buddy does not find the watch | Quit and reopen Claude Desktop (its scanner can hang: `renderer hung` in `~/Library/Logs/Claude/main.log`). |
| Hardware Buddy does not reconnect after the Mac slept | Quit (⌘Q) and reopen Claude Desktop. Its Bluetooth scanner does not restart after sleep (no new `[buddy-ble]` lines in `~/Library/Logs/Claude/main.log`); the watch keeps advertising and reconnects without a code. |
| Wi-Fi fails with Bluetooth on | Internal RAM: keep the reduced Wi-Fi buffers in `sdkconfig.defaults`; the serial log names the disconnect reason. |
| Hardware Buddy folder push fails at once | No SD card, or not enough room on it: the reason is shown in the Hardware Buddy window. Folders over 1.8 MB or with sub-folders are refused by Claude Desktop itself. |
| Files: "Not enough memory right now" | The watch could not start the delete / format job (its stack comes from PSRAM, so this is rare). Nothing was changed: try again a moment later. |
| A sound is missing, the watch only vibrates | No internal DMA memory for the speaker at that moment (for example during an SD format); the next sound plays normally. |
| The watch restarted by itself | Read `last_reset` in `watch://status` (`panic`, `task_watchdog`, `brownout`, …). |

---

## Known issues and roadmap

- Tearing during the slide to the Level screen; scrolling does not follow the finger yet.
- The Mac stops delivering queued questions while it sleeps; the queue server does not start at login yet (a
  LaunchAgent is planned).
- The double-shake wake gesture is experimental (needs the IMU FIFO and the gyroscope).
- Battery capacity and consumption have not been measured. During a Bluetooth folder push with Wi-Fi on and the
  screen awake the battery fell about 45–50 % per hour.
- While Bluetooth or MCP keep the watch awake with the screen dark, BOOT and a wrist raise do not light the screen
  (touch does); they only wake it from deep sleep.
- During a Hardware Buddy folder push, Claude Desktop's permission prompts can reach the watch late (see the folder
  push notes); live listening at the same time can stop the push ("chunk ack timeout").
- Progressive JPEGs are not previewed in Files.
- The Mac helpers are macOS-only for now (Windows / Linux: see `ROADMAP.md`).
- The display buffer stays at 50 lines: 20 lines would free ~64 KB of internal RAM but made animations visibly
  slower and tore the screen.
- Ideas for some day (no promises, no deadlines): a router-less walkie-talkie over ESP-NOW,
  night/field red mode. See "Maybe someday" in `PROGRESS.md`.

The plan ahead, with the status of each item, is in [`ROADMAP.md`](ROADMAP.md).
See [`PROGRESS.md`](PROGRESS.md) for the full log: design decisions with their reasons, the bugs that were fixed
and how.

---

## Third-party components and licences

| Component | Licence |
|---|---|
| [ESP-IDF](https://github.com/espressif/esp-idf) | Apache-2.0 |
| [LVGL](https://github.com/lvgl/lvgl) 9.5 | MIT |
| Waveshare board support package and drivers | see the component manager packages |
| [esp_new_jpeg](https://components.espressif.com/components/espressif/esp_new_jpeg) (JPEG encoder and decoder, prebuilt library) | ESPRESSIF MIT (free for use on Espressif chips) |
| [XPowersLib](https://github.com/lewisxhe/XPowersLib) (`components/XPowersLib`) | MIT |
| TeX Gyre Adventor (`main/fonts`) | GUST Font License |
| Montserrat, JetBrains Mono (`archive/unused_fonts`, not in the firmware) | SIL Open Font License 1.1 |
| MCP logo (`main/mcp_logo.c`), from [Wikimedia Commons](https://commons.wikimedia.org/) | Public domain; trademark of its owner (Model Context Protocol) |
| Claude logo (`main/claude_logo.c`), from [Wikimedia Commons](https://commons.wikimedia.org/) | CC0; trademark of Anthropic |
| Clawd, Claude Code's pixel character (Buddy icon, drawn as rectangles in `main/ui.c`) | Character of Anthropic |

The logos and the character identify the services the watch talks to; this project is not affiliated with or endorsed
by Anthropic or the Model Context Protocol project.

The Wardenclyffe tower background is generated from a blueprint-style drawing by
`archive/theme_wardenclyffe_generators/tower_bg.py`.

---

## License

MCPWatch is released under the [MIT License](LICENSE). Third-party components keep their own licences (see the
table above).
