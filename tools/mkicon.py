# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: CC0-1.0
#
# Usage: python3 tools/mkicon.py metadata
# Draws the app icon: a four-point throwing star on a red tile. Original art.
import math, sys
from PIL import Image, ImageDraw

S = 512
out = sys.argv[1]

def star(cx, cy, r_out, r_in, rot, points=4):
    pts = []
    for i in range(points * 2):
        r = r_out if i % 2 == 0 else r_in
        a = rot + i * math.pi / points
        pts.append((cx + r * math.cos(a), cy + r * math.sin(a)))
    return pts

img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
d = ImageDraw.Draw(img)
# tile: dark red with a lighter band, like lacquer
d.rounded_rectangle((8, 8, S - 8, S - 8), radius=96, fill=(120, 14, 18, 255))
d.rounded_rectangle((8, 8, S - 8, S // 2), radius=96, fill=(150, 22, 24, 255))
d.rectangle((8, S // 2 - 96, S - 8, S // 2), fill=(150, 22, 24, 255))
d.rounded_rectangle((8, 8, S - 8, S - 8), radius=96, outline=(40, 4, 6, 255), width=14)

c = S / 2
rot = math.radians(20)
# shadow
d.polygon(star(c + 10, c + 14, 222, 62, rot), fill=(40, 4, 6, 255))
# blade: dark edge, steel body, light facet
d.polygon(star(c, c, 222, 62, rot), fill=(60, 64, 72, 255))
d.polygon(star(c, c, 200, 52, rot), fill=(196, 202, 212, 255))
for i in range(4):
    a = rot + i * math.pi / 2
    tip = (c + 200 * math.cos(a), c + 200 * math.sin(a))
    side = (c + 52 * math.cos(a + math.pi / 4), c + 52 * math.sin(a + math.pi / 4))
    d.polygon([tip, side, (c, c)], fill=(236, 240, 246, 255))
# hub and hole
d.ellipse((c - 58, c - 58, c + 58, c + 58), fill=(60, 64, 72, 255))
d.ellipse((c - 44, c - 44, c + 44, c + 44), fill=(196, 202, 212, 255))
d.ellipse((c - 24, c - 24, c + 24, c + 24), fill=(120, 14, 18, 255))
d.ellipse((c - 24, c - 24, c + 24, c + 24), outline=(60, 64, 72, 255), width=8)

for n in (16, 32, 64):
    img.resize((n, n), Image.LANCZOS).save(f"{out}/icon{n}.png")
