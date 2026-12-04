#pragma once
// 地图帧组合及帧率统计。由 MotoNav.ino 按依赖顺序包含，仅编译一次。
// v5.8 分步计时（微秒累计，每 2 秒发一次）
#define PROF_N 11
// v7.14 方向切换门槛：低于这个车速按"静止"处理，箭头跟手机罗盘（#A）；
// 达到就交回 #p 的路线前视切线（原版做法）。骑行起步 5 km/h 以内还在挪车/等灯，
// 这时高德的道路方向是定死的，只有罗盘会随车把动。
#define MAP_MOVE_KMH 5
uint32_t profAcc[PROF_N];
uint32_t profT = 0;
static inline void profMark(int i) { uint32_t n = micros(); profAcc[i] += n - profT; profT = n; }

void drawMapFrame() {
  unsigned long t = millis();
  lastMapDraw = t;
  frameIsMap = true;
  // 航向来源：手机给什么板子就画什么（= 原版 MotoNav 的做法）。
  //   posHdg 是手机每次 #p 送来的方向（现在是路线前视切线，入弯前就摆好），
  //   hdgRate 是相邻两次 #p 之间的转角速度，predictPose 用它把方向外推到
  //   "现在 + lead" 那一刻 —— 超前感就来自这里。
  //
  // 为什么不用板上陀螺：陀螺只测角速度、没有绝对基准，一旦让它在没有锚点的时候
  // 自己走，要么被手机值一秒一次地抹掉（看不出转），要么反过来冻结手机值
  // （转几次就不动）。两条路都试过，都不如原版稳。板上 QMI8658 只服务倾斜角。
  float cx, cy, hPred;
  predictPose(t, leadMs / 1000.0f, cx, cy, hPred);
  // 方向来源（v7.14 按两种工况各给一个唯一权威，**不做任何融合** ——
  // 融合正是之前"转几次就不动"的根源：锚点和陀螺互相压就会出现谁都不生效的死区）：
  //   A. 运动（#p 新鲜 且 车速 >= MAP_MOVE_KMH）：原版 MotoNav 的做法，
  //      用手机算好的「路线前视切线 / roadBearing」+ hdgRate 外推。导航里的真理。
  //   B. 静止（#p 新鲜但车速 < MAP_MOVE_KMH）：用 #A 的手机罗盘。
  //      静止时位置不动，高德给的道路方向也就定死不变，手机屏上的地图却是
  //      跟着姿态转的；板子这时必须跟 #A 一起转，否则就是"手机转、板子不转"。
  //   C. #p 断了（室内、丢星、刚开机）：也用 #A。
  // #A = 手机给的「上次 #p 的车头方向 + 从那以后陀螺转过的角度」，不用磁力计，
  // 不怕室内磁干扰，也不需要安装角补偿。
  // v8.3.41 方向逻辑按用户要求回退到仓库版本，此处不再改动。
  const bool poseFresh = posAt != 0 && (uint32_t)(t - posAt) < 2500;
  const bool dirFresh  = mapHdg >= 0 && mapHdgAt != 0 && (uint32_t)(t - mapHdgAt) < 1500;
  const bool moving    = poseFresh && posKmh >= MAP_MOVE_KMH;
  int hdgSrc = 0;                                       // 0=#p 运动 1=#A 罗盘 2=兜底
  float hdgBase;
  if (moving)                   hdgBase = hPred;         // A
  else if (dirFresh)          { hdgBase = (float)mapHdg; hdgSrc = 1; }   // B / C
  else                        { hdgBase = hPred;         hdgSrc = poseFresh ? 0 : 2; }
  (void)hdgSrc;                                         // 只在 DIR_SERIAL_DEBUG 下用到
  float targetHdg = hdgBase;
  if (mapRotManual) targetHdg = mapRotNormalize(mapRotHeading);
  viewTargetHdg = targetHdg;
  if (corrAt) {                                         // v2.6 平滑修正
    float f = fmaxf(0, 1 - (t - corrAt) / 400.0f);
    cx += corrX * f; cy += corrY * f;
  }
  // 朝向平滑转动，缩放跟车速（越快看得越远）
  if (!viewInit) { viewHdg = targetHdg; viewInit = true; }
  float dh = targetHdg - viewHdg;
  while (dh > 180) dh -= 360;
  while (dh < -180) dh += 360;
  // v7.13 按时间平滑转动（和帧率无关）：时间常数 0.10 秒，最快每秒转 200 度。
  //      手机已经把车头方向做成"路线前视切线"（入弯前就摆过去），固件这一层
  //      只负责把它画顺，不能再自己加惯性 —— 之前的 0.22 秒 / 70 度每秒
  //      会让 90 度弯要 1.3 秒才转完，看起来就是"箭头总落后半拍"。
  static unsigned long lastViewAt = 0;
  float vdt = lastViewAt ? (t - lastViewAt) / 1000.0f : 0.05f;
  lastViewAt = t;
  if (vdt > 0.25f) vdt = 0.25f;
  float hstep = dh * (1.0f - expf(-vdt / 0.10f));       // 时间常数 0.10 秒：追得更紧
  float hmax = fminf(200.0f * vdt, 10.0f);              // 每帧最多转 10°（兼顾防撕裂）
  if (hstep > hmax) hstep = hmax;
  if (hstep < -hmax) hstep = -hmax;
  viewHdg += hstep;
#if DIR_SERIAL_DEBUG
  static unsigned long mapDbgAt = 0;
  if (t - mapDbgAt >= 1500) {
    mapDbgAt = t;
    Serial.printf("MAP src=%d hdg=%.1f view=%.1f hPred=%.1f a=%d kmh=%.0f move=%d poseAge=%lu aAge=%lu\n",
                  hdgSrc, hdgBase, viewHdg, hPred, mapHdg, posKmh, moving ? 1 : 0,
                  posAt ? (unsigned long)(t - posAt) : 99999UL,
                  mapHdgAt ? (unsigned long)(t - mapHdgAt) : 99999UL);
  }
#endif
  const bool dragon = styleIdx() == ST_DRAGON;
  bool vecOK = !dragon && mapValid && mapFrame == posFrame;
  bool rasOK = !dragon && rasterValid && rasterFrame == posFrame;
  bool useRaster = rasOK && (!vecOK || rasterAt >= vectorAt);   // v2.5 两种都有时用最新收到的
  // User zoom multiplier on top of the speed-based zoom (double-tap drag).
  // 0.30x..3.00x; while the finger is down the change is applied immediately.
  const float baseS = 0.85f * userMapScale;
  const float speedFactor = constrain(1.0f - (posKmh > 0 ? posKmh : 0) * (0.006f / 0.85f), 0.45f, 1.0f);
  const float targetS = constrain(baseS * speedFactor, 0.15f, 3.00f);
  if (mapZoomActive) viewScale = targetS;
  else viewScale += (targetS - viewScale) * (1.0f - expf(-vdt / 0.8f));
  float sc = viewScale, hs = viewHdg * PI / 180, cs = cosf(hs), sn = sinf(hs);
  float viewR = (CX + (MAP_PY - CX) + 30) / sc;

  float wk = sc / 0.6f;
  profT = micros();
  if (useRaster) drawRasterMap(cx, cy, sc, cs, sn);     // v2.5 天地图图片地图
  else gfx->fillScreen(C_BLOCK);
  profMark(0);
  // 地图块里的要素（文件里已按：水面、绿地、细路 → 粗路 排好序）
  float lx = cx - mapOx, ly = cy - mapOy;
  const float roadW[6] = {0, 15, 12, 10, 7, 5};
  for (int i = 0; i < ((dragon || useRaster) ? 0 : mapFeatN); i++) {
    const int16_t *bx = featBox + 4 * i;
    if (bx[2] < lx - viewR || bx[0] > lx + viewR || bx[3] < ly - viewR || bx[1] > ly + viewR) continue;
    int np = featNp[i];
    if (np > POLY_PTS) np = POLY_PTS;
    const uint8_t *pp = mapShow + featOff[i];
    for (int k = 0; k < np; k++) {
      float dx = rd16(pp + 4 * k) - lx, dy = rd16(pp + 4 * k + 2) - ly;
      tmpX[k] = CX + sc * (dx * cs - dy * sn);
      tmpY[k] = MAP_PY - sc * (dx * sn + dy * cs);
    }
    uint8_t cls = featCls[i];
    if (cls & 0x80) {
      mapFillPoly(tmpX, tmpY, np, (cls & 0x7F) == 11 ? C_WATER : C_PARK);
    } else {
      int c = cls & 0x7F;
      if (c < 1 || c > 5) c = 5;
      mapPolyline(tmpX, tmpY, np, fmaxf(2.0f, roadW[c] * wk), C_ROADM, false);
    }
  }
  {                                                     // v6.1 风格特效（画在路线下面）
    int st = styleIdx();
    if (st == ST_DRAGON) DragonRadar::drawGrid(gfx, LCD_WIDTH, LCD_HEIGHT, nightOn);
    else if (st == ST_BLUEPRINT) drawBlueprintGrid(cx, cy, sc, cs, sn, viewR);
    else if (st == ST_RADAR) drawRadarSweep();
    else if (st == ST_COMPASS) drawHexGrid();
  }
  profMark(1);
  // 导航路线（带深色描边）；v3.0 车已经走过的部分变灰或不画
  // v7.6 巡航没有路线：上一次导航留下的路线、原路线、路况、红绿灯、终点都不画，道路保持原色
  if (!dragon && !cruiseOn) drawGhost(cx, cy, sc, cs, sn, viewR, fmaxf(3, 5 * wk));   // v4.4 原路线（导入的分享路线）
  if (!cruiseOn && routeN > 1 && routeFrame == posFrame) {
    updateRouteProgress(cx, cy);
    float split = routeProg >= 0 ? routeProg : 0;
    float w0 = fmaxf(6, 13 * wk), w1 = fmaxf(4, 9 * wk);
    if (split > 0 && trailMode == 1)
      drawRouteRange(0, split, cx, cy, sc, cs, sn, viewR, w0 * 0.8f, w1 * 0.75f, TH.done2, TH.done);
    drawRouteRange(split, (float)(routeN - 1), cx, cy, sc, cs, sn, viewR, w0, w1, C_ROUTE2, C_ROUTE);
    if (!dragon && styleIdx()!=ST_MINIMAL && curveOn && routeCurv) drawRouteCurved(split, (float)(routeN - 1), cx, cy, sc, cs, sn, viewR, w1);   // v6.1
    if (!dragon && styleIdx()!=ST_MINIMAL) drawTraffic(cx, cy, sc, cs, sn, viewR, w0, w1, split);                       // v5.0 路况颜色
  }
  profMark(2);
  obsN = 0;                                             // v3.8 占位框从头登记
  if (dragon) {
    bool hudCam = hasCam; hasCam = false; // This style hides the camera badge.
    addHudObstacles(); hasCam = hudCam;
  } else addHudObstacles();
  if (!dragon && !cleanOn && !cruiseOn) drawMapLights(cx, cy, sc, cs, sn);   // v3.2 路线上的红绿灯（v4.9 清爽模式不画；v7.6 巡航不画）
  if (!dragon) drawMapCams(cx, cy, sc, cs, sn);                      // v3.5 电子眼
  if (!cruiseOn) drawDestBlip(cx, cy, sc, cs, sn);      // v2.9 目的地标记（v7.6 巡航没有目的地）
  drawPlayer(CX, MAP_PY);
  profMark(3);
  {
    int st = styleIdx();                                // v6.1 纸地图、蓝图、掌机像素不压暗边缘
    // v7.17 白昼（浅底）和夜色（纯黑）也不压：白底上压一圈灰边很难看，黑底压了也看不出来
    if (st != 0 && st != ST_MINIMAL && st != ST_DRAGON && st != ST_PAPER && st != ST_BLUEPRINT &&
        st != ST_PIXEL && st != ST_DAY && st != ST_NIGHT)
      drawVignette(195, 233, 140);   // v7.15 地图铺满整屏，渐暗一直做到边缘（半透明环压在上面要能看清）
    // v7.19 顶部深色渐变（宣传图「深色渐变顶遮罩」）：只压圆内，到 126 行归零，
    // 让白色距离字/罗盘压在亮底图上也能看清，比整块暗底自然。
    if (st != ST_MINIMAL && st != ST_DRAGON && st != ST_PAPER && st != ST_BLUEPRINT && st != ST_PIXEL)
      drawTopScrim();
  }
  profMark(4);
  if (styleIdx() == ST_COMPASS) drawCompassRose(viewHdg);   // v6.1 罗盘刻度
  else if (!dragon) drawNorth(viewHdg);                              // v2.9 北向标记
  if (!dragon && !cleanOn) drawCamIcons(cx, cy, sc, cs, sn);       // v3.8 电子眼图标（v4.9 清爽模式不画）
  profMark(5);
  unsigned long tMapDone = millis();                   // v2.6 统计：画地图用时
  mapMsAcc += tMapDone - t;

  // 边框和信息
  // v4.9 清爽模式：测速牌、超速红圈、底部行程信息（到达时间/里程/红绿灯数）都不显示
  bool saveCam = hasCam, saveTrip = tripOn;
  if (cleanOn || dragon) { hasCam = false; tripOn = false; }
  bool over = hasCam && camLimit > 0 && speedKmh > camLimit;
  // v8.4 行程比例兜底：手机 #e 是跟着「引导回调」发的，直路长时间没有新引导时
  // 它就不刷新，进度环和左下百分比会一起冻在旧值（看起来就是「不会走、还不准」）。
  // 超过 5 秒没收到 #e 就改用「沿路线已走里程 / 总里程」，位置一动比例就跟着走；
  // #e 恢复后自动切回原来的口径。两条路径都过 tripProgress 平滑，切换不会跳。
  {
    const uint32_t nowMs = (uint32_t)millis();
    const bool eStale = progLastAt == 0 ||
                        (uint32_t)(nowMs - (uint32_t)progLastAt) > 5000;
    float geo = -1.0f;
    if (eStale && !cleanOn && !dragon && routeCum && routeN > 3 &&
        routeProg >= 0 && routeFrame == posFrame) {
      const float totalM = routeCum[routeN - 1];
      if (totalM > 300.0f) {
        geo = juncMetersAtU(routeProg) / totalM;
        if (geo < 0) geo = 0; else if (geo > 1) geo = 1;
      }
    }
    tripGeoMode = (geo >= 0);
    if (tripGeoMode) tripProgress.sample(geo, nowMs);
  }
  {                                                     // v5.9 外圈一次画完
    bool isNear = navDist <= STAGE_NEAR_M;
    // v7.4 平时外圈是行程环；出现转弯倒计时就换成倒计时环（盖掉行程环）
    // v7.22.13 倒计时弧已经缩到右半圈，左半圈不再被盖 —— 行程环就一直画着，
    // 否则临近路口那 500 m 左半圈整段没有绿弧，用户只能看到一条黄条在长。
    float tp = tripFrac();
    // v7.16 粗细由手机 #RING 决定：平时 = ringThickPx，临近路口 1.4 倍（5→7、10→14）
    int thick = isNear ? (ringThickPx * 7 + 2) / 5 : ringThickPx;
    // v7.20 环拆成左右两半：左半导航行程、右半电量。
    // 板子自己没电池时用手机电量（PH 那条），两边都没有就让右半空着。
    int pct = batPct >= 0 ? batPct : phonePct;
    float batF = pct >= 0 ? pct / 100.0f : -1.0f;
    // v7.22.8 底轨改成「只要在导航就一直画」：以前 track = (tp < 0)，于是行程比例正好 0
    // （刚起步、或手机 #e 的剩余里程还没开始下降）时左半圈连灰底轨都没有，整块空白，
    // 看起来就是「左侧进度条不显示」。tp = -1（完全没数据）时才由 track 兜着，现在统一画。
    drawRingLayer(navDir != "S", ringActive ? ringShown : 0, thick, isNear ? C_ORANGE : C_YELLOW, over, tp, batF);
    // 两个百分比各自贴在自己那条环的**底部端点**上，左右对称：
    //   左 → 行程（导航走了多少），落在左侧圆环底部
    //   右 → 电量，落在右下角圆环尾部
    // 底部缺口 26° → 两条弧的下端方向是 206° / 154°，半径取 RING_R-29 就在弧内侧。
    // v7.22.10 再往下、往中间挪一点（412/84 → 419/72）：缺口区最宽，落在这里不会压到弧。
    // v7.22.11 再往下、往中间一点（419/72 → 427/54）：已经贴到底部缺口的几何极限，
    // 再低百分比的外下角就会压到环带（环内沿 RING_R-5≈217，文字角点 r 不能超过 ~216）。
    // v7.22.12 再下 6px、再往里 10px（427/54 → 433/44）：角点 r=sqrt((44+24)²+(433-233+7)²)=217.9，
    // 环内沿 220（ringThickPx=5 → 底轨半宽 2），还剩 2px。再往下就必须再往里收。
    const int PPY = 433, PPX = 44;
    // v7.22.3 行程百分比不能跟着 tp 走：tp 在临近路口会被置成 -1（环换倒计时），
    // 于是“导航进度”这个数字一到路口就消失。这里单独取一次 tripFrac()，和环无关。
    float tripPct = tripFrac();
    // v7.22.9 改成显示「还剩多少」：出发时 100%，到终点 0%，和右边电量同向递减。
    // 以前显示已走比例（0% 起步往上加），方向跟电量相反，看着像两条环在互相打架。
    if (tripPct >= 0) {
      int left = (int)lroundf((1.0f - tripPct) * 100);
      if (left < 0) left = 0; else if (left > 100) left = 100;
      String pt = String(left) + "%";
      printOutlinedO(pt, CX - PPX, PPY, 2, TRIP_LEFT_C, 2);
    }
    if (pct >= 0) {
      String pb = String(pct) + "%";
      printOutlinedO(pb, CX + PPX, PPY, 2, batF >= 0.5f ? 0x2689 : (batF >= 0.2f ? 0xFC80 : C_RED), 2);
    }
  }
  profMark(6);
  drawMapSpeed(over);
  if (!cleanOn && !cruiseOn) drawLightBadge();          // v7.19 右侧红灯标（距离米）
  profMark(7);
  // v7.17 路口放大卡：位置在车道(100~130)和车头箭头(262)之间，不挡车道信息
  junctionCardOn = juncShouldShow();
  drawMapLanes();                                       // v3.3 车道（车速下面）
  drawJunctionCard();
  profMark(8);
  drawMapBadge();
  profMark(9);
  hasCam = saveCam; tripOn = saveTrip;
  drawNavHints(300);                                    // v5.0 重新规划中 / 更快路线 / GPS 信号弱
#if HUD_UNIFIED
  // v7.16 左轨（板子自己的状态）：第一行电量，第二行地图朝向模式。
  // 以前电量在正上方、AUTO 在右边中间，现在统一到同一条竖轨、同一个胶囊形状。
  if (hudChips) {
    const int rowH = HUD_CHIP_H;
    // v7.22.1 电量胶囊从左轨搬走了（改画在右半环尾部，见下面百分比那段），
    // 空出来的最上一行让给 AUTO —— 它是导航页唯一的地图按钮，放左上角最顶上最好找。
    if (mapRotManual) {
      // v7.22.3 真的挪到最顶部：不再挂左轨，居中压在圆屏最上面一条（6~28）。
      // 这一行圆内半宽只有 52px（x≈181~285），58 宽的胶囊居中正好放得下；
      // 路口放大卡从 y=28 才开始，两者不重叠。
      const int bw = 58, bx = CX - bw / 2, y = 6;
      hudChip(bx, y, bw, rowH);
      printCentered("AUTO", bx + bw / 2, y + 4, 2, C_WHITE);
    }
  }
#else
  drawBattery(CX - 16, 18, true);                         // v6.8 电量（车速上方）；v7.2 带黑底
#endif
  if (mapZoomActive || (int32_t)(millis() - mapZoomHintUntil) < 0) {
    char zb[16];
    snprintf(zb, sizeof(zb), "ZOOM %.1fX", userMapScale);
    printCentered(zb, CX, 58, 1, mapZoomActive ? C_GREEN : C_GREY);
  }
  if (mapGestureActive) {
    char rb[32];
    snprintf(rb, sizeof(rb), "ZOOM %.1fX  ROT %d", userMapScale, (int)lroundf(mapRotHeading));
    printCentered(rb, CX, 72, 1, C_ORANGE);
  }
#if !HUD_UNIFIED
  if (mapRotManual) {                                   // v7.15.5 同款玻璃按钮，整块落在圆内（原来右边被玻璃切掉）
    // 往上挪到 300：392 那一带底部已经被行程行（399+）和转弯小牌（344+）占满了，
    // 叠上去会互相压。
    const int bw = 104, bx = 258, by = 300;
    glassPanel(bx, by, bw, 28, 14, 120);
    printCentered("AUTO", bx + bw / 2, by + 7, 2, C_WHITE);
  }
#endif
  profMark(10);
  // v2.9 小地图里不画顶部的蓝牙小圆点（会和 N 标记重叠；能收到地图就说明连着）
  needFlush = true;
  mapFrames++;
  mapDrawMsAcc += millis() - t;
  ovlMsAcc += millis() - tMapDone;
}

