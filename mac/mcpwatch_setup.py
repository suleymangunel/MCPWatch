#!/usr/bin/env python3
"""MCPWatch set-up for the Mac, one step after the other (mac/install.sh, mac/uninstall.sh).

Nothing is installed: Python's standard library, the tools that ship with macOS (launchctl, osascript)
and Apple's Command Line Tools (python3, swiftc). Every step shows what it would change and asks;
every settings file is backed up first (<file>.mcpwatch-backup-<time>) and only MCPWatch's own entries
are touched. Running it again is safe: what is already right is skipped.

    mac/install.sh   [--yes] [--dry-run]     pair, Claude Code, hooks, Claude Desktop, queue at login, player
    mac/uninstall.sh [--yes] [--dry-run]     takes all of it back out (the watch keeps its settings)

--dry-run shows every step and writes nothing; --yes answers every question with yes.
"""
import json
import os
import plistlib
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))           # .../mcpwatch/mac
sys.path.insert(0, HERE)
import watch_queue as wq  # noqa: E402  (pairing, token, finding the watch)

HOME = os.path.expanduser("~")
PY = "/usr/bin/python3"
SETTINGS = os.path.join(HOME, ".claude", "settings.json")
DESKTOP = os.path.join(HOME, "Library", "Application Support", "Claude", "claude_desktop_config.json")
AGENT_ID = "com.mcpwatch.queue"
AGENT = os.path.join(HOME, "Library", "LaunchAgents", AGENT_ID + ".plist")
EVENT_HOOK = os.path.join(HERE, "watch_event.sh")
PERMISSION_HOOK = os.path.join(HERE, "watch_permission.sh")
BRIDGE = os.path.join(HERE, "watch_mcp_bridge.py")
QUEUE = os.path.join(HERE, "watch_queue.py")
PLAYER_SRC = os.path.join(HERE, "watch_listen.swift")
PLAYER = os.path.join(HERE, "watch_listen")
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
        with open(path) as f:
            return json.load(f)
    except FileNotFoundError:
        return {}


def write_json(path, data):
    if DRY:
        say("  [dry run] would write %s" % path)
        return
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = path + ".tmp"
    with open(tmp, "w") as f:
        json.dump(data, f, indent=2, ensure_ascii=False)
        f.write("\n")
    os.replace(tmp, path)


def ours(cmd):
    """A hook command of MCPWatch (this clone or an older one)."""
    return isinstance(cmd, str) and (cmd.endswith("/mac/watch_event.sh") or cmd.endswith("/mac/watch_permission.sh"))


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
    if not ask("Pair this Mac with the watch at %s now?" % host):
        return host
    if DRY:
        return host
    import secrets
    code = "%06d" % secrets.randbelow(1000000)
    say("  On the watch: \"Pair this Mac?\" - press Allow if it shows the code  %s" % code)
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
    listing = subprocess.run(["claude", "mcp", "list"], capture_output=True, text=True).stdout
    line = next((l for l in listing.splitlines() if l.startswith("watch:")), "")
    if BRIDGE in line and "Connected" in line:
        say("  already there and connected: %s" % line.split(" - ")[0])
        return
    if "http://" in line:
        say("  now: %s - straight to the watch, with the token in ~/.claude.json" % line.split(" - ")[0])
    say("  would run: claude mcp remove watch -s user; claude mcp add --scope user watch -- /usr/bin/python3 -I %s"
        % BRIDGE)
    say("  (the bridge reads ~/.mcpwatch_token: no token in Claude Code's settings; notify / ask_choice / ask_text"
        " reach a sleeping watch through the queue)")
    if ask("Add / update it?") and not DRY:
        ok, msg = wq.claude_code_add(host, wq.token())
        say("  %s" % ("done" if ok else "failed: %s" % msg))


