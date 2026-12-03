#!/usr/bin/env python3
"""Fill a clock (normally the QEMU emulator) with demo data for screenshots.

Everything is invented or generic: New York, a made-up track and lyrics, a
generated cover, sample market quotes, sample notifications. Nothing comes
from the owner's clock or phone.

    tools/demo_clock.py --host 127.0.0.1 --token demo-token-screenshots \
        --wall ryo.jpg --wall ryo1.jpg

Needs Pillow and numpy (on NixOS: nix-shell -p "python3.withPackages(ps:[ps.pillow ps.numpy])").
"""
import argparse
import json
import math
import struct
import time
import urllib.request
import zlib

import numpy as np
from PIL import Image, ImageDraw, ImageFont

FONT = "android/app/src/main/res/font/selawik_regular.ttf"
FONT_SB = "android/app/src/main/res/font/selawik_semibold.ttf"


class Clock:
    def __init__(self, host, port, token):
        self.base = f"http://{host}:{port}"
        self.token = token

    def req(self, path, body=None, ctype="application/json", headers=None, timeout=30):
        h = {"X-Auth-Token": self.token}
        if body is not None:
            h["Content-Type"] = ctype
            if isinstance(body, (dict, list)):
                body = json.dumps(body).encode()
            elif isinstance(body, str):
                body = body.encode()
        h.update(headers or {})
        r = urllib.request.Request(self.base + path, data=body, headers=h,
                                   method="POST" if body is not None else "GET")
        for attempt in range(20):
            try:
                with urllib.request.urlopen(r, timeout=timeout) as f:
                    return f.read()
            except urllib.error.HTTPError as e:
                # clock busy (an HTTPS fetch, e.g. weather right after boot): retry
                if e.code == 503 and attempt < 19:
                    time.sleep(2)
                    continue
                raise


# ---- images ---------------------------------------------------------------

def stucki_rgb565(img):
    """Crop/scale to 240x320 and dither to RGB565 exactly like the app
    (android .../util/Dither.kt: serpentine Stucki, error damped to 88 %).
    Returns (pixels, 64x85 preview JPEG)."""
    import io
    w, h = 240, 320
    s = max(w / img.width, h / img.height)
    img = img.convert("RGB").resize((round(img.width * s), round(img.height * s)), Image.LANCZOS)
    left, top = (img.width - w) // 2, (img.height - h) // 2
    img = img.crop((left, top, left + w, top + h))
    buf = io.BytesIO()
    img.resize((64, 85), Image.BILINEAR).save(buf, "JPEG", quality=60)
    a = np.asarray(img, dtype=np.float32).copy()
    k = [(1, 0, 8), (2, 0, 4), (-2, 1, 2), (-1, 1, 4), (0, 1, 8), (1, 1, 4), (2, 1, 2),
         (-2, 2, 1), (-1, 2, 2), (0, 2, 4), (1, 2, 2), (2, 2, 1)]
    lv = np.array([31.0, 63.0, 31.0], dtype=np.float32)
    out = np.zeros((h, w), dtype=np.uint16)
    for y in range(h):
        ltr = y % 2 == 0
        for xi in range(w):
            x = xi if ltr else w - 1 - xi
            px = np.clip(a[y, x], 0, 255)
            q = np.floor(px * lv / 255.0 + 0.5)
            out[y, x] = (int(q[0]) << 11) | (int(q[1]) << 5) | int(q[2])
            err = (px - q * 255.0 / lv) * (0.88 / 42.0)
            for dx, dy, wt in k:
                xx, yy = x + (dx if ltr else -dx), y + dy
                if 0 <= xx < w and yy < h:
                    a[yy, xx] += err * wt
    return out.astype("<u2").tobytes(), buf.getvalue()


