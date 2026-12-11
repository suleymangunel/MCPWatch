#!/usr/bin/env python3
"""watch_mcp_bridge: Claude Desktop <-> the watch's MCP server (stdio -> HTTP bridge).

Claude Desktop starts local MCP servers as programs and talks JSON-RPC over
stdin/stdout (one message per line). The watch speaks MCP over HTTP on the home
network (http://<ip>/mcp, Bearer token). This bridge forwards between the two.
Python standard library only: nothing to install.

- The token is read from ~/.mcpwatch_token (the same token the watch uses).
- The watch is found by itself: the last known address first (~/.mcpwatch_ip), then a
  quick scan of the local /24 network. A changed IP needs no settings change.
- initialize is answered here, so Claude Desktop connects even while the watch is
  asleep; tools/list then comes from the last successful list (~/.mcpwatch_tools.json)
  and tool calls answer "watch not reachable" until it is awake again.
- Live listening plays on the Mac itself: live_listen_start also starts watch_listen
  (the Swift player next to this file) with the watch's address and PIN, and
  live_listen_stop ends it. The tool descriptions and results are rewritten so
  Claude Desktop does not send the user to a browser.
- Logs go to stderr (Claude Desktop keeps them in ~/Library/Logs/Claude/mcp-server-watch.log).
"""
import concurrent.futures
import json
import os
import socket
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.request

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import watch_queue as wq  # noqa: E402  (the Mac queue: messages for a sleeping watch)

HOME = os.path.expanduser("~")
TOKEN_FILE = os.path.join(HOME, ".mcpwatch_token")
IP_FILE = os.path.join(HOME, ".mcpwatch_ip")
TOOLS_FILE = os.path.join(HOME, ".mcpwatch_tools.json")
CALL_TIMEOUT = 700     # ask_choice / ask_text wait up to 600 s for the user
PROBE_TIMEOUT = 1.2
PLAYER = os.path.join(os.path.dirname(os.path.abspath(__file__)), "watch_listen")
# the Swift player is macOS only. Windows (2026-12-11, ROADMAP 4): live_listen_start opens the watch's Walkie page in
# the default browser instead (it plays the sound there, after the PIN), and the tool texts stay the watch's own
MAC_PLAYER = not wq.IS_WIN
PLAYER_LOG = os.path.join(HOME, ".mcpwatch_listen.log")
player = None  # the running watch_listen process

LIVE_START_DESC = ("Switch the watch microphone on and play it live on this Mac's speaker (the Mac player "
                   "starts by itself - no browser needed, do not suggest one). Silent on the watch: no "
                   "question, no sound, no vibration, the screen stays off (field use, e.g. wildlife). "
                   "Stops by itself after 'minutes' (default 30, 0 = until live_listen_stop). The watch "
                   "stays awake while listening: battery drains faster.")
LIVE_STOP_DESC = "Switch the watch microphone off and stop the playback on this Mac."

INSTRUCTIONS = ("The user's ESP32-S3 wrist watch (reached on the home network). ask_choice / ask_text ask "
                "the user something on the watch and wait for the answer; live_listen_start / live_listen_stop "
                "switch the watch microphone on/off; " + ("the sound plays on this Mac's speaker by itself (no "
                "browser)" if MAC_PLAYER else "the watch's Walkie page opens in the browser here and plays it "
                "(the PIN is in the result)") + "; screenshot returns a picture of the watch screen, silently; notify tells the user "
                "something without waiting for an answer; motion reads the accelerometer; battery reads the "
                "battery. When the watch is asleep (or its MCP server is off), notify, ask_choice and ask_text "
                "still work: they wait in a queue on this computer for up to 24 hours and the watch shows them at "
                "its next check - notify returns at once with status queued, a question waits for the answer. "
                "The other tools need the watch awake.")

QUEUE_WAIT_S = 86400       # a message for a sleeping watch waits this long in the Mac queue (the user's choice)
QUEUE_NOTIFY_SECONDS = 60  # a queued notification stays on the screen this long unless notify says otherwise:
                           # a timed wake-up comes when the user is not looking
QUEUE_NOTE = (" If the watch is asleep or its MCP server is off, this waits in the queue on the Mac for up to "
              "24 hours and the watch shows it at its next check.")

out_lock = threading.Lock()
ip_lock = threading.Lock()
watch_ip = None


