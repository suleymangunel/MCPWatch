# Security policy

## Reporting a problem

Please do **not** open a public issue for a security problem. Use GitHub's private reporting instead:
**Security → Report a vulnerability** on this repository. Describe what an attacker needs (same Wi-Fi, USB access,
Bluetooth range, …), what they can do, and the firmware version (`watch://status` → `firmware`, or **Info** on the
watch). You will get an answer as soon as possible; this is a one-person hobby project, so please allow some days.

## Supported versions

Only the latest release (and `main`) gets fixes. Update with the [install page](https://suleymangunel.github.io/MCPWatch/install/)
("keep" keeps your settings) or by building from source.

## What MCPWatch protects, and what it does not

The full list is in the README, section [Security](README.md#security). In short:

- **Designed for a home network that is not reachable from the internet.** MCP, the hooks and the web pages use
  plain HTTP. The computer signs its requests instead of sending the token, so the token crosses the network only
  once, when a computer is paired (and on every request in the optional Direct HTTP set-up). A device on the same
  network that captures that can use the watch's tools, including the silent microphone; one that captures other
  traffic can read the questions, answers and screenshots going by. The file manager's and live listening's **PIN**
  and session cookie also go in plain HTTP: a device that captures them can read and delete files and listen to the
  microphone while the File server or Walkie is on, so switch them off when done.
- **Protected:** every MCP and hook call needs the token (130 bits); the file manager and live listening need a
  6-digit PIN with a lock-out per address and a global limit; the computer, the watch and the queue sign their requests and
  answers instead of sending the token, which crosses the network only at pairing (and with Direct HTTP); Bluetooth needs a
  passkey pairing and an encrypted link; browsers are refused on `/mcp` and on the queue.
- **Not protected (known):** traffic on the home network is not encrypted (plain HTTP), and the watch's flash is not
  encrypted (USB access reveals Wi-Fi passwords, the token and Bluetooth keys). A watch set up before 2026-12-05
  keeps its old 48-bit token until **New token** is pressed.

Reports that go beyond these known limits are especially welcome.
