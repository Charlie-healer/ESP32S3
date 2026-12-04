#!/usr/bin/env python3
"""v7.22 缺口遮罩对照图。

上一版只有「底轨 + 两条半环」各自缩进，但倒计时弧 RP.prog 在 >=0.9999 时是
整圈全画（旧分支：prog 满 = 全部在范围内）。所以一到路口 / 刚起步，整条环就被
那条倒计时弧铺满，上下缺口被填上，屏幕上看到的就是一条闭合的、连着的环。

v7.22 在 ringPixel 最前面加了缺口遮罩：上下两个缺口里所有层一律不画。
下面三格：修复前满格 / 修复后满格 / 修复后平时。
"""
import math
from PIL import Image, ImageDraw

S = 466
CX = 233
R = 222
GAP_TOP, GAP_BOT = 12.0, 26.0
TRIP, BAT = 0.62, 0.78
YELLOW = (252, 214, 40)
GREEN = (63, 185, 80)
TEAL = (38, 166, 154)
TRACK = (150, 158, 162)
BG = (22, 58, 62)


def base():
    img = Image.new("RGB", (S, S), (0, 0, 0))
    d = ImageDraw.Draw(img)
    d.ellipse([0, 0, S - 1, S - 1], fill=BG)
    for i in range(-6, 20):
        d.line([(i * 40, 0), (i * 40 + 220, S)], fill=(44, 88, 92), width=2)
    for j in range(-6, 20):
        d.line([(0, j * 40), (S, j * 40 - 160)], fill=(44, 88, 92), width=2)
    # 顶部渐变
    mask = Image.new("L", (S, S), 255)
    md = ImageDraw.Draw(mask)
    for y in range(126):
        k = 1.0 - y / 126.0
        md.line([(0, y), (S, y)], fill=int(255 * (1.0 - 150 * k * k / 255)))
    img = Image.composite(img, Image.new("RGB", (S, S), (0, 0, 0)), mask)
    return img, ImageDraw.Draw(img)


def blend(c, a):
    return tuple(int(BG[i] * (1 - a) + c[i] * a) for i in range(3))


def arc(d, a0, a1, color, w, a=1.0):
    d.arc([CX - R, CX - R, CX + R, CX + R], a0 - 90, a1 - 90,
          fill=blend(color, a), width=max(1, int(round(w))))


def panel(mode):
    img, d = base()
    th = 10
    if mode == "before":
        # 修复前：满格倒计时 → 整圈铺满，缺口被吃掉
        arc(d, 0, 360, YELLOW, th, 0.84)
    else:
        # 修复后：缺口遮罩生效，所有层在上下缺口处断开
        arc(d, GAP_TOP, 180 - GAP_BOT, TRACK, th, 0.43)
        arc(d, 180 + GAP_BOT, 360 - GAP_TOP, TRACK, th, 0.43)
        if mode == "after_full":
            arc(d, GAP_TOP, 180 - GAP_BOT, YELLOW, th, 0.84)
            arc(d, 180 + GAP_BOT, 360 - GAP_TOP, YELLOW, th, 0.84)
        else:
            span = 180 - GAP_TOP - GAP_BOT
            arc(d, GAP_TOP, GAP_TOP + span * BAT, TEAL, th * 0.5)
            arc(d, 180 + GAP_BOT, 180 + GAP_BOT + span * TRIP, GREEN, th * 0.5)
            d.text((CX - 60 - 12, 432), "62%", fill=GREEN)
            d.text((CX + 60 - 12, 432), "78%", fill=TEAL)
    return img


labels = [
    ("before", "BEFORE  full countdown ring  ->  closed loop"),
    ("after_full", "AFTER   full countdown ring  ->  gaps kept"),
    ("after_idle", "AFTER   normal  trip 62% / battery 78%"),
]
canvas = Image.new("RGB", (S * 3 + 40, S + 34), (18, 18, 20))
for i, (mode, label) in enumerate(labels):
    canvas.paste(panel(mode), (i * (S + 20), 0))
    ImageDraw.Draw(canvas).text((i * (S + 20) + 10, S + 10), label, fill=(232, 232, 232))
canvas.save("/users/charlie/Downloads/ESP32S3/tools/preview_ring_closed.png")
print("ok")
