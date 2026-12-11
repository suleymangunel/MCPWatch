#!/usr/bin/env python3
"""The watch and the Mac queue must sign the same way: this runs the watch's own C code
(test/sign_test.c + main/mcpw_sign.c) and common/watch_queue.py's request_sig / answer_sig on the
same vectors and compares. Also checks that a changed body, status, signature or key is refused, and the
watch's signed permission reply (hook_sig, claude-collab 31 E1).
Python standard library only.

    cc -DMCPW_HOST_TEST -I../main sign_test.c ../main/mcpw_sign.c -o /tmp/st && python3 sign_test.py /tmp/st
"""
import os
import subprocess
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "common"))
import watch_queue as wq  # noqa: E402

KEYS = [
    "3fa9c21b07de",                       # an old 12-character token
    "abcdefghijkmnpqrstuvwxyz23",         # a 26-character base32 token
    "k" * 64,                             # the longest key that fits one block
]
REQUESTS = [  # ts, method, path, body
    (1796420000, "GET", "/pending", b""),
    (1796420001, "GET", "/state?id=0b6996b9ed3e", b""),
    (1796420002, "POST", "/answer", b'{"id":"a715575db174","index":0}'),
    (1796420003, "POST", "/answer", '{"id":"x","text":"Türkçe ğüşöçıİ cevap"}'.encode()),
    (1796420004, "POST", "/notice", '{"title":"MCPWatch","text":"Battery 20 %. Put the watch on the charger."}'.encode()),
    (1796420005, "POST", "/answer", b"x" * 8000),
]
ANSWERS = [  # status, body
    (200, b'{"id":"a1","type":"choice","message":"Deploy?","buttons":["Yes","No"],"timeout_s":120}'),
    (204, b""),
    (200, b'{"state": "withdrawn"}'),
    (401, b'{"error": "clock", "time": 1796420600}'),
    (200, '{"message":"Türkçe ğüşöçıİ"}'.encode()),
]


HOOKS = [  # nonce, reason, body: the watch's permission replies
    ("0123456789abcdef0123456789abcdef", "", b'{"hookSpecificOutput":{"hookEventName":"PermissionRequest","decision":{"behavior":"allow"}}}'),
    ("FEDCBA9876543210fedcba9876543210", "", b'{"hookSpecificOutput":{"hookEventName":"PermissionRequest","decision":{"behavior":"deny","message":"The user denied this on the watch."}}}'),
    ("00000000000000000000000000000000", "timeout", b"{}"),
    ("ffffffffffffffffffffffffffffffff", "terminal", b"{}"),
    ("abcdabcdabcdabcdabcdabcdabcdabc", "", b"{}"),      # 31 digits: refused
    ("abcdabcdabcdabcdabcdabcdabcdabcg", "", b"{}"),     # not hex: refused
]


