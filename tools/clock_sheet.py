#!/usr/bin/env python3
"""One image of every clock screen, from tools/clock_shots.sh output.

    tools/clock_sheet.py [shots_dir] [out.png] [scale]

Screens edge to edge, 6 a row, no gaps or captions, scaled with nearest
neighbour (default 2x). The boot animation stays its own GIF (boot.gif).
Needs Pillow.
"""
import sys

from PIL import Image

D = sys.argv[1] if len(sys.argv) > 1 else "docs/screens/clock"
OUT = sys.argv[2] if len(sys.argv) > 2 else "docs/screens/clock-all.png"
S = int(sys.argv[3]) if len(sys.argv) > 3 else 2
NAMES = ["01-clock", "02-weather", "03-music", "04-seismic", "05-system", "06-focus",
         "07-notifications", "09-note", "10-markets", "20-quake-alert", "21-pair-mode"]
COLS = 6
ROWS = (len(NAMES) + COLS - 1) // COLS
W, H = 240 * S, 320 * S

sheet = Image.new("RGB", (COLS * W, ROWS * H), (0, 0, 0))
for i, name in enumerate(NAMES):
    im = Image.open(f"{D}/{name}.png").convert("RGB").resize((W, H), Image.NEAREST)
    sheet.paste(im, ((i % COLS) * W, (i // COLS) * H))
sheet.save(OUT, optimize=True)
print(OUT, sheet.size)
