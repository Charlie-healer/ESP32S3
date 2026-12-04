#!/usr/bin/env python3
"""v7.22.3 布局：AUTO 居中在最顶部；车速表 / 红绿灯标各自再往屏幕两边推；
左上不再有电量胶囊；左下行程百分比、右下电量百分比。"""
from PIL import Image, ImageDraw

S = 466
CX = 233
R = 222
GAP_TOP, GAP_BOT = 12.0, 26.0
TRIP, BAT = 0.62, 0.78
GREEN, TEAL, TRACK = (63, 185, 80), (38, 166, 154), (150, 158, 162)
BG = (22, 58, 62)

img = Image.new("RGB", (S, S), (0, 0, 0))
d = ImageDraw.Draw(img)
d.ellipse([0, 0, S - 1, S - 1], fill=BG)
for i in range(-6, 20):
    d.line([(i * 40, 0), (i * 40 + 220, S)], fill=(44, 88, 92), width=2)
for j in range(-6, 20):
    d.line([(0, j * 40), (S, j * 40 - 160)], fill=(44, 88, 92), width=2)

mask = Image.new("L", (S, S), 255)
md = ImageDraw.Draw(mask)
for y in range(126):
    k = 1.0 - y / 126.0
    md.line([(0, y), (S, y)], fill=int(255 * (1.0 - 150 * k * k / 255)))
img = Image.composite(img, Image.new("RGB", (S, S), (0, 0, 0)), mask)
d = ImageDraw.Draw(img)


def blend(c, a):
    return tuple(int(BG[i] * (1 - a) + c[i] * a) for i in range(3))


def arc(a0, a1, color, w, a=1.0):
    d.arc([CX - R, CX - R, CX + R, CX + R], a0 - 90, a1 - 90,
          fill=blend(color, a), width=max(1, int(round(w))))


th = 10
arc(GAP_TOP, 180 - GAP_BOT, TRACK, th, 0.43)
arc(180 + GAP_BOT, 360 - GAP_TOP, TRACK, th, 0.43)
span = 180 - GAP_TOP - GAP_BOT
arc(GAP_TOP, GAP_TOP + span * BAT, TEAL, th * 0.5)
arc(180 + GAP_BOT, 180 + GAP_BOT + span * TRIP, GREEN, th * 0.5)

# 左下 / 右下 百分比（CX∓84, y=412）
d.text((149 - 12, 405), "62%", fill=GREEN, stroke_width=2, stroke_fill=(0, 0, 0))
d.text((317 - 12, 405), "78%", fill=TEAL, stroke_width=2, stroke_fill=(0, 0, 0))

# 顶部居中 AUTO（bx=204, y=6, 58x22）
d.rounded_rectangle([204, 6, 262, 28], radius=11, fill=(28, 28, 30), outline=(110, 110, 112))
d.text((233 - 24, 15), "AUTO", fill=(240, 240, 240))

# 左：车速表 cx=72 cy=232 r=27
d.ellipse([72 - 27, 232 - 27, 72 + 27, 232 + 27], fill=(16, 16, 18), outline=(120, 120, 124))
d.text((72 - 13, 202), "58", fill=(255, 255, 255), stroke_width=2, stroke_fill=(0, 0, 0))
d.text((72 - 12, 236), "km/h", fill=(220, 220, 220))

# 右：红绿灯标 cx=394 cy=232 r=25
d.ellipse([394 - 25, 232 - 25, 394 + 25, 232 + 25], fill=(16, 16, 18), outline=(224, 32, 32), width=3)
d.rectangle([390, 212, 398, 226], fill=(30, 30, 30))
for i, c in enumerate([(248, 162, 32), (253, 160, 32), (63, 217, 118)]):
    d.ellipse([392, 213 + i * 4, 396, 217 + i * 4], fill=c)
d.text((394 - 11, 228), "120", fill=(255, 255, 255))
d.text((394 - 3, 241), "m", fill=(255, 255, 255))

img.save("/users/charlie/Downloads/ESP32S3/tools/preview_hud_layout2.png")
print("ok")
