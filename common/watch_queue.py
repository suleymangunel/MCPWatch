#!/usr/bin/env python3
"""Question queue between Claude Code and the watch (Python standard library only).

Claude Code (hook) puts a question in the queue and waits for the answer; the
watch looks at the queue whenever it wakes up (wrist raise / BOOT), shows the
question and writes the answer back. Questions are kept in a file, so they
survive a restart of this script.

  watch_queue.py serve          run the queue (the hook starts it when needed)
  watch_queue.py hook           Claude Code PermissionRequest hook, queue only (stdin -> stdout)
  watch_queue.py permission     Claude Code PermissionRequest hook: the watch directly when it can be
                                reached, else the queue; no time limit (see permission())
  watch_queue.py ask "msg" B1 [B2 ...]   ask from the shell, prints the button
  watch_queue.py notify "msg" [--quiet] [--seconds N]   a notification, not waited for
  watch_queue.py status         list waiting questions
  watch_queue.py pair [watch-ip] [--claude-code]   get the token from the watch (Allow on the watch)
  watch_queue.py autopair       the same in the background, code as a notification (the hooks and the
                                Desktop bridge start it when the token is missing or refused)
  watch_queue.py hook-event     Claude Code status hook on Windows (stdin): hands the event to `event` in the
                                background and returns at once (macOS: watch_event.sh does the same)

macOS and Windows (2026-12-11, ROADMAP 4): the platform differences are in the helpers below PY.

Discovery: the watch broadcasts "MCPWATCH-QUEUE?" to UDP 8766, we answer "MCPWATCH-QUEUE 8765".

Endpoints (port 8765):
  POST /ask      localhost only: {"type":"choice"|"text","message",...} -> waits -> answer
                 {"type":"notify","message",...} -> queued at once (shown when the watch looks)
  The watch signs its requests (see Handler.watch_ok): the token itself is never sent. Every answer
  to a signed request carries X-MCPWatch-Sig = HMAC(token, "<request signature>\n<status>\n<body>"),
  which the watch checks (firmware from 2026-12-05): another device cannot pose as the queue.
  GET  /pending  watch (signed): oldest waiting question, 204 if none
  GET  /state?id=ID  watch (signed): {"state": "waiting"|"answered"|"withdrawn"|"unknown"} - while a
                 question is on the watch it asks this; "withdrawn" = answered in the terminal, close it
  POST /answer   watch (signed): {"id", "index"} | {"id", "text"} | {"id", "cancelled": true} | {"id", "shown": true}
  POST /notice   watch (signed): {"title", "text"} -> a macOS notification (e.g. low battery)
"""
import hashlib
import hmac
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time
import urllib.request
import uuid
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

IS_WIN = os.name == "nt"


def utf8_stdio():
    """Text in and out as UTF-8 everywhere. Windows' Python (before 3.15) uses the ANSI code page for pipes and
    files (cp1254 on a Turkish system), where an "Ş" or an emoji in an MCP or hook message would stop the script."""
    for s in (sys.stdin, sys.stdout, sys.stderr):
        try:
            s.reconfigure(encoding="utf-8", errors="replace")
        except (AttributeError, ValueError):  # pythonw: no console streams
            pass

# the Python that hooks and MCP configs start: Apple's on macOS (always there, never moved by an update); on
# Windows the one running the set-up (there is no system Python)
PY = sys.executable if IS_WIN else "/usr/bin/python3"
PORT = 8765
DISCOVERY_PORT = 8766   # the watch broadcasts "MCPWATCH-QUEUE?", we answer: mDNS is often filtered by routers
HOME = os.path.expanduser("~")
STORE = os.path.join(HOME, ".mcpwatch_queue.json")
TOKEN_FILE = os.path.join(HOME, ".mcpwatch_token")   # same token as the watch's MCP screen
LOG = os.path.join(HOME, ".mcpwatch_queue.log")
HOOK_WAIT_S = 570       # Claude Code hook timeout is 600 s
PERMISSION_WAIT_S = 86400  # `permission`: the terminal can answer at any time, so the watch may take its time

SIG_WINDOW_S = 120     # a signed request from the watch must be this fresh
seen_sigs = {}          # signature -> time seen: each signature is accepted once (no replay)
sig_lock = threading.Lock()

def request_sig(tok, ts, method, path, body=b""):
    """The watch's request signature (main/mcpw_sign.c: mcpw_request_auth); test/sign_test.py checks
    that both sides give the same hex for the same input."""
    msg = ("%d\n%s\n%s\n" % (ts, method, path)).encode() + body
    return hmac.new(tok.encode(), msg, hashlib.sha256).hexdigest()


def answer_sig(tok, req_sig, code, body=b""):
    """The queue's answer signature, bound to the request's (main/mcpw_sign.c: mcpw_answer_ok)."""
    return hmac.new(tok.encode(), ("%s\n%d\n" % (req_sig, code)).encode() + body, hashlib.sha256).hexdigest()


def nonce_ok(n):
    return isinstance(n, str) and len(n) == 32 and all(c in "0123456789abcdefABCDEF" for c in n)


def hook_sig(tok, nonce, reason, body=b""):
    """The watch's signature of its permission reply (main/mcpw_sign.c: mcpw_hook_sig; a review):
    HMAC(token, "hook\\n<nonce>\\n<reason>\\n<body>"), the nonce being the one this Mac sent with the request."""
    return hmac.new(tok.encode(), ("hook\n%s\n%s\n" % (nonce, reason or "")).encode() + body, hashlib.sha256).hexdigest()


def hook_reply_ok(tok, nonce, reason, body, sig):
    return bool(sig) and hmac.compare_digest(hook_sig(tok, nonce, reason, body), (sig or "").lower())


def hook_decision(body):
    """The decision Claude Code gets, written here from the watch's (signed) reply: only allow or deny, our own
    text - never the watch's bytes passed on as they are."""
    try:
        d = json.loads(body or b"{}")["hookSpecificOutput"]["decision"]["behavior"]
    except (ValueError, KeyError, TypeError):
        return {}
    if d == "allow":
        return {"hookSpecificOutput": {"hookEventName": "PermissionRequest", "decision": {"behavior": "allow"}}}
    if d == "deny":
        return {"hookSpecificOutput": {"hookEventName": "PermissionRequest",
                                       "decision": {"behavior": "deny", "message": "The user denied this on the watch."}}}
    return {}


clock_offset = 0.0  # the watch's clock minus ours, from its signed "clock" answer (watch_clock)


