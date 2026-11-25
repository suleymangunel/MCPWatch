# Telegraph theme preview (from the Shannon preview's helpers) (410x502): his 1948 communication diagram, redrawn as a
# sepia ink sketch on a dark page, mapped to the watch's MCP path:
#   SOURCE(Claude) -> TRANSMITTER(Mac) -> CHANNEL(Wi-Fi, + NOISE) -> RECEIVER(watch) -> DESTINATION(you)
# The animation walks through the watch's real message states, one after another:
#   IDLE, CHECKING, MESSAGE IN, AWAIT REPLY, REPLY SENT, NO LINK, LIVE LISTEN
# Outputs <out>/shannon_arkaplan.png and <out>/shannon_animasyon.gif
import math, os, struct, sys, zlib

src_bmp, out_dir = sys.argv[1], sys.argv[2]
W, H = 410, 502
BG = (0x07, 0x10, 0x1c); INK = (0xe4, 0xf4, 0xff); RED = (0xff, 0x5a, 0x48)
def mix(a, b, t): return tuple(int(a[k] + (b[k] - a[k]) * t) for k in range(3))
PAL = [mix(BG, INK, i / 95) for i in range(96)] + [mix(BG, RED, i / 31) for i in range(32)]
def ink_i(t): return max(0, min(95, int(round(t * 95))))
def red_i(t): return 96 + max(0, min(31, int(round(t * 31))))

# ---------- tiny single-stroke font (4 x 6 grid), drawn like pen lines ----------
F = {
 'A': [[(0,6),(0,2),(2,0),(4,2),(4,6)],[(0,4),(4,4)]], 'B': [[(0,0),(0,6),(3,6),(4,5),(4,4),(3,3),(0,3)],[(0,0),(3,0),(4,1),(4,2),(3,3)]],
 'C': [[(4,1),(3,0),(1,0),(0,1),(0,5),(1,6),(3,6),(4,5)]], 'D': [[(0,0),(0,6),(3,6),(4,5),(4,1),(3,0),(0,0)]],
 'E': [[(4,0),(0,0),(0,6),(4,6)],[(0,3),(3,3)]], 'F': [[(4,0),(0,0),(0,6)],[(0,3),(3,3)]],
 'G': [[(4,1),(3,0),(1,0),(0,1),(0,5),(1,6),(3,6),(4,5),(4,3),(2,3)]], 'H': [[(0,0),(0,6)],[(4,0),(4,6)],[(0,3),(4,3)]],
 'I': [[(1,0),(3,0)],[(2,0),(2,6)],[(1,6),(3,6)]], 'K': [[(0,0),(0,6)],[(4,0),(0,4)],[(1,3),(4,6)]],
 'L': [[(0,0),(0,6),(4,6)]], 'M': [[(0,6),(0,0),(2,3),(4,0),(4,6)]], 'N': [[(0,6),(0,0),(4,6),(4,0)]],
 'O': [[(1,0),(3,0),(4,1),(4,5),(3,6),(1,6),(0,5),(0,1),(1,0)]], 'P': [[(0,6),(0,0),(3,0),(4,1),(4,2),(3,3),(0,3)]],
 'R': [[(0,6),(0,0),(3,0),(4,1),(4,2),(3,3),(0,3)],[(2,3),(4,6)]], 'S': [[(4,1),(3,0),(1,0),(0,1),(0,2),(1,3),(3,3),(4,4),(4,5),(3,6),(1,6),(0,5)]],
 'T': [[(0,0),(4,0)],[(2,0),(2,6)]], 'U': [[(0,0),(0,5),(1,6),(3,6),(4,5),(4,0)]], 'V': [[(0,0),(2,6),(4,0)]],
 'W': [[(0,0),(1,6),(2,3),(3,6),(4,0)]], 'Y': [[(0,0),(2,3),(4,0)],[(2,3),(2,6)]], 'X': [[(0,0),(4,6)],[(4,0),(0,6)]],
 '-': [[(1,3),(3,3)]], '1': [[(1,1),(2,0),(2,6)],[(1,6),(3,6)]], '4': [[(3,6),(3,0),(0,4),(4,4)]],
 '8': [[(1,3),(0,2),(0,1),(1,0),(3,0),(4,1),(4,2),(3,3),(1,3),(0,4),(0,5),(1,6),(3,6),(4,5),(4,4),(3,3)]],
 '9': [[(4,3),(1,3),(0,2),(0,1),(1,0),(3,0),(4,1),(4,5),(3,6),(1,6)]], '.': [[(2,6),(2,5.6)]], ' ': [],
}
def text_segs(s, x, y, h, center=False):
    sc = h / 6.0; adv = 5.2 * sc
    if center: x -= (len(s) * adv - 1.2 * sc) / 2
    segs = []
    for i, ch in enumerate(s):
        for stroke in F.get(ch, []):
            pts = [(x + i * adv + px * sc, y + py * sc) for px, py in stroke]
            segs += list(zip(pts, pts[1:])) if len(pts) > 1 else [(pts[0], pts[0])]
    return segs

