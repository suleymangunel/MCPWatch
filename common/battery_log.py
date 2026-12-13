#!/usr/bin/env python3
"""Battery-life measurement for MCPWatch (README, Power and wake behaviour). Python standard library only.

    battery_log.py watch [--every 300] [--out FILE]   while the watch stays awake (MCP on): the battery tool
                                                       every 5 min, one CSV row each (nothing when unreachable)
    battery_log.py dump [--out FILE]                   the watch's own log (watch://battery-log: once per
                                                       wake-up and every 15 min awake, also across deep sleep)
    battery_log.py rate FILE                           % per hour on battery and the estimated full run time

The token comes from ~/.mcpwatch_token and the address from ~/.mcpwatch_ip (watch_queue.py pair). CSV columns:
local time, epoch, percent (the estimate from the voltage), mV, usb, charging, source. The rate uses only rows
on battery (no USB) between 100 % and 20 %: below 20 % the voltage curve is too steep to be worth much.
"""
import csv
import json
import os
import sys
import time
import urllib.request

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import watch_queue as wq  # noqa: E402  (token and address, as the other helpers)

FIELDS = ["local_time", "epoch", "percent", "mV", "usb", "charging", "source"]


def arg(name, default):
    return sys.argv[sys.argv.index(name) + 1] if name in sys.argv[:-1] else default


def rpc(method, params, timeout=15):
    host = open(os.path.expanduser("~/.mcpwatch_ip"), encoding="utf-8").read().strip()
    # signed (wq.watch_post): the token stays on this Mac
    r, raw = wq.watch_post(host, "/mcp", json.dumps({"jsonrpc": "2.0", "id": 1, "method": method, "params": params}).encode(),
                           {"Accept": "application/json"}, timeout=timeout)
    if r.status != 200:
        raise RuntimeError("HTTP %d from the watch" % r.status)
    out = json.loads(raw)
    if "error" in out:
        raise RuntimeError(out["error"].get("message", "error"))
    return out["result"]


def write_rows(path, rows):
    new = not os.path.exists(path)
    with open(path, "a", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=FIELDS)
        if new:
            w.writeheader()
        w.writerows(rows)


def watch():
    every = int(arg("--every", "300"))
    out = arg("--out", os.path.expanduser("~/mcpwatch_battery_%s.csv" % time.strftime("%Y%m%d_%H%M")))
    if wq.IS_WIN:  # Windows: keep the PC awake while this runs (the screen may still turn off)
        import ctypes
        ctypes.windll.kernel32.SetThreadExecutionState(0x80000000 | 0x00000001)  # ES_CONTINUOUS | ES_SYSTEM_REQUIRED
        tip = "the PC stays awake while this runs"
    else:
        tip = "keep the Mac awake: caffeinate -i"
    print("every %d s -> %s (Ctrl-C to stop; %s)" % (every, out, tip), flush=True)
    while True:
        try:
            b = rpc("tools/call", {"name": "battery", "arguments": {}})["structuredContent"]
            now = time.time()
            row = {"local_time": time.strftime("%Y-%m-%d %H:%M:%S", time.localtime(now)), "epoch": int(now),
                   "percent": b.get("percent_now"), "mV": b.get("mV"), "usb": int(bool(b.get("usb"))),
                   "charging": int(bool(b.get("charging"))), "source": "battery tool"}
            write_rows(out, [row])
            print("%s  %s %%  %s mV%s" % (row["local_time"], row["percent"], row["mV"], "  usb" if row["usb"] else ""),
                  flush=True)
        except Exception as e:  # asleep, Wi-Fi gone, MCP off: no row, try again next time
            print("%s  not reachable (%s)" % (time.strftime("%H:%M:%S"), e), flush=True)
        time.sleep(every)


def dump():
    out = arg("--out", os.path.expanduser("~/mcpwatch_battery_log_%s.csv" % time.strftime("%Y%m%d_%H%M")))
    res = rpc("resources/read", {"uri": "watch://battery-log"})
    recs = json.loads(res["contents"][0]["text"])["records"]
    rows = [{"local_time": time.strftime("%Y-%m-%d %H:%M:%S", time.localtime(r["t"])), "epoch": r["t"],
             "percent": r["percent"], "mV": r["mV"], "usb": int(r["usb"]), "charging": int(r["charging"]),
             "source": ("timed wake-up" if r["timed_wake"] else "wake-up / awake")
                       + ("; wake %s, reset %s" % (r["wake"], r["reset"]) if "wake" in r else "")} for r in recs]
    if os.path.exists(out):
        os.remove(out)
    write_rows(out, rows)
    print("%d records -> %s" % (len(rows), out))


def rate():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    with open(sys.argv[2], newline="", encoding="utf-8") as f:
        rows = [r for r in csv.DictReader(f)
                if r["usb"] == "0" and r["percent"] not in ("", "-1") and 20 <= int(r["percent"]) <= 100]
    if len(rows) < 2:
        sys.exit("not enough rows on battery between 100 and 20 %")
    a, b = rows[0], rows[-1]
    hours = (int(b["epoch"]) - int(a["epoch"])) / 3600.0
    drop = int(a["percent"]) - int(b["percent"])
    if hours <= 0 or drop <= 0:
        sys.exit("no drop measured yet (%.1f h, %d points)" % (hours, drop))
    per_h = drop / hours
    print("%s -> %s: %d %% -> %d %% in %.1f h (%d rows)" % (a["local_time"], b["local_time"], int(a["percent"]),
                                                             int(b["percent"]), hours, len(rows)))
    print("%.2f %% per hour = %.1f %% per day; 100 -> 0 %% in about %.0f h (%.1f days)" % (
        per_h, per_h * 24, 100 / per_h, 100 / per_h / 24))


if __name__ == "__main__":
    wq.utf8_stdio()
    cmd = sys.argv[1] if len(sys.argv) > 1 else ""
    {"watch": watch, "dump": dump, "rate": rate}.get(cmd, lambda: sys.exit(__doc__))()
