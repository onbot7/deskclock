#!/usr/bin/env python3
"""Generate PNGs covering every colour type / depth / filter / Adam7 combo,
plus the RGB565 output pngdec.c must produce for each (same rules: 16-bit ->
high byte, low-depth grey scaled to 0..255, alpha composited on black with
(v*a+127)//255, power-of-two box average, truncating RGB565 pack)."""
import os
import random
import struct
import sys
import zlib

OUT = sys.argv[1]
os.makedirs(OUT, exist_ok=True)
rng = random.Random(1234)

ERR = {"ok": 0, "io": 1, "format": 2, "unsupported": 3, "too_big": 4, "nomem": 5, "inflate": 6}
CH = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}
A7 = [(0, 0, 8, 8), (4, 0, 8, 8), (0, 4, 4, 8), (2, 0, 4, 4), (0, 2, 2, 4), (1, 0, 2, 2), (0, 1, 1, 2)]


def chunk(t, data):
    return struct.pack(">I", len(data)) + t + data + struct.pack(">I", zlib.crc32(t + data) & 0xFFFFFFFF)


def pack_row(px, ctype, depth):
    if depth < 8:
        bits = []
        for p in px:
            v = p[0]
            for i in range(depth - 1, -1, -1):
                bits.append((v >> i) & 1)
        while len(bits) % 8:
            bits.append(0)
        return bytes(int("".join(map(str, bits[i:i + 8])), 2) for i in range(0, len(bits), 8))
    out = bytearray()
    for p in px:
        for s in p:
            out += struct.pack(">H", s) if depth == 16 else bytes([s])
    return bytes(out)


def paeth(a, b, c):
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    return b if pb <= pc else c


def filt(row, prev, bpp, ft):
    out = bytearray([ft])
    for i, x in enumerate(row):
        a = row[i - bpp] if i >= bpp else 0
        b = prev[i] if prev is not None else 0
        c = prev[i - bpp] if (prev is not None and i >= bpp) else 0
        pred = [0, a, b, (a + b) >> 1, paeth(a, b, c)][ft]
        out.append((x - pred) & 0xFF)
    return bytes(out)