def log(msg):
    print("[watch-bridge] " + msg, file=sys.stderr, flush=True)


def send(obj):
    line = json.dumps(obj, ensure_ascii=False)
    with out_lock:
        sys.stdout.write(line + "\n")
        sys.stdout.flush()


def token():
    try:
        return open(TOKEN_FILE).read().strip()
    except OSError:
        return ""


def what(payload):
    """'tools/call ask_choice', 'resources/read watch://screen', ... for the slow-request log"""
    if not isinstance(payload, dict):
        return "batch"
    p = payload.get("params") or {}
    return ("%s %s" % (payload.get("method", "?"), p.get("name") or p.get("uri") or "")).strip()


class Unsigned(Exception):
    """The answer did not carry the watch's signature for our nonce: not the watch's (or an old firmware)."""


def post(ip, payload, timeout, signed=False):
    t0 = time.time()
    try:
        return post_once(ip, payload, timeout, signed)
    finally:
        # with the watch's own "slow request" log: long here and nothing there = it waited in the watch's
        # web server queue (one request at a time); long on both = it waited inside (ask_* wait for you)
        if time.time() - t0 > 3:
            log("slow: %s took %.1f s (started %s)" % (what(payload), time.time() - t0,
                                                         time.strftime("%H:%M:%S", time.localtime(t0))))


def post_once(ip, payload, timeout, signed=False):
    """signed: the watch must sign its answer (X-MCPWatch-Nonce / X-MCPWatch-Sig, as the permission hook;
    claude-collab 31 E1) - for Codex's permission questions. An answer without it raises Unsigned."""
    tok = token()
    data = json.dumps(payload).encode()
    nonce = os.urandom(16).hex() if signed else None
    for attempt in (0, 1):
        # the request is signed (2026-12-11, claude-collab 33): the token itself never crosses the network
        qpath, auth = wq.watch_auth(tok, "/mcp", data)
        headers = {"Content-Type": "application/json", "Accept": "application/json, text/event-stream",
                   "Authorization": auth}
        if nonce:
            headers["X-MCPWatch-Nonce"] = nonce
        req = urllib.request.Request("http://%s%s" % (ip, qpath), data=data, headers=headers)
        try:
            r = urllib.request.urlopen(req, timeout=timeout)
            break
        except urllib.error.HTTPError as e:  # 401 "your clock is off", signed by the watch: sign again with its time
            if attempt or not wq.watch_clock(tok, auth, e.code, e.read(), e.headers.get("X-MCPWatch-Sig")):
                raise
            log("watch at %s: its clock differs from this Mac's by %.0f s - signing with its time" % (ip, wq.clock_offset))
    with r:
        raw = r.read()
        if nonce and not wq.hook_reply_ok(tok, nonce, "mcp", raw, r.headers.get("X-MCPWatch-Sig")):
            raise Unsigned()
        body = raw.decode("utf-8", "replace")
    if not body.strip():
        return None
    if body.lstrip().startswith("data:") or "\ndata:" in body:  # SSE form, just in case
        body = "\n".join(l[5:].strip() for l in body.splitlines() if l.startswith("data:"))
    return json.loads(body)


def is_watch(ip):
    try:
        r = post(ip, {"jsonrpc": "2.0", "id": 0, "method": "ping"}, PROBE_TIMEOUT)
        return isinstance(r, dict) and "result" in r
    except Exception:
        return False


def looks_like_watch(ip):
    """Without the token: the watch answers /mcp with 401 "token required". The scan asks this
    first, so the token goes only to an address that answers like the watch, not to every
    device on the network."""
    try:
        urllib.request.urlopen(urllib.request.Request(
            "http://%s/mcp" % ip, data=b"{}", headers={"Content-Type": "application/json"}), timeout=PROBE_TIMEOUT)
    except urllib.error.HTTPError as e:
        try:
            return e.code == 401 and e.read(64).strip() == b"token required"
        except Exception:
            return False
    except Exception:
        return False
    return False


def scan_probe(ip):
    return looks_like_watch(ip) and is_watch(ip)


def local_prefix():
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.connect(("192.0.2.1", 9))  # no packet is sent: only picks the local address
        ip = s.getsockname()[0]
        s.close()
        return ip.rsplit(".", 1)[0]
    except OSError:
        return None


SCAN_QUIET_S = 30  # after a /24 scan found nothing: no new scan this soon (the saved address is still tried)
last_miss = 0.0