def watch_auth(tok, path, body):
    """(path to send, Authorization) for a request to the watch (2026-12-11, a review): signed like the
    watch's requests to the queue (main/mcpw_sign.c mcpw_request_ok), so the token itself never crosses the
    network. The path gets "?r=<random>": the watch takes each signature once, and two equal requests in the same
    second (two clients asking tools/list) would otherwise carry the same one."""
    ts = int(time.time() + clock_offset)
    path = "%s?r=%s" % (path, os.urandom(8).hex())
    return path, "MCPW-HMAC %d %s" % (ts, request_sig(tok, ts, "POST", path, body))


def watch_clock(tok, auth, status, body, sig):
    """True when a 401 is the watch's "your clock is off" for the request signed with auth - signed by the watch
    for that very request (as the queue's clock answer): then the next watch_auth uses the watch's time."""
    global clock_offset
    if status != 401 or not sig:
        return False
    if not hmac.compare_digest(answer_sig(tok, auth.split(" ")[2], 401, body), sig.lower()):
        return False
    try:
        t = int(json.loads(body)["time"])
    except (ValueError, KeyError, TypeError):
        return False
    clock_offset = t - time.time()
    return True


def watch_post(host, path, body, headers=None, timeout=5):
    """POST to the watch, signed; once more with the watch's time if it says the clocks differ.
    Returns (response, body bytes). Raises OSError when the watch cannot be reached."""
    import http.client
    tok = token()
    for attempt in (0, 1):
        qpath, auth = watch_auth(tok, path, body)
        h = {"Content-Type": "application/json"}
        h.update(headers or {})
        h["Authorization"] = auth
        c = http.client.HTTPConnection(host, 80, timeout=timeout)
        try:
            c.request("POST", qpath, body, h)
            r = c.getresponse()
            data = r.read()
        finally:
            c.close()
        if attempt == 0 and watch_clock(tok, auth, r.status, data, r.getheader("X-MCPWatch-Sig")):
            continue
        return r, data


MSG_MAX = 1024  # the watch's card (main/ui_ask.h UI_ASK_MSG_MAX): longer = its first and last ~0.5 KB with "..." between


def fit_message(s, limit=MSG_MAX):
    """The user's rule (2026-12-10), the same as the watch: a message over 1 KB keeps its first and last
    (limit - 5) // 2 bytes with "\\n...\\n" between, cut at character boundaries, never over `limit`."""
    s = str(s or "")
    b = s.encode()
    if len(b) <= limit:
        return s
    part = (limit - 5) // 2
    return b[:part].decode("utf-8", "ignore") + "\n...\n" + b[len(b) - part:].decode("utf-8", "ignore")


lock = threading.Condition()
queue = []              # dicts: id, type, message, buttons, placeholder, created, expires, answer


def token():
    try:
        return open(TOKEN_FILE, encoding="utf-8").read().strip()
    except OSError:
        return None


def save():
    # 600 (a review): the questions hold commands and file paths, the answers what was typed on the watch
    write_private(STORE, json.dumps(queue, ensure_ascii=False))


def load():
    global queue
    try:
        queue = json.load(open(STORE, encoding="utf-8"))
    except (OSError, ValueError):
        queue = []


def prune():
    now = time.time()
    queue[:] = [q for q in queue if q["expires"] > now and
                not (q.get("answer") and (q.get("fetched_answer") or q.get("type") == "notify") and
                     now - q.get("answered_at", 0) > 60)]


def log(msg):
    fd = os.open(LOG, os.O_WRONLY | os.O_CREAT | os.O_APPEND, 0o600)
    if not IS_WIN and os.fstat(fd).st_mode & 0o077:  # Windows: the file is in the user's own profile folder
        os.fchmod(fd, 0o600)  # a log from before 2026-12-10 was readable by other users (a review)
    with os.fdopen(fd, "a", encoding="utf-8") as f:
        f.write(time.strftime("%Y-%m-%d %H:%M:%S ") + msg + "\n")


