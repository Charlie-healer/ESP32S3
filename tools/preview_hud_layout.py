#!/usr/bin/env python3
"""v7.22.1 布局确认图：去掉左轨电量胶囊 → AUTO 升到左轨第一行；
两个百分比各自贴在自己那条环的底部端点（左=行程，右=电量）。"""
import math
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

# 百分比：左环底部 / 右下角环尾（CX∓89, y=418）
d.text((149 - 12, 405), "62%", fill=GREEN, stroke_width=2, stroke_fill=(0, 0, 0))
d.text((317 - 12, 405), "78%", fill=TEAL, stroke_width=2, stroke_fill=(0, 0, 0))

# 左轨第一行：AUTO 胶囊（HUD_RAIL_LX=74, HUD_TOP_Y=52, 58x22）
d.rounded_rectangle([88, 52, 146, 74], radius=11, fill=(30, 30, 32), outline=(110, 110, 112))
d.text((88 + 29 - 12, 62), "AUTO", fill=(240, 240, 240), stroke_width=1, stroke_fill=(0, 0, 0))

img.save("/users/charlie/Downloads/ESP32S3/tools/preview_hud_layout.png")
print("ok")
