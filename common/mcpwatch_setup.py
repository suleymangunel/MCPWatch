#!/usr/bin/env python3
"""MCPWatch set-up for macOS and Windows, one step after the other (macOS: mac/install.sh, mac/uninstall.sh;
Windows: windows\\install.cmd, windows\\uninstall.cmd).

Nothing is installed: Python's standard library and what ships with the system - macOS: launchctl, osascript and
Apple's Command Line Tools (python3, swiftc); Windows: PowerShell (Python itself is installed once by the user,
python.org or winget). Windows support 2026-12-11 (ROADMAP 4), tried on a Windows 10 (22H2) PC 2026-12-12. Every step shows
what it would change and asks;
every settings file is backed up first (<file>.mcpwatch-backup-<time>) and only MCPWatch's own entries
are touched. Running it again is safe: what is already right is skipped.

    mac/install.sh   [--yes] [--dry-run]     pair, Claude Code, hooks, Claude Desktop, Codex, queue at login, player
    mac/uninstall.sh [--yes] [--dry-run]     takes all of it back out (the watch keeps its settings)
    (Windows: windows\\install.cmd and windows\\uninstall.cmd, the same options)

--dry-run shows every step and writes nothing; --yes answers every question with yes.
"""
import json
import os
import plistlib
import re
import shlex
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))           # .../mcpwatch/common: shared by macOS and Windows
MAC_DIR = os.path.join(os.path.dirname(HERE), "mac")        # .sh hooks, the Swift player
sys.path.insert(0, HERE)
import watch_queue as wq  # noqa: E402  (pairing, token, finding the watch)

HOME = os.path.expanduser("~")
WIN = wq.IS_WIN
PY = wq.PY  # macOS /usr/bin/python3; Windows the python.exe running this set-up
SETTINGS = os.path.join(os.environ.get("CLAUDE_CONFIG_DIR") or os.path.join(HOME, ".claude"), "settings.json")


def desktop_config():
    """Claude Desktop's config: macOS ~/Library/Application Support/Claude; Windows %APPDATA%\\Claude (the
    Microsoft Store install keeps it under %LOCALAPPDATA%\\Packages\\Claude_*\\LocalCache\\Roaming\\Claude)."""
    if not WIN:
        return os.path.join(HOME, "Library", "Application Support", "Claude", "claude_desktop_config.json")
    plain = os.path.join(os.environ.get("APPDATA", HOME), "Claude", "claude_desktop_config.json")
    if os.path.isdir(os.path.dirname(plain)):
        return plain
    pk = os.path.join(os.environ.get("LOCALAPPDATA", HOME), "Packages")
    try:
        for n in sorted(os.listdir(pk)):
            if n.startswith("Claude_"):
                p = os.path.join(pk, n, "LocalCache", "Roaming", "Claude", "claude_desktop_config.json")
                if os.path.isdir(os.path.dirname(p)):
                    return p
    except OSError:
        pass
    return plain


DESKTOP = desktop_config()
STARTUP = os.path.join(os.environ.get("APPDATA", HOME), "Microsoft", "Windows", "Start Menu", "Programs", "Startup",
                       "MCPWatch queue.cmd")  # Windows: the queue at login (no administrator rights needed)
AGENT_ID = "com.mcpwatch.queue"
AGENT = os.path.join(HOME, "Library", "LaunchAgents", AGENT_ID + ".plist")
EVENT_HOOK = os.path.join(MAC_DIR, "watch_event.sh")
PERMISSION_HOOK = os.path.join(MAC_DIR, "watch_permission.sh")
BRIDGE = os.path.join(HERE, "watch_mcp_bridge.py")
QUEUE = os.path.join(HERE, "watch_queue.py")
PLAYER_SRC = os.path.join(MAC_DIR, "watch_listen.swift")
PLAYER = os.path.join(MAC_DIR, "watch_listen")
CODEX_DIR = os.path.join(HOME, ".codex")
CODEX_HOOKS = os.path.join(CODEX_DIR, "hooks.json")
CODEX_CONFIG = os.path.join(CODEX_DIR, "config.toml")
# Codex with no options asked for almost nothing (2026-12-13, Codex on macOS: its default approval policy had
# sandbox_approval false), so no question reached the watch; with this line it asks before leaving its sandbox
CODEX_APPROVAL = 'approval_policy = "on-request"'
CODEX_APPROVAL_NOTE = "# MCPWatch: Codex asks before leaving its sandbox, and the question shows on the watch"
CODEX_PERMISSION = os.path.join(HERE, "codex_permission.py")  # developed by Codex
CODEX_OLD_COPY = os.path.join(CODEX_DIR, "mcpwatch-hook")      # where the first manual set-up copied the scripts
HOOK_EVENTS = ["PreToolUse", "UserPromptSubmit", "Notification", "Stop", "SessionStart", "SessionEnd"]