class Handler(BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        pass

    def reply(self, code, obj=None, headers=None):
        body = b"" if obj is None else json.dumps(obj, ensure_ascii=False).encode()
        self.send_response(code)
        for k, v in (headers or {}).items():
            self.send_header(k, v)
        req_sig = getattr(self, "req_sig", None)
        if req_sig:
            # the watch checks this: an answer bound to its own signed request (no replay, no clock),
            # so a device answering the discovery broadcast cannot put questions on the watch
            self.send_header("X-MCPWatch-Sig", answer_sig(token(), req_sig, code, body))
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def raw_body(self):
        n = int(self.headers.get("Content-Length") or 0)
        if not 0 < n <= 65536:
            return b""
        return self.rfile.read(n)

    def body(self, raw=None):
        raw = self.raw_body() if raw is None else raw
        try:
            j = json.loads(raw) if raw else {}
        except ValueError:
            return {}
        return j if isinstance(j, dict) else {}

    def watch_ok(self, body=b""):
        """The watch signs its requests (firmware 1.2.1+), so the token never crosses the network:
        Authorization: MCPW-HMAC <unix time> <hex HMAC-SHA256(token, "<time>\\n<METHOD>\\n<path>\\n<body>")>.
        A plain "Bearer <token>" (firmware before 1.2.1) is no longer accepted (2026-12-11, a review):
        it was the easiest way for a device that has the token to read the questions and answer them."""
        t = token()
        if not t:
            return False
        auth = self.headers.get("Authorization") or ""
        parts = auth.split(" ")
        if len(parts) != 3 or parts[0] != "MCPW-HMAC" or not parts[1].isdigit():
            return False
        ts, sig = int(parts[1]), parts[2]
        now = time.time()
        if abs(now - ts) > SIG_WINDOW_S:
            self.clock_hint = True  # the reply tells the watch our time
            if len(sig) == 64 and all(c in "0123456789abcdef" for c in sig):
                # the 401 is signed too, bound to this request (a review): a device answering
                # the discovery broadcast cannot shift the watch's clock. It only ever signs our own
                # current time in a fixed body, so it is no help in forging anything else.
                self.clock_sig = sig
            return False
        want = request_sig(t, ts, self.command, self.path, body)
        if not hmac.compare_digest(sig, want):
            return False
        with sig_lock:
            for s, at in list(seen_sigs.items()):
                if now - at > 2 * SIG_WINDOW_S:
                    del seen_sigs[s]
            if sig in seen_sigs:
                return False  # replayed
            seen_sigs[sig] = now
        self.req_sig = sig  # reply() signs the answer with it
        return True

    def denied(self):
        """401. When the watch's clock was off: our time in the body {"error": "clock", "time": N}
        (and in X-MCPWatch-Time), signed like any answer; the watch uses it only if the signature holds."""
        if not getattr(self, "clock_hint", False):
            return self.reply(401, {"error": "token"})
        now = int(time.time())
        self.req_sig = getattr(self, "clock_sig", None)  # reply() signs with it
        return self.reply(401, {"error": "clock", "time": now}, {"X-MCPWatch-Time": str(now)})

    def do_GET(self):
        if self.path == "/health":
            return self.reply(200, {"ok": True})
        if self.path.startswith("/state?id="):
            if not self.watch_ok():
                return self.denied()
            qid = self.path.split("=", 1)[1]
            with lock:
                q = next((q for q in queue if q["id"] == qid), None)
                state = ("unknown" if q is None else "withdrawn" if q.get("withdrawn") else
                         "answered" if q.get("answer") else "waiting")
            return self.reply(200, {"state": state})
        if self.path != "/pending":
            return self.reply(404, {"error": "not found"})
        if not self.watch_ok():
            return self.denied()
        with lock:
            prune()
            waiting = [q for q in queue if not q.get("answer")]
            if not waiting:
                return self.reply(204)
            q = waiting[0]
            item = {k: q[k] for k in ("id", "type", "message", "buttons", "placeholder", "seconds", "quiet", "from_codex") if k in q}
            item["waiting"] = len(waiting)
            item["timeout_s"] = max(5, int(q["expires"] - time.time()))
            if "screen_timeout_s" in q:
                item["screen_timeout_s"] = min(item["timeout_s"], q["screen_timeout_s"])
                item["timeout_s"] = item["screen_timeout_s"]  # also honored by older firmware (up to 300 s)
            again = q.get("fetched_at")
            q["fetched_at"] = time.strftime("%H:%M:%S")
        # the client port tells two separate requests apart; a repeat means the watch
        # did not get the first reply (lost on Wi-Fi) and asked again
        log("watch fetched %s (port %d)%s" % (q["id"], self.client_address[1],
                                             " - again, first at %s" % again if again else ""))
        self.reply(200, item)

    def do_POST(self):
        try:
            self.post()
        except (ValueError, TypeError, AttributeError) as e:  # e.g. "timeout_s": "abc", or a list as the body
            log("bad request %s: %s" % (self.path, e))
            self.reply(400, {"error": "bad request: %s" % e})

    def post(self):
        if self.path == "/notice":
            raw = self.raw_body()
            if not self.watch_ok(raw):
                return self.denied()
            n = self.body(raw)
            title, text = str(n.get("title", "MCPWatch"))[:60], str(n.get("text", ""))[:300]
            log("notice: %s" % text)
            mac_notify(title, text)
            return self.reply(200, {"ok": True})
        if self.path == "/ask":
            if self.client_address[0] not in ("127.0.0.1", "::1"):
                return self.reply(403, {"error": "localhost only"})
            # a web page in a browser on this Mac could post here too: browsers send Origin,
            # and a JSON content type needs a CORS preflight that this server never allows
            if self.headers.get("Origin") or \
                    (self.headers.get("Content-Type") or "").split(";")[0].strip() != "application/json":
                return self.reply(403, {"error": "browser requests are not accepted"})
            return self.ask(self.body())
        if self.path == "/answer":
            raw = self.raw_body()
            if not self.watch_ok(raw):
                return self.denied()
            a = self.body(raw)
            with lock:
                for q in queue:
                    if q["id"] == a.get("id") and q.get("answer"):
                        # the watch did not get our first reply and sent it again: fine
                        return self.reply(200, {"ok": True, "already": True})
                    if q["id"] == a.get("id") and not q.get("answer"):
                        if a.get("shown"):
                            q["answer"] = {"status": "shown"}
                        elif a.get("timed_out") and "screen_timeout_s" in q:
                            q["answer"] = {"status": "timeout"}
                        elif a.get("cancelled"):
                            q["answer"] = {"status": "cancelled"}
                        elif "text" in a:
                            q["answer"] = {"status": "answered", "text": a["text"]}
                        else:
                            i = int(a.get("index", -1))
                            if not 0 <= i < len(q.get("buttons") or []):
                                return self.reply(400, {"error": "index"})
                            q["answer"] = {"status": "answered", "index": i, "button": q["buttons"][i]}
                        q["answered_at"] = time.time()
                        save()
                        lock.notify_all()
                        log("answer %s: %s" % (q["id"], q["answer"]))
                        return self.reply(200, {"ok": True})
            return self.reply(404, {"error": "no such question"})
        self.reply(404, {"error": "not found"})

    def ask(self, req):
        if req.get("type") == "notify" and not str(req.get("message", "")).strip():
            return self.reply(400, {"error": "message is empty"})
        if req.get("type") == "notify":  # queued and answered at once: nobody waits for it
            q = {"id": uuid.uuid4().hex[:12], "type": "notify", "from_codex": req.get("from_codex") is True, "message": fit_message(req.get("message", "")),
                 "seconds": max(3, min(int(req.get("seconds", 15)), 300)), "quiet": bool(req.get("quiet")),
                 "created": time.time(), "expires": time.time() + max(60, min(int(req.get("timeout_s", 3600)), 86400))}
            with lock:
                prune()
                queue.append(q)
                save()
            log("new notify %s: %s" % (q["id"], q["message"].replace("\n", " | ")[:120]))
            return self.reply(200, {"status": "queued", "id": q["id"]})
        if not str(req.get("message", "")).strip():
            return self.reply(400, {"error": "message is empty"})
        wait = max(5, min(int(req.get("timeout_s", HOOK_WAIT_S)), PERMISSION_WAIT_S))
        pid = int(req.get("pid") or 0)  # the hook process: when it is gone, nobody waits any more
        q = {
            "id": uuid.uuid4().hex[:12],
            "type": "text" if req.get("type") == "text" else "choice",
            "message": fit_message(req.get("message", "")),
            "buttons": [str(b)[:24] for b in (req.get("buttons") or ["Yes", "No"])][:4],
            "from_codex": req.get("from_codex") is True,
            "placeholder": str(req.get("placeholder", ""))[:60],
            "created": time.time(),
            "expires": time.time() + wait,
        }
        if "screen_timeout_s" in req:
            q["screen_timeout_s"] = max(5, min(600, int(req["screen_timeout_s"])))
        with lock:
            prune()
            queue.append(q)
            save()
            log("new %s: %s" % (q["id"], q["message"].replace("\n", " | ")[:120]))
            end = time.time() + wait
            while not q.get("answer") and time.time() < end:
                lock.wait(timeout=min(2.0, end - time.time()))
                if pid and not q.get("answer") and not alive(pid):
                    # Claude Code ended the hook: answered in the terminal. The watch sees
                    # "withdrawn" via /state and closes the question if it is on the screen.
                    q["answer"] = {"status": "withdrawn"}
                    q["withdrawn"] = True
                    q["answered_at"] = time.time()
                    log("withdrawn %s (answered in the terminal)" % q["id"])
            ans = q.get("answer") or {"status": "timeout"}
            if q.get("answer"):
                q["fetched_answer"] = True
            elif q in queue:
                queue.remove(q)  # nobody answered in time: do not show it later
            prune()
            save()
        self.reply(200, ans)


def alive(pid):
    """Is process pid still running? Only asks. On Windows os.kill(pid, 0) would END the process (it calls
    TerminateProcess for any signal but the console ones), so there the question goes through the Win32 API
    (2026-12-11, ROADMAP 4; tried on a Windows 10 (22H2) PC 2026-12-12)."""
    if os.name == "nt":
        import ctypes
        k32 = ctypes.WinDLL("kernel32", use_last_error=True)
        h = k32.OpenProcess(0x1000, False, int(pid))  # PROCESS_QUERY_LIMITED_INFORMATION
        if not h:
            return ctypes.get_last_error() == 5  # access denied: it exists, it is someone else's
        code = ctypes.c_ulong()
        try:
            ok = k32.GetExitCodeProcess(h, ctypes.byref(code))
        finally:
            k32.CloseHandle(h)
        return bool(ok) and code.value == 259  # STILL_ACTIVE
    try:
        os.kill(pid, 0)
        return True
    except ProcessLookupError:
        return False
    except PermissionError:
        return True


def discovery():
    u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    u.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    u.bind(("", DISCOVERY_PORT))
    while True:
        data, addr = u.recvfrom(64)
        if data.strip() == b"MCPWATCH-QUEUE?":
            u.sendto(b"MCPWATCH-QUEUE %d" % PORT, addr)
            log("discovery from %s" % addr[0])


def serve():
    try:
        srv = ThreadingHTTPServer(("0.0.0.0", PORT), Handler)
    except OSError:
        if running():  # another queue already serves (one started by a hook, or by launchd): nothing to do
            log("queue: port %d already served - this one ends" % PORT)
            sys.exit(0)  # a clean exit: the LaunchAgent restarts the queue only after a failure
        raise
    threading.Thread(target=discovery, daemon=True).start()
    load()
    with lock:
        prune()
        save()
    srv.daemon_threads = True
    log("queue on port %d" % PORT)
    srv.serve_forever()


def running():
    try:
        with socket.create_connection(("127.0.0.1", PORT), timeout=0.5):
            return True
    except OSError:
        return False


QUEUE_AGENT = "com.mcpwatch.queue"  # mac/install.sh: the queue at login


def ensure_server():
    """Starts the queue if it does not answer: through launchd when the LaunchAgent is installed (so there
    is only ever one), else as a background process."""
    if running():
        return
    if not IS_WIN and os.path.exists(os.path.join(HOME, "Library", "LaunchAgents", QUEUE_AGENT + ".plist")):
        subprocess.run(["launchctl", "kickstart", "gui/%d/%s" % (os.getuid(), QUEUE_AGENT)], capture_output=True)
    else:
        spawn_bg([gui_python(), "-I", os.path.abspath(__file__), "serve"])
    for _ in range(50):
        if running():
            return
        time.sleep(0.1)


def post_ask(req):
    ensure_server()
    data = json.dumps(req, ensure_ascii=False).encode()
    r = urllib.request.Request("http://127.0.0.1:%d/ask" % PORT, data, {"Content-Type": "application/json"})
    with urllib.request.urlopen(r, timeout=int(req.get("timeout_s", HOOK_WAIT_S)) + 15) as resp:
        return json.load(resp)


CARD_TOOLS = ("Bash", "Edit", "MultiEdit", "Write", "NotebookEdit", "WebFetch", "WebSearch")
CARD_KEYS = ("command", "description", "file_path", "notebook_path", "url", "query")


def permission_message(inp):
    """The card's text, as main/mcp_server.c hook_message() writes it: the whole request (the file's full path,
    another tool's input as JSON), then fitted to 1 KB (head ... tail)."""
    tool = inp.get("tool_name", "?")
    ti = inp.get("tool_input") if isinstance(inp.get("tool_input"), dict) else {}
    proj = os.path.basename(inp.get("cwd") or "")
    s = lambda k: str(ti.get(k) or "")
    if tool == "Bash":
        what, a, b = "Run this command?", s("command"), s("description")
    elif tool in ("Edit", "MultiEdit", "Write", "NotebookEdit"):
        what = "Write this file?" if tool == "Write" else "Edit this file?"
        a, b = s("file_path") or s("notebook_path"), ""
    elif tool == "WebFetch":
        what, a, b = "Open this web page?", s("url"), ""
    elif tool == "WebSearch":
        what, a, b = "Search the web?", s("query"), ""
    else:
        what, a, b = "Use this tool?", tool, json.dumps(ti, ensure_ascii=False, separators=(",", ":")) if ti else ""
    return fit_message("\n".join(x for x in (proj, what, "", a, "", b) if x is not None).strip())


def watch_request(inp):
    """What goes to the watch's /hook/permission: only what its card shows, each text fitted to 1 KB already
    (a Write's whole file has no business crossing the home network in plain HTTP; a review)."""
    tool = inp.get("tool_name", "?")
    ti = inp.get("tool_input") if isinstance(inp.get("tool_input"), dict) else {}
    if tool in CARD_TOOLS:
        small = {k: fit_message(ti[k]) for k in CARD_KEYS if isinstance(ti.get(k), str)}
    else:
        j = json.dumps(ti, ensure_ascii=False, separators=(",", ":"))
        small = ti if len(j.encode()) <= MSG_MAX else {"input": fit_message(j)}
    return json.dumps({"hook_event_name": inp.get("hook_event_name", "PermissionRequest"), "tool_name": tool,
                       "cwd": inp.get("cwd") or "", "tool_input": small}, ensure_ascii=False).encode()


def hook():
    inp = json.load(sys.stdin)
    buttons = ["Allow", "Deny", "Ask in terminal"]
    try:
        ans = post_ask({"type": "choice", "message": permission_message(inp), "buttons": buttons,
                        "timeout_s": HOOK_WAIT_S})
    except Exception as e:  # queue not reachable: let the terminal ask
        log("hook error: %s" % e)
        print("{}")
        return
    if ans.get("status") != "answered" or ans.get("index") == 2:
        print("{}")  # no decision: normal terminal prompt
        return
    decision = {"behavior": "allow"} if ans["index"] == 0 else {
        "behavior": "deny", "message": "The user denied this on the watch."}
    print(json.dumps({"hookSpecificOutput": {"hookEventName": "PermissionRequest", "decision": decision}},
                     ensure_ascii=False))


def watch_host():
    h = os.environ.get("MCPWATCH_HOST")
    if not h:
        try:
            h = open(os.path.join(HOME, ".mcpwatch_ip"), encoding="utf-8").read().strip()
        except OSError:
            h = ""
    return h


probe_errors = []  # why the last watch_reachable() tries failed, for the log


def looks_like_watch(host, timeout=2):
    """Without the token: the watch answers POST /mcp with 401 "token required". The token goes to
    ~/.mcpwatch_ip only after this, in case DHCP has given that address to another device."""
    import http.client
    t0 = time.time()
    try:
        c = http.client.HTTPConnection(host, 80, timeout=timeout)
        c.request("POST", "/mcp", b"{}", {"Content-Type": "application/json"})
        r = c.getresponse()
        body = r.read(64).strip()
        if r.status == 401 and body == b"token required":
            return True
        probe_errors.append("HTTP %d %r" % (r.status, body[:30]))
    except (OSError, ValueError) as e:
        probe_errors.append("%s %s after %.1f s" % (type(e).__name__, e, time.time() - t0))
    return False


# A computer that has not talked to the watch for a while (e.g. just restarted) may need a few tries: the watch's
# Wi-Fi power save misses some address (ARP) queries. With one short try, an awake watch looked asleep and the first
# message after a Windows restart went to the queue until the next check (2026-12-12). Up to ~6.5 s when it sleeps.
REACH_TIMEOUTS = (1.5, 2, 3)


def watch_reachable(host):
    """looks_like_watch, tried again with longer waits before the watch counts as asleep"""
    del probe_errors[:]
    return any(looks_like_watch(host, t) for t in REACH_TIMEOUTS)


def find_tool_use(tpath, name, tool_input):
    """The id of the newest tool_use in the transcript with this tool name and input."""
    if not tpath:
        return None
    try:
        with open(tpath, "rb") as f:
            f.seek(max(0, os.path.getsize(tpath) - 2000000))
            lines = f.read().splitlines()
    except OSError:
        return None
    for line in reversed(lines):
        if b"tool_use" not in line:
            continue
        try:
            msg = json.loads(line).get("message") or {}
        except ValueError:
            continue
        content = msg.get("content")
        if not isinstance(content, list):
            continue
        for c in content:
            if isinstance(c, dict) and c.get("type") == "tool_use" and c.get("name") == name and \
                    c.get("input") == tool_input:
                return c.get("id")
    return None


def permission():
    """PermissionRequest hook with no time limit. Claude Code shows its own prompt in the
    terminal at the same time; whichever is answered first wins, and Claude Code ends this
    process then. 1. The watch directly (Wi-Fi, MCP server on): the question appears at
    once; the watch closes it when this connection closes. 2. Otherwise, or when the watch
    gave up waiting (150 s): the queue - the watch brings it on its next check; the queue
    withdraws it when this process ends. Prints a decision, or {} (= the terminal decides)."""
    raw = sys.stdin.buffer.read()
    try:
        inp = json.loads(raw or b"{}")
    except ValueError:
        inp = {}
    # Claude Code does NOT end this hook when the prompt is answered in the terminal
    # (seen 2026-11-29). So watch for it: the transcript gets a tool_result for this tool
    # call (allowed and run, or denied), or Claude Code itself is gone -> end; the queue
    # then withdraws the question and the watch closes it.
    ppid = os.getppid()
    tpath = inp.get("transcript_path") or ""
    tool_id = find_tool_use(tpath, inp.get("tool_name"), inp.get("tool_input"))
    try:
        start = os.path.getsize(tpath) if tpath else 0
    except OSError:
        start = 0

    def resolved_watch():
        pos = start
        # on Windows a process keeps its parent's id after the parent ends: ask whether it still runs
        while os.getppid() == ppid and (os.name != "nt" or alive(ppid)):
            time.sleep(1)
            try:
                with open(tpath, "rb") as f:
                    f.seek(pos)
                    new = f.read()
            except OSError:
                continue
            pos += len(new)
            # only OUR tool call's result counts: with no id found, any tool_result (a parallel
            # tool, a sub-agent) would withdraw an unanswered question - then rely on the process
            # ending and on an interrupted request only
            if (tool_id and tool_id.encode() in new and b"tool_result" in new) or b"[Request interrupted" in new:
                log("permission: answered in the terminal - withdrawn")
                os._exit(0)
        os._exit(0)
    threading.Thread(target=resolved_watch, daemon=True).start()
    host, tok = watch_host(), token()
    if not tok:
        spawn_autopair()  # no token yet: pair in the background (Allow on the watch); the terminal asks now
    if host and tok and not watch_reachable(host):
        log("permission: %s does not answer like the watch (%s) - to the queue" % (host, "; ".join(probe_errors)))
        host = ""
    if host and tok:
        import http.client
        t0 = time.time()
        try:
            wbody = watch_request(inp)
            for attempt in (0, 1):
                c = http.client.HTTPConnection(host, 80, timeout=3)
                c.connect()
                c.sock.settimeout(None)  # connected: wait as long as the watch shows the question
                nonce = os.urandom(16).hex()  # the watch signs its reply with it: a reply made up by another device fails
                qpath, auth = watch_auth(tok, "/hook/permission", wbody)  # signed: the token stays on this Mac
                c.request("POST", qpath, wbody, {
                    "Authorization": auth, "Content-Type": "application/json", "X-MCPWatch-Nonce": nonce,
                    "X-Claude-Entrypoint": os.environ.get("CLAUDE_CODE_ENTRYPOINT", "unknown")})
                r = c.getresponse()
                body = r.read(65536)
                if attempt or not watch_clock(tok, auth, r.status, body, r.getheader("X-MCPWatch-Sig")):
                    break
            reason = r.getheader("X-MCPWatch-Reason") or ""
            signed = hook_reply_ok(tok, nonce, reason, body, r.getheader("X-MCPWatch-Sig"))
            # the watch's web server was held for this long (one request at a time): to match other waits
            log("permission: watch held %s-%s (%.0f s), HTTP %s %s" % (
                time.strftime("%H:%M:%S", time.localtime(t0)), time.strftime("%H:%M:%S"), time.time() - t0,
                r.status, reason))
            if r.status == 200 and not signed:
                # not the watch's reply (or firmware before 2026-12-10): no decision from it; ask through the signed queue
                log("permission: the watch's reply is not signed - ignored, to the queue")
            elif r.status == 200 and reason != "timeout":
                print(json.dumps(hook_decision(body)))  # allow / deny, or {} (Ask in terminal / Buddy)
                return
            if r.status == 401:
                spawn_autopair()  # the watch has another token (New token): pair again in the background
            log("permission: watch %s %s - to the queue" % (r.status, reason or ""))
        except OSError as e:
            log("permission: watch not reachable (%s) - to the queue" % e)
    buttons = ["Allow", "Deny", "Ask in terminal"]
    try:
        ans = post_ask({"type": "choice", "message": permission_message(inp), "buttons": buttons,
                        "timeout_s": PERMISSION_WAIT_S, "pid": os.getpid()})
    except Exception as e:
        log("permission: queue error: %s" % e)
        print("{}")
        return
    if ans.get("status") != "answered" or ans.get("index") == 2:
        print("{}")
        return
    decision = {"behavior": "allow"} if ans["index"] == 0 else {
        "behavior": "deny", "message": "The user denied this on the watch."}
    print(json.dumps({"hookSpecificOutput": {"hookEventName": "PermissionRequest", "decision": decision}},
                     ensure_ascii=False))


EVENT_KEYS = ("description", "command", "file_path", "notebook_path", "url", "query", "pattern", "prompt")


def hook_event():
    """Windows' Claude Code status hook (macOS: watch_event.sh): no token yet -> pairing in the background; else
    the event goes to `event` in a detached process, so Claude Code never waits for the network."""
    data = sys.stdin.buffer.read()
    if not token():
        spawn_autopair()
        return
    if os.environ.get("MCPWATCH_HOST") or os.path.exists(os.path.join(HOME, ".mcpwatch_ip")):
        spawn_bg([gui_python(), "-I", os.path.abspath(__file__), "event"], data)


def event():
    """watch_event.sh's sender (Claude Code's status hooks): only the fields the watch shows (main/cli_status.c),
    long texts cut, signed (the token stays on this Mac). Prints nothing; the hook does not wait for it."""
    try:
        e = json.load(sys.stdin)
    except ValueError:
        return
    if not isinstance(e, dict):
        return
    ti = e.get("tool_input") if isinstance(e.get("tool_input"), dict) else {}
    o = {k: e[k][:400] for k in ("hook_event_name", "tool_name", "prompt", "message") if isinstance(e.get(k), str)}
    if ti:
        o["tool_input"] = {k: ti[k][:400] for k in EVENT_KEYS if isinstance(ti.get(k), str)}
    host = watch_host()
    if not host or not token() or not watch_reachable(host):
        return
    try:
        r, _ = watch_post(host, "/hook/event", json.dumps(o).encode(), {
            "X-Claude-Entrypoint": os.environ.get("CLAUDE_CODE_ENTRYPOINT", "unknown")}, timeout=3)
    except OSError:
        return
    if r.status == 401:
        autopair()  # the watch refused the token (New token on the watch): pair again


def find_watch_host(given=None):
    """The watch's address for pairing: the one given, else ~/.mcpwatch_ip, else a scan of this Mac's
    /24 network - each address asked without the token (only the watch says "token required")."""
    # a computer that has not talked to the watch for a while may need several tries before the first answer: the
    # watch's Wi-Fi power save misses some address (ARP) queries, and Windows then waits before asking again
    # (measured 2026-12-11 on a Windows PC: first answer after 3 tries of 2 s, or not within 12 s)
    for h in ([given] if given else []) + [watch_host()]:
        if h and any(looks_like_watch(h, 3) for _ in range(5)):
            return h
    if given:
        return None
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.connect(("192.0.2.1", 9))  # no packet is sent: only picks the local address
        prefix = s.getsockname()[0].rsplit(".", 1)[0]
        s.close()
    except OSError:
        return None
    import concurrent.futures
    print("Looking for the watch on %s.0/24 ..." % prefix)
    ips = ["%s.%d" % (prefix, i) for i in range(1, 255)]
    with concurrent.futures.ThreadPoolExecutor(max_workers=64) as ex:
        for ip, ok in zip(ips, ex.map(lambda h: looks_like_watch(h, 1.2), ips)):
            if ok:
                return ip
    return None


def write_private(path, text):
    tmp = path + ".tmp"
    fd = os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "w", encoding="utf-8") as f:
        f.write(text)
    os.chmod(tmp, 0o600)
    os.replace(tmp, path)


