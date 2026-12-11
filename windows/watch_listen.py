"""watch_listen.py: live listening to the watch microphone on Windows, without a browser (2026-12-12, ROADMAP 4).
The Windows twin of watch_listen.swift: Python's standard library and Windows' own winmm, nothing to install.

    set MCPWATCH_PIN=<pin>
    python watch_listen.py <watch-ip> [--gain 3] [--record file.wav] [--no-play]

Connects to ws://<ip>/ws/audio (HTTP Basic auth watch:<pin>), plays the 16 kHz mono 16-bit PCM frames on the
default speaker (waveOut), optionally also writes them to a WAV file. Ends by itself when the watch stops streaming
(live_listen_stop / time limit), or with Ctrl-C. watch_mcp_bridge.py starts and stops it on Windows, as it does the
Swift player on macOS. --no-play only records (it also runs on macOS, to check the stream without a speaker).
"""
import array
import base64
import collections
import ctypes
import math
import os
import socket
import struct
import sys
import time
import wave

RATE = 16000
PREBUFFER = RATE * 2 * 15 // 100   # 150 ms queued before playing starts (again), so Wi-Fi jitter does not click
MAX_QUEUED = RATE * 2              # more than 1 s behind: drop what is queued (low delay beats completeness)
IDLE_S = 15                        # no frame for this long: the watch has stopped streaming


def log(s):
    print("[watch_listen] " + s, flush=True)


# ---------- playback (Windows waveOut) ----------
class WaveOut:
    def __init__(self):
        from ctypes import wintypes as w

        class WAVEFORMATEX(ctypes.Structure):
            _fields_ = [("wFormatTag", w.WORD), ("nChannels", w.WORD), ("nSamplesPerSec", w.DWORD),
                        ("nAvgBytesPerSec", w.DWORD), ("nBlockAlign", w.WORD), ("wBitsPerSample", w.WORD),
                        ("cbSize", w.WORD)]

        class WAVEHDR(ctypes.Structure):
            pass
        WAVEHDR._fields_ = [("lpData", ctypes.c_void_p), ("dwBufferLength", w.DWORD), ("dwBytesRecorded", w.DWORD),
                            ("dwUser", ctypes.c_size_t), ("dwFlags", w.DWORD), ("dwLoops", w.DWORD),
                            ("lpNext", ctypes.POINTER(WAVEHDR)), ("reserved", ctypes.c_size_t)]
        self.WAVEHDR = WAVEHDR
        self.mm = ctypes.WinDLL("winmm")
        self.h = ctypes.c_void_p()
        fmt = WAVEFORMATEX(1, 1, RATE, RATE * 2, 2, 16, 0)
        err = self.mm.waveOutOpen(ctypes.byref(self.h), ctypes.c_uint(0xFFFFFFFF), ctypes.byref(fmt), None, None, 0)
        if err:
            raise OSError("waveOutOpen failed (%d): no audio output?" % err)
        self.queue = collections.deque()  # (header, buffer) written to the device, not yet done
        self.pending = []                 # data held back while prebuffering
        self.pending_bytes = 0

    def _reap(self):
        while self.queue and self.queue[0][0].dwFlags & 1:  # WHDR_DONE
            hdr, _ = self.queue.popleft()
            self.mm.waveOutUnprepareHeader(self.h, ctypes.byref(hdr), ctypes.sizeof(hdr))

    def _write(self, data):
        buf = ctypes.create_string_buffer(data, len(data))
        hdr = self.WAVEHDR()
        hdr.lpData = ctypes.cast(buf, ctypes.c_void_p)
        hdr.dwBufferLength = len(data)
        self.mm.waveOutPrepareHeader(self.h, ctypes.byref(hdr), ctypes.sizeof(hdr))
        self.mm.waveOutWrite(self.h, ctypes.byref(hdr), ctypes.sizeof(hdr))
        self.queue.append((hdr, buf))

    def queued_bytes(self):
        return sum(h.dwBufferLength for h, _ in self.queue)

    def play(self, data):
        self._reap()
        if not self.queue:  # empty (start, or a gap in the stream): wait for PREBUFFER before playing again
            self.pending.append(data)
            self.pending_bytes += len(data)
            if self.pending_bytes < PREBUFFER:
                return
            data, self.pending, self.pending_bytes = b"".join(self.pending), [], 0
        elif self.queued_bytes() > MAX_QUEUED:
            self.mm.waveOutReset(self.h)  # marks every header done
            self._reap()
            log("fell behind: queued sound dropped")
        self._write(data)

    def close(self):
        self.mm.waveOutReset(self.h)
        self._reap()
        self.mm.waveOutClose(self.h)