def find_watch(force=False):
    """address of the watch, or None; last known address first, then a /24 scan"""
    global watch_ip, last_miss
    with ip_lock:
        if watch_ip and not force:
            return watch_ip
        cands = []
        try:
            cands.append(open(IP_FILE).read().strip())
        except OSError:
            pass
        for ip in cands:
            # the saved address too is asked without the token first: DHCP may have given it to another device
            if ip and looks_like_watch(ip) and is_watch(ip):
                watch_ip = ip
                return ip
        prefix = local_prefix()
        if not prefix:
            return None
        if time.time() - last_miss < SCAN_QUIET_S:  # a sleeping watch: every call used to scan twice (~16 s)
            return None
        log("looking for the watch on %s.0/24 ..." % prefix)
        with concurrent.futures.ThreadPoolExecutor(max_workers=64) as ex:
            ips = ["%s.%d" % (prefix, i) for i in range(1, 255)]
            for ip, ok in zip(ips, ex.map(scan_probe, ips)):
                if ok:
                    watch_ip = ip
                    try:
                        open(IP_FILE, "w").write(ip)
                    except OSError:
                        pass
                    log("watch found at " + ip)
                    return ip
        log("watch not found (asleep, Wi-Fi off, or its MCP server off)")
        last_miss = time.time()
        return None


# requests that change nothing on the watch: safe to send twice
SAFE_METHODS = ("ping", "tools/list", "resources/list", "resources/read", "prompts/list", "prompts/get")


def forward(msg, timeout, why=None, signed=False):
    """send to the watch; one retry after looking for it again (its IP may have changed).
    A tool call is sent again only when it never reached the watch (no connection, or the
    request could not be sent): after that, a lost answer must not run it twice (a second
    notify, the same question asked again). why (a dict) gets "not_delivered" when the watch
    certainly did not get the call (not found, no connection, MCP off, wrong token) and "lost"
    when it may have: only the first may go to the queue. signed: the answer must be the watch's own
    (post_once); one without the signature gives why "unsigned" and None - nothing from it is used."""
    global watch_ip
    if why is not None:
        why["reason"] = "not_delivered"
    for attempt in (0, 1):
        ip = find_watch(force=attempt == 1)
        if not ip:
            return None
        try:
            return post(ip, msg, timeout, signed)
        except Unsigned:
            log("watch at %s: answer not signed - ignored" % ip)
            if why is not None:
                why["reason"] = "unsigned"
            return None
        except urllib.error.HTTPError as e:  # the watch answered (401, 503 MCP off, ...): no retry
            log("watch at %s: HTTP %s" % (ip, e.code))
            if e.code == 401:
                spawn_autopair()  # another token on the watch: pair again (Allow on the watch)
            return None
        except urllib.error.URLError as e:   # connecting or sending failed: the watch did not get it
            log("watch at %s: %s" % (ip, e))
            watch_ip = None
        except (socket.timeout, ConnectionError, OSError, ValueError) as e:  # sent, the answer was lost
            log("watch at %s: %s (after sending)" % (ip, e))
            watch_ip = None
            if msg.get("method") not in SAFE_METHODS:
                if why is not None:
                    why["reason"] = "lost"
                return None
    return None


def describe(tools):
    """the bridge's own words for some tools: live listening plays on the Mac; notify / ask_* also work through
    the queue while the watch sleeps"""
    for t in tools:
        if t.get("name") == "live_listen_start":
            t["description"] = LIVE_START_DESC if MAC_PLAYER else t.get("description", "")
        elif t.get("name") == "live_listen_stop":
            t["description"] = LIVE_STOP_DESC if MAC_PLAYER else t.get("description", "")
        elif t.get("name") in ("notify", "ask_choice", "ask_text") and QUEUE_NOTE not in t.get("description", ""):
            t["description"] = t.get("description", "") + QUEUE_NOTE


def tool_result(msg_id, out, error=False):
    r = {"content": [{"type": "text", "text": json.dumps(out, ensure_ascii=False)}], "structuredContent": out}
    if error:
        r["isError"] = True
    return {"jsonrpc": "2.0", "id": msg_id, "result": r}