def gui_python():
    """Windows: pythonw.exe next to python.exe (no console window for a background process)."""
    if IS_WIN:
        w = os.path.join(os.path.dirname(sys.executable), "pythonw.exe")
        if os.path.exists(w):
            return w
    return sys.executable


def spawn_bg(args, data=None):
    """Starts args in the background, detached (nobody waits for it; it outlives the caller), with data on its
    stdin when given. macOS: a new session. Windows: no console, its own process group, and out of the caller's
    job when the job allows it (Claude Code ending a hook must not end what the hook started)."""
    kw = {"stdin": subprocess.PIPE if data is not None else subprocess.DEVNULL,
          "stdout": subprocess.DEVNULL, "stderr": subprocess.DEVNULL}
    if IS_WIN:
        flags = subprocess.CREATE_NEW_PROCESS_GROUP | subprocess.CREATE_NO_WINDOW
        tries = [flags | 0x01000000, flags]  # CREATE_BREAKAWAY_FROM_JOB, refused when the job forbids it
    else:
        kw["start_new_session"] = True
        tries = [0]
    for f in tries:
        try:
            p = subprocess.Popen(args, creationflags=f, **kw) if IS_WIN else subprocess.Popen(args, **kw)
            break
        except OSError:
            p = None
    if p and data is not None:
        try:
            p.stdin.write(data)
            p.stdin.close()
        except OSError:
            pass
    return p


