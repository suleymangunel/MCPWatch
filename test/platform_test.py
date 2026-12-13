"""The helpers' platform code (macOS and Windows, ROADMAP 4), standard library only. macOS and Windows only: on
other systems it says so and stops (the helpers support no other). CI runs it on
windows-latest (.github/workflows/build.yml, "Helpers on Windows"); on a Mac:  python3 test/platform_test.py. Nothing here talks to a watch or changes the user's
settings: HOME, APPDATA and CLAUDE_CONFIG_DIR point into a temporary folder.

  - alive() only asks: a running process stays running (on Windows os.kill(pid, 0) would end it)
  - spawn_bg() starts a detached process that gets its stdin data and outlives the caller's wait
  - the set-up's hook entries: exec form on Windows (python.exe + arguments), .sh scripts on macOS, and ours()
    recognises both (so a second run changes nothing and uninstall finds them)
  - a dry run of the whole set-up and of uninstall writes nothing
  - Turkish letters and an emoji go through stdin / stdout, the queue file and the set-up's JSON unchanged (Windows'
    Python uses the ANSI code page by default, cp1252 on the runner)
"""
import io
import json
import os
import subprocess
import sys
import tempfile
import time
from contextlib import redirect_stdout
from unittest import mock

if sys.platform not in ("darwin", "win32"):
    print("platform_test.py: macOS and Windows only (this is %s) - nothing tested" % sys.platform)
    sys.exit(0)

HERE = os.path.dirname(os.path.abspath(__file__))
COMMON = os.path.join(os.path.dirname(HERE), "common")
sys.path.insert(0, COMMON)

failed = 0


def check(ok, what):
    global failed
    print("%s  %s" % ("ok  " if ok else "FAIL", what))
    if not ok:
        failed += 1


tmp = tempfile.mkdtemp(prefix="mcpw-platform-")
os.environ.update(HOME=tmp, USERPROFILE=tmp, APPDATA=os.path.join(tmp, "AppData", "Roaming"),
                  LOCALAPPDATA=os.path.join(tmp, "AppData", "Local"), CLAUDE_CONFIG_DIR=os.path.join(tmp, ".claude"))
import watch_queue as wq  # noqa: E402

# 1. alive() only asks
p = subprocess.Popen([sys.executable, "-c", "import time; time.sleep(30)"])
try:
    check(wq.alive(p.pid), "alive(): a running process is alive")
    check(wq.alive(p.pid), "alive(): asked twice, still alive")
    check(p.poll() is None, "alive(): asking did not end the process")
finally:
    p.kill()
    p.wait()
check(not wq.alive(p.pid), "alive(): an ended process is not alive")

# 2. spawn_bg(): detached, gets its stdin, outlives the caller
out = os.path.join(tmp, "spawned.txt")
code = ("import sys, time; d = sys.stdin.buffer.read(); time.sleep(1); "
        "open(%r, 'wb').write(d)" % out)
t0 = time.time()
wq.spawn_bg([wq.gui_python(), "-c", code], b"hello watch")
check(time.time() - t0 < 1.0, "spawn_bg(): returns at once")
for _ in range(100):
    if os.path.exists(out) and os.path.getsize(out):
        break
    time.sleep(0.1)
check(os.path.exists(out) and open(out, "rb").read() == b"hello watch", "spawn_bg(): the child got its stdin data")

# 3. the set-up's hook entries
import mcpwatch_setup as setup  # noqa: E402

want = setup.wanted_hooks()
check(set(want) == set(setup.HOOK_EVENTS) | {"PermissionRequest"}, "hooks: seven events")
for ev, g in want.items():
    h = g["hooks"][0]
    if wq.IS_WIN:
        ok = h["command"] == sys.executable and h["args"][0] == "-I" and h["args"][1] == setup.QUEUE and \
            h["args"][2] == ("permission" if ev == "PermissionRequest" else "hook-event")
    else:
        ok = h["command"].endswith("/mac/watch_permission.sh" if ev == "PermissionRequest" else "/mac/watch_event.sh")
    check(ok and setup.ours(h), "hooks: %s is %s and recognised" % (ev, "exec form" if wq.IS_WIN else "the .sh script"))