YES = "--yes" in sys.argv
DRY = "--dry-run" in sys.argv


def say(text=""):
    print(text, flush=True)


def ask(question, default=True):
    if DRY:
        say("  [dry run] %s -> would answer %s" % (question, "yes" if default else "no"))
        return default
    if YES:
        return True
    hint = "[Y/n]" if default else "[y/N]"
    try:
        a = input("  %s %s " % (question, hint)).strip().lower()
    except EOFError:
        return default
    return default if not a else a.startswith("y") or a.startswith("e")  # yes / evet


def backup(path):
    if os.path.exists(path) and not DRY:
        b = "%s.mcpwatch-backup-%s" % (path, time.strftime("%Y%m%d-%H%M%S"))
        shutil.copy2(path, b)
        say("  backup: %s" % b)


def load_json(path):
    try:
        with open(path, encoding="utf-8-sig") as f:  # -sig: a config saved by Notepad may start with a BOM
            return json.load(f)
    except FileNotFoundError:
        return {}


def write_json(path, data):
    if DRY:
        say("  [dry run] would write %s" % path)
        return
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(data, f, indent=2, ensure_ascii=False)
        f.write("\n")
    os.replace(tmp, path)


def codex_ours(cmd):
    """MCPWatch's Codex permission hook (this clone, another clone, or the old copy in ~/.codex/mcpwatch-hook)."""
    return isinstance(cmd, str) and "codex_permission.py" in cmd


def codex_wanted_hook():
    # the script in this clone, not a copy: an update of the repository needs nothing more. 86700 s: far above the
    # hook's own limit (codex_permission.QUEUE_WAIT_S, 90 s in the queue), so Codex never cuts it short. Windows: a
    # plain quoted command line (no exec; tried with Codex 0.177.1 on 2026-12-12)
    cmd = subprocess.list2cmdline([PY, "-I", CODEX_PERMISSION]) if WIN else \
        "exec %s -I %s" % (PY, shlex.quote(CODEX_PERMISSION))
    return {"type": "command", "command": cmd,
            "timeout": 86700, "statusMessage": "Waiting for MCPWatch"}


def ours(h):
    """A hook entry of MCPWatch (this clone or an older one): macOS the .sh scripts; Windows python.exe with
    watch_queue.py hook-event / permission as its arguments (common/ since 2026-12-12, mac/ before)."""
    if not isinstance(h, dict):
        return False
    cmd, args = h.get("command"), h.get("args")
    if isinstance(cmd, str) and (cmd.endswith("/mac/watch_event.sh") or cmd.endswith("/mac/watch_permission.sh")):
        return True
    return isinstance(args, list) and any(isinstance(a, str) and a.replace("\\", "/").endswith(("/common/watch_queue.py", "/mac/watch_queue.py"))
                                          for a in args) and ("hook-event" in args or "permission" in args)


# ---------------------------------------------------------------- steps of install

