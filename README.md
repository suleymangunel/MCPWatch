<div class="sag">
    <th><a href="LICENSE"><img alt="License: MIT" src="https://img.shields.io/badge/License-MIT-green?style=plastic"></a></th>
    <th><img alt="Static Badge" src="https://img.shields.io/badge/Type-Firmware-gold?style=plastic"></th>
    <th><img alt="Static Badge" src="https://img.shields.io/badge/Language-C-red?style=plastic"></th>
    <th><img alt="Static Badge" src="https://img.shields.io/badge/Platform-ESP32%2FS3-blue?style=plastic"></th>
    <th><img alt="Static Badge" src="https://img.shields.io/badge/Framework-ESP%E2%94%80IDF-white?style=plastic"></th>
    <th><img alt="Static Badge" src="https://img.shields.io/badge/OS-FreeRTOS-black?style=plastic"></th>
    <th><a href="https://github.com/suleymangunel/MCPWatch/actions/workflows/build.yml"><img alt="build" src="https://img.shields.io/github/actions/workflow/status/suleymangunel/MCPWatch/build.yml?label=Build&style=plastic"></a></th>
    <th><a href="https://github.com/suleymangunel/MCPWatch/releases/latest"><img alt="Latest release" src="https://img.shields.io/github/v/release/suleymangunel/MCPWatch?label=Release&style=plastic"></a></th>
</div>