def powershell(script, env, wait=False):
    """Windows: a PowerShell snippet; the texts go in as environment variables, so no quoting issues."""
    args = ["powershell.exe", "-NoProfile", "-NonInteractive", "-WindowStyle", "Hidden", "-Command", script]
    full = dict(os.environ, **env)
    if wait:
        return subprocess.run(args, env=full, capture_output=True, text=True, encoding="utf-8", errors="replace",
                              creationflags=subprocess.CREATE_NO_WINDOW)
    subprocess.Popen(args, env=full, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                     stderr=subprocess.DEVNULL, creationflags=subprocess.CREATE_NO_WINDOW)


def mac_notify(title, text):
    """A desktop notification, built in: macOS Notification Center (osascript; the texts go in as arguments),
    Windows a balloon / toast from the notification area (PowerShell, Windows Forms)."""
    try:
        if IS_WIN:
            powershell("Add-Type -AssemblyName System.Windows.Forms; Add-Type -AssemblyName System.Drawing; "
                       "$n = New-Object System.Windows.Forms.NotifyIcon; "
                       "$n.Icon = [System.Drawing.SystemIcons]::Information; $n.Visible = $true; "
                       "$n.ShowBalloonTip(10000, $env:MCPW_TITLE, $env:MCPW_TEXT, 'Info'); "
                       "Start-Sleep -Seconds 11; $n.Dispose()", {"MCPW_TITLE": title, "MCPW_TEXT": text})
            return
        subprocess.Popen(["osascript", "-e", "on run argv", "-e",
                          "display notification (item 2 of argv) with title (item 1 of argv)", "-e", "end run",
                          title, text], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    except OSError:
        pass


def ask_update(text):
    """A two-button question on the desktop (Update / Not now, Not now the default). -> True for Update."""
    try:
        if IS_WIN:
            r = powershell("Add-Type -AssemblyName System.Windows.Forms; "
                           "[System.Windows.Forms.MessageBox]::Show($env:MCPW_TEXT, 'MCPWatch', 'YesNo', "
                           "'Question', 'Button2')", {"MCPW_TEXT": text + "\n\nYes = Update, No = Not now"},
                           wait=True)
            return r.stdout.strip() == "Yes"
        r = subprocess.run(["osascript", "-e", "on run argv", "-e", 'display dialog (item 1 of argv) buttons '
                            '{"Update", "Not now"} default button "Not now" giving up after 120', "-e", "end run",
                            text], capture_output=True, text=True, encoding="utf-8", errors="replace")
        return r.stdout.strip().startswith("button returned:Update,")
    except OSError:
        return False


def mac_name():
    try:
        n = os.environ.get("COMPUTERNAME", "") if IS_WIN else \
            subprocess.run(["scutil", "--get", "ComputerName"], capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=5).stdout.strip()
    except (OSError, subprocess.SubprocessError):
        n = ""
    return n or socket.gethostname()


OLD_FIRMWARE = ("The watch's firmware is older than these helpers (they sign their requests; it does not know how): "
                "update the watch from the install page, https://suleymangunel.github.io/MCPWatch/install/ (keep "
                "the settings)")


def pair_request(host, code):
    """POST /pair: the watch asks "Pair this computer?" and waits up to 60 s for Allow. -> (status, body)"""
    import http.client
    c = http.client.HTTPConnection(host, 80, timeout=75)
    c.request("POST", "/pair", json.dumps({"name": mac_name(), "code": code}).encode(),
              {"Content-Type": "application/json"})
    r = c.getresponse()
    try:
        body = json.loads(r.read() or b"{}")
    except ValueError:
        body = {}
    return r.status, body


def save_pairing(tok, ip):
    """~/.mcpwatch_token (600, never printed; a different old one kept as .old) and ~/.mcpwatch_ip."""
    old = token()
    if old and old != tok:
        write_private(TOKEN_FILE + ".old", old + "\n")
    write_private(TOKEN_FILE, tok + "\n")
    with open(os.path.join(HOME, ".mcpwatch_ip"), "w", encoding="utf-8") as f:
        f.write(ip + "\n")
    return bool(old and old != tok)


BRIDGE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "watch_mcp_bridge.py")