def step_pair():
    say("\n1. Pairing with the watch (the token: Allow on the watch, nothing typed)")
    host = wq.find_watch_host()
    if host and wq.token_works(host):
        say("  already paired: the watch at %s accepts ~/.mcpwatch_token" % host)
        return host
    if not host:
        say("  The watch was not found: wake it, switch Wi-Fi and MCP > Server on, and run this again\n"
            "  (or: %s %s pair <watch-ip>). The other steps go on." % (PY, QUEUE))
        return None
    if not ask("Pair this computer with the watch at %s now?" % host):
        return host
    if DRY:
        return host
    import secrets
    code = "%06d" % secrets.randbelow(1000000)
    say("  On the watch: \"Pair this computer?\" - press Allow if it shows the code  %s" % code)
    try:
        status, body = wq.pair_request(host, code)
    except OSError as e:
        say("  pairing failed: %s" % e)
        return host
    if status != 200 or not body.get("token"):
        say("  not paired: %s" % (body.get("error") or "HTTP %d" % status))
        return host
    wq.save_pairing(body["token"], body.get("ip") or host)
    say("  paired: ~/.mcpwatch_token (600, not shown) and ~/.mcpwatch_ip written")
    return body.get("ip") or host


def step_claude_code(host):
    say("\n2. Claude Code: the watch MCP server (user scope, through the local bridge)")
    if not shutil.which("claude"):
        say("  Claude Code (the `claude` command) not found: skipped")
        return
    if not host or not wq.token():
        say("  needs the pairing first: skipped")
        return
    listing = subprocess.run([shutil.which("claude"), "mcp", "list"], capture_output=True, text=True, encoding="utf-8", errors="replace").stdout
    line = next((l for l in listing.splitlines() if l.startswith("watch:")), "")
    if BRIDGE in line and "Connected" in line:
        say("  already there and connected: %s" % line.split(" - ")[0])
        return
    if "http://" in line:
        say("  now: %s - straight to the watch, with the token in ~/.claude.json" % line.split(" - ")[0])
    say("  would run: claude mcp remove watch -s user; claude mcp add --scope user watch -- %s -I %s"
        % (PY, BRIDGE))
    say("  (the bridge reads ~/.mcpwatch_token: no token in Claude Code's settings; notify / ask_choice / ask_text"
        " reach a sleeping watch through the queue)")
    if ask("Add / update it?") and not DRY:
        ok, msg = wq.claude_code_add(host, wq.token())
        say("  %s" % ("done" if ok else "failed: %s" % msg))


def hook_cmd(sh, sub):
    """macOS: the .sh script (shell form). Windows: exec form, python.exe itself with its arguments - no shell, so
    it runs the same whether Claude Code would use Git Bash or PowerShell."""
    return {"type": "command", "command": PY, "args": ["-I", QUEUE, sub]} if WIN else {"type": "command", "command": sh}


def wanted_hooks():
    want = {"PermissionRequest": {"matcher": "*", "hooks": [dict(hook_cmd(PERMISSION_HOOK, "permission"),
                                                                 timeout=86400)]}}
    for ev in HOOK_EVENTS:
        g = {"hooks": [hook_cmd(EVENT_HOOK, "hook-event")]}
        if ev == "PreToolUse":
            g = {"matcher": "*", **g}
        want[ev] = g
    return want


def step_hooks():
    say("\n3. Claude Code hooks (what Claude is doing on the watch; permission prompts on the watch)")
    s = load_json(SETTINGS)
    hooks = s.get("hooks") or {}
    changes = []
    for ev, group in wanted_hooks().items():
        w = group["hooks"][0]
        groups = hooks.get(ev, [])
        found = [(g, h) for g in groups for h in g.get("hooks", []) if ours(h)]
        if any(h.get("command") == w["command"] and h.get("args") == w.get("args") and
               (ev != "PermissionRequest" or h.get("timeout") == 86400) for _, h in found):
            continue
        changes.append(ev)
    if not changes:
        say("  all seven already set: %s" % ", ".join(wanted_hooks()))
        return
    say("  to add or correct: %s (your other hooks stay as they are)" % ", ".join(changes))
    if not ask("Change ~/.claude/settings.json?"):
        return
    backup(SETTINGS)
    for ev in changes:
        groups = hooks.setdefault(ev, [])
        for g in groups:  # an older MCPWatch entry (other clone, no timeout): take it out
            g["hooks"] = [h for h in g.get("hooks", []) if not ours(h)]
        hooks[ev] = [g for g in groups if g.get("hooks")] + [wanted_hooks()[ev]]
    s["hooks"] = hooks
    write_json(SETTINGS, s)
    if not DRY:
        say("  done: new Claude Code sessions use them")


