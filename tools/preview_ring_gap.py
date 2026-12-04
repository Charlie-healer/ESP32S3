#!/usr/bin/env python3
"""v7.21 自检：两半环上下留空 + 顶部无卡片。按固件同几何离线渲染一张 466x466 预览。

几何全部照源码抄：
  CX=233, RING_R=222, track 半宽 2, 行程/电量半宽 1
  左半 trip  : 角度 [180+gap, 180+gap+(180-2gap)*trip]
  右半 bat   : 角度 [gap,    gap+(180-2gap)*bat]
  gap = 12°
角度定义：0 = 正上方，顺时针（和 ringAngle 一致）。
"""
import math
from PIL import Image, ImageDraw

W = H = 466
CX = 233
R = 222
GAP_TOP = 12.0
GAP_BOT = 26.0

img = Image.new("RGB", (W, H), (0, 0, 0))
d = ImageDraw.Draw(img)

# 底色：假装一张青绿海岸底图（浅一点的青绿 + 几条路）
d.ellipse([0, 0, W - 1, H - 1], fill=(24, 62, 66))
for i in range(-6, 20):
    d.line([(i * 40, 0), (i * 40 + 220, H)], fill=(46, 92, 96), width=3)
for j in range(-6, 20):
    d.line([(0, j * 40), (W, j * 40 - 160)], fill=(46, 92, 96), width=3)

# 顶部渐变（同 drawTopScrim：到 126 行归零）
mask = Image.new("L", (W, H), 255)
md = ImageDraw.Draw(mask)
for y in range(126):
    k = 1.0 - y / 126.0
    dark = int(150 * k * k)
    keep = 1.0 - dark / 255.0
    md.line([(0, y), (W, y)], fill=int(255 * keep))
img = Image.composite(img, Image.new("RGB", (W, H), (0, 0, 0)), mask)
d = ImageDraw.Draw(img)

# 顶部转弯引导：无卡片，直接画在中线上（道路带 + 金色路线）
pts = [(CX, 34), (CX - 6, 58), (CX - 10, 84), (CX - 4, 108)]
d.line(pts, fill=(2, 40, 44), width=19)
d.line(pts, fill=(46, 204, 113), width=15)
d.line(pts, fill=(106, 96, 0), width=8)
d.line(pts, fill=(255, 208, 32), width=5)
d.ellipse([CX - 7, 46 - 7, CX + 7, 46 + 7], fill=(255, 255, 255))


def arc(center, r, a0, a1, color, width):
    d.arc([center - r, center - r, center + r, center + r], a0, a1, fill=color, width=width)


def ang_deg(theta_deg):
    """数学角度 -> PIL 角度（PIL 的 0 = 3 点方向，顺时针为正）"""
    return theta_deg - 90.0


# 底轨：v7.21.1 起也断成两段（右段 [gT,180-gB]、左段 [180+gB,360-gT]）
arc(CX, R, ang_deg(GAP_TOP), ang_deg(180 - GAP_BOT), (86, 96, 100), 4)
arc(CX, R, ang_deg(180 + GAP_BOT), ang_deg(360 - GAP_TOP), (86, 96, 100), 4)

trip, bat = 0.62, 0.78
span = 180.0 - GAP_TOP - GAP_BOT
t0, t1 = 180 + GAP_BOT, 180 + GAP_BOT + span * trip
b0, b1 = GAP_TOP, GAP_TOP + span * bat
arc(CX, R, ang_deg(t0), ang_deg(t1), (63, 185, 80), 4)      # 左：行程
arc(CX, R, ang_deg(b0), ang_deg(b1), (38, 166, 154), 4)     # 右：电量

# 行程终点小白点
a = math.radians(t1)
d.ellipse([CX + R * math.sin(a) - 4, CX - R * math.cos(a) - 4,
           CX + R * math.sin(a) + 4, CX - R * math.cos(a) + 4], fill=(255, 255, 255))

# 下方百分比：挪到各自进度条的底部（底部缺口里）
PPY, PPX = 432, 60
d.text((CX - PPX - 12, PPY), "62%", fill=(63, 185, 80))
d.text((CX + PPX - 12, PPY), "78%", fill=(38, 166, 154))

img.save("/users/charlie/Downloads/ESP32S3/tools/preview_ring_gap.png")
print("ok")