# ---------- drawing helpers: anti-aliased lines into an intensity layer ----------
def stamp(layer, segs, w, a=1.0, wobble=0.0):
    for (x0, y0), (x1, y1) in segs:
        n = int(max(abs(x1 - x0), abs(y1 - y0)) * 2.5) + 1
        for k in range(n + 1):
            t = k / n; cx = x0 + (x1 - x0) * t; cy = y0 + (y1 - y0) * t
            if wobble: cy += wobble * math.sin((cx + cy) * 0.35)        # hand-drawn wobble
            for yy in range(int(cy - w - 1), int(cy + w + 2)):
                for xx in range(int(cx - w - 1), int(cx + w + 2)):
                    if 0 <= xx < W and 0 <= yy < H:
                        v = max(0.0, min(1.0, w + 0.5 - math.hypot(xx + 0.5 - cx, yy + 0.5 - cy))) * a
                        if v > layer.get((xx, yy), 0): layer[(xx, yy)] = v
def rect(x0, y0, x1, y1):  # a sketched box: corners slightly overshoot like pen work
    o = 2
    return [((x0 - o, y0), (x1 + o, y0)), ((x1, y0 - o), (x1, y1 + o)), ((x1 + o, y1), (x0 - o, y1)), ((x0, y1 + o), (x0, y0 - o))]
def arrow(x0, y, x1):
    return [((x0, y), (x1, y)), ((x1, y), (x1 - 5, y - 3)), ((x1, y), (x1 - 5, y + 3))]



