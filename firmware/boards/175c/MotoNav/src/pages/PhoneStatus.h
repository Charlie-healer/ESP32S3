#pragma once
// Companion data that is not navigation: phone battery, rain, next fuel,
// speed breaker and the ride summary. Drawn as a small overlay after the
// normal page so it never changes the navigation state machine.

#include <Arduino.h>

static void phoneRedrawCurrent() {
  if (page == 2) musicDirty = true;
  else if (page == 1) wxDirty = true;
  else if (page == 3) { /* compass redraws on its own */ }
  else if (page == 4) notifyDirty = true;
  else if (inNav) navDirty = true;
  else drawWaiting(bleConnected && bleAuthed ? WAIT_READY : WAIT_NOLINK);
}

#if HUD_UNIFIED
// 右轨的一条：右边界对齐，胶囊形，和板子电量/ GPS / AUTO 完全同一套尺寸和透明度
static void hudTextChipRight(const String &t, int y, uint16_t col) {
  int w = (int)t.length() * 6 - 1 + 22;
  hudChipRight(w, y);
  printCentered(t, HUD_RAIL_RX - w / 2, y + 7, 1, col);
}
#endif

void drawPhoneStatus() {
  if (screenDark || page != 0 || notifyBanner) return;
  int lines = 0;
  char buf[40];
  uint16_t colors[4];
  String text[4];
  if (phonePct >= 0) {
    snprintf(buf, sizeof(buf), "PH %d%%%s", phonePct, phoneChg ? "+" : "");
    text[lines] = buf; colors[lines++] = phoneChg ? C_CYAN : 0x8C71;
  }
#if HUD_UNIFIED
  // v7.16 统一到右轨：PH 永远在最上面一行，RAIN/FUEL/BUMP 依次往下。
  // 进弯那几百米车道面板（y≈100~130 居中）会占过来，附加行先让开，只留 PH。
  const bool extra = hudInfoExtraOn();
#else
  const bool extra = true;
#endif
  if (extra && rainMin >= 0) {
    snprintf(buf, sizeof(buf), "RAIN %dm", rainMin);
    text[lines] = buf; colors[lines++] = C_CYAN;
  }
  if (extra && fuelNextM >= 0) {
    snprintf(buf, sizeof(buf), "FUEL %.1fkm", fuelNextM / 1000.0f);
    text[lines] = buf; colors[lines++] = C_GREEN;
  }
  if (extra && bumpM >= 0) {
    snprintf(buf, sizeof(buf), "BUMP %dm", bumpM);
    text[lines] = buf; colors[lines++] = C_ORANGE;
  }
  if (!lines) return;
#if HUD_UNIFIED
  if (!hudChips) return;
  if (phonePct >= 0) hudTextChipRight(text[0], HUD_ROW_Y(hudPhoneRow()), colors[0]);
  int row = hudInfoRow0();
  for (int i = (phonePct >= 0 ? 1 : 0); i < lines; i++) hudTextChipRight(text[i], HUD_ROW_Y(row++), colors[i]);
#else
  // v7.15.5 原来是个 150px 宽的不透明黑框，左半边被圆屏玻璃切掉，看着是个缺角。
  // 改成贴着圆内的半透明玻璃按钮：宽度按最长一行算，四角全部落在圆内。
  int inkW = 0;
  for (int i = 0; i < lines; i++) inkW = max(inkW, (int)text[i].length() * 6 - 1);
  const int w = inkW + 22;
  const int h = 5 + lines * 14;
  const int x0 = 74, y0 = 68;
  glassPanel(x0, y0, w, h, 9, 120);
  for (int i = 0; i < lines; i++) {
    printCentered(text[i], x0 + w / 2, y0 + 6 + i * 14, 1, colors[i]);
  }
#endif
  needFlush = true;
}

void drawRideSummary() {
  onWaitScreen = false;
  frameIsMap = false;
  gfx->fillScreen(C_BLACK);
  printCentered("RIDE COMPLETE", CX, 54, 4, C_GREEN);
  char buf[40];
  snprintf(buf, sizeof(buf), "%.2f KM", rideKm);
  printCentered(buf, CX, 116, 5, C_WHITE);
  snprintf(buf, sizeof(buf), "%d MIN", rideMin);
  printCentered(buf, CX, 166, 3, C_CYAN);
  snprintf(buf, sizeof(buf), "AVG %.1f   MAX %.1f KM/H", rideAvg, rideMax);
  printCentered(buf, CX, 210, 2, C_GREY);
  snprintf(buf, sizeof(buf), "LEAN L %.0f   R %.0f", rideLeanL, rideLeanR);
  printCentered(buf, CX, 244, 2, C_GREY);
  snprintf(buf, sizeof(buf), "MAX G %.2f", rideMaxG);
  printCentered(buf, CX, 278, 2, C_GREY);
  printCentered("TAP TO CLOSE", CX, 360, 2, 0x6B4D);
  needFlush = true;
}

bool rideSummaryTap(int, int) {
  if (!rideSummaryOpen) return false;
  rideSummaryOpen = false;
  // Start the next ride's lean/G maxima from a clean slate.
  leanMaxL = leanMaxR = 0;
  leanMaxG = 0;
  phoneRedrawCurrent();
  needFlush = true;
  return true;
}

void phoneStatusTick() {
  if (screenDark) return;
  if (rideSummaryOpen) {
    if (millis() - rideSummaryAt > 10000) {
      rideSummaryOpen = false;
      phoneRedrawCurrent();
    } else {
      drawRideSummary();
      return;
    }
  }
  drawPhoneStatus();
}
