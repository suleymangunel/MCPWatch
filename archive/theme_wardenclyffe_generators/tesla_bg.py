# Watch-face background "Wardenclyffe" since 2026-12-11: TeslaTower.jpeg (white lines on black), the lines grey
# #808080 on a black page for AMOLED (about 37 % less light than the navy blueprint before it), fitted to the screen
# height and centred like wtower2.png (same 788 x 1505 size, same fit), black side margins; Floyd-Steinberg RGB565.
#   sips -s format bmp TeslaTower.jpeg --out tesla.bmp
#   python3 tesla_bg.py tesla.bmp face_bg565.c            (the background)
#   python3 tesla_bg.py tesla.bmp face_bg_lit565.c lit    (the same, lines #E0E0E0: the scan band)
# Made from tower_bg.py.
import struct, sys
src, out = sys.argv[1], sys.argv[2]
LIT = len(sys.argv) > 3 and sys.argv[3] == 'lit'
SYM = 'face_bg_lit' if LIT else 'face_bg'
W, H = 410, 502
BG = (0, 0, 0); INK = (0xe0, 0xe0, 0xe0) if LIT else (0x80, 0x80, 0x80); LINE = 1.0  # TeslaTower: black, #808080 lines (lit: #E0E0E0)
d = open(src, 'rb').read()
off = struct.unpack('<I', d[10:14])[0]; sw, sh = struct.unpack('<ii', d[18:26]); bpp = struct.unpack('<H', d[28:30])[0]
bu = sh > 0; sh = abs(sh); stride = ((sw * bpp + 31) // 32) * 4
def red_at(x, y):
    yy = (sh - 1 - y) if bu else y
    return d[off + yy * stride + x * (bpp // 8) + 2]
SC = H / sh; IW = int(sw * SC); OX = (W - IW) // 2
img = []
for y in range(H):
    row = []
    for x in range(W):
        sx = x - OX
        if 0 <= sx < IW:
            acc = 0
            for j in (0.25, 0.75):
                for i in (0.25, 0.75):
                    acc += red_at(min(sw - 1, int((sx + i) / SC)), min(sh - 1, int((y + j) / SC)))
            t = max(0.0, min(1.0, (acc / 4 - 24) / 216))  # white lines on black; JPEG noise below 24 -> black
        else:
            gx = (x - OX) % int(sw * SC / 14); gy = y % int(sh * SC / 21)
            t = 0.0  # black margins
        t = t * LINE
        row += [BG[c] + (INK[c] - BG[c]) * t for c in range(3)]
    img.append(row)
lev = (31, 63, 31); data = bytearray(W * H * 2)
for y in range(H):
    row = img[y]; nxt = img[y + 1] if y + 1 < H else None
    for x in range(W):
        q = []
        for c in range(3):
            v = min(255, max(0, row[x * 3 + c])); n = round(v * lev[c] / 255); q.append(n)
            e = v - n * 255 / lev[c]
            if x + 1 < W: row[(x + 1) * 3 + c] += e * 7 / 16
            if nxt:
                if x > 0: nxt[(x - 1) * 3 + c] += e * 3 / 16
                nxt[x * 3 + c] += e * 5 / 16
                if x + 1 < W: nxt[(x + 1) * 3 + c] += e / 16
        p = (q[0] << 11) | (q[1] << 5) | q[2]
        data[(y * W + x) * 2] = p & 0xff; data[(y * W + x) * 2 + 1] = p >> 8
with open(out, 'w') as f:
    f.write('// Watch-face background%s: Wardenclyffe Tower (TeslaTower.jpeg), black + grey lines (tesla_bg.py), dithered RGB565\n#include "lvgl.h"\n\nstatic const uint8_t %s_map[] = {\n' % (' (lit, for the scan band)' if LIT else '', SYM))
    for i in range(0, len(data), 32): f.write(','.join(str(v) for v in data[i:i + 32]) + ',\n')
    f.write('};\n\nconst lv_image_dsc_t %s = {\n    .header.magic = LV_IMAGE_HEADER_MAGIC,\n    .header.cf = LV_COLOR_FORMAT_RGB565,\n    .header.w = 410,\n    .header.h = 502,\n    .header.stride = 820,\n    .data_size = sizeof(%s_map),\n    .data = %s_map,\n};\n' % (SYM, SYM, SYM))
print('OX', OX, 'SC', round(SC, 5))
