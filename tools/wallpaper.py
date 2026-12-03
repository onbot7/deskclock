#!/usr/bin/env python3
"""Pack custom images into the ESP32 `wall` partition (v2 layout).

Usage:
    tools/wallpaper.py [image ...] [-o firmware/wall.bin]

Each supplied image is centre-cropped/scaled to the panel's 240x320 portrait UI
and stored as raw little-endian RGB565 in one of three fixed slots. Empty slots
are left for the Android app's gallery uploader to fill over HTTP. The firmware
memory-maps the partition, so no pixel data ever has to fit in RAM.

Flash the result with esptool, e.g.:
    esptool.py --chip esp32 -p /dev/ttyUSB0 -b 115200 write_flash 0x370000 firmware/wall.bin
"""
import argparse
import os
import struct
import subprocess
import tempfile
import zlib

W, H = 240, 320
SLOTS = 3
PIXEL_SIZE = W * H * 2         # 153600
SLOT_SIZE = 0x26000            # 38 flash sectors, 153600 bytes rounded up
SLOT_BASE = 0x1000             # sector 0 holds the header
ENTRY = 64
MAX_IMAGES = SLOTS
FMT_RGB565 = 1


def convert(src: str) -> bytes:
    with tempfile.NamedTemporaryFile(suffix='.raw', delete=False) as f:
        out = f.name
    try:
        subprocess.run([
            'ffmpeg', '-v', 'error', '-y', '-i', src, '-frames:v', '1',
            '-vf', f'scale={W}:{H}:force_original_aspect_ratio=increase,crop={W}:{H}',
            '-pix_fmt', 'rgb565le', '-f', 'rawvideo', out,
        ], check=True)
        data = open(out, 'rb').read()
    finally:
        os.unlink(out)
    if len(data) != PIXEL_SIZE:
        raise RuntimeError(f'{src}: got {len(data)} bytes, expected {PIXEL_SIZE}')
    return data


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('images', nargs='*', help='source images (any ffmpeg-readable format)')
    ap.add_argument('-o', '--out', default='firmware/wall.bin', help='output binary')
    args = ap.parse_args()
    if len(args.images) > MAX_IMAGES:
        raise SystemExit(f'at most {MAX_IMAGES} images fit')

    images = [(os.path.basename(p)[:43], convert(p)) for p in args.images]
    header = bytearray(struct.pack('<4sHHII', b'WALL', 2, SLOTS,
                                   16 + SLOTS * ENTRY, 0))
    for i in range(SLOTS):
        if i < len(images):
            name, pixels = images[i]
            header += struct.pack('<HHHHIII', i + 1, W, H, FMT_RGB565,
                                  SLOT_BASE + i * SLOT_SIZE, len(pixels),
                                  zlib.crc32(pixels))
            header += name.encode('utf-8', 'replace').ljust(44, b'\0')
        else:
            header += struct.pack('<HHHHIII', i + 1, 0, 0, 0,
                                  SLOT_BASE + i * SLOT_SIZE, 0, 0)
            header += b'\0' * 44

    blob = bytearray(header)
    blob += b'\xff' * (SLOT_BASE - len(blob))
    for i in range(SLOTS):
        pixels = images[i][1] if i < len(images) else b'\xff' * PIXEL_SIZE
        blob += pixels.ljust(SLOT_SIZE, b'\xff')
    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    open(args.out, 'wb').write(blob)
    print(f'wrote {args.out}: {len(images)} image(s) in {SLOTS} slots, {len(blob)} bytes')


if __name__ == '__main__':
    main()
