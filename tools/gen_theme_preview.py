#!/usr/bin/env python3
"""Generate a 300x300 round-screen preview for the GTA5 map theme.

Colors come straight from firmware THEMES[2] / Android THEME_PALETTE[2]:
block 0x3A08, road 0x9D15, park 0x4327, water 0x2A8F, route 0xA2DF.
"""
from PIL import Image, ImageDraw, ImageFont

SS = 4
W = 300
P = W * SS


def s(v):
    return int(round(v * SS))


BLOCK = (0x39, 0x40, 0x41)
ROAD = (0x9C, 0xA1, 0xAC)
PARK = (0x41, 0x65, 0x39)
WATER = (0x29, 0x50, 0x7B)
ROUTE = (0xA4, 0x59, 0xFF)
ROUTE_EDGE = (0x3A, 0x1C, 0x5E)
FRAME = (0x12, 0x13, 0x14)
INK = (0x0A, 0x0C, 0x0D)

CX = CY = 150
R_OUT = 146
R_IN = 138

map_im = Image.new("RGBA", (P, P), (0, 0, 0, 0))
m = ImageDraw.Draw(map_im)
m.rectangle([0, 0, P, P], fill=BLOCK)

# --- water: river down the left edge + a lake bottom-right
m.polygon([(s(18), s(40)), (s(64), s(30)), (s(78), s(110)), (s(62), s(200)),
           (s(70), s(300)), (s(4), s(300)), (s(0), s(110))], fill=WATER)
m.ellipse([s(178), s(228), s(262), s(300)], fill=WATER)

# --- green blocks
m.rectangle([s(92), s(28), s(140), s(70)], fill=PARK)
m.rectangle([s(196), s(186), s(246), s(224)], fill=PARK)

# --- roads: sparse major grid + one side street each way
for x in (92, 182, 272):
    m.rectangle([0, s(x) - s(4), P, s(x) + s(4)], fill=ROAD) if False else None
for x in (92, 182, 272):
    m.rectangle([s(x - 4), 0, s(x + 4), P], fill=ROAD)
for y in (92, 182, 272):
    m.rectangle([0, s(y - 4), P, s(y + 4)], fill=ROAD)
for x in (137, 227):
    m.rectangle([s(x - 2), 0, s(x + 2), P], fill=ROAD)
for y in (137, 227):
    m.rectangle([0, s(y - 2), P, s(y + 2)], fill=ROAD)
# diagonal boulevard
m.line([(s(0), s(262)), (s(300), s(46))], fill=ROAD, width=s(6))

# --- route on top of everything, with a dark halo so it reads on light roads
route_pts = [(s(150), s(306)), (s(150), s(182)), (s(227), s(182)),
             (s(227), s(96)), (s(256), s(96))]
m.line(route_pts, fill=ROUTE_EDGE, width=s(18), joint="curve")
m.line(route_pts, fill=ROUTE, width=s(12), joint="curve")

# destination ring
dx, dy, dr = 256, 96, 10
m.ellipse([s(dx - dr), s(dy - dr), s(dx + dr), s(dy + dr)], fill=ROUTE_EDGE)
m.ellipse([s(dx - dr + 3), s(dy - dr + 3), s(dx + dr - 3), s(dy + dr - 3)], fill=ROUTE)
m.ellipse([s(dx - 3), s(dy - 3), s(dx + 3), s(dy + 3)], fill=BLOCK)

# --- own position: white arrow pointing up the route
m.polygon([(s(150), s(196)), (s(133), s(228)), (s(150), s(218)), (s(167), s(228))],
          fill=(255, 255, 255), outline=INK)
m.line([(s(150), s(196)), (s(133), s(228)), (s(150), s(218)),
        (s(167), s(228)), (s(150), s(196))], fill=INK, width=s(1.5))

# --- speed badge
try:
    font = ImageFont.truetype(
        "/System/Library/Fonts/Supplemental/Arial Bold.ttf", s(24))
except Exception:
    font = ImageFont.load_default()
m.rounded_rectangle([s(126), s(18), s(174), s(48)], radius=s(7), fill=INK)
m.text((s(150), s(33)), "42", font=font, fill=(255, 255, 255), anchor="mm")

# --- clip to round panel and add the bezel
mask = Image.new("L", (P, P), 0)
ImageDraw.Draw(mask).ellipse([s(CX - R_IN), s(CY - R_IN),
                              s(CX + R_IN), s(CY + R_IN)], fill=255)

out = Image.new("RGBA", (P, P), (0, 0, 0, 0))
d = ImageDraw.Draw(out)
d.ellipse([s(CX - R_OUT), s(CY - R_OUT), s(CX + R_OUT), s(CY + R_OUT)], fill=FRAME)
out.paste(map_im, (0, 0), mask)
d.ellipse([s(CX - R_IN), s(CY - R_IN), s(CX + R_IN), s(CY + R_IN)],
          outline=(0x00, 0x00, 0x00, 110), width=s(2))

out = out.resize((W, W), Image.LANCZOS)
out.save("/tmp/theme_2.png")
print("wrote /tmp/theme_2.png", out.size)