def via_queue(msg, msg_id):
    """notify / ask_choice / ask_text for a watch that cannot be reached now: through the Mac queue (it waits
    there up to QUEUE_WAIT_S and the watch shows it at its next check). None for the other tools."""
    p = msg.get("params") or {}
    name, a = p.get("name"), p.get("arguments") or {}
    message = str(a.get("message", "")).strip()
    if name not in ("notify", "ask_choice", "ask_text"):
        return None
    if not message:
        return tool_result(msg_id, {"status": "error", "error": "message is empty"}, True)
    try:
        if name == "notify":
            seconds = a.get("seconds", QUEUE_NOTIFY_SECONDS)
            ans = wq.post_ask({"type": "notify", "from_codex": a.get("from_codex") is True, "message": message, "quiet": bool(a.get("quiet")),
                               "seconds": seconds if isinstance(seconds, int) else QUEUE_NOTIFY_SECONDS,
                               "timeout_s": QUEUE_WAIT_S})
            log("watch asleep: notify queued (%s)" % ans.get("id"))
            return tool_result(msg_id, {"status": "queued", "via": "queue", "id": ans.get("id"),
                                        "note": "The watch is asleep: it shows this at its next check (within "
                                                "24 hours, or it is dropped)."})
        req = {"from_codex": a.get("from_codex") is True, "message": message, "timeout_s": QUEUE_WAIT_S, "pid": os.getpid()}  # the bridge gone: withdrawn
        # keep the requested screen time apart from the queue lifetime (added by Codex)
        default = 120 if name == "ask_choice" else 300
        timeout = a.get("timeout_seconds", default)
        req["screen_timeout_s"] = max(5, min(600, timeout)) if type(timeout) is int else default
        if name == "ask_choice":
            # the watch's button checks, before an offline question is queued (added by Codex)
            buttons = a.get("buttons")
            if (not isinstance(buttons, list) or not 1 <= len(buttons) <= 4
                    or not all(isinstance(b, str) and b for b in buttons)):
                return tool_result(msg_id, {"status": "error", "error": "Expected 1-4 nonempty button labels."}, True)
            req.update({"type": "choice", "buttons": buttons})
        else:
            req.update({"type": "text", "placeholder": str(a.get("placeholder", ""))})
        log("watch asleep: %s queued, waiting for the answer (up to 24 h)" % name)
        ans = wq.post_ask(req)  # blocks until answered, withdrawn or 24 h
    except (OSError, ValueError) as e:
        return tool_result(msg_id, {"status": "error", "error": "the queue on this Mac is not running: %s" % e}, True)
    st = ans.get("status")
    out = {"status": st if st in ("answered", "timeout") else "cancelled", "via": "queue"}
    if st == "answered" and name == "ask_choice":
        out.update({"button": ans.get("button"), "index": ans.get("index")})
    elif st == "answered":
        out["text"] = ans.get("text")
    return tool_result(msg_id, out)


def stop_player():
    global player
    if player and player.poll() is None:
        player.terminate()
        try:
            player.wait(3)
        except subprocess.TimeoutExpired:
            player.kill()
        log("Mac player stopped")
    player = None


def start_player(ip, pin):
    global player
    stop_player()
    try:
        player = subprocess.Popen([PLAYER, ip], env=dict(os.environ, MCPWATCH_PIN=pin), stdout=open(PLAYER_LOG, "a"), stderr=subprocess.STDOUT,
                                  stdin=subprocess.DEVNULL)
        log("Mac player started (%s)" % ip)
        return True
    except OSError as e:
        log("Mac player could not start: %s" % e)
        return False


def live_result(r, name, msg_id):
    """live_listen_*: start/stop the Mac player and say so (no browser URL / PIN)"""
    try:
        inner = json.loads(r["result"]["content"][0]["text"])
    except (KeyError, IndexError, TypeError, ValueError):
        return r
    if not MAC_PLAYER:  # Windows: the watch's answer as it is (listen URL and PIN), and the page opened here
        if name == "live_listen_start" and inner.get("status") == "started" and inner.get("listen_url"):
            try:
                import webbrowser
                webbrowser.open(inner["listen_url"])
                log("Walkie page opened in the browser")
            except Exception as e:  # noqa: BLE001  (a missing browser must not break the tool)
                log("browser could not open: %s" % e)
        return r
    if name == "live_listen_start" and inner.get("status") == "started":
        url = inner.get("listen_url", "")
        ip = url.split("//", 1)[-1].split("/", 1)[0]
        ok = start_player(ip, inner.get("pin", ""))
        out = {"status": "started", "playing": "on this Mac's speaker" if ok else "Mac player failed to start"}
        for k in ("stops_after_minutes", "stops"):
            if k in inner:
                out[k] = inner[k]
    elif name == "live_listen_stop":
        stop_player()
        out = {"status": "stopped", "playing": "off"}
    else:
        return r
    return {"jsonrpc": "2.0", "id": msg_id,
            "result": {"content": [{"type": "text", "text": json.dumps(out, ensure_ascii=False)}]}}