# ---------- the tower (user's blueprint), darkened for AMOLED ----------
import struct as _st
d = open(src_bmp, 'rb').read()
off = _st.unpack('<I', d[10:14])[0]; sw, sh = _st.unpack('<ii', d[18:26]); bpp = _st.unpack('<H', d[28:30])[0]
bu = sh > 0; sh = abs(sh); stride = ((sw * bpp + 31) // 32) * 4
def red_at(x, y):
    yy = (sh - 1 - y) if bu else y
    return d[off + yy * stride + x * (bpp // 8) + 2]
SC = H / sh; IW = int(sw * SC); OX = (W - IW) // 2          # fit the height, centre
base_t = [[0.0] * W for _ in range(H)]
for y in range(H):
    for x in range(W):
        sx = x - OX
        if 0 <= sx < IW:
            acc = 0
            for j in (0.25, 0.75):
                for i in (0.25, 0.75):
                    acc += red_at(min(sw - 1, int((sx + i) / SC)), min(sh - 1, int((y + j) / SC)))
            r = acc / 4
            base_t[y][x] = max(0.0, min(1.0, (r - 40) / 190)) ** 1.1      # white lines on blue -> line strength
        else:  # side margins: continue the blueprint grid faintly
            gx = (x - OX) % int(sw * SC / 14); gy = y % int(sh * SC / 21)
            base_t[y][x] = 0.10 if (gx == 0 or gy == 0) else 0.0
LINE = 0.78        # the blueprint as background (not full brightness)
def base_grid():
    return [[ink_i(base_t[y][x] * LINE) for x in range(W)] for y in range(H)]
BASE = base_grid()
# dome geometry (measured on the blueprint)
# geometry in source pixels: dome centre x, dome top, dome bottom, dome half-width,
# ladder x, ground y (defaults: Tower.png); the bolt start is in screen pixels
G = [float(v) for v in os.environ.get('GEOM', '398,28,297,208,398,1150').split(',')]
DCX = OX + G[0] * SC; DTOP = G[1] * SC; DBOT = G[2] * SC; DRX = G[3] * SC
# the dome is a half sphere on a straight-sided band: its centre is at the equator
DCY = (G[6] if len(G) > 6 else G[2] - 10) * SC
LADDER_X = OX + G[4] * SC; GROUND = G[5] * SC
BOLT_FROM = [float(v) for v in os.environ.get('BOLT', '24,168').split(',')]
print('dome', int(DCX), int(DTOP), int(DBOT), int(DRX))

import random
rnd = random.Random(7)
frames, delays = [], []
def emit(dyn_ink=None, dyn_red=None, caption='', dl=8, dim=1.0):
    g = [row[:] for row in BASE] if dim == 1.0 else [[ink_i(base_t[y][x] * LINE * dim) for x in range(W)] for y in range(H)]
    for (x, y), v in (dyn_ink or {}).items(): g[y][x] = max(g[y][x] if g[y][x] < 96 else 0, ink_i(v))
    for (x, y), v in (dyn_red or {}).items():
        if v > 0.05: g[y][x] = red_i(v)
    if caption:
        cap = {}; stamp(cap, text_segs(caption, 72, 205, 7, True), 0.6, 0.95)
        for (x, y), v in cap.items(): g[y][x] = red_i(v * 0.9)
    frames.append(g); delays.append(dl)
def pulse(layer, x, y, a=1.0, r=4.0):
    for yy in range(int(y - r - 2), int(y + r + 3)):
        for xx in range(int(x - r - 2), int(x + r + 3)):
            if 0 <= xx < W and 0 <= yy < H:
                v = max(0.0, min(1.0, (r + 0.5 - math.hypot(xx + 0.5 - x, yy + 0.5 - y)) / 2)) * a
                if v > layer.get((xx, yy), 0): layer[(xx, yy)] = v
def bolt(x0, y0, x1, y1, rough=0.32, depth=5):
    """jagged lightning path by midpoint displacement"""
    pts = [(x0, y0), (x1, y1)]
    for _ in range(depth):
        nxt = [pts[0]]
        for a, b in zip(pts, pts[1:]):
            L = math.hypot(b[0] - a[0], b[1] - a[1])
            mx = (a[0] + b[0]) / 2 + rnd.uniform(-1, 1) * L * rough * ((b[1] - a[1]) / (L + 1e-6))
            my = (a[1] + b[1]) / 2 + rnd.uniform(-1, 1) * L * rough * (-(b[0] - a[0]) / (L + 1e-6))
            nxt += [(mx, my), b]
        pts = nxt
    return pts
def draw_bolt(layer, pts, a=1.0):
    segs = list(zip(pts, pts[1:]))
    stamp(layer, segs, 2.2, 0.35 * a)       # glow
    stamp(layer, segs, 0.8, 1.0 * a)        # core
def dome_arc(r_add, a=1.0, layer=None, top_only=True):
    """an arc around the dome (rings of the wireless wave)"""
    pts = []
    for k in range(0, 61):
        ang = math.pi + math.pi * k / 60 if top_only else 2 * math.pi * k / 60
        x = DCX + (DRX + r_add) * math.cos(ang); y = DCY + (DCY - DTOP + r_add) * math.sin(ang)
        pts.append((x, y))
    stamp(layer, list(zip(pts, pts[1:])), 0.6, a)
def dome_outline(layer, a):
    """the dome is a sphere cut flat underneath: the circle runs over the top and on
    below the equator (curving in) down to the flat bottom edge"""
    R = DRX
    cut = math.asin(max(-1.0, min(1.0, (DBOT - DCY) / R)))       # angle of the flat bottom below the equator
    pts = []
    for k in range(73):
        phi = -cut + (math.pi + 2 * cut) * k / 72                 # right bottom -> over the top -> left bottom
        pts.append((DCX + R * math.cos(phi), DCY - R * math.sin(phi)))
    stamp(layer, list(zip(pts, pts[1:])) + [(pts[-1], pts[0])], 1.0, a)

def sparks(layer, n, length=7, a=0.9):
    for _ in range(n):
        ang = rnd.uniform(math.pi * 1.05, math.pi * 1.95)
        x = DCX + DRX * math.cos(ang); y = DCY + (DCY - DTOP) * math.sin(ang)
        p = bolt(x, y, x + length * math.cos(ang), y + length * math.sin(ang), 0.5, 2)
        stamp(layer, list(zip(p, p[1:])), 0.5, a)
SAMPLE_AT = {}
# 1. IDLE: the dome glows very softly
for f in range(14):
    L = {}; dome_outline(L, 0.35 + 0.1 * math.sin(f / 14 * 2 * math.pi)); emit(L, caption='IDLE')
# 2. CHECKING: small sparks crackle on the dome (the tower listens)
for f in range(30):
    L = {}; dome_outline(L, 0.45); sparks(L, 3 if f % 3 else 6, 6 + (f % 4)); emit(L, caption='CHECKING')
    if f == 15: SAMPLE_AT['checking'] = len(frames) - 1
# 3. MESSAGE IN: lightning strikes the dome, rings run down, the charge runs down to the ground (the watch)
if os.environ.get('BOLT_TOP'):   # sky above the dome: strike its top from above
    SX, SY = DCX - DRX * 0.25, DTOP + 3
else:
    SX, SY = DCX - DRX * 0.92, DCY - 14
strike = bolt(BOLT_FROM[0], BOLT_FROM[1], SX, SY, 0.30, 5)
for f in range(34):
    L = {}; R = {}
    if f < 6:
        draw_bolt(L, strike, 1.0 if f % 2 == 0 else 0.55)
        if f < 3:  # a small local flash around the strike point, not the whole screen
            pulse(L, SX, SY, 0.35, 7)
    dome_outline(L, 0.9 if f < 10 else 0.5)
    for k in range(3):
        r = (f - 4 - k * 6) * 6
        if r > 0: dome_arc(r, max(0.0, 0.9 - r / 140), L, top_only=False)
    t = (f - 6) / 26
    if 0 <= t <= 1:  # the charge runs down the central ladder to the ground
        y = DBOT + (GROUND - DBOT) * t
        for k in range(4): pulse(R, LADDER_X, y - k * 7, 1.0 - k * 0.22, 3.2 - k * 0.5)
    emit(L, R, caption='MESSAGE IN')
    if f == 2: SAMPLE_AT['strike'] = len(frames) - 1
# 4. AWAIT REPLY: the dome pulses red
for f in range(26):
    R = {}; dome_outline(R, 0.45 + 0.5 * abs(math.sin(f / 26 * 3 * math.pi))); emit(None, R, caption='AWAIT REPLY')
    if f == 4: SAMPLE_AT['await'] = len(frames) - 1
# 5. REPLY SENT: the charge climbs the tower, rings fly out from the dome into the sky
for f in range(36):
    L = {}; R = {}
    t = f / 14
    if t <= 1:
        y = GROUND + (DBOT - GROUND) * t
        for k in range(4): pulse(R, LADDER_X, y + k * 7, 1.0 - k * 0.22, 3.2 - k * 0.5)
    dome_outline(L, 0.9 if 12 <= f < 20 else 0.5)
    for k in range(4):
        r = (f - 14 - k * 5) * 7
        if r > 0: dome_arc(r, max(0.0, 0.95 - r / 150), L, top_only=True)
    if 14 <= f < 18: sparks(L, 8, 10, 1.0)
    emit(L, R, caption='REPLY SENT')
    if f == 24: SAMPLE_AT['reply'] = len(frames) - 1
for f in range(8): L = {}; dome_outline(L, 0.4); emit(L, caption='IDLE')
# 6. NO LINK: the tower goes dark; now and then a weak, broken spark
for f in range(30):
    L = {}
    if f % 9 in (0, 1): sparks(L, 1, 5, 0.5)
    emit(L, caption='NO LINK', dim=0.45)
    if f == 9: SAMPLE_AT['nolink'] = len(frames) - 1
# 7. LIVE LISTEN: steady rings stream out of the dome
for f in range(36):
    L = {}; dome_outline(L, 0.55)
    for k in range(5):
        r = ((f * 4 + k * 28) % 140)
        dome_arc(r, max(0.0, 0.75 - r / 190), L, top_only=True)
    emit(L, caption='LIVE LISTEN')
for f in range(10): L = {}; dome_outline(L, 0.35); emit(L, caption='IDLE')
delays[-1] = 120
print('frames', len(frames))
still = [row[:] for row in BASE]
NAME = os.environ.get('NAME', 'tower')
# ---------- PNG (still, no caption) + GIF ----------
def png(path, grid):
    raw = bytearray()
    for row in grid:
        raw.append(0)
        for i in row: raw += bytes(PAL[i])
    def chunk(t, b): return struct.pack('>I', len(b)) + t + b + struct.pack('>I', zlib.crc32(t + b) & 0xffffffff)
    open(path, 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', W, H, 8, 2, 0, 0, 0))
                           + chunk(b'IDAT', zlib.compress(bytes(raw), 9)) + chunk(b'IEND', b''))
png(os.path.join(out_dir, NAME + '_arkaplan.png'), still)

def lzw(data, min_size=7):
    clear = 1 << min_size; eoi = clear + 1
    dic = {bytes([i]): i for i in range(clear)}; nxt = eoi + 1; size = min_size + 1
    out = bytearray(); bb = 0; nb = 0
    def emitc(code):
        nonlocal bb, nb
        bb |= code << nb; nb += size
        while nb >= 8: out.append(bb & 0xff); bb >>= 8; nb -= 8
    emitc(clear); w = b''
    for c in data:
        wc = w + bytes([c])
        if wc in dic: w = wc; continue
        emitc(dic[w])
        if nxt < 4096:
            dic[wc] = nxt; nxt += 1
            if nxt > (1 << size) and size < 12: size += 1
        else:
            emitc(clear); dic = {bytes([i]): i for i in range(clear)}; nxt = eoi + 1; size = min_size + 1
        w = bytes([c])
    if w: emitc(dic[w])
    emitc(eoi)
    if nb: out.append(bb & 0xff)
    blocks = bytearray()
    for i in range(0, len(out), 255): blocks.append(len(out[i:i + 255])); blocks += out[i:i + 255]
    return bytes([min_size]) + bytes(blocks) + b'\x00'
def gif(path):
    g = bytearray(b'GIF89a' + struct.pack('<HHBBB', W, H, 0xF6, 0, 0))
    for c in PAL: g += bytes(c)
    g += b'\x21\xff\x0bNETSCAPE2.0\x03\x01\x00\x00\x00'
    prev = None
    for fr, dl in zip(frames, delays):
        if prev is None: x0, y0, x1, y1 = 0, 0, W - 1, H - 1
        else:
            ys = [y for y in range(H) if fr[y] != prev[y]]
            if not ys: x0 = y0 = x1 = y1 = 0
            else:
                xs = [x for y in ys for x in range(W) if fr[y][x] != prev[y][x]]
                x0, x1, y0, y1 = min(xs), max(xs), min(ys), max(ys)
        g += b'\x21\xf9\x04' + struct.pack('<BHBB', 0x04, dl, 0, 0)
        g += b'\x2c' + struct.pack('<HHHHB', x0, y0, x1 - x0 + 1, y1 - y0 + 1, 0)
        g += lzw(bytes(fr[y][x] for y in range(y0, y1 + 1) for x in range(x0, x1 + 1)))
        prev = fr
    g += b'\x3b'; open(path, 'wb').write(g)
gif(os.path.join(out_dir, NAME + '_animasyon.gif'))
if os.environ.get('SAMPLES'):
    for name, i in SAMPLE_AT.items(): png(os.path.join(out_dir, 'sample_' + name + '.png'), frames[i])
print('ok')
