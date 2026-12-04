#pragma once
// 地图上的车速、车道和行程信息。由 MotoNav.ino 按依赖顺序包含，仅编译一次。
// ---- v2.7 上下弧形面板：和黑色外圈连成一体 ----
#define CAP_R      213      // 面板填到这个半径（和外圈黑边接上）
#define TOPCAP_Y   98       // 上面板下沿（有测速时 112）
#define BOTCAP_Y   368      // 下面板上沿（离路口 150 米内 334）
#define BOTCAP_Y2  334

// 填充圆内 y0~y1 行（圆的一个弓形）
void fillCapRows(int y0, int y1, uint16_t c) {
  for (int y = max(0, y0); y <= min(LCD_HEIGHT - 1, y1); y++) {
    float dy = y + 0.5f - CX;
    if (fabsf(dy) >= CAP_R) continue;
    float h = sqrtf((float)CAP_R * CAP_R - dy * dy);
    int xa = max(0, (int)(CX - h)), xb = min(LCD_WIDTH - 1, (int)(CX + h));
    gfx->drawFastHLine(xa, y, xb - xa + 1, c);
  }
}

// 面板和地图之间的分隔线（只画到外圈黑边以内）
void capLine(int y, int thick, uint16_t c) {
  for (int k = 0; k < thick; k++) {
    float dy = y + k + 0.5f - CX;
    if (fabsf(dy) >= 211) continue;
    float h = sqrtf(211.0f * 211.0f - dy * dy);
    gfx->drawFastHLine((int)(CX - h), y + k, (int)(2 * h), c);
  }
}
// v7.16 右轨行号（HUD_ROW_Y / hudPhoneRow / hudGpsRow / hudInfoRow0）放在 MapState.h 里，
// 因为它要在 PhoneStatus / NavigationMarkers 之前就能用。

// v2.8 带黑色描边的文字（直接浮在地图上）。o 是描边宽度，v7.15.3 抽出来单列一个函数：
// 车速那种压在任意底图上的大字要 3px 描边，直接给 printOutlined 加默认参数会和
// FunctionDeclarations.h 里的原型撞成两个重载，5 参数调用就变 ambiguous。
void printOutlinedO(const String &t, int x, int y, int size, uint16_t col, int o) {
  // v5.8 只画最外一圈偏移（字的笔画至少 o 像素粗，里面那圈会被盖住，画了也白画）
  for (int dy = -o; dy <= o; dy++)
    for (int dx = -o; dx <= o; dx++)
      if ((dx || dy) && (o < 2 || abs(dx) == o || abs(dy) == o)) printCentered(t, x + dx, y + dy, size, C_BLACK);
  printCentered(t, x, y, size, col);
}

void printOutlined(const String &t, int x, int y, int size, uint16_t col) {
  printOutlinedO(t, x, y, size, col, size >= 3 ? 2 : 1);
}

// 把一块区域调暗（半透明深色底），a = 保留多少原来的亮度（0~255）
void dimRect(int x, int y, int w, int h, int r, int keep) {
  uint16_t *fb = gfx->getFramebuffer();
  if (!fb) return;
  for (int j = max(0, y); j < min(LCD_HEIGHT, y + h); j++) {
    for (int i = max(0, x); i < min(LCD_WIDTH, x + w); i++) {
      int dx = i < x + r ? x + r - i : (i >= x + w - r ? i - (x + w - r - 1) : 0);
      int dy = j < y + r ? y + r - j : (j >= y + h - r ? j - (y + h - r - 1) : 0);
      if (dx * dx + dy * dy > r * r) continue;
      uint16_t &p = fb[j * LCD_WIDTH + i];
      p = blend565(C_BLACK, p, keep);
    }
  }
}

