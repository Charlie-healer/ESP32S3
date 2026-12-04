#!/usr/bin/env python3
"""对照图：同一套半环几何，粗细 / 不透明度跟着 #RING 变。

固件里：底轨半宽 = thick/2，行程/电量半宽 = thick/4，透明度 = base×ringAlphaPct/100。
这里按同一套公式画三档，用来确认“可配粗细、可配透明度”没有被拆环改掉。
"""
import math
from PIL import Image, ImageDraw

S = 466
CX = 233
R = 222
GAP_TOP, GAP_BOT = 12.0, 26.0
TRIP, BAT = 0.62, 0.78


def panel(thick, alpha):
    img = Image.new("RGB", (S, S), (0, 0, 0))
    d = ImageDraw.Draw(img)
    d.ellipse([0, 0, S - 1, S - 1], fill=(24, 62, 66))
    for i in range(-6, 20):
        d.line([(i * 40, 0), (i * 40 + 220, S)], fill=(46, 92, 96), width=3)
    for j in range(-6, 20):
        d.line([(0, j * 40), (S, j * 40 - 160)], fill=(46, 92, 96), width=3)

    # 顶部渐变
    mask = Image.new("L", (S, S), 255)
    md = ImageDraw.Draw(mask)
    for y in range(126):
        k = 1.0 - y / 126.0
        md.line([(0, y), (S, y)], fill=int(255 * (1.0 - 150 * k * k / 255)))
    img = Image.composite(img, Image.new("RGB", (S, S), (0, 0, 0)), mask)
    d = ImageDraw.Draw(img)

    BG = (24, 62, 66)

    def blend(c, a):
        return tuple(int(BG[i] * (1 - a) + c[i] * a) for i in range(3))

    def arc(a0, a1, color, w, a):
        d.arc([CX - R, CX - R, CX + R, CX + R], a0 - 90, a1 - 90,
              fill=blend(color, a), width=max(1, int(round(w))))

    tr = thick * alpha / 100.0
    arc(GAP_TOP, 180 - GAP_BOT, (86, 96, 100), thick, alpha / 100.0)
    arc(180 + GAP_BOT, 360 - GAP_TOP, (86, 96, 100), thick, alpha / 100.0)
    span = 180 - GAP_TOP - GAP_BOT
    arc(180 + GAP_BOT, 180 + GAP_BOT + span * TRIP, (63, 185, 80), tr / 2, alpha / 100.0)
    arc(GAP_TOP, GAP_TOP + span * BAT, (38, 166, 154), tr / 2, alpha / 100.0)

    # 百分比（跟着条底，都在底部缺口里）
    d.text((CX - 60 - 12, 432), "62%", fill=(63, 185, 80))
    d.text((CX + 60 - 12, 432), "78%", fill=(38, 166, 154))
    return img


variants = [(5, 100, "thick 5px / alpha 100%"), (12, 100, "thick 12px / alpha 100%"), (5, 35, "thick 5px / alpha 35%")]
canvas = Image.new("RGB", (S * 3 + 40, S + 40), (18, 18, 20))
for i, (t, a, label) in enumerate(variants):
    im = panel(t, a)
    canvas.paste(im, (i * (S + 20), 0))
    ImageDraw.Draw(canvas).text((i * (S + 20) + 12, S + 8), label, fill=(230, 230, 230))
canvas.save("/users/charlie/Downloads/ESP32S3/tools/preview_ring_variants.png")
print("ok")