// v2.2 每 2 秒统计一次帧率，发给手机显示
void updateStats() {
  unsigned long now = millis();
  if (now - statAt < 2000) return;
  float secs = (now - statAt) / 1000.0f;
  if (statAt != 0 && mapFrames > 0) {
    uint32_t fc = flushCnt, fm = flushMsAcc;
    pendingStat = "S," + String(mapFrames / secs, 1) + "," + String(mapDrawMsAcc / mapFrames) + "," +
                  String(fc ? fm / fc : 0) + "," + String(qspiMHz) + "," +
                  String(mapMsAcc / mapFrames) + "," + String(ovlMsAcc / mapFrames) + "," + String(fastDev ? 1 : 0) + "," +
                  String(rasMsAcc / mapFrames) + "," + String(helperTask ? 2 : 1);   // v5.7 底图用时、几个核心在画
    String q = "Q";                                    // v5.8 分步用时（0.1 毫秒/帧）
    for (int i = 0; i < PROF_N; i++) q += "," + String(profAcc[i] / 100 / mapFrames);
    pendingProf = q;
#if FPS_SERIAL_DIAGNOSTICS
    Serial.printf("FPSSTAT %s | %s | deg=%d\n",pendingStat.c_str(),q.c_str(),screenDeg);
#endif
  }
  for (int i = 0; i < PROF_N; i++) profAcc[i] = 0;
  statAt = now; mapFrames = 0; mapDrawMsAcc = 0; mapMsAcc = 0; ovlMsAcc = 0; flushCnt = 0; flushMsAcc = 0; rasMsAcc = 0;
}
