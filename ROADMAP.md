# MCPWatch roadmap

Goal: a watch that does everything Anthropic's maker example
[claude-desktop-buddy](https://github.com/anthropics/claude-desktop-buddy) does, plus what it cannot.

> claude-desktop-buddy is a **reference / example** project in Anthropic's GitHub organisation. Its Bluetooth API
> works only while Claude Desktop is in developer mode and is not an officially supported product feature, so it may
> change. MCPWatch is built on MCP, an open standard; MCP stays the main path, Bluetooth is the extra one.

Project rule for every item: **nothing gets installed on the computer** (apart from Apple's Command Line Tools on a
Mac, or Python on Windows). Built-in tools only (Python standard library, Swift, launchd; on Windows the Startup
folder, PowerShell, winmm).

Status: ✅ done · 🟡 partly there · ⬜ not started

**Suggested order (updated 2026-12-12):** 1 (live with the public repository, 2026-12-14) → 16 → 9 → 2 → 11
(3, 5, 13, 18 and 19 are done: next the demo video people see first, then the battery numbers they ask for, then the
watch's own Wi-Fi set-up, then voice.)

---

## 1. Remove the barriers (so people actually try it)

- 🟡 **1. One-click install** — *page ready 2026-11-28 (`docs/install/`, tested locally); release workflow
  2026-12-05; goes live with GitHub Pages once the repository is public*
  A version tag builds the firmware in GitHub Actions (`release.yml`), puts the three `.bin` files on a GitHub
  Release and publishes the browser flashing page (ESP Web Tools, kept in the repository) to GitHub Pages: no
  ESP-IDF needed. The version is written only in `PROJECT_VER`; CI checks it. The step that would bring the most
  people in.

- 🟡 **2. Set-up on the watch** — *pairing done 2026-12-05*
  Done: **pairing** instead of a QR code - the Mac asks the watch for the token, the watch shows the Mac's name, its
  address and a code, one **Allow** hands the token over (`watch_queue.py pair`, or by itself from the hooks and the
  Claude Desktop bridge). Still to do: a Wi-Fi access point with a captive portal on first start, to enter the network
  from a phone, with a form for hidden networks (name + security type + password).

- ✅ **3. One-command Mac set-up** — *done 2026-12-05*
  `mac/install.sh`: pairing (Allow on the watch), the Claude Code MCP server, the hooks, the Claude Desktop bridge, a
  LaunchAgent for the queue and the listening player; asks before every change, backs every file up, keeps the
  user's other settings, safe to run again (`--dry-run` shows it all first). `mac/uninstall.sh` takes it out. No
  packages (no Homebrew, no pip).

- 🟡 **4. Windows (next to macOS)** — *written 2026-12-11; checked on GitHub's Windows runner; tried on a Windows 10 (22H2) PC 2026-12-12*
  The watch and its web pages already work with any computer; the helpers now run on Windows too (same
  files, Python standard library). 2026-12-12: `common/` (shared Python), `mac/` (.sh hooks, Swift player,
  install.sh) and `windows/` (install.cmd, watch_listen.py); the set-up recognises entries from the old `mac/`
  paths and replaces them. Linux is not planned
  for now. See README "On Windows".
  1. ✅ `alive()` asks the Win32 API on Windows (`os.kill(pid, 0)` would END the process); the permission hook's
     "is Claude Code still there" check too.
  2. ✅ Hooks: on Windows exec form, `python.exe -I common\watch_queue.py hook-event` / `permission` (no shell, so Git
     Bash or PowerShell does not matter); `hook-event` hands the event to a detached process like `watch_event.sh`.
     macOS keeps the `.sh` scripts.
  3. ✅ The queue at login: `MCPWatch queue.cmd` in the Startup folder (pythonw, no window, no administrator
     rights); the set-up says that Windows Firewall asks once (allow Python on private networks).
  4. ✅ Set-up: `windows\install.cmd` / `uninstall.cmd` find Python (`py -3`, else `python`) and run
     `mcpwatch_setup.py`, which branches per platform (Claude Desktop config in `%APPDATA%\Claude` or the Store
     package folder; Claude Code, Codex as on the Mac).
  5. ✅ Notifications and the "Update Claude Code?" question: PowerShell (Windows Forms), texts passed as environment
     variables.
  6. ✅ Live listening: `windows/watch_listen.py` (2026-12-12), the Windows twin of the Swift player: WebSocket by
     hand and winmm `waveOut` through ctypes, standard library only; the bridge starts and stops it as on the Mac.
  7. ✅ `battery_log.py` keeps the PC awake (`SetThreadExecutionState`); token files rely on the profile folder.
  ✅ CI: "Helpers on Windows" (windows-latest) runs `test/platform_test.py` (alive, detached start, hook entries,
  dry runs write nothing), `bridge_test.py` and `install.cmd --dry-run`.
  ✅ On a Windows 10 (22H2) PC (2026-12-12): set-up, pairing, the bridge in Claude Code and in Claude Desktop (Microsoft
  Store install: the config under `%LOCALAPPDATA%\Packages\Claude_*`), the status hook, permission questions (Allow
  and Deny), live listening on the PC's speaker, Hardware Buddy over Bluetooth with folder push.
  Found there: a PC that has not talked to the watch for a while may need a few tries before the watch answers
  (Wi-Fi power save on the watch misses some ARP queries); pairing now tries the known address 5 times. The lasting
  fix on the watch is done too: an ARP request to each queue computer once a minute while MCP is on (below).
  The home Wi-Fi was a **Public** network in Windows: the firewall then keeps the watch from reaching the queue.
  ✅ After a restart the queue started from the Startup folder; the firewall prompt (pythonw, Private) let the watch
  in; a queued question and a permission question reached the woken watch through the PC's queue.
  Found there: the watch used only the queue that answered its UDP search first and kept it (with the Mac's queue
  running too, the PC's messages waited). Firmware (2026-12-12, `queue_client.c`): every check asks again and looks
  at every queue that answers (up to 4); notices go to all of them. Tried: questions asked on the Mac and the PC while the watch slept both came at its next wake-up and both answers went back.
  ✅ Codex 0.177.1 on the PC (the official release package): its watch MCP server and the permission hook; writing
  and deleting a file on the desktop were asked on the watch and Allow went back to Codex.
  Codex with a sleeping watch (2026-12-12): Codex's agent ends a command whose permission hook waits (after 2 to 3.3
  minutes, looking every 30 s), so the hook now waits 90 s in the queue and then leaves the request to Codex's
  terminal prompt. Later: (a) a bridge to `codex app-server` that answers Codex's own approval request
  (`item/commandExecution/requestApproval`) from the watch - Codex holds the model while its own approval is pending;
  first a 2-4 h try whether a second client can answer for a terminal session (the Windows TUI already talks to a
  managed app-server daemon); (b) propose to openai/codex that the same hold covers the PermissionRequest hook
  (`core/src/tools/approvals.rs`, around `run_permission_request_hooks`). `features.code_mode=false` did not help
  (tried 2026-12-12: the session still ran commands in exec cells).
  ✅ Claude Desktop for Windows, file tools (2026-12-12): its Bluetooth heartbeats carry no prompt for Write / Edit,
  so the watch learns such tools (for each computer, by its Bluetooth address) and asks for them through the hook
  over Wi-Fi, with one card when the same question comes both ways. With Desktop on two computers, the linked one's
  IP address is learned, so the other one's hooks are not left to Bluetooth. To report to Anthropic through Claude
  Desktop's feedback (claude-desktop-buddy is not maintained; text in the collab repository, 37). Cowork sessions on
  Windows run no hooks: their file questions stay on the computer.
  ✅ Signed requests over ~330 bytes (2026-12-12): the SHA hardware's DMA read the PSRAM body wrong; hashed in
  64-byte pieces now.
  ✅ First message after a restart (2026-12-12): the watch sends an ARP request to each queue computer once a
  minute while MCP is on, so a restarted PC learns its address within a minute.
  ✅ Notifications on Windows (2026-12-12): a signed `POST /notice` (as the watch sends a low battery) showed as a
  Windows notification from the queue started by the Startup folder. A queue started over SSH runs in session 0 and
  shows nothing: the set-up is meant to run on the desktop.

## 2. Match Buddy where it is ahead

- ✅ **5. Speak Buddy's Bluetooth protocol** — *done 2026-11-28*
  Claude Desktop (Cowork, Claude Code Desktop) permission prompts are answered on the watch (Allow / Deny), with
  passkey pairing, the status panel in the Hardware Buddy window, and the session state on the watch. MCP over Wi-Fi
  and Bluetooth run at the same time. **Folder push** (done 2026-11-28): a folder dropped on the Hardware Buddy window
  lands on the SD card in `ClaudeBuddyFolder/<name>` (Claude Desktop's limits: 1.8 MB, files only; ~2.3–3.7 KB/s, 1.37 MB in 6–10 min).
  Left out on purpose: the GIF desk pets.

- ✅ **6. A screen that shows what Claude is doing** — *done 2026-11-28*
  Claude Desktop through Bluetooth (face line `5:BT`, the tower, the Buddy page) and Claude Code in the terminal
  through its hooks (`mac/watch_event.sh` → `/hook/event`: face line `8:MCP SRV` WORKING / WAITING, the tower, the
  Buddy → Claude Code page).

- ✅ **7. Permission prompts in the default set-up** — *done 2026-11-28*
  A set-up step in the README: `mac/watch_permission.sh` as the `PermissionRequest` hook (Allow / Deny / Ask in
  terminal). The terminal asks at the same time and the first answer wins; a sleeping watch gets the question through
  the queue (2026-11-29), and a question answered in the terminal is withdrawn from the watch. No token in
  `~/.claude/settings.json`, nor (since 2026-12-06, through the bridge) in `~/.claude.json`: the token stays in
  `~/.mcpwatch_token` and only signs the requests.

## 3. Make the wrist advantage real

- 🟡 **8. Away from home** — *saved networks done 2026-11-29*
  The watch remembers up to 10 Wi-Fi networks and switches by itself to the strongest saved one (auto-join, forget,
  security type shown). Still to do: document a way in from outside (Tailscale, Cloudflare Tunnel, a phone hotspot).
  The hidden-network form goes with the captive portal (item 2).

- 🟡 **9. Measure and improve battery life** — *power management done 2026-11-29*
  Done: 80-240 MHz and automatic light sleep while the screen is dark (Bluetooth / MCP keep the watch out of deep
  sleep), Animations Full / Reduced / Off, no face refresh while dark, one shared PMIC reading, a steady battery
  number and phone-like warnings. Tried and dropped: Wi-Fi modem sleep with the MCP server on (48 of 60 requests
  lost with Bluetooth on). Measured 2026-12-05..10 (S1-S6, README "Battery life"): deep sleep ~28 h, timed
  checks every 15 min ~25-37 h, Bluetooth + Claude Desktop ~2 h, MCP on ~1 h. Still to do: a full discharge to
  confirm the estimates. Bluetooth with Desktop linked (Wi-Fi off) drew about half of MCP over Wi-Fi: MCP over
  Bluetooth might double the time awake, still hours, not days.

- ⬜ **10. Quick replies**
  Ready answers for common kinds of questions: typing on a wrist is slow.

## 4. What nobody else can copy

- ⬜ **11. Answer by voice**
  The microphone and the tool plumbing exist. The recording goes to the Mac and becomes the `ask_text` answer. Not
  Whisper (it would need an install): macOS's built-in speech recognition (`SFSpeechRecognizer` from Swift, on device,
  Turkish included), next to the existing `watch_listen.swift`. Windows later: its built-in speech recognition
  (`Windows.Media.SpeechRecognition`, needs a language pack) would have to be reached from Python without an install.

- 🟡 **12. Sensors as tools** — *motion and battery done 2026-11-28*
  `motion`: the accelerometer as numbers in the screen's axes (gravity, tilt, face angle, motion spread), explained
  with measured examples in the README. `battery` plus a **low-battery warning** on the watch and as a Mac
  notification (20 % and 10 %; with Developer mode any threshold 10–90 % and every 10 % step below it; a notice
  missed without Wi-Fi is sent when Wi-Fi is back). Maybe later: ambient sound level, steps (the QMI8658 has a
  pedometer, not used yet).

- ✅ **13. A notification tool** — *done 2026-11-28*
  `notify(message, seconds, quiet)` shows a card with OK and returns at once; through the queue too
  (`watch_queue.py notify "Build done"`), so it reaches a sleeping watch when it next looks.

- ✅ **14. Full MCP specification** — *done 2026-11-28*
  MCP 2025-06-18 over Streamable HTTP (JSON responses) with version negotiation; **resources** (`watch://status`,
  `watch://screen`, `watch://calls`, `watch://claude-code`, `watch://battery-log`, `watch://crash`); **prompts**
  (`away`, `notify_when_done`, slash commands in Claude Code); tool titles and annotations; `structuredContent`; `Origin` requests refused. Left out on
  purpose: elicitation (server-to-client; the watch is where the user answers) and resource subscriptions.

## 5. Reliability and visibility

- ⬜ **15. Less hardware lock-in**
  Board drivers behind a thin layer. A port to a second watch (e.g. LilyGO T-Watch S3) turns a one-board hobby into a
  platform.

- ⬜ **16. 30-second demo video**
  "Claude asks → the watch vibrates → you answer → Claude continues." At the top of the README and on LinkedIn.

- ⬜ **17. Get listed**
  awesome-mcp-servers and the Espressif component registry (components.espressif.com).

- ✅ **18. CI** — *done 2026-11-28*
  `.github/workflows/build.yml`: a clean firmware build in `espressif/idf:v6.1` (binaries kept as an artifact),
  the host tests (wrist wake, timekeeper, level maths, storage paths, BMP header, watch <-> queue signatures, the Mac
  bridge with a sleeping watch in `test/bridge_test.py`, written by Codex), a syntax check and
  `shellcheck` for the Mac helpers on every push, and since 2026-12-11 a Windows runner (`platform_test.py`,
  `bridge_test.py`, `install.cmd --dry-run`); the status badge is in the README. A release workflow
  (`release.yml`) builds a version tag into a GitHub Release and the install page. Still to come with the public
  repository: building `mac/watch_listen.swift` on a macOS runner.

- ✅ **19. Internal RAM headroom** — *done 2026-11-29*
  Wi-Fi, Bluetooth, the SD card, sound and the display all need internal (DMA) RAM. Done: sound only while it plays
  (`main/audio_hw.c`), task stacks from measurements, no endless wait when a job cannot start: idle free internal RAM
  ~10 → ~38 KB, and the crash under load (folder push + MCP + a permission prompt) is gone. 2026-11-29: allocations
  above 512 bytes to PSRAM (`CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL` 4096 → 512): ~43 KB; our static buffers (and, by the
  same option, Espressif's Wi-Fi / lwIP static data) to PSRAM: ~79 KB free (DMA ~71 KB). 2026-11-29..12-02: power
  management costs ~14 KB; Bluetooth trimmed to a peripheral (+~45 KB) and the task stacks in PSRAM (+~26 KB):
  **~82 KB free** with Wi-Fi, MCP, Bluetooth (Claude Desktop linked) and the SD card running, ~115 KB with Bluetooth
  off (re-measured 2026-12-13 on the launch firmware; 89 / 122 KB on 2026-12-05), ~55-60 KB at the busiest moment
  (2026-12-05; 49 KB the lowest seen since start-up on 2026-12-13). Tried and dropped: a
  20-line display buffer (visibly slower, tearing); running the BLE controller from flash (+~20 KB) not needed.

- ⬜ **20. Airplane mode**
  The battery measurements (S1–S6) are published, so this can start: add an Airplane mode
  action button directly below Wi-Fi in Settings. On every press, turn off Wi-Fi, Bluetooth, the MCP server,
  the MCP queue timer (Sleep between checks), and other features that keep the watch awake or wake it periodically.
  Then display a message listing what was turned off or was already off. Pressing again safely repeats the
  same action and leaves those features off. The button has no persistent on/off state.

- ⬜ **21. Smooth scrolling**
  Long cards scroll unevenly and lag the finger: the screen is drawn in 50-line bands, not in step with the panel's
  refresh (no tearing signal), so the top half can show the new position and the bottom the old. Since 2026-12-10 a
  long card is drawn as 6-line labels (one long label made it crawl) and question text is kept to 1 KB. The real fix
  is a whole-screen buffer in PSRAM sent in step with the panel; a 20-line buffer was slower (item 19).

- ✅ **22. Wrong signatures on long answers (seen once, 2026-12-10)** — *very likely fixed 2026-12-12*
  Two long MCP answers came with a signature that did not match; not reproduced after a restart (PROGRESS.md,
  2026-12-10, "Open"). A one-hour test (348 signed long answers) found none. 2026-12-12: every signed request over
  ~330 bytes was refused, reproducibly - the SHA hardware's DMA read a PSRAM buffer wrong. The watch now hashes in
  64-byte pieces through a stack buffer (`mcpw_sign.c`), the fix that was kept ready here; the same code signs the
  watch's long answers.

---

**Target sentence (when 5 and 11 are done):**
*"MCPWatch: everything Buddy does, plus what it cannot."* — 5 is done.