// 车速（浮在顶部）+ 测速牌
// v7.15.3 地图铺满整屏以后，车速压在任意底图上（暖沙、纸地图、卫星图都很亮）。
// 单靠描边不够：主题色本身也可能是浅色（罪恶都市的青色压在沙色地面上就发糊）。
// 所以先垫一层圆角暗底，数字描边再加粗到 3px，任何主题都能一眼看清。
#ifndef SPEED_BACK_KEEP
#define SPEED_BACK_KEEP 120     // 暗底保留的亮度（0 = 全黑，255 = 不垫）
#endif
// v7.19 右下角两个圆标的位置（测速牌在上、限速在下，和宣传图一致）
#define CAM_BX 368
#define CAM_BY 298
#define LIGHT_BX 394
#define LIGHT_BY 232
// v7.19 宣传图那套圆形表盘：圆盘 r=32、圆心 CX,65（上沿 33、下沿 97，正好压在车道面板 95 之上）。
// 数字还在原来的 44 行，字还是 size 4（两位数墨迹 44px，圆内左右各留 12px），三位数降到 size 3。
#ifndef SPEED_R
#define SPEED_R 27
#endif
// v7.20 车速表从正上方挪到左侧 9 点方向，和右侧红绿灯圆标以圆心为轴对称。
// v7.22.2 两个圆标都往屏幕边缘再推一段（98→72、368→394）：它们原来离中心太近，
// 车头箭头和前方路线正好从中间穿过去，挡地图。半径按 209(=RING_R-13) 留给圆标的余量算，
// 72+27=99、394-233+25+... 都还在环内侧，不会被圆边切。
#ifndef SPEED_CX
#define SPEED_CX 72
#endif
#define SPEED_CY 232
void drawMapSpeed(bool over) {
  if (speedKmh < 0) return;
  String sp = String(speedKmh);
  // v7.15.4 内建字体每字进深 6*size，最后一个字右边那 1*size 是空白。printCentered 按
  // 进深居中，墨迹就整体偏左 size/2 像素；底板按墨迹居中，于是左右留边一边 7px、一边 11px，
  // 看起来就是“数字在底板里不对称”。绘制中心右移 size/2，描边和字一起移，才真正对中。
  // v7.20 圆盘缩到 r=27（要和右边的灯标一样大）：两位数 size 4 墨迹 44+描边 6 = 50 < 54，
  // 三位数 size 3 会顶到边，降成 size 2。
  int sz = sp.length() >= 3 ? 2 : 4;
  // v7.22.2 圆盘半径、透明度都能在手机上调（#DISC）；字号和文字位置跟着半径走
  const int sr = pctR(SPEED_R, speedSizePct);
  if (sz == 4 && sr < 24) sz = 3;                       // 缩到 r<24 时 size 4 的墨迹会顶出圆边
  const int numY = SPEED_CY - (sz >= 4 ? 22 : 16) * sr / SPEED_R;   // 出厂 r=27：size4 → 210，size3 → 216
#if HUD_UNIFIED
  glassDisc(SPEED_CX, SPEED_CY, sr, discKeep(hudKeepNav(), speedAlphaPct), 40 + hudAlpha / 4);
#else
  glassDisc(SPEED_CX, SPEED_CY, sr, discKeep(SPEED_BACK_KEEP, speedAlphaPct), 40);
#endif
  printOutlinedO(sp, SPEED_CX + sz / 2, numY, sz, over ? C_RED : TH.hud, sz == 4 ? 3 : 2);
  printOutlinedO("km/h", SPEED_CX, SPEED_CY + 11 * sr / SPEED_R, 1, over ? 0xFC10 : TH.hud, 2);
  if (hasCam) {                                         // v7.19 测速牌搬到右下角（宣传图 60 那个位置）
    const int bx = CAM_BX, by = CAM_BY;
    aaDisc(bx, by, 25, C_BLACK);
    aaDisc(bx, by, 23, C_SIGNRED);
    aaDisc(bx, by, 18, C_WHITE);
    String lim = String(camLimit);
    int sz2 = lim.length() >= 3 ? 2 : 3;
    printCentered(lim, bx, by - 4 * sz2, sz2, C_BLACK);
    printOutlined(distText(camDist), bx, by + 27, 2, over ? 0xFC10 : C_WHITE);
  }
}

// ---- v3.1 红绿灯小图标：竖着的黑色灯箱 + 红黄绿三个灯 ----
void drawTrafficLight(float cx, float cy, float h) {
  float w = h * 0.46f, r = h * 0.13f;
  gfx->fillRoundRect((int)(cx - w / 2 - 1), (int)(cy - h / 2 - 1), (int)w + 2, (int)h + 2, (int)(w / 2.6f), C_BLACK);
  gfx->fillRoundRect((int)(cx - w / 2), (int)(cy - h / 2), (int)w, (int)h, (int)(w / 3), 0x2104);
  aaDisc(cx, cy - h * 0.29f, r, 0xF8A2);     // 红
  aaDisc(cx, cy, r, 0xFDA0);                // 黄
  aaDisc(cx, cy + h * 0.29f, r, 0x3F09);    // 绿
}

// v7.19 右侧红灯标（宣传图那个红圈）：暗玻璃底 + 红环 + 小灯图标 + 距离（米）。
// 高德 SDK 只给前方红绿灯的距离（#g），不给剩余秒数，所以这里显示距离；
// 等哪天能从无障碍拿到倒计时秒数，把 d 换成秒数就是纯倒计时。
void drawLightBadge() {
  if (lightDist < 0) return;
  // v7.22.2 半径与透明度手机可调（#DISC），里面的图标/文字按 r/25 等比缩放
  const int r = pctR(25, lightSizePct);
  const int bx = LIGHT_BX, by = LIGHT_BY;
  const float k = r / 25.0f;
  glassDisc(bx, by, r, discKeep(90, lightAlphaPct), 0);
  // 红环浓淡跟着透明度走（环本身是不透明绘制，所以按比例压向黑色，看着就淡了）
  const uint16_t rc = blend565(C_RED, C_BLACK, 255 - lightAlphaPct * 255 / 100);
  for (int i = 0; i < 3; i++) gfx->drawCircle(bx, by, r - i, rc);
  drawTrafficLight(bx, by - 12 * k, 14 * k);          // 小灯图标在上
  const int sz = r >= 20 ? 2 : 1;
  String d = String(lightDist);
  printOutlinedO(d, bx + 1, by - 4 * k, sz, C_WHITE, sz >= 2 ? 1 : 0);   // 距离（米）
  if (r >= 18) printCentered("m", bx, by + 13 * k, 1, C_WHITE);
}