def step_desktop():
    say("\n4. Claude Desktop: the watch through the local bridge")
    if not os.path.isdir(os.path.dirname(DESKTOP)):
        say("  Claude Desktop not found: skipped")
        return
    d = load_json(DESKTOP)
    want = {"command": PY, "args": ["-I", BRIDGE]}
    have = (d.get("mcpServers") or {}).get("watch")
    if have == want:
        say("  already set")
        return
    say("  now:   %s" % (json.dumps(have) if have else "(no watch server)"))
    say("  would: %s  (your other servers stay)" % json.dumps(want))
    if not ask("Change claude_desktop_config.json?"):
        return
    backup(DESKTOP)
    d.setdefault("mcpServers", {})["watch"] = want
    write_json(DESKTOP, d)
    if not DRY:
        say("  done: quit Claude Desktop (%s) and open it again" % ("File > Exit, or the tray icon" if WIN else "Cmd-Q"))


def step_codex():
    say("\n5. Codex: the watch MCP server and permission requests on the watch (the adapter was developed by Codex)")
    codex = shutil.which("codex")
    if not codex and not os.path.isdir(CODEX_DIR):
        say("  Codex not found: skipped")
        return
    # a) the MCP server (ask_choice, notify, ... from Codex), through the same bridge
    if not codex:
        say("  the `codex` command is not on PATH: MCP server skipped (the hook below still works)")
    else:
        got = subprocess.run([codex, "mcp", "get", "watch"], capture_output=True, text=True, encoding="utf-8", errors="replace")
        if got.returncode == 0 and BRIDGE in got.stdout:
            say("  MCP server: already there")
        else:
            say("  MCP server would be: codex mcp add watch -- %s -I %s" % (PY, BRIDGE))
            if ask("Add / update Codex's watch MCP server?") and not DRY:
                if got.returncode == 0:
                    subprocess.run([codex, "mcp", "remove", "watch"], capture_output=True)
                r = subprocess.run([codex, "mcp", "add", "watch", "--", PY, "-I", BRIDGE], capture_output=True, text=True, encoding="utf-8", errors="replace")
                say("  %s" % ("done" if r.returncode == 0 else "failed: %s" % r.stderr.strip()[:200]))
    # b) the PermissionRequest hook in ~/.codex/hooks.json
    want = codex_wanted_hook()
    d = load_json(CODEX_HOOKS)
    groups = (d.get("hooks") or {}).get("PermissionRequest", [])
    found = [h for g in groups for h in g.get("hooks", []) if codex_ours(h.get("command"))]
    if any(h == want for h in found):
        say("  permission hook: already set")
    else:
        if found:
            say("  permission hook now: %s" % found[0].get("command"))
        say("  would set: %s  (timeout 86700 s; your other hooks stay)" % want["command"])
        if ask("Change ~/.codex/hooks.json?"):
            backup(CODEX_HOOKS)
            hooks = d.setdefault("hooks", {})
            groups = hooks.setdefault("PermissionRequest", [])
            for g in groups:  # an older MCPWatch entry (the copy in ~/.codex/mcpwatch-hook, another clone): out
                g["hooks"] = [h for h in g.get("hooks", []) if not codex_ours(h.get("command"))]
            hooks["PermissionRequest"] = [g for g in groups if g.get("hooks")] + [{"hooks": [want]}]
            write_json(CODEX_HOOKS, d)
            if not DRY:
                say("  done: in a new Codex session run /hooks and trust the PermissionRequest hook (Codex asks again"
                    " after every change of the command)")
    if os.path.isdir(CODEX_OLD_COPY):
        say("  %s (the old copies) is no longer used: you can delete it" % CODEX_OLD_COPY)
    # c) the approval policy in ~/.codex/config.toml
    text = read_text(CODEX_CONFIG)
    now = codex_approval_line(text)
    if now is not None:
        say("  approval policy: already set (%s); not changed" % now.strip())
    else:
        say("  Codex's default asks almost nothing, so nothing would reach the watch; would add to %s:\n    %s"
            % (CODEX_CONFIG, CODEX_APPROVAL))
        if ask("Add the approval policy to ~/.codex/config.toml?"):
            backup(CODEX_CONFIG)
            write_text(CODEX_CONFIG, codex_with_approval(text))