check(setup.ours({"type": "command", "command": "/x/mac/watch_event.sh"}), "ours(): a macOS entry")
check(setup.ours({"type": "command", "command": "C:\\Py\\python.exe",
                  "args": ["-I", "C:\\Users\\u\\MCPWatch\\common\\watch_queue.py", "hook-event"]}), "ours(): a Windows entry")
check(setup.ours({"type": "command", "command": "C:\\Py\\python.exe",
                  "args": ["-I", "C:\\Users\\u\\MCPWatch\\mac\\watch_queue.py", "permission"]}),
      "ours(): a Windows entry from before the move to common/")
check(not setup.ours({"type": "command", "command": "python", "args": ["other.py", "permission"]}),
      "ours(): someone else's hook is left alone")
check(wq.PY == (sys.executable if wq.IS_WIN else "/usr/bin/python3"), "PY: the right Python for this system")

# 4. UTF-8: a message with Turkish letters and an emoji, as Claude or the watch may send it
TEXT = "Şimdi mi? ğüışöç İ ✅"
child = ("import json, sys; sys.path.insert(0, %r); import watch_queue as wq; wq.utf8_stdio(); "
         "m = json.loads(sys.stdin.readline())['m']; print(json.dumps({'m': m}, ensure_ascii=False))" % COMMON)
r = subprocess.run([sys.executable, "-I", "-c", child], input=(json.dumps({"m": TEXT}, ensure_ascii=False) +
                   "\n").encode("utf-8"), capture_output=True)
try:
    got = json.loads(r.stdout.decode("utf-8"))["m"]
except ValueError:
    got = None
check(got == TEXT, "UTF-8: stdin -> stdout unchanged (%s)" % (r.stderr.decode("utf-8", "replace").strip()[-80:] or "ok"))
wq.queue = [{"id": "x", "message": TEXT}]
wq.save()
wq.queue = []
wq.load()
check(wq.queue and wq.queue[0]["message"] == TEXT, "UTF-8: the queue file keeps the text")
cfg = os.path.join(tmp, "utf8.json")
setup.write_json(cfg, {"m": TEXT})
check(setup.load_json(cfg) == {"m": TEXT}, "UTF-8: the set-up's JSON keeps the text")
with open(cfg, "w", encoding="utf-8-sig") as f:  # as Notepad may save it
    json.dump({"m": TEXT}, f, ensure_ascii=False)
check(setup.load_json(cfg) == {"m": TEXT}, "UTF-8: a config with a BOM still loads")
os.remove(cfg)
os.remove(wq.STORE)

# 5. dry runs write nothing
before = sorted(os.path.relpath(os.path.join(d, f), tmp) for d, _, fs in os.walk(tmp) for f in fs)
argv = sys.argv
for cmd in ("install", "uninstall"):
    sys.argv = ["mcpwatch_setup.py", cmd, "--dry-run"]
    setup.DRY = True
    buf = io.StringIO()
    with mock.patch.object(wq, "find_watch_host", return_value=None), \
            mock.patch.object(setup.wq, "find_watch_host", return_value=None), redirect_stdout(buf):
        getattr(setup, cmd)()
    check("Done." in buf.getvalue(), "set-up %s --dry-run runs to the end" % cmd)
sys.argv = argv
after = sorted(os.path.relpath(os.path.join(d, f), tmp) for d, _, fs in os.walk(tmp) for f in fs)
check(before == after, "dry runs wrote nothing (%d files before and after)" % len(after))

print("FAILED: %d" % failed if failed else "OK")
sys.exit(1 if failed else 0)