def cover_r565(size=192):
    """An abstract gradient cover (no copyrighted art)."""
    img = Image.new("RGB", (size, size))
    d = ImageDraw.Draw(img)
    for y in range(size):
        t = y / size
        d.line([(0, y), (size, y)], fill=(int(30 + 120 * t), int(20 + 40 * t), int(90 + 110 * (1 - t))))
    for i, (cx, cy, r, col) in enumerate([(60, 70, 48, (255, 120, 90)), (130, 120, 64, (255, 200, 120)),
                                          (90, 150, 30, (120, 200, 255))]):
        d.ellipse([cx - r, cy - r, cx + r, cy + r], fill=col)
    img = img.filter(__import__("PIL.ImageFilter", fromlist=["GaussianBlur"]).GaussianBlur(10))
    a = np.asarray(img, dtype=np.uint16)
    px = ((a[:, :, 0] >> 3) << 11) | ((a[:, :, 1] >> 2) << 5) | (a[:, :, 2] >> 3)
    return b"R565" + struct.pack("<HH", size, size) + px.astype("<u2").tobytes()


def rle4(q, w, h):
    """firmware feeds/textimg.h RLE4 (q: 0..15 per pixel)."""
    data, offs = bytearray(), []
    for y in range(h):
        offs.append(len(data))
        r = q[y * w:(y + 1) * w]
        x = 0
        while x < w:
            if r[x] == 0:
                n = 0
                while x + n < w and r[x + n] == 0 and n < 128:
                    n += 1
                data.append(n - 1)
            else:
                n = 0
                while x + n < w and n < 128 and not (r[x + n] == 0 and (x + n + 1 >= w or r[x + n + 1] == 0)):
                    n += 1
                data.append(0x80 | (n - 1))
                for k in range(0, n, 2):
                    data.append((r[x + k] << 4) | (r[x + k + 1] if k + 1 < n else 0))
            x += n
    offs.append(len(data))
    return struct.pack("<HH", w | 0x8000, h) + b"".join(struct.pack("<H", o) for o in offs) + bytes(data)