def read_text(path):
    try:
        with open(path, encoding="utf-8-sig") as f:
            return f.read()
    except FileNotFoundError:
        return ""


def write_text(path, text):
    if DRY:
        say("  [dry run] would write %s" % path)
        return
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8", newline="") as f:
        f.write(text)
    os.replace(tmp, path)


def codex_top_lines(text):
    """The lines before the first [table]: only there is a key Codex's own setting (TOML)."""
    lines = text.splitlines(True)
    n = next((i for i, l in enumerate(lines) if l.lstrip().startswith("[")), len(lines))
    return lines, n


def codex_approval_line(text):
    lines, n = codex_top_lines(text)
    return next((l for l in lines[:n] if re.match(r"\s*approval_policy\s*=", l)), None)


def codex_with_approval(text):
    lines, n = codex_top_lines(text)
    nl = "\r\n" if "\r\n" in text else "\n"
    if n and not lines[n - 1].endswith(("\n", "\r")):
        lines[n - 1] += nl
    return "".join(lines[:n] + [CODEX_APPROVAL_NOTE + nl, CODEX_APPROVAL + nl] + lines[n:])


def codex_without_approval(text):
    """Only the lines this set-up added (the note and the line right after it)."""
    lines = text.splitlines(True)
    out, i = [], 0
    while i < len(lines):
        if lines[i].strip() == CODEX_APPROVAL_NOTE and i + 1 < len(lines) and lines[i + 1].strip() == CODEX_APPROVAL:
            i += 2
            continue
        out.append(lines[i])
        i += 1
    return "".join(out)


def step_queue_startup():
    """Windows: a small .cmd in the user's Startup folder starts the queue (pythonw: no window) at every login."""
    say("\n6. The queue at login (Startup folder: %s)" % os.path.basename(STARTUP))
    # cmd.exe reads a .cmd in the console code page: switch it to UTF-8 first, so a path with "Ş" (a user name)
    # still reads right
    line = '@chcp 65001 >nul\r\n@start "" %s\r\n' % subprocess.list2cmdline([wq.gui_python(), "-I", QUEUE, "serve"])
    try:
        with open(STARTUP, newline="", encoding="utf-8") as f:
            same = f.read() == line
    except OSError:
        same = False
    if same and wq.running():
        say("  already installed and running")
        return
    say("  would write %s and start the queue now" % STARTUP)
    say("  Windows Firewall may ask once whether Python may use the network: allow it on PRIVATE networks (the watch"
        " finds the queue over UDP 8766 and fetches messages over TCP 8765)")
    if not ask("Install it?"):
        return
    if DRY:
        return
    os.makedirs(os.path.dirname(STARTUP), exist_ok=True)
    with open(STARTUP, "w", newline="", encoding="utf-8") as f:
        f.write(line)
    wq.ensure_server()
    say("  %s" % ("running" if wq.running() else "could not start: try  %s -I %s serve  in a terminal" % (PY, QUEUE)))