# ---------- WebSocket (client side, RFC 6455: just what this stream needs) ----------
def recv_exact(sk, n):
    b = bytearray()
    while len(b) < n:
        c = sk.recv(n - len(b))
        if not c:
            raise ConnectionError("closed")
        b += c
    return bytes(b)


def send_frame(sk, opcode, payload=b""):
    mask = os.urandom(4)  # a client must mask what it sends
    head = bytes([0x80 | opcode, 0x80 | len(payload)]) + mask  # control frames only: under 126 bytes
    sk.sendall(head + bytes(b ^ mask[i % 4] for i, b in enumerate(payload)))


def connect(ip, pin):
    sk = socket.create_connection((ip, 80), timeout=10)
    key = base64.b64encode(os.urandom(16)).decode()
    auth = base64.b64encode(("watch:%s" % pin).encode()).decode()
    sk.sendall(("GET /ws/audio HTTP/1.1\r\nHost: %s\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                "Sec-WebSocket-Key: %s\r\nSec-WebSocket-Version: 13\r\nAuthorization: Basic %s\r\n\r\n"
                % (ip, key, auth)).encode())
    head = b""
    while b"\r\n\r\n" not in head:
        c = sk.recv(1)
        if not c:
            break
        head += c
    if b" 101 " not in head.split(b"\r\n", 1)[0]:
        sk.close()
        raise ConnectionError("the watch refused: wrong PIN, or live listening is off")
    sk.settimeout(IDLE_S)
    return sk


def frames(sk):
    """the binary payloads, until the watch closes the stream"""
    while True:
        b0, b1 = recv_exact(sk, 2)
        op, n = b0 & 0x0F, b1 & 0x7F
        if n == 126:
            n = struct.unpack(">H", recv_exact(sk, 2))[0]
        elif n == 127:
            n = struct.unpack(">Q", recv_exact(sk, 8))[0]
        mask = recv_exact(sk, 4) if b1 & 0x80 else None
        data = recv_exact(sk, n)
        if mask:
            data = bytes(b ^ mask[i % 4] for i, b in enumerate(data))
        if op in (0, 2):        # binary (or its continuation): sound
            yield data
        elif op == 8:           # close
            return
        elif op == 9:           # ping
            send_frame(sk, 10, data)


def main(argv):
    pin = os.environ.get("MCPWATCH_PIN", "")
    if len(argv) < 2 or not pin:
        sys.stderr.write("usage: set MCPWATCH_PIN=<pin>, then: watch_listen.py <watch-ip> [--gain 3] "
                         "[--record file.wav] [--no-play]\n")
        return 2
    ip = argv[1]
    opt = lambda name: argv[argv.index(name) + 1] if name in argv[:-1] else None  # noqa: E731
    try:
        gain = max(0.1, min(20.0, float(opt("--gain") or 3)))  # the watch microphone is quiet, like the page: 3x
    except ValueError:
        gain = 3.0
    out = None if "--no-play" in argv else WaveOut()
    wav = None
    if opt("--record"):
        wav = wave.open(opt("--record"), "wb")
        wav.setnchannels(1), wav.setsampwidth(2), wav.setframerate(RATE)
        log("recording to %s" % opt("--record"))
    # louder, soft-limited (no harsh clipping): the same curve as the Swift player
    table = array.array("h", (int(32767 * math.tanh((v - 32768) / 32768 * gain)) for v in range(65536)))
    count, last_level, why = 0, time.time(), "the watch stopped streaming"
    log("connecting to %s ..." % ip)
    try:
        sk = connect(ip, pin)
        for data in frames(sk):
            s = array.array("h", data[: len(data) // 2 * 2])
            if sys.byteorder == "big":
                s.byteswap()
            if wav:
                wav.writeframes(s.tobytes())
            peak = max((abs(v) for v in s), default=0)
            loud = array.array("h", (table[v + 32768] for v in s))
            if out:
                out.play(loud.tobytes())
            count += 1
            if count == 1:
                log("sound is coming in")
            if time.time() - last_level > 10:  # a level line now and then
                last_level = time.time()
                log("level %.0f %%" % (min(peak, 32767) / 327.67))
    except KeyboardInterrupt:
        why = "Ctrl-C"
    except (OSError, ConnectionError) as e:
        why = ("could not connect (%s)" % e) if count == 0 else "the watch stopped streaming"
    finally:
        if wav:
            log("recording saved, %.1f s" % (wav.getnframes() / RATE))
            wav.close()
        if out:
            time.sleep(0.3)  # let the last sound out
            out.close()
    log("stopped: " + why)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
