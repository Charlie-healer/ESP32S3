#pragma once
// 电池、连接状态、车速和限速牌。由 MotoNav.ino 按依赖顺序包含，仅编译一次。

// 半透明“玻璃按钮”：圆角暗底 + 一圈淡描边，底下的地图还能透出来。
// keep = 底色保留的亮度（0 全黑 / 255 不垫），rimA = 描边不透明度（0~255）。
// v7.15.5 给 PH 面板和 AUTO 按钮用，替代原来不透明的 fillRoundRect。
void glassPanel(int x, int y, int w, int h, int r, int keep, int rimA = 46) {
  uint16_t *fb = gfx->getFramebuffer();
  if (!fb || w <= 0 || h <= 0) return;
  if (r > h / 2) r = h / 2;
  if (r < 0) r = 0;
  for (int j = max(0, y); j < min(LCD_HEIGHT, y + h); j++) {
    for (int i = max(0, x); i < min(LCD_WIDTH, x + w); i++) {
      int dx = i < x + r ? x + r - i : (i >= x + w - r ? i - (x + w - r - 1) : 0);
      int dy = j < y + r ? y + r - j : (j >= y + h - r ? j - (y + h - r - 1) : 0);
      if (dx * dx + dy * dy > r * r) continue;
      uint16_t &p = fb[j * LCD_WIDTH + i];
      p = blend565(C_BLACK, p, keep);
    }
  }
  // 描边：白按 rimA 混进原像素，跟着底图一起透，不是一条实线框
  auto edge = [&](int i, int j) {
    if (i < 0 || i >= LCD_WIDTH || j < 0 || j >= LCD_HEIGHT) return;
    uint16_t &p = fb[j * LCD_WIDTH + i];
    p = blend565(p, C_WHITE, rimA);
  };
  const int x1 = x + w - 1, y1 = y + h - 1;
  for (int i = x + r; i <= x1 - r; i++) { edge(i, y); edge(i, y1); }
  for (int j = y + r; j <= y1 - r; j++) { edge(x, j); edge(x1, j); }
  for (int a = 0; a <= 90; a += 3) {
    float ca = cosf(a * PI / 180.0f) * r, sa = sinf(a * PI / 180.0f) * r;
    edge((int)lroundf(x + r - ca), (int)lroundf(y + r - sa));
    edge((int)lroundf(x1 - r + ca), (int)lroundf(y + r - sa));
    edge((int)lroundf(x + r - ca), (int)lroundf(y1 - r + sa));
    edge((int)lroundf(x1 - r + ca), (int)lroundf(y1 - r + sa));
  }
}

// v7.19 圆形毛玻璃底盘（宣传图那块的圆形车速表）：一张圆盘 + 一圈 1px 淡白边，
// 白边按 rimA 和底图混，所以透出来的是底图而不是一条实线。
void glassDisc(int cx, int cy, int r, int keep, int rimA = 46) {
  uint16_t *fb = gfx->getFramebuffer();
  if (!fb || r <= 0) return;
  const int r2 = r * r, rin = (r - 1) * (r - 1);
  for (int j = max(0, cy - r); j <= min(LCD_HEIGHT - 1, cy + r); j++) {
    int dy = j - cy;
    for (int i = max(0, cx - r); i <= min(LCD_WIDTH - 1, cx + r); i++) {
      int dx = i - cx, d2 = dx * dx + dy * dy;
      if (d2 > r2) continue;
      uint16_t &p = fb[(size_t)j * LCD_WIDTH + i];
      p = blend565(C_BLACK, p, keep);
      if (d2 > rin) p = blend565(p, C_WHITE, rimA);
    }
  }
}

// ================= v7.16 统一 HUD 小标签 =================
// 所有“不影响导航、只是提示”的小块（板子电量、手机 PH、GPS、AUTO）都走这一条路：
// 同样的高度、同样的圆角（h/2 = 胶囊形）、同样的透明度（hudAlpha，手机可调）。
// 位置由调用方按两条竖轨给出，避免再出现“每个角各塞一个”的散乱感。
#if HUD_UNIFIED
void hudChip(int x, int y, int w, int h) {
  if (w <= 0 || h <= 0) return;
  glassPanel(x, y, w, h, h / 2, hudKeep(), 40 + hudAlpha / 4);
}
// 右轨：右边界对齐 HUD_RAIL_RX
void hudChipRight(int w, int y, int h = HUD_CHIP_H) {
  hudChip(HUD_RAIL_RX - w, y, w, h);
}
#endif

void drawBattery(int x0, int y0, bool backing = false) {
  if (batPct < 0) return;                                  // 没接电池不画
  if (backing) {                                           // v7.2 小地图上垫一块黑底
    int tw = String(batPct).length() * 6;
    gfx->fillRoundRect(x0 - 4, y0 - 3, 24 + 2 + 5 + tw + 7, 12 + 6, 6, C_BLACK);
  }
  uint16_t c = batChg ? C_CYAN : batPct > 50 ? C_GREEN : batPct >= 20 ? 0xFE60 : C_RED;
  if (!batChg && batPct < 10 && (millis() / 600) % 2) c = 0x4208;   // 快没电：闪
  const int W = 24, H = 12;
  gfx->drawRoundRect(x0, y0, W, H, 3, c);
  gfx->drawRoundRect(x0 + 1, y0 + 1, W - 2, H - 2, 2, c);
  gfx->fillRect(x0 + W, y0 + 3, 2, H - 6, c);
  int fw = (W - 6) * constrain(batPct, 0, 100) / 100;
  if (fw > 0) gfx->fillRect(x0 + 3, y0 + 3, fw, H - 6, c);
  if (batChg) {                                            // 小闪电
    int bx = x0 + W / 2, by = y0 + H / 2;
    gfx->fillTriangle(bx + 1, by - 5, bx - 3, by + 1, bx, by + 1, C_BLACK);
    gfx->fillTriangle(bx - 1, by + 5, bx + 3, by - 1, bx, by - 1, C_BLACK);
  }
  gfx->setTextSize(1);
  gfx->setTextColor(c);
  gfx->setCursor(x0 + W + 5, y0 + 2);
  gfx->print(String(batPct));
}

void drawStatus() {
  gfx->fillRect(CX - 9, 21, 9 + 14 + 24 + 2 + 5 + 18 + 4, 19, C_BLACK);   // v7.2 先擦掉旧的（只重画状态栏时用）
  aaDisc(CX, 30, 7, bleConnected ? C_GREEN : C_GREY);
  drawBattery(CX + 14, 24);                               // v6.8 电量（蓝牙小圆点右边）
  needFlush = true;
}

// ================= 车速和限速牌 =================

void drawSpeedBlock(bool over) {
  if (speedKmh < 0) return;
  int sx = hasCam ? 200 : CX;
  printCentered(String(speedKmh), sx, SPEED_Y, 5, over ? C_RED : C_WHITE);   // 每个字符 30x40
  printCentered("km/h", sx, SPEED_Y + 46, 2, over ? 0xFC10 : C_GREY);
  if (hasCam) {
    const int bx = 298, by = 76;
    aaDisc(bx, by, 28, C_SIGNRED);
    aaDisc(bx, by, 21, C_WHITE);
    String lim = String(camLimit);
    int sz = lim.length() >= 3 ? 2 : 3;
    printCentered(lim, bx, by - 4 * sz, sz, C_BLACK);
    printCentered(distText(camDist), bx, by + 34, 2, over ? 0xFC10 : C_GREY);
  }
}