[![Listed on mcpservers.org](https://mcpservers.org/badge.svg)](https://mcpservers.org/servers/suleymangunel/mcpwatch) [![Indexed on TensorBlock MCP Index](https://mcp-index.tensorblock.co/v1/servers/github-suleymangunel-mcpwatch-a7229677/badge.svg)](https://tensorblock.co/mcp/servers/github-suleymangunel-mcpwatch-a7229677)

[![MCPWatch MCP server – quality and maintenance score on Glama](https://glama.ai/mcp/servers/suleymangunel/MCPWatch/badges/card.svg)](https://glama.ai/mcp/servers/suleymangunel/MCPWatch)

# MCPWatch

https://github.com/user-attachments/assets/36ba497e-bb47-4dcb-b903-2ac15e874e8e

[Watch the demo on YouTube](https://youtu.be/Jnl0J1e2EKo) · [Project page on Hackaday.io](https://hackaday.io/project/207803-mcpwatch)

**Try it:** [install the firmware from your browser](https://suleymangunel.github.io/MCPWatch/install/) (Chrome, Edge or
Opera, USB-C data cable). It needs the Waveshare ESP32-S3-Touch-AMOLED-2.06 watch.

**Approval on the wrist.** MCPWatch is firmware for the Waveshare **ESP32-S3-Touch-AMOLED-2.06** smart watch
that runs a **Model Context Protocol (MCP) server on the watch itself**. When Claude (Claude Code or Claude
Desktop) needs a decision or a short answer, it asks you on your wrist: the watch vibrates, shows the question,
and you answer with a button or the on-screen keyboard.

It works with **Codex** (OpenAI's coding agent) too: Codex permission requests show on the watch with the OpenAI
logo, answered with **Allow**, **Deny** or **Ask in terminal**, and Codex can call the same watch tools
([set-up](#connect-codex-permission-requests-to-mcpwatch-macos-and-windows); this part developed by Codex).

The watch can also lend its hardware to the computer: `live_listen_start` turns the watch microphone into a
silent, remote live microphone that plays on the computer (a Mac or a Windows PC).

> Core rule of the project: **nothing gets installed on the computer** apart from Apple's own Command Line Tools
> (`xcode-select --install`, for `python3` and `swiftc`) on a Mac, or Python itself on Windows (which has none).
> Everything lives in the watch; the helpers use only the Python standard library, Swift and tools that ship with
> the system.

---

## Contents

- [Hardware](#hardware)
- [Screenshots](#screenshots)
- [How it works](#how-it-works)
- [Features](#features)
- [Using the watch](#using-the-watch): [watch face](#the-watch-face-station-log),
  [questions](#questions-and-notifications), [sounds](#sounds-and-vibration), [Time](#time), [Level](#level),
  [Files](#files-and-the-web-file-server), [Walkie](#walkie-live-listening), [MCP menu](#the-mcp-menu),
  [Settings](#settings), [Developer mode](#developer-mode)
- [The queue](#the-queue-questions-while-the-watch-sleeps)
- [Repository layout](#repository-layout)
- [Install from the browser](#install-from-the-browser)
- [Building and flashing](#building-and-flashing)
- [First-time setup](#first-time-setup)
- [MCP tools](#mcp-tools)
- [Claude Desktop over Bluetooth (Hardware Buddy)](#claude-desktop-over-bluetooth-hardware-buddy)
- [The computer helpers](#the-computer-helpers)
- [Power and wake behaviour](#power-and-wake-behaviour)
- [Security](#security)
- [HTTP endpoints](#http-endpoints)
- [Tests](#tests)
- [Troubleshooting](#troubleshooting)
- [Known issues and roadmap](#known-issues-and-roadmap)
- [Third-party components and licences](#third-party-components-and-licences)
- [License](#license)

---

## Hardware

**Board:** [Waveshare ESP32-S3-Touch-AMOLED-2.06](https://www.waveshare.com/esp32-s3-touch-amoled-2.06.htm)

<table align="center">
  <tr>
    <td align="center"><img src="docs/hardware/waveshare-esp32-s3-touch-amoled-2.06.jpg" height="261" alt="The Waveshare ESP32-S3-Touch-AMOLED-2.06 watch with its strap"><br><sub>The board, with Waveshare's own demo on the screen (not MCPWatch).<br>Image: <a href="https://www.waveshare.com/esp32-s3-touch-amoled-2.06.htm">Waveshare</a></sub></td>
    <td align="center"><img src="docs/hardware/MainScreen.jpg" height="261" alt="MCPWatch main screen: the Station Log with time, date, battery, Wi-Fi and MCP server status"><br><sub>MCPWatch's main screen<br>(Station Log)</sub></td>
    <td align="center"><img src="docs/hardware/Desktop.jpg" height="261" alt="MCPWatch desktop: Time, Info, Settings, Files, Walkie, Level, MCP and Buddy icons"><br><sub>MCPWatch's desktop<br>(app icons)</sub></td>
  </tr>
</table>

<p align="center"><sub>More MCPWatch screens are just below, in <a href="#screenshots">Screenshots</a>.</sub></p>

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
`storage` FAT 7 MB, `coredump` 64 KB at 0xF10000 (the last crash, see [Troubleshooting](#troubleshooting)).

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
    <td align="center"><img src="docs/screenshots/charge.jpg" width="205" alt="Charge: Limit keeps the battery at about 80 %"><br><sub>Charge: Limit keeps the battery at about 80 % (the PMIC's own gauge says 100 % there; the watch shows the real level)</sub></td>
    <td align="center"><img src="docs/screenshots/claude_desktop.jpg" width="205" alt="Buddy: Claude Desktop over Bluetooth"><br><sub>Buddy: Claude Desktop over Bluetooth</sub></td>
    <td align="center"><img src="docs/screenshots/claude_code.jpg" width="205" alt="Buddy: Claude Code in the terminal, through its hooks"><br><sub>Buddy: Claude Code in the terminal, through its hooks</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="docs/screenshots/files_watch.jpg" width="205" alt="Files: the web file server with its address and PIN"><br><sub>Files: the web file server with its address and PIN</sub></td>
    <td align="center"><img src="docs/screenshots/walkie_watch.jpg" width="205" alt="Walkie: the microphone in a browser"><br><sub>Walkie: the microphone in a browser</sub></td>
    <td align="center"><img src="docs/screenshots/notify.jpg" width="205" alt="notify: a card with OK"><br><sub><code>notify</code>: a card with OK</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="docs/screenshots/permission.jpg" width="205" alt="A Claude Code permission prompt (hook)"><br><sub>A Claude Code permission prompt (hook)</sub></td>
    <td align="center"><img src="docs/screenshots/buddy_push_watch.jpg" width="205" alt="Hardware Buddy folder push: saved to the SD card"><br><sub>Hardware Buddy folder push: saved to the SD card</sub></td>
    <td align="center"><img src="docs/screenshots/permission_codex.jpg" width="205" alt="A Codex permission request: the OpenAI logo blinks"><br><sub>A Codex permission request: the OpenAI logo blinks</sub></td>
  </tr>
</table>

*Taken with the watch's own `screenshot` MCP tool (410×502 JPEG, straight from the display memory).*

---

## How it works

![MCPWatch core components](docs/mcpwatch_diagram.png)

*Core components of the system ([SVG version](docs/mcpwatch_diagram.svg)).*

```
                         home Wi-Fi (not exposed to the internet)
 ┌──────────────┐  hooks → /hook/*                    ┌──────────────────────────────┐
 │ Claude Code  │ ───────────────────────────────────►│            WATCH             │
 │  + hooks     │  stdio  ┌─────────────────────┐     │  ESP32-S3 · AMOLED · touch   │
 └──────────────┘ ──────► │                     │     │                              │
 ┌──────────────┐  stdio  │ watch_mcp_bridge.py │ HTTP│  1 MCP server   POST /mcp    │
 │ Codex + hook │ ──────► │  (Mac/PC, stdlib)   │ ───►│                 /hook/*      │
 └──────────────┘         │  sleeping watch:    │ MCP │  2 Tools        ask_choice   │
 ┌──────────────┐  stdio  │  → the queue        │     │                 ask_text     │
 │Claude Desktop│ ──────► └─────────────────────┘     │                 notify       │
 │              │                                     │                 live_listen_*│
 │              │                                     │                 screenshot   │
 │              │                                     │                 motion       │
 │              │  Bluetooth LE (Hardware Buddy)      │                 battery      │
 │              │ ═══════════════════════════════════►│  7 Buddy        permission   │
 └──────────────┘  passkey pairing, encrypted         │                 prompts,     │
 ┌──────────────┐  POST /ask ┌─────────────────┐ poll │                 session      │
 │ Claude / you │ ─────────► │ watch_queue.py  │◄─────│                 state, push  │
 │ (shell, hook)│            │ (Mac/PC queue)  │signed│  3 UI           question     │
 └──────────────┘            └─────────────────┘ GET  │                 screen,      │
                                                      │                 vibration,   │
                                                      │                 chime, Morse │
                                                      └──────────────────────────────┘
```

There are three ways to reach the watch:

1. **Directly (MCP).** Claude Code, Claude Desktop and Codex start the local stdio bridge `common/watch_mcp_bridge.py`, which
   forwards to the watch. The answer comes back immediately, as long as the watch is awake and on Wi-Fi. (Claude
   Code can also talk HTTP MCP to the watch without the bridge: [step 3](#3-claude-code).)
2. **Through the queue.** The watch spends most of its time in deep sleep. `common/watch_queue.py` keeps questions on
   the computer; the watch picks them up whenever it wakes (wrist raise, BOOT button, or a timed silent wake), shows
   them and posts the answer back. The bridge sends `notify`, `ask_choice` and `ask_text` there by itself when the
   watch cannot be reached; they wait up to 24 hours.
3. **Over Bluetooth (Hardware Buddy).** Claude Desktop's own Bluetooth API sends its permission prompts to the
   watch, which shows Allow / Deny and sends the decision back
   (see [Claude Desktop over Bluetooth](#claude-desktop-over-bluetooth-hardware-buddy)).

**Which link for which Claude**

| | Claude Desktop (Cowork, Code tab) | Claude Code (terminal) | Codex |
|---|---|---|---|
| Permission prompts (Allow / Deny) | **Bluetooth** (Hardware Buddy); the Code tab's hook over **Wi-Fi** when Bluetooth is not linked, and on Windows for Write / Edit ([why](#4-claude-code-hooks-what-claude-is-doing-and-permission-prompts)) | **Wi-Fi + MCP server** (`watch_permission.sh` hook), or the **queue** while the watch sleeps | **Wi-Fi + MCP server** (`codex_permission.py` hook), or the **queue** |
| What Claude is doing (face, Buddy pages) | **Bluetooth** (Hardware Buddy) | **Wi-Fi + MCP server** (`watch_event.sh` hook) | — |
| The watch's tools (`ask_choice`, `notify`, `screenshot`, …) | **Wi-Fi + MCP server** (through the bridge); `notify` / `ask_*` through the **queue** while the watch sleeps | the same | the same |
| The queue (questions while the watch sleeps) | — | **Wi-Fi** (the watch looks when it wakes; no MCP server needed) | the same |

Hardware Buddy is Claude Desktop's own Bluetooth feature; the terminal Claude Code has no Bluetooth link, so Wi-Fi is
its only way. Both can be on at the same time. For permission prompts in Claude Desktop alone, Bluetooth is enough;
for the terminal, or for Claude to use the watch's tools, turn on Wi-Fi and **MCP → Server**.

The seven building blocks of the system:

| # | Component | Where |
|---|---|---|
| 1 | **MCP server** — JSON-RPC 2.0 over HTTP; signed requests (`MCPW-HMAC`, the token never sent), a plain `Bearer` token only with **Direct HTTP** on | `main/mcp_server.c` |
| 2 | **Tools** — `ask_choice`, `ask_text`, `live_listen_start`, `live_listen_stop`, `screenshot`, `notify`, `motion`, `battery` | `main/mcp_server.c` |
| 3 | **User interface** — question screen, buttons, Turkish keyboard, vibration, chime, Morse sound, tower animation | `main/ui_ask.c`, `main/tower_anim.c` |
| 4 | **Queue** — holds questions and Claude Code permission prompts while the watch sleeps, passes the watch's battery notices to the computer; the watch signs its requests | `common/watch_queue.py`, `main/queue_client.c` |
| 5 | **Clients** — Claude Code (bridge, plus its hooks: what it is doing, permission prompts), Claude Desktop (bridge), Codex (bridge, plus its permission hook) | `common/watch_mcp_bridge.py`, `mac/watch_event.sh`, `mac/watch_permission.sh`, `common/codex_permission.py` |
| 6 | **Network and security** — home Wi-Fi, a token handed over by pairing (Allow on the watch) and then only used to sign: signed requests from the computer to the watch, signed queue requests and answers, PIN with a lock-out for listening and files | `main/file_server.c`, `main/queue_client.c` |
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
- **Codex permission requests:** a `PermissionRequest` hook (`common/codex_permission.py`, developed by Codex) brings
  Codex's approvals to the watch, through the queue when the watch sleeps
  (see [Codex set-up](#connect-codex-permission-requests-to-mcpwatch-macos-and-windows)).
- Question screen with 1–4 buttons or an on-screen keyboard with full Turkish letters.
- Optional Mac queue with UDP discovery (`MCPWATCH-QUEUE?` on port 8766), so questions reach a sleeping watch.
- **Check messages** on every wake-up (and every 1–60 min while the watch stays awake) or on a timer (15/30/60 min;
  1/3/5/10 with Developer mode), **Check messages now**, and **Sleep between checks**: the watch wakes from deep sleep on a timer with the screen dark, checks the queue and
  goes straight back to sleep (about 5.6 s awake).
- **Claude Code hooks** (part of the set-up): permission prompts on the watch (Allow / Deny / Ask in terminal) - at
  once when the watch is awake, through the queue when it sleeps, and withdrawn from the watch when answered in the
  terminal - and what Claude is doing in the terminal on the face, the tower and the **Buddy → Claude Code** page.

**Watch face "STATION LOG"**
- Eight status lines typed in like a teleprinter, over a grey drawing of Tesla's Wardenclyffe tower whose animation
  shows the real state: a question arriving, waiting for you, the reply going out, a check, a connection problem.
  Every line and every animation: [The watch face](#the-watch-face-station-log).

**Apps**
- **Time** — alarms, stopwatch, timer (countdown), reminders ([details](#time)).
- **Files** — SD card and flash browser with BMP and JPEG preview (baseline JPEG up to 3 MB, scaled while decoding:
  a 1460×1984 photo shows in ~0.8 s, decoded in the background while the screen stays usable; progressive JPEGs are
  not previewed), and a PIN-protected web file server ([details](#files-and-the-web-file-server)).
- **Walkie** — the watch microphone in a browser or on the computer ([details](#walkie-live-listening)).
- **Level** — two-axis spirit level with calibration ([details](#level)).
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
- **Info** and **MCP** (server, connection, tools, recent calls, check messages, new token;
  [details](#the-mcp-menu)). Questions, notifications and sounds: [Using the watch](#using-the-watch).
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
- The same message goes to the computer as a notification when the queue runs (`watch_queue.py serve`, `POST /notice`).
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
  follows the measurement by one point per 30 s (per 3 s when it is more than 5 points away and USB has not changed for
  5 min, e.g. after a long sleep), and never goes up while on battery. The PMIC is read at most every
  2 s, and everything (face, Charge page, Bluetooth, MCP) shares that reading.

**Other**
- Screenshot: hold BOOT for 2 s → 24-bit BMP in `/sdcard/screenshots/`, with a flash and a shutter sound.
  Claude can also look at the screen with the `screenshot` MCP tool (silent, nothing saved).
- One font everywhere (TeX Gyre Adventor Bold, also served to the web pages as `/font.otf`).
- Deep sleep with raise-to-wake (`components/wrist_wake`).

---

## Using the watch

What each screen shows and does on the watch itself. The MCP side (what Claude calls) is in
[MCP tools](#mcp-tools).

### The watch face (STATION LOG)

On every wake-up the face types its lines in one by one, like a teleprinter. Two lines also start something when
they are typed: **`7:WIFI`** switches Wi-Fi on (if Settings has it on, or a message check needs it), and
**`8:MCP SRV`** starts the message check. A wake-up that ends before then (a rejected wrist raise) costs no radio
time. After the typing, the values refresh four times a second; states marked *blinking* flash.

| Line | Values | Meaning |
|---|---|---|
| `1:TIME`, `2:DATE` | `14:05`, `03.12.2026` | local time (see [Time](#time) for the time zone) |
| `3:BATTERY` | `79%`, `79% ⚡`, `100% FULL`, `USB`, `--` | the battery number ([how it is computed](#features)); ⚡ charging, and also while the number still climbs after the charger stopped; on USB a heart shows the **Limit** charge mode and a plug **Off**; `FULL` once the charger stopped and the number reached 100 % |
| `4:FILE SRV` | `OFF`, `ON`, `TRANSFERRING` (blinking) | the web file manager ([Files](#files-and-the-web-file-server)) |
| `5:BT` | `OFF`, `ON`, `PAIRING`, `DESKTOP`, `WORKING` / `APPROVE` (blinking) | Bluetooth: on but not linked, pairing, Claude Desktop linked, a Desktop session at work, a Desktop permission prompt waiting |
| `6:WALKIE` | `OFF`, `STARTING`, `ON`, `LIVE 2` | live microphone ([Walkie](#walkie-live-listening)); `LIVE n` = n listeners |
| `7:WIFI` | `OFF`, `CONNECTING` (blinking), `ONLINE`, `FAILED`, `NO NETWORK` | Wi-Fi |
| `8:MCP SRV` | `OFFLINE`, `STANDBY`, `ACTIVE`, `CHECKING` / `WORKING` / `WAITING` (blinking), `AWAIT REPLY`, `REPLY SENT` | MCP server and queue both off; on but no Wi-Fi yet; online; looking at the queue; Claude Code at work or waiting for you (its hooks); a question on the screen; the answer reached the Mac (shown for 4 s) |

The tower behind the lines shows the same state:

| Tower | What happened |
|---|---|
| Lightning hits the dome, a charge runs down the tower | a question or a permission prompt arrived |
| The dome pulses red | something waits for your answer (a question, a Desktop or Claude Code prompt) |
| A charge climbs up, rings fly out | the reply was sent |
| Sparks crackle on the dome | checking the queue, or Claude (Desktop or Code) is at work |
| Rings stream out | live listening is on |
| The dome goes dark, a weak spark now and then | a real connection problem: Wi-Fi should be up and is not (Wi-Fi switched off on purpose is not shown) |
| Idle: a soft glow, a beacon ring every 15 s (two on the hour), sparks every 3–7 s, a blue charge every 20 s, a slow scan band; between 18:00 and 06:00 stars and far-off sheet lightning | nothing to do |

<table>
  <tr>
    <td align="center"><img src="docs/screenshots/face_working.jpg" width="205" alt="Face: Claude Code at work"><br><sub>Claude Code at work: <code>WORKING</code>, sparks on the dome</sub></td>
    <td align="center"><img src="docs/screenshots/face_waiting.jpg" width="205" alt="Face: Claude Code waits for you"><br><sub>Claude Code waits for you: <code>WAITING</code>, the dome pulses red</sub></td>
    <td align="center"><img src="docs/screenshots/face_reply_sent.jpg" width="205" alt="Face: the answer went out"><br><sub>The answer reached the computer: <code>REPLY SENT</code> for 4 s, rings fly out</sub></td>
  </tr>
</table>

**Settings → Animations** changes how much of this moves:

| Animations | Frames per second | What you see |
|---|---|---|
| Full (default) | 20 | everything above |
| Reduced | 10 | only the states (lightning, red pulse, sparks, rings); idle is a still glow, no stars or scan band |
| Off | 2 | nothing moves: the dome's colour and brightness show the state (red = waiting for you, dark = no link) |

The face is not refreshed while the screen is dark.

### Questions and notifications

| What | On the watch |
|---|---|
| `ask_choice` | The screen comes on with the Claude and OpenAI logos (the sender's blinks), a chime and a double vibration. The message, then 1–4 buttons: one or two side by side, three or four under each other; the first is highlighted. A long message scrolls; one over 1 KB shows its first and last ~0.5 KB with `...` between. |
| `ask_text` | The message, a text box with the placeholder and a keyboard: Turkish letters (ı, ş, ğ, ü, ö, ç, İ), **ABC** / **abc** for capitals, **1#** for digits and symbols, ↵ for a new line, ← → to move the cursor, ✓ to send. There is no "hide keyboard" key on purpose. |
| Ends | with an answer, or when `timeout_seconds` runs out (`timeout`). A question that is answered somewhere else (a permission prompt answered in the terminal or in Claude Desktop) closes by itself (`cancelled`). While one question is open, a second one gets `busy`. |
| `notify` | A card with the message and **OK**; it closes after `seconds` (default 15; 60 when it came through the queue) or on OK. A chime and a double vibration unless `quiet`. A newer direct `notify` replaces the older one; notifications from the queue come one after another (each waits until the card before it is gone). |
| Low-battery warning | The same card with a "Battery" heading instead of the logos (see [Features](#features)). |
| Claude Code permission prompt (hook) | The project, "Run this command?" / "Edit this file?" / …, the whole command, the file's full path, the URL or the search (another tool: its input as JSON), and **Allow / Deny / Ask in terminal**. Over 1 KB: the first and last ~0.5 KB with `...` between, and **Allow** is still offered: read it, or choose **Ask in terminal** to see the middle. The terminal shows its own prompt at the same time ([hooks](#4-claude-code-hooks-what-claude-is-doing-and-permission-prompts)). |
| Claude Desktop permission prompt (Bluetooth) | "Claude Desktop: allow *tool*?" with Claude Desktop's hint (the same 1 KB rule) and **Allow / Deny** ([Hardware Buddy](#claude-desktop-over-bluetooth-hardware-buddy)). A question Claude Desktop does not send over Bluetooth (on Windows: Write, Edit) comes as the Claude Code card above, through the hook. |

<p align="center">
  <img src="docs/screenshots/ask_choice.jpg" width="205" alt="ask_choice with three buttons">
  <img src="docs/screenshots/notify.jpg" width="205" alt="A notify card">
  <img src="docs/screenshots/permission.jpg" width="205" alt="A Claude Code permission prompt">
</p>

### Sounds and vibration

| Sound / vibration | When | Switched off by |
|---|---|---|
| Beep-beep with vibration, once a second, up to 60 s | an alarm, the timer, a reminder | **Snooze** / **OK** on the ringing screen; volume: **Master volume** |
| Chime + double vibration | a question or a notification arrives, the low-battery warning | the chime: **MCP sounds**; a `notify` with `quiet` has neither |
| Morse **CQ** (`-.-. --.-`) | each time the watch looks at the queue while you use it (on wake-up, **Check messages now**) | **MCP sounds** |
| Morse **CQ** on a timed silent check | when the watch wakes by itself for **Sleep between checks** | off by default: **Morse on timed checks** |
| Camera shutter | BOOT held for 2 s (screenshot) | **Screenshot** |

"CQ" is the radio operators' general call, "is anyone there?": the watch is a small radio station looking for
messages, which fits the STATION LOG theme. **Settings → System Sounds** has **Master volume** (every sound of the
watch, default 80 %) and **System sounds** (a share of it for the chime, Morse and shutter, default 70 %), and
**Test** plays the shutter, the Morse call and the chime. Vibration is not switched off by any of these.

### Time

| Part | Notes |
|---|---|
| Alarms | up to 6; a time and the weekdays (none = once). A one-time alarm switches itself off after it rang. **Snooze 5 min** on the ringing screen. |
| Timer | a countdown: start, pause, resume, cancel; rings when done. |
| Stopwatch | start / stop / reset; it keeps running through deep sleep (kept in RTC memory). |
| Reminders | up to 10, a date and time with a short text (40 characters). |

Alarms, the timer and reminders are kept in flash and **wake the watch from deep sleep** (the timer wake in
[Power and wake behaviour](#power-and-wake-behaviour)); that wake shows the alarm and, while **Sleep between checks** is on, does not check the queue (the timer does). An
event missed by up to 10 minutes (for example while the watch was restarting) still rings when the watch is up; one
missed by more is skipped (`test/time_test.c` covers both).

The time comes from the RTC (PCF85063, kept in UTC) and is corrected by NTP whenever Wi-Fi is up. **Settings → Time
zone** picks the local zone from a list of 21, with their daylight-saving rules (default: UTC+3 Istanbul). To add a
zone, append its POSIX string to `CLOCK_ZONES` in `main/clock.c`.

### Level

Lay the watch flat for a two-axis bubble level, or stand it on an edge for a tube level. The big number is the
total tilt; **X** and **Y** are the two edges. **SENSOR x y z** is the raw accelerometer in g, in the sensor's own axes
(the `motion` tool uses the screen's axes instead).

- **Calibrate** removes the sensor's own offset: measure, turn the watch 180° on the same spot, press **Next**, done.
  Both positions must be the same way (flat or on the edge). Stored in NVS.
- **Axes** learns how the sensor sits in the case: lay it flat, raise the right edge, lay it flat, raise the top edge
  (each step goes on by itself after about a second of stillness). Needed only after a reset of the settings; then
  press **Calibrate**.
- The watch stays awake while the reading changes and falls back to the normal sleep timer after a minute of
  stillness.

### Files and the web file server

**On the watch:** **Files** browses the SD card and the flash disk, previews BMP and JPEG pictures (see
[Features](#features)), and deletes or formats. **File server** switches the web file manager on: the screen shows
the address and a **PIN** (a new one each time the server starts). Leaving the screen asks **STOP** (the browser
loses the connection) or **BACKGROUND** (the server keeps running and the watch stays awake with the screen dark,
which uses the battery fast).

**In a browser:** open `http://<watch-ip>/`, type the PIN. The **Watch Files** page:

- **SD card** / **Watch memory** (the 7 MB flash disk), with the free space,
- **Upload files** or drag files onto the page, **New folder**, **Open**, **Download**, **Rename**, **Delete**,
- **Search** in the current folder and below: plain words must all appear in the name; `*` and `?` work as
  wildcards (`*.jpg`, `IMG_00??.*`),
- **Format SD card** in two steps: a one-time code, then **Quick format** (the FAT partition only) or **Erase whole
  card**, with progress,
- **Log out**.

<p align="center"><img src="docs/screenshots/files_browser.png" width="820" alt="The Watch Files page in a browser"></p>

**From the command line** the same API answers HTTP Basic with the user `watch` and the PIN:

```bash
curl -u watch:<PIN> "http://<watch-ip>/api/list?vol=sd&path=/"                      # JSON list
curl -u watch:<PIN> -o photo.jpg "http://<watch-ip>/api/download?vol=sd&path=/photo.jpg"
curl -u watch:<PIN> --data-binary @notes.txt "http://<watch-ip>/api/upload?vol=flash&path=/notes.txt"
curl -u watch:<PIN> "http://<watch-ip>/api/search?vol=sd&path=/&q=*.bmp"
```

`vol` is `sd` or `flash`. Limits: a folder lists at most 400 entries and a search returns at most 200 hits; a path
with `..` is refused; an upload is written to `<name>.mcpw-part` first and needs the free space up front; a file of the
same name is replaced only once the new one is complete (if that fails, the old one stays; your own `.part` or
`.old` files next to it are left alone). **Log out** ends the session on the watch too, and only a logged-in browser
can do it. Five wrong PINs
from one address lock it out for 30 s ([Security](#security)). Plain HTTP: use it on a network you trust.

**From Claude:** there is no MCP tool for the file server. Claude Desktop can still put files on the watch over
Bluetooth: drop a folder on its Hardware Buddy window and it lands in `ClaudeBuddyFolder/<name>` on the SD card
([folder push](#claude-desktop-over-bluetooth-hardware-buddy)), where **Files** and the web page show it.

<p align="center">
  <img src="docs/screenshots/buddy_window.png" width="460" alt="Claude Desktop's Hardware Buddy window with the drop area">
  <img src="docs/screenshots/buddy_push_watch.jpg" width="205" alt="The watch: Saved to ClaudeBuddyFolder">
</p>

### Walkie: live listening

**On the watch:** **Walkie** switches the microphone on. The screen shows `http://<watch-ip>/walkie`, the PIN and how
many are listening. Leaving it asks **STOP** (microphone off), **BACKGROUND** (keeps streaming with the screen dark)
or **CANCEL**.

**In a browser:** `http://<watch-ip>/walkie` → **Watch Walkie**: type the PIN, press **Listen**, set the volume. The
page shows the level, the delay (about 160 ms on a home network) and dropouts.

<p align="center"><img src="docs/screenshots/walkie_browser.png" width="320" alt="The Watch Walkie page while listening"></p>

**From Claude, silently:** `live_listen_start` (`minutes`, default 30, `0` = until `live_listen_stop`) switches the
same stream on without a sound, a vibration or the screen: only the face line `6:WALKIE` and the tower's rings show
it when you look. Through the bridge (Claude Desktop, Claude Code, Codex) the sound plays on the computer by itself: on the Mac
[`watch_listen`](#macwatch_listenswift--live-listening-player) (with `--gain` and `--record out.wav` when run by
hand), on Windows `windows\watch_listen.py` ([On Windows](#on-windows)). The watch stays awake while it streams.

<p align="center"><img src="docs/screenshots/walkie_claude_desktop.png" width="620" alt="Claude Desktop starting live listening on the watch"></p>

Audio: 16 kHz, 16-bit mono PCM in 20 ms frames over a WebSocket (`/ws/audio`); up to 4 listeners at once (a fifth
is refused). Same PIN
and lock-out as the file manager.

### The MCP menu

| Item | What it does |
|---|---|
| **Server** | the MCP server on / off. While it is on the watch does not deep-sleep. |
| **Connection** | **Direct HTTP (token)**, off by default: a client that sends the token itself (`Authorization: Bearer`) is accepted only while it is on; the computer helpers sign instead and need nothing here. Then the address, the token (26 characters in groups of four, typed as one word; an old 12-character token in two halves, with a hint to renew it) and, with Direct HTTP on, the `claude mcp add` command with a warning. Do not share a photo of this screen. |
| **Tools** | a switch for each tool; `live_listen_stop` follows **Live listening**. A switched-off tool disappears from `tools/list`; with **Screenshot** off, the `watch://screen` resource is gone too. |
| **Recent calls** | the last tool calls with their time and result. |
| **Check messages** | the queue: **Check on every wake-up**, **Check every** (1–60 min; **Set timer** needs 15 min or more, less with Developer mode), **Sleep between checks**, **Set timer** / **Cancel timer**, **Check messages now**, and the last result ("No waiting question", "No queue found", "Queue: wrong token", …). See [The queue](#the-queue-questions-while-the-watch-sleeps). |
| **New token** | asks once more, then makes a new 26-character token (shown big, in groups): the old one stops working at once. The Mac pairs again by itself at its next request (Allow on the watch), or run `watch_queue.py pair --claude-code`. |

### Settings

| Setting | What it does | Default | Battery |
|---|---|---|---|
| Wi-Fi | on / off, **Connect…** (saved networks, see [Features](#features)) | off until you join a network | needed for MCP and the queue; off between checks with **Sleep between checks** |
| Brightness | 10–100 % (the **50%** button left of the slider sets 50 % at once) | 60 % | not measured |
| Animations | Full / Reduced / Off ([watch face](#the-watch-face-station-log)) | Full | not measured (Reduced and Off draw less) |
| Bluetooth | on / off; **Sleep without Claude Desktop** 1 / 2 / 5 / 10 min / Never | off; 2 min | keeps the watch awake while Claude Desktop is linked |
| Sleep timer | screen-off time: 5, 10, 15, 30, 60, 120 s | 15 s | shorter = less |
| Time zone | 21 zones with daylight saving ([Time](#time)) | UTC+3 Istanbul | — |
| Wake up: BOOT button | wakes from deep sleep with BOOT | on | — |
| Wake up: Movement | **Raise Wrist**, or **Double Shake** (experimental: needs the IMU FIFO and the gyroscope) | on, Raise Wrist | a rejected raise keeps the chip awake (screen off) for up to 2.5 s |
| System Sounds, Charge | [Sounds](#sounds-and-vibration), [battery care](#features) | | |
| Developer mode | [below](#developer-mode) | off | |
| Sleep now | deep sleep at once | | |
| Restart | a full restart after a Yes / No question; settings are kept | | |

Measured battery life in each mode: [Battery life](#battery-life-measured).

### Developer mode

Settings that are useful for testing but drain the battery or change safe defaults:

- **Set timer** / **Sleep between checks** with a **Check every** of 1, 3, 5 or 10 minutes (otherwise 15 minutes at
  least; checks while the watch is awake can use any interval). Switching Developer mode off cancels such a timer.
- **Settings → Charge → Warn below**: a low-battery threshold other than 20 % (10–90 %).

## The queue: questions while the watch sleeps

Most of the time the watch is in deep sleep and cannot be reached. The queue on the computer (`common/watch_queue.py`)
keeps questions until the watch looks:

```
 the bridge (watch asleep), Claude Code / Codex permission hooks, watch_queue.py ask, notify
        │  POST /ask (local only)
        ▼
 ┌───────────────┐   the watch wakes (wrist, BOOT, timer) and finds the queue
 │ watch_queue.py│◄──────────── UDP broadcast "MCPWATCH-QUEUE?" ─────────── watch
 │  (Mac or PC)  │──── question ──► GET /pending (signed)  ──► on the screen
 │               │◄─── answer  ──── POST /answer (signed)  ◄── you
 └───────────────┘
        │  the answer
        ▼
 Claude (or the shell)
```

1. The bridge (`notify` / `ask_*` for a watch that cannot be reached), Claude Code's or Codex's permission hook
   (watch asleep or MCP off), or `watch_queue.py ask` / `notify` from a shell, puts a question in the queue. The queue server starts by itself if it is not running.
2. The watch looks at the queue when it wakes: a wrist raise or BOOT (with **Check on every wake-up**), a timed
   silent wake (**Sleep between checks**), or **Check messages now**. It finds the queue by a UDP broadcast; with the queue on more than one computer (a Mac and a PC, up to 4) it looks at every queue that answers. While the MCP
   server is on, the watch also sends each of those computers an ARP request once a minute, so a computer that has just
   restarted learns the watch's address within a minute and its first message goes straight to the watch, not to the queue.
3. The question shows on the watch; the answer goes back to the queue and from there to the hook or the shell.
4. A permission prompt answered in the terminal first is withdrawn: never shown, or closed on the watch within a
   few seconds.

**Which setting:**

| You want | Set |
|---|---|
| answers while you use the watch | **Check on every wake-up** |
| questions to reach you even if you do not look at the watch | **Check every** 15–60 min + **Set timer** (automatically enables **Sleep between checks**) (the watch wakes silently with the screen dark, checks, sleeps again; about 5.6 s awake each time) |
| the longest battery life | MCP **Server** off, the timer as long as you can bear |

Below 20 % on battery the timed wake-ups stop. During a check while you use the watch it plays Morse **CQ** (see
[Sounds](#sounds-and-vibration)) and **MCP → Check messages** shows the last result.

Limits: the computer must be awake and on the same network. `mac/install.sh` sets the queue up to start at login (a
LaunchAgent), `windows\install.cmd` too (the Startup folder; the network must be a **Private** one); without it,
the hooks start it when needed. The watch and the queue sign what they send each other
with the token, so another device on the network can neither read the token nor show its own questions
([Security](#security)).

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
│   ├── battery_log.c         battery log in NVS for the battery-life measurement (watch://battery-log)
│   ├── crash_report.c        the last crash, short and shareable: watch://crash and the start-up log
│   ├── psram_task.c          short-lived tasks with their stack in PSRAM
│   ├── radio_guard.c         one lock: radio start/stop vs making the MCP token
│   ├── mcpw_sign.c           the watch <-> queue signatures (HMAC-SHA256), also built for the host test
│   ├── ui*.c                 screens (desktop, ask, files, level, time, walkie, MCP, sounds, charge)
│   ├── glass_theme.c         the glass look: colours, font, icon circles, LVGL theme
│   ├── directives_face.c     the "STATION LOG" watch face
│   ├── tower_anim.c          state-driven Wardenclyffe animation
│   ├── file_server.c         HTTP server: web files, Walkie, MCP endpoints
│   ├── walkie.c, mic.c       microphone streaming (WebSocket)
│   ├── alert.c, audio_hw.c   vibration, chime, Morse, shutter sound
│   ├── wifi_mgr.c            Wi-Fi: fast reconnect, saved networks, auto-join, time sync
│   ├── storage.c             SD card and flash disk: mount, list, search, format
│   ├── storage_path.c        volume roots and the path check (shared with the host test)
│   ├── bmp_check.h           BMP header check of the Files preview (shared with the host test)
│   ├── clock.c, timekeeper.c RTC (PCF85063), alarms, reminders, countdown
│   ├── level_math.c          spirit level maths (shared with the host test)
│   ├── settings.c            persistent settings (NVS namespace "mcpwatch")
│   ├── screenshot.c          screen capture: BOOT-hold BMP on SD, MCP screenshot as JPEG
│   ├── *_icon.c, *565.c      generated images (icons, backgrounds; *_logo.c: the MCP, Claude and OpenAI logos)
│   ├── secrets.example.h     empty template (no secrets in the source: everything is set on the watch)
│   ├── idf_component.yml     component manager dependencies (LVGL, board package, …)
│   ├── fonts/                TeX Gyre Adventor Bold + licence
│   └── www/                  web pages (file manager, Walkie)
├── components/
│   ├── wrist_wake/           deep sleep + raise-to-wake library (own README, host tests)
│   └── XPowersLib/           AXP2101 driver (MIT)
├── common/                   the computer side, the same files on macOS and Windows (Python standard library)
│   ├── watch_queue.py        question queue server, CLI, the permission hook and pairing
│   ├── watch_mcp_bridge.py   stdio ↔ HTTP bridge (Claude Desktop, Claude Code, Codex); sleeping watch → queue
│   ├── codex_permission.py   Codex PermissionRequest hook → the watch (developed by Codex)
│   ├── mcpwatch_setup.py     the step-by-step set-up behind install.sh / install.cmd and uninstall
│   └── battery_log.py        battery-life measurement (CSV from the battery tool or the watch's own log)
├── mac/                      macOS only
│   ├── watch_event.sh        Claude Code hook: what Claude is doing → the watch
│   ├── watch_permission.sh   Claude Code hook: permission prompts on the watch (or via the queue)
│   ├── watch_listen.swift    live listening player
│   └── install.sh, uninstall.sh   the set-up in one command, and taking it out
├── windows/                  Windows only
│   ├── watch_listen.py       live listening player (winmm, standard library)
│   └── install.cmd, uninstall.cmd the set-up in one command, and taking it out
├── docs/                     diagrams, screenshots, the board photo, install page (GitHub Pages; install/make.sh fills it from a build)
├── .github/workflows/        CI (build.yml: firmware, host tests, checks) and releases (release.yml: Release + Pages)
├── test/                     host tests (timekeeper, level math, storage paths, BMP header, watch <-> queue signatures,
│                             bridge_test.py: the bridge's sleeping-watch calls, written by Codex;
│                             platform_test.py: the macOS / Windows code of the helpers, UTF-8)
├── archive/                  retired themes and features (see the READMEs inside)
├── PROGRESS.md               detailed progress log, decisions and fixed bugs
├── ROADMAP.md                the plan ahead, with the status of each item
├── LICENSE                   MIT
├── SECURITY.md               how to report a security problem
├── CMakeLists.txt            project (PROJECT_VER)
├── dependencies.lock         exact component versions
├── partitions.csv
├── sdkconfig                 the full build configuration (from sdkconfig.defaults by idf.py; kept in git)
└── sdkconfig.defaults        the project's own settings on top of ESP-IDF's defaults
```

---

## Install from the browser

No ESP-IDF needed: open **[the install page](https://suleymangunel.github.io/MCPWatch/install/)** in Chrome, Edge or Opera on a
computer, connect the watch with a USB-C data cable and press **Install** (ESP Web Tools over Web Serial). Choose
**erase** for a first install and **keep** when updating: the page writes only the bootloader (0x0), the partition
table (0x8000) and the app (0x10000), so the settings in NVS (0x9000: Wi-Fi, MCP token, Bluetooth bond, alarms) stay.
Each release is built by GitHub Actions from a version tag ([`release.yml`](.github/workflows/release.yml)): the three
files, and `mcpwatch.elf` of the same build for reading crash dumps, go to the
[Releases](https://github.com/suleymangunel/MCPWatch/releases) page and, with
[`docs/install/`](docs/install/), to the install page. The version is written in one place, `PROJECT_VER` in
`CMakeLists.txt`; the tag must match it. ESP Web Tools is kept in `docs/install/esp-web-tools/` (no script from
another site). To try the page locally: `idf.py build`, then `sh docs/install/make.sh` (writes the firmware files and
`manifest.json`, not kept in git), `python3 -m http.server 8000` in `docs/` and open `http://localhost:8000/install/`
(Web Serial needs HTTPS or localhost).

**Keep the watch and the computer helpers on the same release.** The helpers sign their requests (since 2026-12-11);
an older watch refuses them, and pairing then says "The watch's firmware is older than these helpers". Update the
watch from the install page with **keep**, then `git pull` the clone (or the other way round).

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

### One command on the Mac

On the watch: **Settings → Wi-Fi**, then **MCP → Server** on. Then, in your clone of this repository:

```bash
mac/install.sh            # or: mac/install.sh --dry-run   to see every step first, nothing written
```

It goes through the steps below one by one, says what it would change and asks each time:

1. **Pairing:** finds the watch, prints a code; press **Allow** on the watch when it shows the same code. The token
   goes to `~/.mcpwatch_token` (never printed).
2. **Claude Code:** the `watch` MCP server (user scope, through the local bridge).
3. **Claude Code hooks** in `~/.claude/settings.json`: your other hooks stay; an older MCPWatch entry is corrected.
4. **Claude Desktop:** the bridge in `claude_desktop_config.json`; your other servers stay.
5. **Codex** (when installed): the `watch` MCP server and the permission hook in `~/.codex/hooks.json`, run from
   this clone; your other hooks stay. Then trust it once with `/hooks` in a new Codex session. If
   `~/.codex/config.toml` sets no approval policy, it offers to add `approval_policy = "on-request"` (see
   [Codex asks almost nothing by default](#codex-asks-almost-nothing-by-default)); one you set yourself stays.
6. **The queue at login:** a LaunchAgent (`com.mcpwatch.queue`), so queued questions and battery notices work after
   a restart.
7. **The live listening player** (`swiftc`).
8. **A check:** a notification waits in the queue for the watch.

Every settings file is backed up first (`<file>.mcpwatch-backup-<time>`). Running it again is safe: what is right
is skipped. `mac/uninstall.sh` takes it all back out (the watch keeps its settings). Only Python's standard library,
macOS's own tools and Apple's Command Line Tools are used: nothing is installed.

### On Windows

> Added 2026-12-11, checked on GitHub's Windows runner (`test/platform_test.py`, the set-up's dry run) and tried on
> a Windows 10 (22H2) PC with the watch on 2026-12-12: set-up, pairing, the bridge in Claude Code and Claude Desktop (Microsoft
> Store install), hooks, permission questions (Allow and Deny), the Codex hook, live listening, notifications, the
> queue at login and after a restart, a Mac and the PC at the same time, and Hardware Buddy over Bluetooth with
> permission prompts and folder push. Please report what does not work.

Install Python once (Windows has none): `winget install Python.Python.3.12`, or python.org. Then, in your clone of
this repository, double-click `windows\install.cmd` or run it in a terminal:

```bat
windows\install.cmd
```
(`windows\install.cmd --dry-run` shows every step first and writes nothing.)

The same steps as on the Mac, with these differences:

| | macOS | Windows |
|---|---|---|
| Python | Apple's `/usr/bin/python3` (Command Line Tools) | the `python.exe` that ran the set-up |
| Claude Code hooks | `mac/watch_event.sh`, `mac/watch_permission.sh` | `python.exe -I common\watch_queue.py hook-event` / `permission`, written as exec form (no shell: the same with Git Bash or PowerShell) |
| Claude Desktop config | `~/Library/Application Support/Claude/` | `%APPDATA%\Claude\` (the Microsoft Store install: under `%LOCALAPPDATA%\Packages\Claude_*`) |
| The queue at login | LaunchAgent `com.mcpwatch.queue` | `MCPWatch queue.cmd` in the Startup folder (no administrator rights); Windows Firewall asks once: allow Python on **private** networks (UDP 8766, TCP 8765). The home Wi-Fi must be a **Private** network (Settings → Network & internet → Wi-Fi → the network → Network profile type): on a Public one the watch cannot reach the queue |
| Notifications (pairing code, battery) | Notification Center | a notification from the notification area (tried: the watch's notice; run the set-up on the desktop, not over SSH, or the queue has no screen to show it on) |
| Live listening | the Swift player `mac/watch_listen` plays on the Mac | `windows\watch_listen.py` plays on the PC (Python and Windows' own audio, winmm): no browser, no PIN to type |
| `battery_log.py` | `caffeinate -i` keeps the Mac awake | keeps the PC awake by itself |
| Codex permission hook | tried | tried (Codex 0.177.1: `codex --ask-for-approval on-request --sandbox read-only` asks for every write) |
| Token files | mode 600 | in your own profile folder (Windows keeps other users out of it) |

`windows\uninstall.cmd` takes it back out. Linux is not supported for now.

### Let Claude Code do it

Each step below can be handed to Claude Code as a prompt. Run Claude Code in your clone of this repository, paste
the prompt, and check what it proposes before you approve. Steps marked **on the watch** are done with your finger.

| Step | Prompt for Claude Code |
|---|---|
| Build and flash | *Build this MCPWatch firmware with ESP-IDF v6.1 (README, "Building and flashing") and flash it to the watch on `/dev/cu.usbmodem*`. Do not erase the flash (my settings stay), and do not install anything else on my Mac.* |
| — or install from the browser | **on the computer:** open the [install page](https://suleymangunel.github.io/MCPWatch/install/) in Chrome, Edge or Opera. |
| 1. Wi-Fi, 2. MCP server | **on the watch:** Settings → Wi-Fi, then MCP → Server on; MCP → Connection shows the IP and the token. |
| Token and address files | **Pairing** (nothing to type): *Run `common/watch_queue.py pair --claude-code` in this repository.* It finds the watch, prints a code; **on the watch** press **Allow** when it shows the same code. It writes `~/.mcpwatch_token` (600) and `~/.mcpwatch_ip` and adds the MCP server to Claude Code (step 3 is then done too). Without the command, the hooks and the bridge start the same pairing by themselves when the token is missing; the code then comes as a notification (macOS or Windows). |
| 3. Claude Code | *Add the MCPWatch bridge to Claude Code for all my projects (user scope) as `watch`: `/usr/bin/python3 -I <this clone>/common/watch_mcp_bridge.py` (README, step 3).* (Done already by the pairing command above with `--claude-code`.) |
| 4. Claude Code hooks | *Set up the MCPWatch Claude Code hooks as in the README section "Claude Code hooks": back up `~/.claude/settings.json`, merge the hooks with any I already have, use the full path of this clone, and give the `PermissionRequest` hook a timeout of 86400.* |
| 5. Claude Desktop | *Add the MCPWatch bridge to Claude Desktop: back up `~/Library/Application Support/Claude/claude_desktop_config.json`, add a server `watch` that runs `/usr/bin/python3 -I <this clone>/common/watch_mcp_bridge.py`, and tell me to restart Claude Desktop.* |
| Codex | `mac/install.sh` (step 5), or by hand: [Codex set-up](#connect-codex-permission-requests-to-mcpwatch-macos-and-windows). |
| Live listening on the Mac | *Build `mac/watch_listen.swift` with `swiftc -O` into `mac/watch_listen`.* |
| 6. The queue | *Start the MCPWatch queue in the background with `/usr/bin/python3 -I common/watch_queue.py serve` and show me `watch_queue.py status`.* (It brings questions and permission prompts to a sleeping watch and shows the watch's battery notices on the Mac. The hooks and `watch_queue.py ask` start it by themselves when it is not running; `mac/install.sh` adds a LaunchAgent so it also runs after a Mac restart.) |
| — on the watch | **on the watch:** MCP → Check messages: **Check on every wake-up**, or an interval and **Set timer** so questions reach a sleeping watch. |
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
On the watch: **MCP → Server** on. **MCP → Connection** shows the watch IP and the token (and, with **Direct HTTP**
on, the `claude mcp add` command for the set-up without the bridge). A new token can be generated with **MCP → New token**.

### 3. Claude Code
```bash
claude mcp add --scope user watch -- /usr/bin/python3 -I /path/to/mcpwatch/common/watch_mcp_bridge.py
```
(`watch_queue.py pair --claude-code` and `mac/install.sh` do this.) The tools then appear as
`mcp__watch__ask_choice`, `mcp__watch__ask_text`, and so on. Ask Claude something like *"ask me on the watch whether
to continue"*. Through the local bridge, as for Claude Desktop: it reads the token from `~/.mcpwatch_token` and finds
the watch itself (no token in Claude Code's settings), and while the watch sleeps or its MCP server is off,
`notify`, `ask_choice` and `ask_text` wait in the queue for up to 24 hours and the watch shows them at its next
check (`notify` returns at once with `status: queued`; a question waits for the answer).

Without the bridge (for example on a computer without this repository), Claude Code can talk to the watch
directly. First switch on **MCP → Connection → Direct HTTP (token)** on the watch (off by default). Then it reaches
only an awake watch (no queue, no permission prompts or status: those come with the bridge and the hooks), keeps
the token in plain text in `~/.claude.json` and sends it with every request (the bridge signs instead,
[Security](#security)):
```bash
claude mcp add --scope user --transport http watch http://<watch-ip>/mcp --header "Authorization: Bearer <token>"
```

### 4. Claude Code hooks: what Claude is doing, and permission prompts
Two small scripts connect Claude Code's [hooks](https://code.claude.com/docs/en/hooks) to the watch
(`watch_event.sh` hands over to `watch_queue.py event`, `watch_permission.sh` to `watch_queue.py permission`, Python
standard library):

- `mac/watch_event.sh` posts every prompt, tool call, "waiting for you" and "done" to the watch, in the background
  (only the fields the watch shows: the tool, the command or file name, the prompt; a file's contents never go).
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

Both read the watch address from `~/.mcpwatch_ip` (one line; the bridge keeps it up to date) and the token
from `~/.mcpwatch_token`, so no secret goes into `~/.claude/settings.json` (nor into `~/.claude.json` with the bridge
of step 3; only the direct HTTP alternative stores the token there):

**Pairing** writes both files: `/usr/bin/python3 common/watch_queue.py pair` finds the watch (the saved address, else
a scan of the local network asking each address without the token), prints a 6-digit code, and the watch asks
**Pair this computer?** with the computer's name, its address and the same code. **Allow** hands the token over; it is never
printed. With `--claude-code` the command also (re)adds the watch to Claude Code. You do not even have to run it:
when `~/.mcpwatch_token` is missing, or the watch refuses it after **MCP → New token**, the hooks and the bridge start
the same pairing in the background, show the code as a notification (macOS or Windows), and offer to update Claude
Code; the only step is **Allow** on the watch (the second button: **Deny** comes first and is highlighted, so an
unexpected question is not one tap from Allow). Deny or no answer: no new pairing question for 60 s on the watch, then
10 min, then 1 h when it happens again in a row; no automatic attempt for 10 minutes on the computer. By hand instead:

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
Bluetooth link the hooks serve Claude Desktop too. Claude Desktop for Windows sends no Bluetooth prompt for its file tools (Write, Edit;
seen 2026-12-12): the watch notices that the first time (that question shows on the computer only) and asks for those
tools through the hook over Wi-Fi from then on; Bash and the like still come over Bluetooth. It keeps this for each
computer it links with (up to 4, by its Bluetooth address; Claude Desktop for macOS sends every prompt), over deep
sleep, and shows one card when the same question comes both ways. With Claude Desktop on two computers and
Bluetooth linked to one, the watch learns the linked computer's IP address from its first question and asks the
other computer's questions over Wi-Fi (before that, the other computer's first question may show on its screen only).

New Claude Code sessions pick the hooks up. This is the terminal counterpart of Claude Desktop's Hardware Buddy:
whichever Claude you use, the watch shows what it is doing and lets you approve from the wrist.

**Turning it off.** The set-up only adds a `hooks` block to `~/.claude/settings.json`; nothing else is installed and
the scripts stay in your clone. To remove it for good, delete those entries (or use `/hooks` inside Claude Code).
Leaving the hooks installed never blocks Claude Code: the terminal prompt always comes up as well, and the first
answer wins. With the watch asleep or **MCP → Server** off, `watch_event.sh` exits quietly and `watch_permission.sh`
passes the question to the queue (it starts `watch_queue.py serve` itself if it is not running). To keep permission
questions off the watch for a while, switch **MCP → Server** and **MCP → Check messages** off: the questions then
wait in the queue, nobody fetches them, and the terminal prompt decides.

### Connect Codex permission requests to MCPWatch (macOS and Windows)

*Developed by Codex (OpenAI's coding agent): the permission adapter `common/codex_permission.py`, the Codex sender
logo on the watch cards, the bridge tests in `test/bridge_test.py` and this installation guide. Changed by Claude Code
on 2026-12-10 at the user's request: a request over 1 KB is shown as its first and last ~0.5 KB and still offers
**Allow** (it used to offer only terminal review or denial), and the watch's direct answer must be signed.* Codex calls this lifecycle event **`PermissionRequest`**. When a supported action requires approval, Codex invokes the adapter automatically. The adapter uses the Mac bridge to reach the watch directly and can fall back to the paired Mac queue when the watch cannot be reached.

Start with a paired watch and a working Mac queue. **`mac/install.sh` does the set-up below** (step 5: the MCP
server and the hook, run from your clone, so an update of the repository needs nothing more); then open a new Codex
session, run `/hooks` and trust the `PermissionRequest` hook (the `install.sh` step was added later by Claude Code). By hand instead:

On Windows `windows\install.cmd` writes the same hook with the `python.exe` that ran it. In `~/.codex/hooks.json`, add the following user-level hook (replace the path with your clone's `common/` folder). If the file already has hooks, append this matcher group to the existing `hooks.PermissionRequest` array and keep the other entries. For a new file, use the complete example.

~~~json
{
  "hooks": {
    "PermissionRequest": [
      {
        "hooks": [
          {
            "type": "command",
            "command": "exec /usr/bin/python3 -I \"/path/to/mcpwatch/common/codex_permission.py\"",
            "timeout": 86700,
            "statusMessage": "Waiting for MCPWatch"
          }
        ]
      }
    ]
  }
}
~~~

Open a new Codex CLI session. Run `/hooks`, inspect the `PermissionRequest` command and trust it. The user-level configuration applies across projects. The adapter imports `watch_mcp_bridge.py` from its own directory; `watch_queue.py` supplies the local queue client. Codex asks for trust again whenever the hook's command changes. An older set-up that copied the scripts to `~/.codex/mcpwatch-hook/` keeps working; `mac/install.sh` points the hook at the clone instead, and that folder can then be deleted.

To also expose the watch as an MCP server for explicit tool calls such as `ask_choice` and `notify`, register it once from the repository root:

~~~sh
codex mcp add watch -- /usr/bin/python3 -I "$PWD/common/watch_mcp_bridge.py"
codex mcp get watch
~~~

#### Codex asks almost nothing by default

Started with no options, Codex (macOS, 2026-12-13) asked for no approval at all: its default policy lets a command
run inside its sandbox and simply fail outside it (`sandbox_approval` false in the session log), so no question was
made and none reached the watch. Two things make Codex ask:

- **An approval policy.** The top of `~/.codex/config.toml` (before any `[table]`):

  ~~~toml
  approval_policy = "on-request"
  ~~~

  `mac/install.sh` / `windows\install.cmd` offer to add it (step 5), with a backup of the file. Codex then asks
  before a command leaves its sandbox (a write outside the project, network access). `"untrusted"` asks for almost
  every command. Per session: `codex -a on-request`. Tried with `on-request` on macOS on 2026-12-13: a delete and a
  write on the Desktop asked on the watch.
- **Start Codex in the project folder, not in your home folder.** Codex's sandbox is the folder it starts in: started
  in `~`, the whole home folder (Desktop included) is inside it and a write there is never asked.

**Verify automatic approval routing.** In a fresh session, request a harmless action that normally requires approval under your current policy. No special watch prompt is needed. The watch offers **Allow**, **Deny** and **Ask in terminal**; a request over 1 KB shows its first and last ~0.5 KB with `...` between (the same rule as every card; since 2026-12-10 **Allow** stays for those too). Codex waits for the hook first and resumes its normal approval flow when the hook returns without a decision. Once displayed, the watch allows 60 seconds to answer.

**A sleeping watch: 90 seconds, then the terminal.** When the watch cannot be reached the request goes to the queue
and waits there for **90 seconds** (`QUEUE_WAIT_S` in `common/codex_permission.py`; since 2026-12-12, before that up
to 24 hours). If the watch has not answered by then, the hook ends without a decision, the request leaves the queue
and Codex asks in its terminal. The reason: while the hook waits, Codex shows no prompt of its own, and its agent
treats the command as still running: it looks every 30 seconds (each look is a model request) and ended the command
after 2 to 3.3 minutes in our tries (codex-cli 0.174 on macOS, 0.177.1 on Windows), so a longer wait left the
request answered nowhere. An instruction in `~/.codex/AGENTS.md` to keep waiting did not hold. To answer Codex on a
sleeping watch, set **Sleep between checks** to **1 minute** (MCP > Check messages): the watch then picks the
request up within about 70 seconds. The outer hook timeout (86,700 s) stays as Codex's upper limit. Claude Code is
not affected: it waits for its hook without asking the model, so its requests still wait up to 24 hours.

<p align="center"><img src="docs/screenshots/permission_codex.jpg" width="205" alt="A Codex permission request on the watch"></p>

Every question card shows both logos, Claude and OpenAI; the sender's logo blinks while the question waits.

In testing, the Mac received both **Allow** and **Ask in terminal** from the watch for real queued Codex permission requests, and on 2026-12-10 a Codex command approved on the watch (through the queue, with the hook set by `mac/install.sh`) ran to completion. On 2026-12-10 the signed answer was tested: a direct question answered with **Deny** gave deny, and
an unsigned **Allow** from a fake "watch" on the Mac was ignored and the question came through the queue. On
2026-12-12 Codex 0.177.1 on Windows asked a file write and delete on the watch and got Allow back.

### 5. Claude Desktop (optional)
Claude Desktop's custom connectors require public HTTPS, so the watch is reached through a local stdio bridge
instead. Save the token in `~/.mcpwatch_token` (one line, `chmod 600`) and add this to
`~/Library/Application Support/Claude/claude_desktop_config.json`:

```json
{
  "mcpServers": {
    "watch": {
      "command": "/usr/bin/python3",
      "args": ["-I", "/path/to/mcpwatch/common/watch_mcp_bridge.py"]
    }
  }
}
```

Restart Claude Desktop. The bridge finds the watch on the local /24 network by itself, answers `initialize`
even while the watch sleeps, and plays live listening on the computer's speaker. On Windows the set-up writes the
file under `%APPDATA%\Claude\` or, for the Microsoft Store install, its package folder.

### 6. The queue (optional)
The queue uses the same token file as the bridge: `~/.mcpwatch_token` (one line, `chmod 600`).
```bash
/usr/bin/python3 -I common/watch_queue.py serve      # keep running on the Mac (mac/install.sh: at every login)
```
On the watch: **MCP → Check messages → Check on every wake-up**, and/or pick an interval and press **Set timer** (intervals below 15 min need **Settings → Developer mode**).

---

## MCP tools

| Tool | Arguments | Result |
|---|---|---|
| `ask_choice` | `message`, `buttons` (1–4 captions), `timeout_seconds` (5–600, default 120) | `{"status":"answered","button":"Yes","index":0}`, or `timeout`, `busy` (another question is on the screen), `cancelled` |
| `ask_text` | `message`, `placeholder`, `timeout_seconds` (5–600, default 300) | `{"status":"answered","text":"..."}`, or `timeout`, `busy`, `cancelled` |
| `live_listen_start` | `minutes` (default 30, at most 720, `0` = until stopped; a negative value is an error) | URL and PIN for the browser; the bridge plays it on the computer directly |
| `live_listen_stop` | — | microphone off |
| `screenshot` | — | JPEG picture of the screen (410×502) plus the time it was taken |
| `notify` | `message`, `seconds` (3–300, default 15), `quiet` | `{"status":"shown"}` at once; the watch shows the message until OK or the time is up (through the bridge while the watch sleeps: `{"status":"queued"}`, default 60 s) |
| `motion` | `window_ms` (100–3000, default 500) | accelerometer numbers in the screen's axes, silent — see [Reading the motion numbers](#reading-the-motion-numbers) |
| `battery` | — | `percent` (as on the face), `percent_now` (the estimate right now), `mV`, `usb`, `charging`, `charge_mode`, `warned_below` (the lowest low-battery threshold already shown, 0 = none) |

- A question waits at most 10 minutes for an answer (`timeout_seconds` up to 600).
- Live listening is **silent on purpose**: no prompt, no sound, no vibration, and the screen stays off, so it can be
  used outdoors (for example, near wildlife). It stops by itself after `minutes`.
- `screenshot` is silent too: no sound, no flash, nothing saved on the watch. It uses the same capture code as
  the BOOT-button screenshot (`main/screenshot.c`) and encodes it as JPEG (quality 80, about 40–70 KB, ~0.7–0.9 s;
  ~1.9 s while the screen is dark, as the CPU then runs at 80 MHz).
  The watch's HTTP server handles one request at a time, so while a direct `ask_choice` / `ask_text` call waits for
  an answer, `screenshot` waits too. A question from the queue normally does not block it (the watch fetches those
  itself; see [Known issues](#known-issues-and-roadmap) for one exception seen).

Example request (by hand, with **MCP → Connection → Direct HTTP** on; the bridge and the hooks sign instead):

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
| `watch://screen` | JPEG | the display now, taken silently (only while the **Screenshot** tool is switched on) |
| `watch://calls` | JSON | the last tool calls |
| `watch://claude-code` | JSON | what Claude Code in the terminal is doing (from its hooks) |
| `watch://battery-log` | JSON | the battery once per wake-up and every 15 min while awake, the last 96 readings (kept in NVS, also across deep sleep), each with what woke the watch (`wake`) and why the chip last reset (`reset`, e.g. `panic`): for measuring battery life ([`battery_log.py`](#commonbattery_logpy--battery-life-measurement)) and finding restarts |
| `watch://crash` | JSON | the last firmware crash, if any: task, panic reason, backtrace addresses, firmware version and time; no memory contents, safe to share ([If the watch crashes](#if-the-watch-crashes)) |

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
Claude's own tools, Bluetooth for Claude Desktop's permission prompts. Claude Desktop for Windows does not send its
Write and Edit prompts over Bluetooth; the watch learns that and asks them through the Code tab's hook over Wi-Fi
([details](#4-claude-code-hooks-what-claude-is-doing-and-permission-prompts)). Cowork sessions run no hooks, so on
Windows their file questions show on the computer only.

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

**Pairing again.** **Forget** in the Hardware Buddy window erases the bond on the watch, but the computer keeps its own
copy: also remove `Claude-MCPWatch-XXXX` in macOS **System Settings → Bluetooth** (ⓘ → Forget This Device) or in
Windows **Settings → Bluetooth & devices** (… → Remove device), otherwise the next connection fails at encryption and
no code is shown.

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
- **Free internal RAM today: ~82 KB** with Wi-Fi, the MCP server, Bluetooth (Claude Desktop linked) and the SD card
  running, ~115 KB with Bluetooth off (measured 2026-12-13 on the launch firmware; 89 / 122 KB on 2026-12-05, before
  the multi-queue, Buddy learning and replay-list work); the lowest point since start-up was 49 KB, and under load on
  2026-12-05 (folder push, MCP screenshot, live listening and permission prompts at once) around 55-60 KB. It was ~10 KB at the start of this work. What got it there:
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

## The computer helpers

All of them use only what ships with macOS: no `pip install`, no Homebrew packages. On Windows the same files run
with the Python you installed ([On Windows](#on-windows)). The shared files are in `common/`, the macOS-only ones
(`.sh` hooks, the Swift player, `install.sh`) in `mac/`, the Windows-only ones in `windows/`.

### `mac/install.sh`, `windows\install.cmd` — set-up in one command
```bash
mac/install.sh [--dry-run] [--yes]     # pairing, Claude Code, hooks, Claude Desktop, Codex, queue LaunchAgent, player, a check
mac/uninstall.sh [--dry-run] [--yes]   # takes it back out (asks before deleting the token and other files)
```
Both run `common/mcpwatch_setup.py` (Python standard library). See [One command on the Mac](#one-command-on-the-mac).

### `common/watch_queue.py` — question queue
```bash
watch_queue.py serve                       # run the queue (HTTP 8765, UDP discovery 8766, POST /notice);
                                           # ask, notify and the hooks start it when it is not running (through
                                           # launchd when mac/install.sh added the LaunchAgent com.mcpwatch.queue)
watch_queue.py notify "Build done" [--quiet] [--seconds N]   # a notification, returns at once
watch_queue.py ask "Deploy now?" Yes No    # ask from the shell; prints the answer as JSON
watch_queue.py status                      # list waiting questions
watch_queue.py permission                  # the PermissionRequest hook (watch_permission.sh runs it): the watch
                                           # directly, else the queue; withdrawn when answered in the terminal
watch_queue.py pair [watch-ip] [--claude-code]  # get the token from the watch: Allow on the watch, nothing typed
watch_queue.py autopair                    # the same in the background, code as a notification (the hooks
                                           # and the bridge start it when the token is missing or refused)
watch_queue.py hook                        # older queue-only PermissionRequest hook (kept for compatibility)
```
Files: token `~/.mcpwatch_token`, watch address `~/.mcpwatch_ip`, questions `~/.mcpwatch_queue.json`, log
`~/.mcpwatch_queue.log`, pairing back-off `~/.mcpwatch_pair.json`. The questions and the log hold commands, paths
and what was typed on the watch: both are readable only by you (600 on macOS; on Windows the files are in your
profile folder, which other users cannot read).
The watch **signs** its requests to the queue instead of sending the token (`Authorization: MCPW-HMAC <time> <HMAC-SHA256>`,
valid for 2 minutes and only once; a watch clock that is off is corrected by the queue's time). A plain `Bearer`
token (firmware before 1.2.1) is not accepted.
While it runs, the watch can also post **`POST /notice`** (signed, `{"title","text"}`) to it, which becomes a
desktop notification on macOS or Windows (used by the low-battery warning), and asks **`GET /state?id=`** while a queued question is on the
screen (`withdrawn` = answered in the terminal: the watch closes it).

### `common/watch_mcp_bridge.py` — the bridge for Claude Desktop, Claude Code and Codex
stdio ↔ HTTP bridge. Remembers the last watch IP (`~/.mcpwatch_ip`); when the watch is not there it scans the local
/24 network, asking each address without the token first (not again within 30 s after a scan found nothing). Caches
the tool list (`~/.mcpwatch_tools.json`) so Claude connects even while the watch sleeps. When the watch cannot be
reached, `notify`, `ask_choice` and `ask_text` go to the queue (`watch_queue.py`) and wait up to 24 hours: `notify`
returns `status: queued` at once (shown for 60 s unless `seconds` says otherwise, as a timed wake-up comes when you
are not looking), a question waits for the answer and is withdrawn if the bridge ends. A call the watch may already
have received (the answer was lost) is never queued again. The other tools need the watch awake.

### `mac/watch_event.sh`, `mac/watch_permission.sh` — Claude Code hooks
See [Claude Code hooks](#4-claude-code-hooks-what-claude-is-doing-and-permission-prompts). `watch_event.sh` hands
over to `watch_queue.py event` (in the background, signed); `watch_permission.sh` hands over to `watch_queue.py permission` (Python standard library: the watch
directly, else the queue, withdrawn when answered in the terminal). The watch address from `$MCPWATCH_HOST` or
`~/.mcpwatch_ip`, the token from `~/.mcpwatch_token`. On Windows the hooks call `watch_queue.py hook-event` (the
same as `watch_event.sh`: the event goes to `event` in a detached process) and `watch_queue.py permission` directly.

### `common/battery_log.py` — battery-life measurement
```bash
battery_log.py watch [--every 300]   # while the watch stays awake (MCP on): the battery every 5 min into a CSV
battery_log.py dump                  # the watch's own log (watch://battery-log), also across deep sleep
battery_log.py rate FILE.csv         # % per hour on battery (100-20 %) and the estimated full run time
```
Python standard library; the token and address as the other helpers. Keep the Mac awake while it runs
(`caffeinate -i`, built in).

### `mac/watch_listen.swift` — live listening player
```bash
swiftc -O mac/watch_listen.swift -o mac/watch_listen
MCPWATCH_PIN=<pin> mac/watch_listen <watch-ip> [--gain 3] [--record out.wav]
```
Plays the watch microphone (WebSocket `/ws/audio`) through AVAudioEngine with a soft limiter, and can record a WAV.
The PIN comes from `MCPWATCH_PIN`, so it does not show in `ps` (a second argument still works).

---

## Power and wake behaviour

| Wake reason | What happens |
|---|---|
| Wrist raise | IMU wake-on-motion, the gesture is checked with the screen off; rejected wakes go straight back to sleep |
| BOOT button | Wakes immediately. A short press while awake goes to sleep; holding for 2 s takes a screenshot |
| Timer (alarm / reminder) | Shows the alarm; with **Sleep between checks** on no queue check (the timer covers it), so a wake you did not cause stays quiet; with the timer off, **Check on every wake-up** checks here too |
| Timer (timed check) | Silent: the screen stays dark, the queue is checked, and the watch sleeps again if there is nothing |

Fast reconnect keeps the BSSID, channel and last IP in RTC memory, so Wi-Fi is up about 4 s after a wake.
The Level screen keeps the watch awake while it moves and falls back to the normal sleep timer after one
minute of stillness.

With **MCP → Server** on, the watch never deep-sleeps (only the screen goes dark), so Claude can reach it at any
time; switch the server off for the longest battery life. With **Bluetooth** on it stays awake while Claude Desktop is
linked, and deep-sleeps after **Settings → Bluetooth → Sleep without Claude Desktop** (default 2 min) without a link.
While the screen is dark and the watch stays awake, the CPU slows to 80 MHz and light-sleeps between events.
**Sleep between checks** stops its timed wake-ups when the battery is below 20 % and the watch is not on USB. For a
watch that lives on a charger, **Settings → Charge → Limit** keeps the battery at about 80 % (see Features).

### Battery life (measured)

Short runs on one watch (v1.2.1, December 2026), on battery, the percentage as the watch shows it. The battery was
never run flat, so the times are straight-line estimates from the drop per hour, not measured run times. The drop is
in points of a full battery per hour: over 100 % means a full battery lasts less than an hour (the runs were
shorter than an hour and scaled up).

| Mode | Drop per hour (of a full battery) | A full battery lasts about |
|---|---:|---:|
| Deep sleep, nothing on (S1) | 3.6 % | 28 h |
| Deep sleep + **Set timer**, a check every 15 min, MCP and Bluetooth off (S2) | 2.7–4.0 % | 25–37 h |
| Bluetooth on, Claude Desktop linked, Wi-Fi off (S4) | 48–67 % | 1.5–2 h |
| MCP **Server** on, Bluetooth off (S3) | 90–115 % | 50–65 min |
| MCP on + Bluetooth on, Desktop linked (S5) | 93–113 % | 55–65 min |
| The same + live listening (S6) | ~130 % | 45 min |

- **Timed checks cost almost nothing:** a check every 15 minutes uses about as much as plain deep sleep (each check
  is ~5.6 s awake). To wear the watch all day and still get Claude's questions, switch the MCP server off and use
  **Set timer**.
- **MCP or Bluetooth on keeps the watch awake** (see above): the battery lasts under an hour with MCP on, up to two hours with only Bluetooth. Use these modes on
  USB, or for short sessions.
- Under load the voltage sags and the percentage falls fastest at first, so the high-drain rows run slightly
  pessimistic. Full runs and the raw readings: [`PROGRESS.md`](PROGRESS.md) (S1–S6); measure your own with
  [`common/battery_log.py`](#commonbattery_logpy--battery-life-measurement).

---

## Security

- The watch is meant for a **home network that is not exposed to the internet**.
- **Pairing** (`POST /pair`, no token) hands the token to a computer only after **Allow** on the watch, which shows the
  computer's name, its address and a code to compare with the one the computer shows; **Deny** is the first, highlighted button; refused for
  browsers, one at a time; after Deny or no answer the watch stays quiet for 60 s, then 10 min, then 1 h, so a device
  on the network cannot keep asking. The name is whatever the asking device says: compare the code and the address.
  While the question is open the watch's web server waits for it (one request at a time), so MCP calls wait too.
- Every MCP call needs the **token** generated on the watch; a wrong token gets `401`. The computer helpers (the bridge
  for Claude Code, Claude Desktop and Codex, both hooks, `battery_log.py`) never send it: they **sign** each request
  like the watch signs its requests to the queue (`Authorization: MCPW-HMAC <time> <HMAC-SHA256(token, "<time>\n
  POST\n<path>\n<body>")>`, a random `?r=` in the path), and the watch takes each signature once, within 2 minutes
  of its clock. When the clocks differ, the watch tells its time in a 401 signed for that request and the computer signs
  again with it. `Authorization: Bearer <token>` is accepted only while **MCP → Connection → Direct HTTP (token)**
  is on (off by default), for the direct HTTP set-up ([Claude Code without the bridge](#3-claude-code)); that
  set-up sends the token itself. With it off, a Bearer request gets `401 Direct HTTP is off on the watch`. The token is 26
  characters (130 random bits; lower case, no `0`/`o`/`1`/`l`). A watch set up before 2026-12-05 keeps its old
  12-character (48-bit) token until **MCP → New token** is pressed; **MCP → Connection** says so.
- The web file server and live listening need a 6-digit **PIN** shown on the watch (new each time the server
  starts). Five wrong PINs from one address lock that address for 30 s - on the login page, the `Basic watch:PIN`
  header of the file API, `/api/auth` and the microphone WebSocket alike; other addresses are not locked out. An
  address that is locked or failed recently keeps its place in the table, so many addresses taking turns gain
  nothing, and 20 wrong PINs from all addresses within a minute lock everybody for 30 s. The other side of this: a
  device on the network can keep the web pages (files, Walkie) locked for a while with wrong PINs; the apps on the
  watch itself are not affected.
- The watch never sends its token to the queue: it signs each request (HMAC-SHA256 over a time stamp, the path and
  the body; each signature accepted once). The queue signs its answer in turn, bound to that request, and the watch
  ignores an answer without it ("Queue: answer not signed") - the "your clock is off" reply too. A device that answers the queue's discovery broadcast
  gets no token, cannot put questions on the watch, and would have to find a 130-bit key to use what it saw.
- The watch's answer to a direct permission question is signed too: the computer sends a new random number with each
  question, the watch signs its reply with it and the token (HMAC-SHA256 over the number, the reason and the body),
  and the computer acts only on a reply whose signature holds; an unsigned one is ignored and the question goes to the
  signed queue. Since 2026-12-11 the request is signed instead of carrying the token, so a device in the watch's
  place - a changed DHCP address, or one that captures the traffic (ARP spoofing) - never sees the token and cannot
  sign an "Allow" (until 2026-12-11 the request carried it as `Bearer`). The Mac also writes the
  decision for Claude Code itself (only allow or deny) instead of passing on the watch's text.
  Codex's permission questions go to the watch as an MCP `ask_choice`; the hook asks for a signed answer the same
  way (`X-MCPWatch-Nonce` on `/mcp`) and sends the question to the queue when the answer is not signed.
- The helpers never send the token itself, only signatures. Before they talk to an address they still check that it
  answers like the watch (`POST /mcp` without a signature → `401 token required`): during the bridge's network scan,
  and for the address saved in `~/.mcpwatch_ip`, in case DHCP has given it to another device. The token itself goes
  over the network only at pairing, and with **Direct HTTP** on, from a client that sends it as `Bearer`.
- The queue's `/ask` accepts only local, non-browser requests (no `Origin` header, `Content-Type: application/json`),
  so a web page open on the computer cannot put questions on the watch.
- **Limits (plain HTTP on the home network):** the token crosses the network unencrypted **once**, when the computer is
  paired (the watch's answer to `POST /pair`, after Allow on the watch), and on every request when Claude Code is set
  up without the bridge (the direct HTTP set-up, only with **Direct HTTP** switched on on the watch). The traffic itself is not encrypted: a device that captures it
  (for example by ARP spoofing) can read the questions, answers and screenshots going by, but cannot make MCP or hook
  requests of its own or answer for the watch. **The PIN is different:** the file manager and live listening send it
  (the login form, the `Basic watch:PIN` header of the walkie page and the session cookie) in plain HTTP too, so such a
  device can use them while **MCP → File server** or **Walkie** is on: read and delete files on the SD card, or
  **listen to the microphone**. Switch them off when you are done. A device that has the token (captured at pairing, or from the direct HTTP
  set-up) can use the watch's tools, including the silent microphone, **and answer the permission questions on your
  Mac** for Claude Code and Codex (sign an "Allow" to a direct question; read and answer the queue's questions).
  Keep the watch on a network you trust, pair where nobody is listening, and make a **New token** on the watch if
  you suspect it leaked (then pair the computer again).
- No credentials are in the repository: Wi-Fi, token and PIN live on the watch; `secrets.h` is git-ignored.
- **On the watch itself nothing is encrypted:** flash encryption, NVS encryption and Secure Boot are off. Anyone who
  can plug the watch into a computer can read the Wi-Fi passwords, the MCP token and the Bluetooth bond keys from
  the flash (`esptool.py read_flash`), or flash other firmware. Keep the watch with you as you would a phone with no
  lock screen. After losing it: change the Wi-Fi passwords it knew, remove it from Claude Code
  (`claude mcp remove watch`) and the queue (`~/.mcpwatch_token`), and forget it in Claude Desktop and in the
  computer's Bluetooth settings.
- How to report a security problem: [`SECURITY.md`](SECURITY.md).
- The bridge runs locally and never opens a port.
- `/mcp` refuses requests that carry an `Origin` header (a page in a browser trying to reach the watch).
- Bluetooth: the Hardware Buddy link carries transcript snippets and tool hints, so it requires **LE Secure
  Connections bonding** with a passkey shown on the watch; the watch sends nothing over an unencrypted link.

---

## HTTP endpoints

| Endpoint | Purpose | Auth |
|---|---|---|
| `POST /mcp` | MCP JSON-RPC | signed request (`MCPW-HMAC`, the computer helpers), or Bearer token while **Direct HTTP** is on; with `X-MCPWatch-Nonce` the answer carries `X-MCPWatch-Sig` (Codex's permission hook asks for it) |
| `POST /hook/permission` | Claude Code permission prompt on the watch | signed request (or Bearer with **Direct HTTP** on) + `X-MCPWatch-Nonce`; the reply carries `X-MCPWatch-Sig` |
| `POST /hook/event` | Claude Code hook events (status on the watch, no answer) | signed request (or Bearer with **Direct HTTP** on) |
| `POST /pair` | pairing: the token to a computer after **Allow** on the watch | the watch's screen |
| `GET /` and `/api/*` | web file manager (list, upload, download, rename, delete, search, format) | PIN (cookie, or HTTP Basic `watch:PIN`; with the lock-out) |
| `GET /walkie`, `GET /ws/audio` | Walkie page and microphone WebSocket | PIN (with the lock-out) |
| `GET /api/auth` | PIN check for the Walkie page | PIN (with the lock-out) |
| `GET /font.otf` | the UI font for the web pages | — |

On the computer, the queue (`watch_queue.py serve`, port 8765): `POST /ask` (local, non-browser only), and from the
watch, signed: `GET /pending`, `GET /state?id=`, `POST /answer`, `POST /notice`.

---

## Tests

Every push and pull request runs [`.github/workflows/build.yml`](.github/workflows/build.yml) on GitHub: a clean
firmware build with ESP-IDF v6.1 (the `espressif/idf:v6.1` image; the binaries are kept for 30 days as an artifact)
and the host tests below, plus a syntax check of the computer helpers and `shellcheck` on the shell scripts, and on
a Windows runner `test/platform_test.py`, `bridge_test.py` and `windows\install.cmd --dry-run`. A push or pull request that changes only
documentation (Markdown, screenshots, diagrams) is skipped; the workflow can still be started by
hand from the Actions tab. To run the tests locally:

```bash
# wrist_wake gesture detection: synthetic cases + 19 labelled real recordings
components/wrist_wake/test/host/run_tests.sh

# -Werror on all of them here (CI uses it for the storage, BMP and signature tests; CI builds with GCC, which warns
# about a few things clang does not)

# timekeeper (alarms, reminders, countdown) on the host
(cd test && cc -Wall -Wextra -Werror -DTK_HOST_TEST -I../main time_test.c ../main/timekeeper.c -o /tmp/tt && /tmp/tt)

# spirit level maths
(cd test && cc -O2 -Wall -Wextra -Werror -I../main level_test.c ../main/level_math.c -lm -o /tmp/lt && /tmp/lt)

# storage paths: every path from the web file manager and the Files app goes through storage_full_path
# (no way out of the volume with "..", nothing longer than the buffer)
(cd test && cc -Wall -Wextra -Werror -I../main storage_path_test.c ../main/storage_path.c -o /tmp/spt && /tmp/spt)

# BMP header check of the Files preview: every row inside the file, huge sizes refused
(cd test && cc -Wall -Wextra -Werror -I../main bmp_check_test.c -o /tmp/bct && /tmp/bct)

# the watch <-> queue signatures: the watch's own C code (main/mcpw_sign.c) and common/watch_queue.py
# sign the same vectors the same way, and refuse a changed body, status, signature or key; also the watch's
# signed answer to a permission question (nonce, reason, body), and the computer's signed requests to the watch
(cd test && cc -Wall -Wextra -Werror -DMCPW_HOST_TEST -I../main sign_test.c ../main/mcpw_sign.c -o /tmp/st && python3 sign_test.py /tmp/st)
(cd test && python3 bridge_test.py)  # the bridge with a sleeping watch (written by Codex)
(cd test && python3 platform_test.py)  # the macOS / Windows branches: alive(), detached start, hook entries, dry runs
```

---

## Troubleshooting

| Symptom | Cause / fix |
|---|---|
| Claude says the watch is not reachable | The watch is asleep, Wi-Fi is off, or **MCP → Server** is off. Wake it, or use the queue. |
| Claude Code cannot connect after a while | With the bridge (step 3) it finds a new IP by itself. With the direct HTTP alternative the watch IP changed (DHCP): update the URL with `claude mcp add`, or reserve the IP on your router. |
| The queue never delivers | The computer is asleep, or `watch_queue.py serve` is not running. On Windows: the Wi-Fi must be a **Private** network and Python allowed in Windows Firewall. Check with `watch_queue.py status` (with the LaunchAgent: `launchctl print gui/$(id -u)/com.mcpwatch.queue`). On the watch: **Check on every wake-up**, or a timer set with **Set timer**. |
| `401` from the watch | Wrong token (for example after **MCP → New token**): the hooks and the bridge start pairing by themselves - press **Allow** on the watch - or run `watch_queue.py pair --claude-code`. |
| The watch shows "Queue: wrong token" | `~/.mcpwatch_token` on the computer is not the watch's token (after **MCP → New token**): pair again (`watch_queue.py pair`, Allow on the watch). The queue checks the watch's signature with it. |
| MCP calls or `screenshot` hang while a permission question is on the watch | The watch's web server answers one request at a time and a direct permission question holds it until it is answered. Answer it (or **Ask in terminal**); questions from the queue do not block. |
| Flashing fails, port busy or missing | Close serial monitors; press BOOT to wake the watch. |
| Codex: no prompt on the watch, Codex runs the command or fails without asking | No approval policy: add `approval_policy = "on-request"` to `~/.codex/config.toml` (step 5 of the installer offers it) and start Codex in the project folder, not in `~`. See [Codex asks almost nothing by default](#codex-asks-almost-nothing-by-default). |
| Claude Code: no prompt on the watch, the command just runs | The session is in **auto** mode (`"defaultMode": "auto"` in `~/.claude/settings.json`, or chosen with Shift+Tab): it asks for almost nothing, so no question is made. Switch back with **Shift+Tab**. |
| Hardware Buddy: no prompt on the watch | The session's permission mode is automatic: choose **Ask permissions**. Read-only commands (`ls`, `dir`) never ask. On Windows the first Write / Edit question shows on the computer only, later ones on the watch. |
| Hardware Buddy: no pairing code after Forget | Also forget the watch in the computer's Bluetooth settings (macOS **System Settings → Bluetooth**, Windows **Settings → Bluetooth & devices**). |
| Hardware Buddy does not find the watch | Quit and reopen Claude Desktop (its scanner can hang: `renderer hung` in `~/Library/Logs/Claude/main.log`). |
| Hardware Buddy does not reconnect after the Mac slept | Quit (⌘Q) and reopen Claude Desktop. Its Bluetooth scanner does not restart after sleep (no new `[buddy-ble]` lines in `~/Library/Logs/Claude/main.log`); the watch keeps advertising and reconnects without a code. |
| Wi-Fi fails with Bluetooth on | Internal RAM: keep the reduced Wi-Fi buffers in `sdkconfig.defaults`; the serial log names the disconnect reason. |
| Hardware Buddy folder push fails at once | No SD card, or not enough room on it: the reason is shown in the Hardware Buddy window. Folders over 1.8 MB are refused by Claude Desktop itself; sub-folders and files starting with `.` are not sent ([Folder push](#claude-desktop-over-bluetooth-hardware-buddy)). |
| Files: "Not enough memory right now" | The watch could not start the delete / format job (its stack comes from PSRAM, so this is rare). Nothing was changed: try again a moment later. |
| A sound is missing, the watch only vibrates | No internal DMA memory for the speaker at that moment (for example during an SD format); the next sound plays normally. |
| The watch restarted by itself | Read `last_reset` in `watch://status` (`panic`, `task_watchdog`, `brownout`, …); `watch://battery-log` shows earlier restarts (`reset`). After a crash, read the crash dump (below). |

### If the watch crashes

Strange but true: this watch is advanced enough to crash. It is less a "smart watch" than a computer you wear on your
wrist, and like any computer it can crash. Don't worry: under normal conditions it is at least as robust as a Casio
F-91W, and if it ever does crash, it will not show you a meaningless blue screen like Windows.

When the firmware crashes (panic, watchdog, `abort()`), ESP-IDF writes a crash dump to the `coredump` partition before
it restarts the watch: the crashed task, its backtrace and the stacks of all tasks. The dump stays there until the next
crash overwrites it, also across deep sleep and updates that keep the settings.

**For a bug report, the short summary is enough** (task, panic reason, backtrace addresses, firmware version, time; no
memory contents, so it is safe to post). Two ways to get it, no ESP-IDF needed:

- ask Claude to read `watch://crash` (MCP on), or
- connect the watch over USB and wake it, open the [install page](https://suleymangunel.github.io/MCPWatch/install/),
  press **Install MCPWatch** (it only connects), pick the port, then choose **Logs & Console** (not Install) and press
  **Reset Device**: while a crash is kept, every start prints three `crash:` lines. An idle watch prints nothing, and a
  watch that falls asleep drops the USB connection: switch **MCP → Server** on first to keep it awake.

The addresses are turned into functions and lines with the `.elf` of the same firmware:
`xtensa-esp32s3-elf-addr2line -pfiaC -e mcpwatch.elf <addresses>` (ESP-IDF's toolchain; we do this for you if you post
the summary in an issue).

**The full dump** needs the watch on USB and ESP-IDF:

~~~sh
idf.py -p /dev/cu.usbmodem* coredump-info      # in this repository, after building the same version
~~~

Reading a dump needs ESP-IDF (its gdb) and the `.elf` of exactly the firmware that crashed. `idf.py coredump-info`
uses `build/mcpwatch.elf` of the repository: right for your own build. For a firmware from the install page or a
Release, download `mcpwatch.elf` from the same [Release](https://github.com/suleymangunel/MCPWatch/releases) and run,
in the ESP-IDF environment:

~~~sh
esp-coredump --port /dev/cu.usbmodem* info_corefile mcpwatch.elf
~~~

The tools do not check that the dump and the `.elf` belong together: with the `.elf` of another version the
function names and lines are wrong. `Core dump version "0xffff" is not supported` means the partition is empty: no
crash since it was erased or added.

> **Do not post a full crash dump in a public issue.** It contains memory of the watch's tasks, and may hold parts of
> the MCP token, the Wi-Fi password or a message. For a bug report, the crashed task and the backtrace lines from
> `coredump-info` (`#0 ... #9 ...`: function names, files and lines) are enough.

---

## Known issues and roadmap

- Tearing during the slide to the Level screen; scrolling does not follow the finger yet and wavers on long
  question cards ([ROADMAP](ROADMAP.md) 21).
- The computer stops delivering queued questions while it sleeps.
- Claude Desktop for Windows sends no Bluetooth prompt for Write / Edit: the first such question after the watch
  restarts shows on the computer only, and Cowork sessions on Windows (no hooks) never reach the watch for them.
- With Claude Desktop on two computers and Bluetooth linked to one, the other computer's first question may show on
  its screen only, until the watch has learned the linked computer's address.
- The double-shake wake gesture is experimental (needs the IMU FIFO and the gyroscope).
- Battery life has been measured only for the settings in [Battery life (measured)](#battery-life-measured); a full
  0 % discharge was not run. During a Bluetooth folder push with Wi-Fi on and the screen awake the battery fell about
  45–50 % per hour.
- While Bluetooth or MCP keep the watch awake with the screen dark, BOOT and a wrist raise do not light the screen
  (touch does); they only wake it from deep sleep.
- During a Hardware Buddy folder push, Claude Desktop's permission prompts can reach the watch late (see the folder
  push notes); live listening at the same time can stop the push ("chunk ack timeout").
- Progressive JPEGs are not previewed in Files.
- Once (2026-12-05) an MCP `screenshot` waited ~20 s while a question from the queue was being answered; it did not
  happen again in ~180 more tries, and the cause is not known yet. A screenshot now waits at most 2 s for the display
  and then returns an error (try again), and MCP requests over 3 s are logged on the serial port; on the computer the
  bridge logs its requests over 3 s, and the permission hook logs how long it held the watch
  (`~/.mcpwatch_queue.log`), so a wait can be told apart: queued behind another request, or waiting inside.
- The helpers (`common/`, with `mac/` and `windows/`) run on macOS and, since 2026-12-11, on Windows
  ([On Windows](#on-windows); tried on a Windows 10 (22H2) PC 2026-12-12). Linux is not supported for now. The watch and its web pages work with any computer.
- The display buffer stays at 50 lines: 20 lines would free ~48 KB of internal RAM but made animations visibly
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
| [ESP Web Tools](https://github.com/esphome/esp-web-tools) (`docs/install/esp-web-tools`, the browser installer) | Apache-2.0 |
| [XPowersLib](https://github.com/lewisxhe/XPowersLib) (`components/XPowersLib`, licence in `components/XPowersLib/LICENSE`) | MIT |
| TeX Gyre Adventor (`main/fonts`) | GUST Font License |
| Montserrat, JetBrains Mono (`archive/unused_fonts`, not in the firmware) | SIL Open Font License 1.1 |
| MCP logo (`main/mcp_logo.c`), from [Wikimedia Commons](https://commons.wikimedia.org/) | Public domain; trademark of its owner (Model Context Protocol) |
| Claude logo (`main/claude_logo.c`), from [Wikimedia Commons](https://commons.wikimedia.org/) | CC0; trademark of Anthropic |
| OpenAI logo (`main/openai_logo.c`, added by Codex), from [Simple Icons](https://simpleicons.org/) 13.0.0 | CC0; trademark of OpenAI |
| Clawd, Claude Code's pixel character (Buddy icon, drawn as rectangles in `main/ui.c`) | Character of Anthropic |
| Photo of the board (`docs/hardware/waveshare-esp32-s3-touch-amoled-2.06.jpg`, resized), from [Waveshare's product page](https://www.waveshare.com/esp32-s3-touch-amoled-2.06.htm) | © Waveshare; shown to identify the hardware |

The logos and the character identify the services the watch talks to; this project is not affiliated with or endorsed
by Anthropic, OpenAI, the Model Context Protocol project or Waveshare.

The Wardenclyffe tower drawing on the watch-face and desktop background
(`archive/theme_wardenclyffe_generators/TeslaTower.jpeg`, since 2026-12-11) was
generated with Google Gemini from the project author's prompt and edited by the author.
`archive/theme_wardenclyffe_generators/tesla_bg.py` turns it into the RGB565 images in `main/` (grey lines on black).
The earlier blueprint drawing and its caption (`wtower2.png`, `tower_bg.py`) are the project author's own work,
released with the rest of the project under the MIT License.

---

## License

MCPWatch is released under the [MIT License](LICENSE). Third-party components keep their own licences (see the
table above).