def step_queue_agent():
    if WIN:
        return step_queue_startup()
    say("\n6. The queue at login (LaunchAgent %s)" % AGENT_ID)
    # restarted only after a failure: a queue that finds the port already served ends cleanly
    plist = {"Label": AGENT_ID, "ProgramArguments": [PY, "-I", QUEUE, "serve"], "RunAtLoad": True,
             "KeepAlive": {"SuccessfulExit": False}, "ProcessType": "Background"}
    try:
        with open(AGENT, "rb") as f:
            same = plistlib.load(f) == plist
    except (OSError, plistlib.InvalidFileException):
        same = False
    loaded = subprocess.run(["launchctl", "print", "gui/%d/%s" % (os.getuid(), AGENT_ID)],
                            capture_output=True).returncode == 0
    if same and loaded:
        say("  already installed and running")
        return
    say("  would write %s and start it (it starts again at every login)" % AGENT)
    if not ask("Install the LaunchAgent?"):
        return
    if DRY:
        return
    subprocess.run(["pkill", "-f", "watch_queue.py serve"], capture_output=True)  # one started by hand
    subprocess.run(["launchctl", "bootout", "gui/%d/%s" % (os.getuid(), AGENT_ID)], capture_output=True)
    os.makedirs(os.path.dirname(AGENT), exist_ok=True)
    with open(AGENT, "wb") as f:
        plistlib.dump(plist, f)
    r = subprocess.run(["launchctl", "bootstrap", "gui/%d" % os.getuid(), AGENT], capture_output=True, text=True, encoding="utf-8", errors="replace")
    for _ in range(30):  # wait until it answers: the check below must not start a second queue
        if wq.running():
            break
        time.sleep(0.2)
    say("  %s" % ("running" if r.returncode == 0 and wq.running() else "could not start: %s" % r.stderr.strip()))


def step_player():
    if WIN:
        say("\n7. Live listening: on Windows the bridge plays it with windows\\watch_listen.py (Python and Windows' own"
            " audio): nothing to build")
        return
    say("\n7. Live listening player (mac/watch_listen, Swift)")
    if os.path.exists(PLAYER) and os.path.getmtime(PLAYER) >= os.path.getmtime(PLAYER_SRC):
        say("  already built")
        return
    if not shutil.which("swiftc"):
        say("  swiftc not found (xcode-select --install): skipped")
        return
    if not ask("Build it with swiftc -O?"):
        return
    if DRY:
        return
    r = subprocess.run(["swiftc", "-O", PLAYER_SRC, "-o", PLAYER], capture_output=True, text=True, encoding="utf-8", errors="replace")
    say("  %s" % ("built" if r.returncode == 0 else "failed: %s" % r.stderr.strip()[:200]))


def step_check(host):
    say("\n8. Check")
    if not host or not wq.token():
        say("  not paired yet: run %s again when the watch is awake with MCP > Server on"
            % ("windows\\install.cmd" if WIN else "mac/install.sh"))
        return
    if DRY:
        say("  [dry run] would send a notification to the watch through the queue")
        return
    wq.post_ask({"type": "notify", "message": "MCPWatch set-up done on %s" % wq.mac_name(), "seconds": 30})
    say("  a notification waits in the queue: on the watch, MCP > Check messages now (or the next check)")


def install():
    say("MCPWatch set-up for this %s%s - nothing is installed, every change is asked first."
        % ("PC" if WIN else "Mac", " (dry run)" if DRY else ""))
    host = step_pair()
    step_claude_code(host)
    step_hooks()
    step_desktop()
    step_codex()
    step_queue_agent()
    step_player()
    step_check(host)
    say("\nDone. Taking it all back out: %s" % ("windows\\uninstall.cmd" if WIN else "mac/uninstall.sh"))


# ---------------------------------------------------------------- uninstall