def claude_code_add(ip=None, tok=None):
    """(Re)adds the watch to Claude Code (user scope) through the local bridge, like Claude Desktop: the bridge
    reads ~/.mcpwatch_token and finds the watch itself, so no token goes into Claude Code's settings or onto a
    command line, and notify / ask_* reach a sleeping watch through the queue. -> (ok, message)"""
    config_dir = os.environ.get("CLAUDE_CONFIG_DIR")
    config = os.path.join(config_dir, ".claude.json") if config_dir else os.path.join(HOME, ".claude.json")
    desired = {"type": "stdio", "command": PY, "args": ["-I", BRIDGE]}
    try:
        with open(config, encoding="utf-8-sig") as f:
            old = json.load(f).get("mcpServers", {}).get("watch")
    except FileNotFoundError:
        old = None
    except (OSError, ValueError, AttributeError):
        return False, "Could not read the existing Claude Code configuration."

    if isinstance(old, dict) and old in (desired, dict(desired, env={})):
        return True, "Already configured."
    command = [shutil.which("claude") or "claude", "mcp"]  # Windows: claude.exe or an npm claude.cmd
    backup = None
    try:
        if old is not None:
            # Keep the original entry recoverable even if this process is interrupted.
            with tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", prefix=".mcpwatch-watch-before-bridge-",
                                             dir=HOME, delete=False) as f:
                backup = f.name
                json.dump(old, f)
                f.flush()
                os.fsync(f.fileno())
            removed = subprocess.run(command + ["remove", "watch", "-s", "user"], capture_output=True)
            if removed.returncode:
                return False, "Could not remove the existing user registration. Backup: " + backup
        added = subprocess.run(command + ["add", "--scope", "user", "watch", "--", PY, "-I", BRIDGE],
                               capture_output=True)
        if added.returncode == 0:
            return True, "Bridge registered."
    except OSError:
        if not backup:
            return False, "Could not register the bridge."
    if backup:
        try:
            restored = subprocess.run(command + ["add-json", "--scope", "user", "watch", "-"],
                                      input=json.dumps(old), text=True, encoding="utf-8", errors="replace", capture_output=True)
            if restored.returncode == 0:
                return False, "Bridge registration failed. Previous entry restored."
        except OSError:
            pass
        return False, "Bridge registration failed. Previous entry backup: " + backup
    return False, "Could not register the bridge."


