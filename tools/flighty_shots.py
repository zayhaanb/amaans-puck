# Crops the owner's Flighty/Calendar screenshots into data/flighty/*.jpg for the how-to page,
# blurs personal details and outlines tap targets. The source screenshots are not in the repo.
# Usage: .venv/bin/python tools/flighty_shots.py <dir with the 7 screenshots> data/flighty
# Coordinates are in the 923x2000 preview frame.
import sys
from PIL import Image, ImageDraw, ImageFilter
U = sys.argv[1]; OUT = sys.argv[2]
F = {1: "c183d594", 2: "25d9f40e", 3: "f4016543", 4: "cceae2fa", 5: "4da98958", 6: "a4bdd909", 7: "a3d8d738"}
GREEN = (52, 209, 122)

def load(n):
    im = Image.open(f"{U}/{F[n]}-image.png").convert("RGB")
    return im, im.width / 923.0

def sc(box, k): return tuple(int(round(v * k)) for v in box)

def blur(im, k, box, oval=False):
    b = sc(box, k)
    patch = im.crop(b).filter(ImageFilter.GaussianBlur(28 * k))
    mask = None
    if oval:
        mask = Image.new("L", patch.size, 0)
        ImageDraw.Draw(mask).ellipse((0, 0, patch.width - 1, patch.height - 1), fill=255)
    im.paste(patch, b, mask)

def ring(im, k, box, oval=False):
    d = ImageDraw.Draw(im)
    b = sc(box, k)
    w = int(6 * k)
    if oval: d.ellipse(b, outline=GREEN, width=w)
    else: d.rounded_rectangle(b, radius=int(22 * k), outline=GREEN, width=w)

def crop(im, k, box): return im.crop(sc(box, k))

def stack(parts, gap=14):
    w = max(p.width for p in parts)
    h = sum(p.height for p in parts) + gap * (len(parts) - 1)
    out = Image.new("RGB", (w, h), (11, 11, 12))
    y = 0
    for p in parts:
        out.paste(p, (0, y)); y += p.height + gap
    return out

def save(im, name, width=700):
    if im.width > width: im = im.resize((width, round(im.height * width / im.width)), Image.LANCZOS)
    im.save(f"{OUT}/{name}.jpg", quality=74, optimize=True, progressive=True)

# 1. My Flights header: tap the profile photo.
im, k = load(1)
blur(im, k, (752, 893, 862, 1000), oval=True); ring(im, k, (744, 884, 870, 1008), oval=True)
save(crop(im, k, (0, 880, 923, 1020)), "1-profile")
# 2. Menu: Settings (name and photo blurred).
im, k = load(2)
blur(im, k, (320, 935, 770, 1045)); ring(im, k, (322, 1160, 852, 1255))
save(crop(im, k, (262, 885, 872, 1290)), "2-settings")
# 3. Settings: Automations > Calendar Sync.
im, k = load(3)
ring(im, k, (26, 1288, 902, 1400))
save(crop(im, k, (0, 1190, 923, 1420)), "3-calendar-sync")
# 4. Calendar Sync: Export Flights on, Choose Calendar, Friend's Flights.
im, k = load(4)
ring(im, k, (730, 1244, 900, 1334), oval=True); ring(im, k, (26, 1346, 902, 1442))
save(crop(im, k, (0, 1240, 923, 1560)), "4-export")
# 5. Select Calendar: Flighty row + Done (other calendars left out).
im, k = load(5)
ring(im, k, (704, 192, 894, 308)); ring(im, k, (20, 1000, 902, 1084))
save(stack([crop(im, k, (0, 186, 923, 318)), crop(im, k, (0, 994, 923, 1090))]), "5-choose")
# 6. Calendar app: (i) next to Flighty.
im, k = load(6)
ring(im, k, (780, 1678, 860, 1768), oval=True)
save(crop(im, k, (0, 1652, 923, 1796)), "6-info")
# 7. Edit Calendar: Public Calendar, Share Link..., then the check mark.
im, k = load(7)
ring(im, k, (690, 1434, 858, 1520), oval=True); ring(im, k, (44, 1546, 880, 1652)); ring(im, k, (774, 194, 892, 310), oval=True)
save(stack([crop(im, k, (0, 186, 923, 318)), crop(im, k, (0, 1410, 923, 1760))]), "7-public")