def uninstall():
    say("MCPWatch: taking the set-up back out of this %s%s." % ("PC" if WIN else "Mac", " (dry run)" if DRY else ""))
    say("\n1. The queue at login")
    if WIN and os.path.exists(STARTUP) and ask("Remove %s and stop the queue?" % STARTUP):
        if not DRY:
            os.remove(STARTUP)
            wq.powershell("Get-CimInstance Win32_Process | Where-Object { $_.CommandLine -like '*watch_queue.py*serve*' }"
                          " | Invoke-CimMethod -MethodName Terminate | Out-Null", {}, wait=True)
        say("  removed")
    if not WIN and os.path.exists(AGENT) and ask("Stop and remove %s?" % AGENT_ID):
        if not DRY:
            subprocess.run(["launchctl", "bootout", "gui/%d/%s" % (os.getuid(), AGENT_ID)], capture_output=True)
            os.remove(AGENT)
        say("  removed")
    say("\n2. Claude Code hooks")
    s = load_json(SETTINGS)
    hooks = s.get("hooks") or {}
    n = sum(1 for gs in hooks.values() for g in gs for h in g.get("hooks", []) if ours(h))
    if n and ask("Remove MCPWatch's %d hook entries from ~/.claude/settings.json (others stay)?" % n):
        backup(SETTINGS)
        for ev in list(hooks):
            for g in hooks[ev]:
                g["hooks"] = [h for h in g.get("hooks", []) if not ours(h)]
            hooks[ev] = [g for g in hooks[ev] if g.get("hooks")]
            if not hooks[ev]:
                del hooks[ev]
        s["hooks"] = hooks
        write_json(SETTINGS, s)
    say("\n3. Claude Desktop")
    d = load_json(DESKTOP)
    if "watch" in (d.get("mcpServers") or {}) and ask("Remove the watch server from claude_desktop_config.json?"):
        backup(DESKTOP)
        del d["mcpServers"]["watch"]
        write_json(DESKTOP, d)
    say("\n4. Claude Code MCP server")
    if shutil.which("claude") and ask("claude mcp remove watch -s user?"):
        if not DRY:
            subprocess.run([shutil.which("claude"), "mcp", "remove", "watch", "-s", "user"], capture_output=True)
    say("\n5. Codex")
    d = load_json(CODEX_HOOKS)
    groups = (d.get("hooks") or {}).get("PermissionRequest", [])
    n = sum(1 for g in groups for h in g.get("hooks", []) if codex_ours(h.get("command")))
    if n and ask("Remove MCPWatch's permission hook from ~/.codex/hooks.json (others stay)?"):
        backup(CODEX_HOOKS)
        for g in groups:
            g["hooks"] = [h for h in g.get("hooks", []) if not codex_ours(h.get("command"))]
        d["hooks"]["PermissionRequest"] = [g for g in groups if g.get("hooks")]
        if not d["hooks"]["PermissionRequest"]:
            del d["hooks"]["PermissionRequest"]
        write_json(CODEX_HOOKS, d)
    codex = shutil.which("codex")
    if codex and subprocess.run([codex, "mcp", "get", "watch"], capture_output=True).returncode == 0 \
            and ask("codex mcp remove watch?"):
        if not DRY:
            subprocess.run([codex, "mcp", "remove", "watch"], capture_output=True)
    text = read_text(CODEX_CONFIG)
    if codex_without_approval(text) != text and \
            ask("Remove the approval policy MCPWatch added to ~/.codex/config.toml (Codex's default again)?"):
        backup(CODEX_CONFIG)
        write_text(CODEX_CONFIG, codex_without_approval(text))
    if os.path.isdir(CODEX_OLD_COPY) and ask("Delete %s (old copies of the scripts)?" % CODEX_OLD_COPY, default=False):
        if not DRY:
            shutil.rmtree(CODEX_OLD_COPY)
    say("\n6. Files of the helpers in your home folder")
    files = [os.path.join(HOME, n) for n in (".mcpwatch_token", ".mcpwatch_token.old", ".mcpwatch_ip",
                                             ".mcpwatch_queue.json", ".mcpwatch_queue.log", ".mcpwatch_tools.json",
                                             ".mcpwatch_listen.log", ".mcpwatch_pair.json")]
    there = [f for f in files if os.path.exists(f)]
    if there and ask("Delete %s?" % ", ".join(os.path.basename(f) for f in there), default=False):
        for f in there:
            if not DRY:
                os.remove(f)
    say("\nDone. The watch keeps its own settings; the clone of the repository stays where it is.")


if __name__ == "__main__":
    wq.utf8_stdio()
    cmd = next((a for a in sys.argv[1:] if not a.startswith("--")), "")
    if cmd == "install":
        install()
    elif cmd == "uninstall":
        uninstall()
    else:
        sys.exit(__doc__)
