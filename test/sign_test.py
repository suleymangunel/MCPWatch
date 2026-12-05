#!/usr/bin/env python3
"""The watch and the Mac queue must sign the same way: this runs the watch's own C code
(test/sign_test.c + main/mcpw_sign.c) and mac/watch_queue.py's request_sig / answer_sig on the
same vectors and compares. Also checks that a changed body, status, signature or key is refused.
Python standard library only.

    cc -DMCPW_HOST_TEST -I../main sign_test.c ../main/mcpw_sign.c -o /tmp/st && python3 sign_test.py /tmp/st
"""
import os
import subprocess
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "mac"))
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


def hx(b):
    return b.hex() if b else "-"


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    lines, expect = [], []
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
    out = subprocess.run([sys.argv[1]], input="\n".join(lines) + "\n", capture_output=True, text=True)
    if out.returncode != 0:
        sys.exit("C side failed (exit %d): %s" % (out.returncode, out.stderr.strip()))
    got = out.stdout.splitlines()
    fails = [(n, w, g) for (n, w), g in zip(expect, got) if w != g]
    if len(got) != len(expect):
        fails.append(("number of answers", str(len(expect)), str(len(got))))
    for n, w, g in fails:
        print("FAIL %s\n  Python: %s\n  C:      %s" % (n, w, g))
    print("signatures: %d checks, %d failed - %s" % (len(expect), len(fails), "ALL PASSED" if not fails else "FAILED"))
    sys.exit(1 if fails else 0)


if __name__ == "__main__":
    main()