def claude_code_uses_bridge():
    """Claude Code's watch server is this bridge (then a new token needs nothing in Claude Code)"""
    try:
        out = subprocess.run([shutil.which("claude") or "claude", "mcp", "list"], capture_output=True, text=True, encoding="utf-8", errors="replace",
                             timeout=60).stdout
    except (OSError, subprocess.SubprocessError):
        return False
    return any(l.startswith("watch:") and "watch_mcp_bridge.py" in l for l in out.splitlines())


def token_works(host):
    """True when the watch accepts the token in ~/.mcpwatch_token."""
    import http.client
    tok = token()
    if not tok:
        return False
    try:
        r, _ = watch_post(host, "/mcp", b'{"jsonrpc":"2.0","id":1,"method":"ping"}')
        return r.status == 200
    except OSError:
        return False


def signed_refused(host):
    """True only when the watch answers a signed ping with 401 (not on a lost connection): after a fresh pairing
    that means a firmware that does not know signed requests."""
    try:
        r, _ = watch_post(host, "/mcp", b'{"jsonrpc":"2.0","id":1,"method":"ping"}')
        return r.status == 401
    except OSError:
        return False


def pair(args):
    """By hand: gets the MCP token from the watch (it asks "Pair this computer?" with the code printed here);
    Allow -> ~/.mcpwatch_token and ~/.mcpwatch_ip. --claude-code also (re)adds the watch to Claude Code."""
    import secrets
    claude_code = "--claude-code" in args
    args = [a for a in args if a != "--claude-code"]
    host = find_watch_host(args[0] if args else None)
    if not host:
        sys.exit("The watch was not found. Wake it, switch MCP > Server on, and give its address "
                 "(MCP > Connection):  watch_queue.py pair <watch-ip>")
    code = "%06d" % secrets.randbelow(1000000)
    print("Watch at %s. On the watch: \"Pair this computer?\" - press Allow if it shows the code  %s" % (host, code))
    try:
        status, body = pair_request(host, code)
    except OSError as e:
        sys.exit("Pairing failed: %s" % e)
    if status == 404:  # a watch from before 2026-12-05 has no /pair
        sys.exit(OLD_FIRMWARE)
    if status != 200 or not body.get("token"):
        sys.exit("Not paired: %s" % (body.get("error") or "HTTP %d" % status))
    ip = body.get("ip") or host
    kept_old = save_pairing(body["token"], ip)
    if signed_refused(ip):
        sys.exit("Paired, but the watch still refuses the signed requests. " + OLD_FIRMWARE)
    print("Paired. The token is in ~/.mcpwatch_token (not shown)%s; the watch's address in ~/.mcpwatch_ip."
          % (", the old one in ~/.mcpwatch_token.old" if kept_old else ""))
    if claude_code:
        ok, msg = claude_code_add(ip, body["token"])
        print("Claude Code: the watch MCP server (through the local bridge) was %s." % ("added" if ok else "NOT added (%s)" % msg))
    else:
        print("Claude Code: run this command again with --claude-code, or\n  claude mcp add --scope user watch -- "
              "%s -I %s" % (PY, BRIDGE))