def scanlines(img, w, h, ctype, depth, interlace, fmode):
    bpp = max(1, CH[ctype] * depth // 8)
    data = bytearray()
    passes = A7 if interlace else [(0, 0, 1, 1)]
    for x0, y0, dx, dy in passes:
        rows = [[img[y][x] for x in range(x0, w, dx)] for y in range(y0, h, dy)]
        rows = [r for r in rows if r]
        prev = None
        for r in rows:
            raw = pack_row(r, ctype, depth)
            ft = rng.randrange(5) if fmode == "rand" else fmode
            data += filt(raw, prev, bpp, ft)
            prev = raw
    return bytes(data)


def to_rgb(p, ctype, depth, pal, trns):
    if ctype == 3:
        r, g, b = pal[p[0]]
        a = trns[p[0]] if p[0] < len(trns) else 255
    else:
        s = [v >> 8 for v in p] if depth == 16 else list(p)
        if ctype in (0, 4) and depth < 8:
            s[0] = s[0] * 255 // ((1 << depth) - 1)
        if ctype == 0:
            r = g = b = s[0]; a = 255
        elif ctype == 2:
            r, g, b = s; a = 255
        elif ctype == 4:
            r = g = b = s[0]; a = s[1]
        else:
            r, g, b, a = s
    if a != 255:
        r, g, b = ((v * a + 127) // 255 for v in (r, g, b))
    return r, g, b


def pack565(r, g, b):
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)


def expected(img, w, h, ctype, depth, pal, trns, max_dim):
    s = 0
    while s < 3 and ((w >> s) > max_dim or (h >> s) > max_dim):
        s += 1
    ow, oh = w >> s, h >> s
    rgb = [[to_rgb(img[y][x], ctype, depth, pal, trns) for x in range(w)] for y in range(h)]
    out = []
    n = 1 << (2 * s)
    for oy in range(oh):
        for ox in range(ow):
            acc = [0, 0, 0]
            for y in range(oy << s, (oy + 1) << s):
                for x in range(ox << s, (ox + 1) << s):
                    for k in range(3):
                        acc[k] += rgb[y][x][k]
            out.append(pack565(*(v // n for v in acc)))
    return ow, oh, b"".join(struct.pack("<H", v) for v in out)


def raw_size(w, h, ctype, depth, interlace):
    bits = CH[ctype] * depth
    if not interlace:
        return h * (1 + (w * bits + 7) // 8)
    t = 0
    for x0, y0, dx, dy in A7:
        pw = (w - x0 + dx - 1) // dx if w > x0 else 0
        ph = (h - y0 + dy - 1) // dy if h > y0 else 0
        if pw and ph:
            t += ph * (1 + (pw * bits + 7) // 8)
    return t


def make(name, w, h, ctype, depth, interlace=0, fmode="rand", level=6, max_dim=80,
         max_raw=40 * 1024, idat_split=None, extra=True, mutate=None, expect=None):
    maxv = (1 << depth) - 1
    pal, trns = [], []
    if ctype == 3:
        npal = rng.randint(1, 1 << depth)
        pal = [tuple(rng.randrange(256) for _ in range(3)) for _ in range(npal)]
        if rng.random() < 0.6:
            trns = [rng.randrange(256) for _ in range(rng.randint(1, npal))]
        img = [[(rng.randrange(npal),) for _ in range(w)] for _ in range(h)]
    else:
        # mix of smooth gradients and noise so every filter type matters
        img = []
        for y in range(h):
            row = []
            for x in range(w):
                if rng.random() < 0.7:
                    base = [((x * 7 + y * 3 + k * 50) * maxv // max(1, w * 7 + h * 3)) & maxv
                            for k in range(CH[ctype])]
                else:
                    base = [rng.randrange(maxv + 1) for _ in range(CH[ctype])]
                if ctype in (4, 6) and rng.random() < 0.5:
                    base[-1] = maxv  # many fully opaque pixels
                row.append(tuple(base))
            img.append(row)

    z = zlib.compress(scanlines(img, w, h, ctype, depth, interlace, fmode), level)
    if mutate == "adler":
        z = z[:-1] + bytes([z[-1] ^ 0x55])
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, depth, ctype, 0, 0, interlace))
    if extra:
        png += chunk(b"gAMA", struct.pack(">I", 45455)) + chunk(b"tEXt", b"Comment\x00deskclock test")
    if ctype == 3:
        png += chunk(b"PLTE", b"".join(bytes(p) for p in pal))
        if trns:
            png += chunk(b"tRNS", bytes(trns))
    if extra and ctype == 2:
        png += chunk(b"tRNS", struct.pack(">HHH", 1, 2, 3))  # colour key: ignored by both sides
    split = idat_split or len(z)
    for i in range(0, len(z), split):
        png += chunk(b"IDAT", z[i:i + split])
    if extra:
        png += chunk(b"tIME", b"\x07\xea\x0b\x17\x15\x1e\x00")
    png += chunk(b"IEND", b"")

    if mutate == "trunc":
        png = png[: len(png) // 2]
    elif mutate == "badfilter":
        raw = bytearray(scanlines(img, w, h, ctype, depth, interlace, 0))
        raw[0] = 5
        z2 = zlib.compress(bytes(raw), level)
        png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, depth, ctype, 0, 0, interlace))
               + (chunk(b"PLTE", b"".join(bytes(p) for p in pal)) if ctype == 3 else b"")
               + chunk(b"IDAT", z2) + chunk(b"IEND", b""))
    elif mutate == "notpng":
        png = b"\xff\xd8\xff\xe0" + png[4:]
    elif mutate == "noiend":
        png = png[: png.rfind(b"IEND") - 4]

    with open(os.path.join(OUT, name + ".png"), "wb") as f:
        f.write(png)

    if expect is None:
        s = 0
        while s < 3 and ((w >> s) > max_dim or (h >> s) > max_dim):
            s += 1
        if (w >> s) > max_dim or (h >> s) > max_dim:
            expect = "too_big"
        elif interlace and s:
            expect = "unsupported"
        elif raw_size(w, h, ctype, depth, interlace) > max_raw:
            expect = "too_big"
        else:
            expect = "ok"
    ow = oh = 0
    if expect == "ok":
        ow, oh, data = expected(img, w, h, ctype, depth, pal, trns, max_dim)
        with open(os.path.join(OUT, name + ".565"), "wb") as f:
            f.write(data)
    manifest.append(f"{name} {max_dim} {max_raw} {ERR[expect]} {ow} {oh}")


manifest = []
combos = [(0, 1), (0, 2), (0, 4), (0, 8), (0, 16), (2, 8), (2, 16), (3, 1), (3, 2), (3, 4), (3, 8),
          (4, 8), (4, 16), (6, 8), (6, 16)]
n = 0
for ctype, depth in combos:
    for interlace in (0, 1):
        for (w, h) in ((64, 64), (1, 1), (7, 5), (13, 80), (80, 3), (33, 17)):
            for fmode in ("rand", 0, 1, 2, 3, 4):
                if fmode != "rand" and (w, h) != (33, 17):
                    continue
                make(f"c{ctype}d{depth}i{interlace}_{w}x{h}_f{fmode}", w, h, ctype, depth, interlace, fmode,
                     level=rng.choice([0, 1, 6, 9]), idat_split=rng.choice([None, 1, 7, 100, 513]))
                n += 1
    # downscaled variants (non-interlaced only)
    for (w, h) in ((128, 128), (160, 96), (200, 120), (321, 77)):
        make(f"c{ctype}d{depth}_down_{w}x{h}", w, h, ctype, depth, 0, "rand",
             max_raw=1 << 30, idat_split=rng.choice([None, 64, 4096]))
        n += 1

# Last.fm-shaped: 64x64 RGBA and RGB at the production cap
make("lastfm_rgba_64", 64, 64, 6, 8, fmode="rand", level=9)
make("lastfm_rgb_64", 64, 64, 2, 8, fmode=4, level=9)
# policy / error paths
make("too_big_raw", 120, 120, 6, 8, max_raw=40 * 1024)                     # 174s-style: refuse
make("too_big_dim", 800, 700, 2, 8, max_raw=1 << 30)                        # needs shift 4
make("interlaced_needs_scale", 100, 100, 2, 8, interlace=1, max_raw=1 << 30)
make("adler_mismatch", 32, 32, 2, 8, mutate="adler", expect="inflate")
make("truncated", 64, 64, 6, 8, mutate="trunc", expect="io")
make("bad_filter", 16, 16, 2, 8, mutate="badfilter", expect="format")
make("not_png", 16, 16, 2, 8, mutate="notpng", expect="format")
make("no_iend_ok", 24, 24, 6, 8, mutate="noiend")

with open(os.path.join(OUT, "manifest.txt"), "w") as f:
    f.write("\n".join(manifest) + "\n")
print(f"{len(manifest)} cases")