def wanted_hooks():
    want = {"PermissionRequest": {"matcher": "*", "hooks": [{"type": "command", "timeout": 86400, "command": PERMISSION_HOOK}]}}
    for ev in HOOK_EVENTS:
        g = {"hooks": [{"type": "command", "command": EVENT_HOOK}]}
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
        cmd = group["hooks"][0]["command"]
        groups = hooks.get(ev, [])
        found = [(g, h) for g in groups for h in g.get("hooks", []) if ours(h.get("command"))]
        if any(h.get("command") == cmd and (ev != "PermissionRequest" or h.get("timeout") == 86400) for _, h in found):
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
            g["hooks"] = [h for h in g.get("hooks", []) if not ours(h.get("command"))]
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
        say("  done: quit (Cmd-Q) and reopen Claude Desktop")


def step_queue_agent():
    say("\n5. The queue at login (LaunchAgent %s)" % AGENT_ID)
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
    r = subprocess.run(["launchctl", "bootstrap", "gui/%d" % os.getuid(), AGENT], capture_output=True, text=True)
    for _ in range(30):  # wait until it answers: the check below must not start a second queue
        if wq.running():
            break
        time.sleep(0.2)
    say("  %s" % ("running" if r.returncode == 0 and wq.running() else "could not start: %s" % r.stderr.strip()))


def step_player():
    say("\n6. Live listening player (mac/watch_listen, Swift)")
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
    r = subprocess.run(["swiftc", "-O", PLAYER_SRC, "-o", PLAYER], capture_output=True, text=True)
    say("  %s" % ("built" if r.returncode == 0 else "failed: %s" % r.stderr.strip()[:200]))


def step_check(host):
    say("\n7. Check")
    if not host or not wq.token():
        say("  not paired yet: run mac/install.sh again when the watch is awake with MCP > Server on")
        return
    if DRY:
        say("  [dry run] would send a notification to the watch through the queue")
        return
    wq.post_ask({"type": "notify", "message": "MCPWatch set-up done on %s" % wq.mac_name(), "seconds": 30})
    say("  a notification waits in the queue: on the watch, MCP > Check messages now (or the next check)")


def install():
    say("MCPWatch set-up for this Mac%s - nothing is installed, every change is asked first." % (" (dry run)" if DRY else ""))
    host = step_pair()
    step_claude_code(host)
    step_hooks()
    step_desktop()
    step_queue_agent()
    step_player()
    step_check(host)
    say("\nDone. Taking it all back out: mac/uninstall.sh")


# ---------------------------------------------------------------- uninstall

def uninstall():
    say("MCPWatch: taking the set-up back out of this Mac%s." % (" (dry run)" if DRY else ""))
    say("\n1. Queue LaunchAgent")
    if os.path.exists(AGENT) and ask("Stop and remove %s?" % AGENT_ID):
        if not DRY:
            subprocess.run(["launchctl", "bootout", "gui/%d/%s" % (os.getuid(), AGENT_ID)], capture_output=True)
            os.remove(AGENT)
        say("  removed")
    say("\n2. Claude Code hooks")
    s = load_json(SETTINGS)
    hooks = s.get("hooks") or {}
    n = sum(1 for gs in hooks.values() for g in gs for h in g.get("hooks", []) if ours(h.get("command")))
    if n and ask("Remove MCPWatch's %d hook entries from ~/.claude/settings.json (others stay)?" % n):
        backup(SETTINGS)
        for ev in list(hooks):
            for g in hooks[ev]:
                g["hooks"] = [h for h in g.get("hooks", []) if not ours(h.get("command"))]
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
            subprocess.run(["claude", "mcp", "remove", "watch", "-s", "user"], capture_output=True)
    say("\n5. Files of the helpers in your home folder")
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
    cmd = next((a for a in sys.argv[1:] if not a.startswith("--")), "")
    if cmd == "install":
        install()
    elif cmd == "uninstall":
        uninstall()
    else:
        sys.exit(__doc__)