def unreachable(msg_id, method):
    if method == "tools/call":  # a normal tool result, so Claude can tell the user
        send({"jsonrpc": "2.0", "id": msg_id, "result": {"isError": True, "content": [{"type": "text", "text":
             "The watch is not reachable: it must be awake, on Wi-Fi, with MCP > Server on."}]}})
    else:
        send({"jsonrpc": "2.0", "id": msg_id, "error": {"code": -32000, "message": "watch not reachable"}})


client_is_codex = False


def handle(msg):
    global client_is_codex
    method, msg_id = msg.get("method"), msg.get("id")
    if method == "initialize":  # answered here: Claude Desktop connects even if the watch sleeps
        info = (msg.get("params") or {}).get("clientInfo") or {}
        client_is_codex = "codex" in str(info.get("name", "")).lower()
        pv = (msg.get("params") or {}).get("protocolVersion")
        if pv not in ("2025-06-18", "2025-03-26", "2024-11-05"):  # the versions the watch speaks
            pv = "2025-06-18"
        send({"jsonrpc": "2.0", "id": msg_id, "result": {
            "protocolVersion": pv, "capabilities": {"tools": {}, "resources": {}, "prompts": {}},
            "serverInfo": {"name": "watch-bridge", "version": "1.0"}, "instructions": INSTRUCTIONS}})
        threading.Thread(target=find_watch, daemon=True).start()  # look for it meanwhile
        return
    if msg_id is None:  # notification: nothing to answer
        if method and not method.startswith("notifications/"):
            forward(msg, 5)
        return
    if method == "ping":
        send({"jsonrpc": "2.0", "id": msg_id, "result": {}})
        return
    if method == "tools/call" and (msg.get("params") or {}).get("name") == "live_listen_stop":
        stop_player()  # the Mac player goes off even if the watch cannot be reached
    if method == "tools/call" and (msg.get("params") or {}).get("name") in ("notify", "ask_choice", "ask_text"):
        msg["params"].setdefault("arguments", {})["from_codex"] = client_is_codex
    why = {}
    r = forward(msg, CALL_TIMEOUT if method == "tools/call" else 10, why)
    if r is None and method == "tools/call" and why.get("reason") == "not_delivered":
        q = via_queue(msg, msg_id)  # notify / ask_*: to the Mac queue, the watch shows it at its next check
        if q is not None:
            send(q)
            return
    if method == "tools/list":
        if r and "result" in r:
            describe(r["result"].get("tools", []))
            try:
                json.dump(r["result"], open(TOOLS_FILE, "w"))  # for when the watch sleeps
            except OSError:
                pass
        else:
            try:
                r = {"jsonrpc": "2.0", "id": msg_id, "result": json.load(open(TOOLS_FILE))}
                describe(r["result"].get("tools", []))  # a list saved by an older bridge has the old texts
                log("watch asleep: tools from the last list")
            except (OSError, ValueError):
                r = None
    if r is None:
        unreachable(msg_id, method)
        return
    r["id"] = msg_id
    if method == "tools/call":
        name = (msg.get("params") or {}).get("name", "")
        if name.startswith("live_listen_"):
            r = live_result(r, name, msg_id)
    send(r)


def spawn_autopair():
    """Pairing in the background (watch_queue.py autopair: the code as a notification, Allow on the
    watch); it does nothing when a pairing runs or was refused a moment ago."""
    wq.spawn_autopair()


def main():
    log("started (token %s)" % ("found" if token() else "MISSING: " + TOKEN_FILE))
    if not token():
        spawn_autopair()
    for line in sys.stdin:
        line = line.strip()
        if not line:
            continue
        try:
            msg = json.loads(line)
        except ValueError:
            log("not JSON: " + line[:80])
            continue
        # every request in its own thread: a question waiting on the watch does not
        # hold up anything else
        threading.Thread(target=handle, args=(msg,), daemon=True).start()


if __name__ == "__main__":
    main()