// v3.1 底部一行行程信息：到达时间 · 剩余里程 · 红绿灯数（半透明深色底）
void drawTripLine(int y) {
  char eta[8];
  snprintf(eta, sizeof(eta), "%02d:%02d", (tripEta / 100) % 24, tripEta % 100);
  String a = String(eta);
  String b = tripRemainM >= 100000 ? String(tripRemainM / 1000) + "km" : distText(tripRemainM);
  String c = String(tripLights);
  const int CW = 12, GAP = 14, ICON = 10;
  bool lights = tripLights > 0;
  int w = (a.length() + b.length()) * CW + GAP + (lights ? GAP + ICON + 3 + c.length() * CW : 0);
  int x = CX - w / 2;
#if HUD_UNIFIED
  dimRect(x - 10, y - 5, w + 20, 26, 12, hudKeepNav());
#else
  dimRect(x - 10, y - 5, w + 20, 26, 12, 75);
#endif
  printCentered(a, x + a.length() * CW / 2, y, 2, TH.hud);
  x += a.length() * CW + GAP;
  printCentered(b, x + b.length() * CW / 2, y, 2, C_WHITE);
  x += b.length() * CW + GAP;
  if (lights) {
    drawTrafficLight(x + ICON / 2, y + 7, 18);
    x += ICON + 3;
    printCentered(c, x + c.length() * CW / 2, y, 2, C_WHITE);
  }
}

// v7.18 底部行程胶囊（照宣传图那套）：手机把「路名 · 14分 · 6.2 km」渲染成一张图（slot 1），
// 这里只负责垫一块圆角玻璃底，并保证整块落在圆屏内。
void drawMapTripPill(int y) {
  TextImg &im = imgs[1];
  if (!im.show || im.showW <= 0 || im.showH <= 0) return;
  // v7.22.11 往下让 5px：PADY 5→3 收薄一点，同时把「是否切边」的判定半径 198→205 放宽，
  // 否则整条胶囊会因为中心下移而被判成越界、直接不画（这个门是 w > half*2 就 return）。
  // v7.22.12 再下 4px，判定半径继续放宽到 212（圆屏半径 233，212 处还不会切到边框）。
  // v7.22.13 字号加大一号后整条更宽，判定半径放到 218（几何上底边 429 处仍有 127px 半宽，
  //            实测 245px 宽的胶囊不会被切到；不放宽就会被下面这条 return 整块丢掉）。
  // v7.22.17 胶囊上移到 y=394，判定半径沿用 218（底边更靠圆心，可用半宽反而更大，不用放宽）。
  const int PADX = 10, PADY = 3;
  int w = im.showW + PADX * 2, h = im.showH + PADY * 2;
  float dy = fabsf((float)(y - PADY + h / 2) - CX);
  int half = dy < 218 ? (int)sqrtf(218.0f * 218.0f - dy * dy) : 0;
  if (half < 24 || w > half * 2) return;                 // 太靠边或太宽就整块不画，宁可少一行也别切边
  int x = CX - w / 2;
  glassPanel(x, y - PADY, w, h, h / 2, 110, 40);
  drawTextImgAt(1, CX - im.showW / 2, y, 0xE2);
}

// 车道跟随转弯倒计时显示（当前从 500 米开始）；有测速牌时再往下让一点。
void drawMapLanes() {
  const bool visible = laneN > 0 && ringActive;
#if FPS_SERIAL_DIAGNOSTICS
  static int previous = -1;
  const int state = visible ? laneN : 0;
  if (state != previous) {
    Serial.printf("LANE HUD visible=%d lanes=%d ring=%d metres=%d\n", visible, laneN, ringActive, navDist);
    previous = state;
  }
#endif
  if (!visible) return;
  const int H = 30, MAXW = 210;
  int lw = (int)(fminf(36.0f * H / 32, (float)MAXW / laneN) * laneN);
  int y = hasCam ? 114 : 100;
#if HUD_UNIFIED
  glassPanel(CX - lw / 2 - 9, y - 5, lw + 18, H + 10, 12, hudKeepNav(), 40 + hudAlpha / 4);
#else
  glassPanel(CX - lw / 2 - 9, y - 5, lw + 18, H + 10, 12, 70, 40);
#endif
  drawLanesAt(CX, y, MAXW, H);
}
