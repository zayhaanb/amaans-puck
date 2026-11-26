#!/usr/bin/env python3
"""Tile simulator screenshots (from ./sim --shots DIR) into one labeled image."""
import os
import sys

from PIL import Image, ImageDraw

src, out = sys.argv[1], sys.argv[2]
cols = int(sys.argv[3]) if len(sys.argv) > 3 else 5
files = sorted(f for f in os.listdir(src) if f.endswith(".png"))
W = H = 360
sheet = Image.new("RGB", (cols * W, ((len(files) + cols - 1) // cols) * (H + 22)), (40, 40, 44))
d = ImageDraw.Draw(sheet)
for i, f in enumerate(files):
    x, y = (i % cols) * W, (i // cols) * (H + 22)
    sheet.paste(Image.open(os.path.join(src, f)).convert("RGB"), (x, y + 22))
    d.text((x + 8, y + 5), f[:-4], fill=(230, 230, 230))
sheet.save(out)
print(out, sheet.size)