def text_img(text, px, box_w, box_h, wrap=False, font=FONT):
    """Render text like the phone (Selawik, left-aligned, cropped) as RLE4."""
    f = ImageFont.truetype(font, px)
    lines = [text]
    if wrap:
        words, lines, cur = text.split(), [], ""
        for wd in words:
            t = (cur + " " + wd).strip()
            if f.getlength(t) <= box_w:
                cur = t
            else:
                lines.append(cur)
                cur = wd
        lines.append(cur)
    asc, desc = f.getmetrics()
    lh = asc + desc
    h = min(box_h, lh * len(lines)) if wrap else box_h
    w = min(1024, max(1, int(max(f.getlength(l) for l in lines)) + 2))
    if wrap:
        w = min(w, box_w)
    img = Image.new("L", (w, h), 0)
    d = ImageDraw.Draw(img)
    y0 = 0 if wrap else (h - lh) // 2
    for i, l in enumerate(lines):
        d.text((0, y0 + i * lh), l, font=f, fill=255)
    q = [(v + 8) // 17 for v in img.getdata()]
    return rle4(q, w, h)


# ---- demo -----------------------------------------------------------------

def send_music(c, title, artist):
    c.req("/media", {"source": "APP", "playing": True, "title": title, "artist": artist,
                     "album": "Night Drive", "duration_ms": 214000, "position_ms": 61000, "rate": 1.0,
                     "art_id": "demo0001"})
    c.req("/media/art", cover_r565(), "application/octet-stream", {"X-Art-Id": "demo0001"}, timeout=60)
    c.req("/media/text?slot=title", text_img(title, 21, 216, 28), "application/octet-stream")
    c.req("/media/text?slot=artist", text_img(artist, 16, 136, 22), "application/octet-stream")
    c.req("/media/text?slot=lyric", text_img("we drove until the city lights became the stars",
                                            22, 216, 112, wrap=True), "application/octet-stream")
    c.req("/media/text?slot=next", text_img("and the radio played our song", 15, 216, 24),
          "application/octet-stream")
    c.req("/media/map", "s=0:0,8000:2,40000:1,72000:3&l=8000,12000,16000,40000,44000,48000&b=104&o=120",
          "text/plain")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=8266)
    ap.add_argument("--token", required=True)
    ap.add_argument("--wall", action="append", default=[])
    ap.add_argument("--skip-walls", action="store_true")
    ap.add_argument("--music", action="store_true",
                    help="only re-send the playing track and its lyric lines (the clock "
                         "drops lyric lines when it leaves the music slide)")
    a = ap.parse_args()
    c = Clock(a.host, a.port, a.token)
    now = int(time.time())

    if a.wall and not a.skip_walls:
        # the active slot (0 on a fresh clock) can't be overwritten: use 1 and 2
        c.req("/config", {"wallpaper_index": 0})
        for slot, path in enumerate(a.wall[:2], start=1):
            raw, prev = stucki_rgb565(Image.open(path))
            crc = "%08x" % (zlib.crc32(raw) & 0xFFFFFFFF)
            body = struct.pack("<H", len(prev)) + prev + raw     # app framing (ApiClient.putWallpaperRaw)
            c.req(f"/wallpaper?slot={slot}&format=rgb565", body, "application/octet-stream",
                  {"X-Wall-Name": f"Wallpaper {slot}", "X-Wall-Crc32": crc}, timeout=120)
            print("wallpaper", slot, "uploaded")
    c.req("/config", {"wallpaper_index": 1, "city": "New York", "home_lat": 40.71, "home_lon": -74.01,
                      "music_hold": False, "boot_text": "deskclock", "boot_sub": "", "boot_icon": "clock",
                      "led_mode": "song", "led_palette": "album"})

    # music: a made-up track
    title, artist = "Neon Avenue", "City Lights"
    if a.music:
        send_music(c, title, artist)
        return
    send_music(c, title, artist)

    # cards: a note and a markets card
    c.req("/cards", {"cards": [
        {"enabled": True, "type": "message", "title": "note", "text": "Pick up flowers on the way home",
         "footer": "", "size": "large", "align": "left", "dwell": 8,
         "days": 127, "from": 0, "to": 0, "color": -1},
        {"enabled": True, "type": "stocks", "title": "markets",
         "symbols": ["^GSPC", "AAPL", "MSFT", "NVDA", "GOOGL", "AMZN"], "dwell": 8, "refresh": 5,
         "days": 127, "from": 0, "to": 0, "color": -1},
    ]})
    def series(p0, drift, seed):
        out, v = [], p0
        for i in range(32):
            v *= 1 + drift / 32 + 0.004 * math.sin(i * 0.7 + seed)
            out.append(round(v, 2))
        return out
    quotes = []
    for sym, name, prev, drift in [("^GSPC", "S&P 500", 6050.2, 0.006), ("AAPL", "Apple", 228.4, 0.011),
                                   ("MSFT", "Microsoft", 431.9, -0.004), ("NVDA", "NVIDIA", 138.7, 0.019),
                                   ("GOOGL", "Alphabet", 176.3, 0.007), ("AMZN", "Amazon", 205.1, -0.009)]:
        pts = series(prev, drift, len(sym))
        quotes.append({"sym": sym, "name": name, "cur": "USD", "price": pts[-1], "prev": prev,
                       "ts": now, "pts": pts})
    c.req("/stocks", {"quotes": quotes})

    # focus, notifications, quake
    c.req("/pomodoro", {"action": "start", "work_min": 25, "break_min": 5, "long_min": 15, "rounds": 4,
                        "label": "Deep work"})
    for app, t, x in [("Messages", "Maya", "Running 5 minutes late, save me a seat"),
                      ("Calendar", "Design review", "Today at 4:30 PM, Room 2"),
                      ("Mail", "Order shipped", "Your package arrives Thursday")]:
        c.req("/notify", {"app": app, "title": t, "text": x, "ts": now - 120})
    c.req("/quake", {"src": "usgs", "events": [
        {"id": "demo-q1", "place": "54 km E of Hachijo-jima, Japan", "lat": 33.0, "lon": 140.4,
         "depth_km": 32.0, "mag": 6.1, "time": now - 1500, "mmi": 5.2}]})
    print("demo data loaded")


if __name__ == "__main__":
    main()