PAIR_STATE = os.path.join(HOME, ".mcpwatch_pair.json")
PAIR_LOCK = os.path.join(HOME, ".mcpwatch_pair.lock")


def spawn_autopair():
    """Starts `watch_queue.py autopair` in the background (nobody waits for it)."""
    spawn_bg([gui_python(), "-I", os.path.abspath(__file__), "autopair"])


def autopair():
    """Pairing without a command (2026-12-05): started in the background by the hooks and the Claude
    Desktop bridge when ~/.mcpwatch_token is missing or the watch refuses it (401). The code is shown
    as a macOS notification; the only step left is Allow on the watch. One at a time (a lock file),
    and not again for 2 min when the watch was not found, 10 min after Deny or no answer."""
    import secrets
    now = time.time()
    try:
        state = json.load(open(PAIR_STATE, encoding="utf-8"))
    except (OSError, ValueError):
        state = {}
    if now < state.get("next", 0):
        return
    try:
        fd = os.open(PAIR_LOCK, os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o600)
    except FileExistsError:
        try:
            if now - os.path.getmtime(PAIR_LOCK) < 120:
                return  # another one is pairing
            os.remove(PAIR_LOCK)  # left behind
            fd = os.open(PAIR_LOCK, os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o600)
        except OSError:
            return
    os.write(fd, str(os.getpid()).encode())
    os.close(fd)

    def later(seconds, why):
        state.update(next=time.time() + seconds, last=why)
        try:
            write_private(PAIR_STATE, json.dumps(state))
        except OSError:
            pass
        log("autopair: %s (next try in %d s)" % (why, seconds))

    try:
        host = find_watch_host()
        if not host:
            return later(120, "watch not found")
        if token_works(host):
            return later(0, "token already works")
        code = "%06d" % secrets.randbelow(1000000)
        mac_notify("MCPWatch: pair this computer", "Press Allow on the watch if it shows %s" % code)
        log("autopair: asking the watch at %s (code shown as a notification)" % host)
        try:
            status, body = pair_request(host, code)
        except OSError as e:
            return later(120, "pairing failed: %s" % e)
        if status == 404:  # a watch from before 2026-12-05 has no /pair
            mac_notify("MCPWatch: update the watch", OLD_FIRMWARE)
            return later(3600, "the watch has no /pair: old firmware")
        if status != 200 or not body.get("token"):
            mac_notify("MCPWatch", "Not paired: %s" % (body.get("error") or "HTTP %d" % status))
            return later(600, "not paired: %s" % (body.get("error") or status))
        ip = body.get("ip") or host
        save_pairing(body["token"], ip)
        if signed_refused(ip):  # paired, still 401: a watch from before 2026-12-11 wants the token, not a signature
            mac_notify("MCPWatch: update the watch", OLD_FIRMWARE)
            return later(3600, "paired, but signed requests are refused: old firmware")
        later(0, "paired with %s" % ip)
        mac_notify("MCPWatch", "Paired: the token is in ~/.mcpwatch_token")
        if shutil.which("claude") and not claude_code_uses_bridge():
            # through the bridge Claude Code reads the new token by itself: nothing to ask. Otherwise offer the
            # switch; "Not now" is the default (Return changes nothing), only a click on Update changes it
            if ask_update("MCPWatch is paired. Connect Claude Code to the watch through the local bridge (no token "
                          "in its settings; messages reach a sleeping watch)?"):
                ok, msg = claude_code_add(ip, body["token"])
                mac_notify("MCPWatch", "Claude Code updated" if ok else "Claude Code NOT updated: %s" % msg)
                log("autopair: Claude Code %s" % ("updated" if ok else "not updated: " + msg))
    finally:
        try:
            os.remove(PAIR_LOCK)
        except OSError:
            pass


def main():
    utf8_stdio()
    cmd = sys.argv[1] if len(sys.argv) > 1 else "status"
    if cmd == "serve":
        serve()
    elif cmd == "hook":
        hook()
    elif cmd == "permission":
        permission()
    elif cmd == "pair":
        pair(sys.argv[2:])
    elif cmd == "autopair":
        autopair()
    elif cmd == "event":
        event()
    elif cmd == "hook-event":
        hook_event()
    elif cmd == "ask":
        msg, buttons = sys.argv[2], sys.argv[3:] or ["Yes", "No"]
        print(json.dumps(post_ask({"type": "choice", "message": msg, "buttons": buttons, "timeout_s": 600}),
                         ensure_ascii=False))
    elif cmd == "notify":
        args = sys.argv[2:]
        quiet = "--quiet" in args
        sec = 15
        if "--seconds" in args:
            sec = int(args[args.index("--seconds") + 1])
        words = [a for i, a in enumerate(args) if a != "--quiet" and a != "--seconds" and
                 (i == 0 or args[i - 1] != "--seconds")]
        print(json.dumps(post_ask({"type": "notify", "message": " ".join(words), "quiet": quiet, "seconds": sec}),
                         ensure_ascii=False))
    elif cmd == "status":
        load()
        prune()
        print("server:", "running" if running() else "stopped")
        for q in queue:
            print(q["id"], "answered" if q.get("answer") else "waiting",
                  int(q["expires"] - time.time()), "s left:", q["message"].replace("\n", " | ")[:80])
    else:
        print(__doc__)


if __name__ == "__main__":
    main()