def hx(b):
    return b.hex() if b else "-"


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    lines, expect, fails_py = [], [], []
    for key in KEYS:
        for ts, method, path, body in REQUESTS:
            lines.append("R %s %d %s %s %s" % (key, ts, method, path, hx(body)))
            expect.append(("request %s %s with a %d-character key" % (method, path, len(key)),
                           "MCPW-HMAC %d %s" % (ts, wq.request_sig(key, ts, method, path, body))))
        auth = "MCPW-HMAC 1796420000 " + wq.request_sig(key, 1796420000, "GET", "/pending")
        for code, body in ANSWERS:
            good = wq.answer_sig(key, auth.split(" ")[2], code, body)
            cases = [
                ("answer %d signed by the queue" % code, body, code, good, key, "ok"),
                ("answer %d, upper-case hex" % code, body, code, good.upper(), key, "ok"),
                ("answer %d, body changed" % code, body + b" ", code, good, key, "bad"),
                ("answer %d, other status" % code, body, code + 1, good, key, "bad"),
                ("answer %d, signature changed" % code, body, code, ("0" if good[0] != "0" else "1") + good[1:], key, "bad"),
                ("answer %d, other key" % code, body, code, good, key + "x" if len(key) < 64 else key[:-1], "bad"),
                ("answer %d, no signature" % code, body, code, "0" * 63, key, "bad"),
            ]
            for name, b, c, sig, k, want in cases:
                lines.append("A %s %s %d %s %s" % (k, auth.encode().hex(), c, hx(b), sig))
                expect.append((name + " (%d-character key)" % len(key), want))
        # the Mac's requests to the watch (claude-collab 33): signed by the Mac, checked by the watch
        body = b'{"jsonrpc":"2.0","id":1,"method":"ping"}'
        a = "MCPW-HMAC 1796420100 " + wq.request_sig(key, 1796420100, "POST", "/mcp", body)
        for name, auth, path, b, want in [
                ("as signed", a, "/mcp", body, "ok 1796420100"),
                ("other path", a, "/hook/event", body, "bad"),
                ("other body", a, "/mcp", body + b" ", "bad"),
                ("other time", a.replace("1796420100", "1796420101"), "/mcp", body, "bad"),
                ("upper-case hex", a[:21] + a[21:].upper(), "/mcp", body, "bad"),
                ("Bearer", "Bearer " + key, "/mcp", body, "bad"),
                ("cut signature", a[:-1], "/mcp", body, "bad")]:
            lines.append("V %s %s POST %s %s" % (key, auth.encode().hex(), path, hx(b)))
            expect.append(("watch checks a Mac request, %s (%d-character key)" % (name, len(key)), want))
        # the watch's signed "your clock is off" answer, checked by the Mac like the queue's
        cb = b'{"error":"clock","time":1796420700}'
        lines.append("S %s %s 401 %s" % (key, a.encode().hex(), hx(cb)))
        expect.append(("watch signs its clock answer (%d-character key)" % len(key), wq.answer_sig(key, a.split(" ")[2], 401, cb)))
        # the watch's permission reply (claude-collab 31 E1): signed by the watch, checked by the Mac
        for nonce, why, body in HOOKS:
            want = wq.hook_sig(key, nonce, why, body) if wq.nonce_ok(nonce) else "refused"
            lines.append("H %s %s %s %s" % (key, nonce, hx(why.encode()), hx(body)))
            expect.append(("permission reply %r %r (%d-character key)" % (nonce[:8], why, len(key)), want))
        n0 = "0123456789abcdef0123456789abcdef"
        good = wq.hook_sig(key, n0, "", b'{"x":1}')
        for name, args, ok in [("as signed", (n0, "", b'{"x":1}', good), True),
                               ("other body", (n0, "", b'{"x":2}', good), False),
                               ("other reason", (n0, "timeout", b'{"x":1}', good), False),
                               ("other nonce", (n0[::-1], "", b'{"x":1}', good), False),
                               ("no signature", (n0, "", b'{"x":1}', ""), False)]:
            if wq.hook_reply_ok(key, *args) != ok:
                fails_py.append("Mac check of a permission reply, %s (%d-character key)" % (name, len(key)))
    out = subprocess.run([sys.argv[1]], input="\n".join(lines) + "\n", capture_output=True, text=True)
    if out.returncode != 0:
        sys.exit("C side failed (exit %d): %s" % (out.returncode, out.stderr.strip()))
    got = out.stdout.splitlines()
    fails = [(n, w, g) for (n, w), g in zip(expect, got) if w != g]
    if len(got) != len(expect):
        fails.append(("number of answers", str(len(expect)), str(len(got))))
    for n, w, g in fails:
        print("FAIL %s\n  Python: %s\n  C:      %s" % (n, w, g))
    for n in fails_py:
        fails.append((n, "", ""))
        print("FAIL " + n)
    print("signatures: %d checks, %d failed - %s" % (len(expect), len(fails), "ALL PASSED" if not fails else "FAILED"))
    sys.exit(1 if fails else 0)


if __name__ == "__main__":
    main()
