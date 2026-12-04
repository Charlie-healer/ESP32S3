#pragma once
// 地图外圈、渐暗及风格特效。由 MotoNav.ino 按依赖顺序包含，仅编译一次。
// 画一整帧小地图
uint32_t mapFrames = 0, mapDrawMsAcc = 0, mapMsAcc = 0, ovlMsAcc = 0;
unsigned long statAt = 0;
String pendingStat = "";

// ---- v5.9 外圈和边缘渐暗：逐行、两个核心一起画 ----
static inline uint16_t blendF(uint16_t a, uint16_t b, uint32_t t) {   // t: 0~256，256 = 全是 b
  uint32_t ar = a >> 11, ag = (a >> 5) & 63, ab = a & 31;
  uint32_t br = b >> 11, bg = (b >> 5) & 63, bb = b & 31;
  uint32_t r = (ar * (256 - t) + br * t) >> 8, g = (ag * (256 - t) + bg * t) >> 8, bl = (ab * (256 - t) + bb * t) >> 8;
  return (uint16_t)((r << 11) | (g << 5) | bl);
}

// 快速 atan2（误差约 0.01°），返回 0~1：0 = 正上方，顺时针
static inline float ringAngle(float dx, float dy) {
  float ax = fabsf(dx), ay = fabsf(dy);
  float mx = fmaxf(ax, ay), mn = fminf(ax, ay);
  float a = mx > 0 ? mn / mx : 0, s2 = a * a;
  float r = ((-0.0464964749f * s2 + 0.15931422f) * s2 - 0.327622764f) * s2 * a + a;
  if (ay > ax) r = 1.57079637f - r;
  if (dx < 0) r = 3.14159265f - r;      // 这里的 “x” 是向上的分量，见下面调用
  if (dy < 0) r = -r;
  float t = r / 6.2831853f;
  return t < 0 ? t + 1 : t;
}

// 外圈参数
struct { uint16_t *fb; bool track; float prog; float ph; uint16_t pcol; bool over; float trip; float bat; uint16_t batCol; } RP;   // v7.4 trip：行程环（-1 = 不画）；v7.20 bat：电量（-1 = 没电池）
static inline float bandCov(float r, float rIn, float rOut) {
  float a = fminf(r - rIn + 0.5f, rOut - r + 0.5f);
  return a <= 0 ? 0 : (a >= 1 ? 1 : a);
}

// v6.0 整数版。坐标放大 2 倍取整：ix = 2x+1-W，iy = 2y+1-H，q = ix²+iy² = 4×半径²
#define RQ_MIN  (4 * 209 * 209)              // 半径 209 以内不用管
#define RQ_MAX  (4 * 235 * 235)              // 半径 235 以外整段清零
#define RQ_SH   4
uint16_t *rq2r = nullptr;                    // (q - RQ_MIN) >> 4 → 半径 × 64
int16_t ringInH[LCD_HEIGHT], ringOutH[LCD_HEIGHT];   // 每行：内圈半宽（以内跳过）、外圈半宽（以外清零）
float ringUx = 0, ringUy = -1;               // 进度条末端方向
float tripUx = 0, tripUy = -1;               // v7.4 行程环“走过 / 没走”交界方向
// v7.20 左右半环各自的“填充终点方向”（单位向量）：左半从 6 点向上长，右半从 12 点向下长
// v7.21 起点也单独存一份：上下各留 RING_HALF_GAP_DEG 的空隙，
//   左半 角度 [180+gap, 180+gap+span×trip]，右半 角度 [gap, gap+span×bat]，span = 180-2gap
float tripSx = 0, tripSy = 1;                // 左半起点（180°+gap）
float tripEx = 0, tripEy = 1;                // 左半终点
// v7.22.10 左半「剩余」段：贴着顶部缺口，从 12 点往下 span×(1-trip)。
// 这样行程减少时是顶端往下缩（和右侧电量一致），不是底部往上退。
float tripRsx = 0, tripRsy = 1;              // 剩余段起点（更靠下的那端）
float tripRex = 0, tripRey = -1;             // 剩余段终点（顶部缺口下沿）
float batSx = 0, batSy = -1;                 // 右半起点（gap）
float batEx = 0, batEy = -1;                 // 右半终点
// v7.21.1 底轨也跟着断开：整条环画成两段 —— 右段 [gap, 180-gap]、左段 [180+gap, 360-gap]。
// 原来底轨是整圈，两半再怎么留空也被这条灰线连在一起，看着就是“一条连着的进度条”。
float trSx = 0, trSy = -1, trEx = 0, trEy = 1;   // 底轨右段：起点 / 终点方向
float tlSx = 0, tlSy = 1, tlEx = 0, tlEy = -1;   // 底轨左段：起点 / 终点方向
// v7.22 缺口遮罩用的正切值（tan(顶部缺口半角) / tan(底部缺口半角)），drawRingLayer 里算一次
float gapTopTan = 0.2126f, gapBotTan = 0.4877f;

bool ringTablesInit() {
  if (rq2r) return true;
  int n = ((RQ_MAX - RQ_MIN) >> RQ_SH) + 2;
  rq2r = (uint16_t *)heap_caps_malloc(n * 2, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (!rq2r) return false;
  for (int k = 0; k < n; k++) rq2r[k] = (uint16_t)(sqrtf((float)(RQ_MIN + (k << RQ_SH) + 8)) * 32.0f);   // √q/2×64
  for (int y = 0; y < LCD_HEIGHT; y++) {
    int iy = 2 * y + 1 - LCD_HEIGHT;
    long iy2 = (long)iy * iy;
    int hin = 0, hout = 0;
    for (int x = LCD_WIDTH / 2; x < LCD_WIDTH; x++) {                // 右半边往外找
      int ix = 2 * x + 1 - LCD_WIDTH;
      long q = (long)ix * ix + iy2;
      if (q < RQ_MIN) hin = x - LCD_WIDTH / 2 + 1;
      if (q < RQ_MAX) hout = x - LCD_WIDTH / 2 + 1;
    }
    ringInH[y] = hin; ringOutH[y] = hout;
  }
  return true;
}

// 环的粗细由 DeviceContext.h 的 ringThickPx 决定（手机 #RING 可调）：
//   底轨   半宽 ringTrackH() = 弧宽 / 2
//   行程环 半宽 ringTripH()  = 弧宽 / 4
//   进度弧 半宽 = 弧宽 / 2（drawRingLayer 传进来的 thick / 2）
// 三层都由同一个值推出来，改粗细不会露出不同心的毛边。

// 一段圆环的覆盖率（0~64）：r64 = 半径×64；带宽 [a, b]
static inline int bandCov64(int r64, int a, int b) {
  int c = min(r64 - (a * 64 - 32), (b * 64 + 32) - r64);
  return c <= 0 ? 0 : (c >= 64 ? 64 : c);
}

// 半透明叠加：a = 覆盖率 0~64，alpha = 0~256 的不透明度
static inline uint16_t ringBlend(uint16_t c, uint16_t col, int a, int alpha) {
  return blendF(c, col, (uint32_t)(a * alpha) >> 6);
}

#include "../../RingFastColors.h"
uint16_t* ringFastColors=nullptr;
RingFastColors::Key ringFastKey={};
bool ringFastValid=false,ringFastTried=false;
void prepareRingFastColors() {
  if(!ringFastColors && !ringFastTried) {
    ringFastTried=true;
    const size_t bytes=4*RingFastColors::Count*sizeof(uint16_t);
    if(heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)>bytes+32768)
      ringFastColors=(uint16_t*)heap_caps_malloc(bytes,MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
    Serial.printf("FPS RINGCACHE ready=%d bytes=%u internalFree=%u\n",ringFastColors!=nullptr,(unsigned)bytes,(unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));
  }
  if(!ringFastColors)return;
  RingFastColors::Key key={RP.track,RP.trip>=0,RP.prog>0.002f,RP.over,(int)RP.ph,RP.pcol};
  if(ringFastValid && RingFastColors::same(key,ringFastKey))return;
  for(int phase=0;phase<4;phase++)for(int i=0;i<RingFastColors::Count;i++)
    ringFastColors[phase*RingFastColors::Count+i]=RingFastColors::color(i+RingFastColors::First,phase,key,RING_R,TRIP_H,C_TRACK,TRIP_DONE_C,TRIP_LEFT_C,C_RED);
  ringFastKey=key;ringFastValid=true;
}
static inline __attribute__((always_inline)) void ringPixel(uint16_t *px, int ix, long iy2, int iy) {
  long q = (long)ix * ix + iy2;
  int k = (int)((q - RQ_MIN) >> RQ_SH);
  int r64 = rq2r[k < 0 ? 0 : k];
#if RING_OVERLAY
  // 叠加模式（1.75C）：环只画自己那一窄条，其它像素原样留给地图，不再铺 211~240 的黑底。
  // alpha：底轨 110、行程环 165、进度弧 215、超速圈 200（256 = 完全不透明）。
  if (r64 <= (RING_R - 13) * 64 || r64 >= (RING_R + 13) * 64) return;
  // v7.22 缺口遮罩：上下两个缺口里，所有层（底轨 / 行程 / 电量 / 倒计时 / 超速）一律不画。
  // 之前只是让底轨和两条半环各自缩进，但倒计时弧有“prog 接近 1 就整圈全画”的分支，
  // 一满格就把两个缺口重新填满 —— 屏幕上看到的就是一条闭合的、连着的环。
  // 判定用正切：上半缺口 |θ|<gT ⟺ |ix| < (-iy)·tan(gT)，下半 |θ|<gB ⟺ |ix| < iy·tan(gB)。
  if (iy < 0) { float lim = (-iy) * gapTopTan; if (ix > -lim && ix < lim) return; }
  else if (iy > 0) { float lim = iy * gapBotTan; if (ix > -lim && ix < lim) return; }
  uint16_t c = *px;
  int a;
  const int th = ringTrackH(), thTrip = ringTripH();
  if (RP.track) {
    a = bandCov64(r64, RING_R - th, RING_R + th);
    if (a) {
      // v7.21.1 底轨也断成两段（上下各一个缺口），否则灰线把左右两条进度条连成一条
      bool seg = ix >= 0 ? ((iy * trSx - ix * trSy) >= 0 && (ix * trEy - iy * trEx) >= 0)
                         : ((iy * tlSx - ix * tlSy) >= 0 && (ix * tlEy - iy * tlEx) >= 0);
      if (seg) c = ringBlend(c, C_TRACK, a, ringAlphaOf(110));
    }
  }
  // v7.20 环拆成左右两半（宣传图那种对称表盘）：
  //   左半 = 导航行程，从 6 点往 12 点方向长（角度 180°→360°）；
  //   右半 = 电量，从 12 点往 6 点方向长（角度 0°→180°）。
  // 两段都是“从下往上/从上往下”各占一半，互不重叠；trip/bat 为 -1 时那半不画，只留底轨。
  // v7.22.13 左半圈「剩余」段改成真正的从上往下缩：
  //   剩余（绿）贴着底部缺口，长度 span×(1-trip) —— 也就是说绿段的**顶端**随行程往下退；
  //   已走（灰）贴着顶部缺口，长度 span×trip，从 12 点往下铺。
  //   之前是反的：绿贴在顶部、从下往上被吃掉，用户看到的就是「从下往上缩减」。
  if (RP.trip >= 0 && ix < 0) {
    a = bandCov64(r64, RING_R - thTrip, RING_R + thTrip);
    if (a) {
      bool leftSeg = (iy * tlSx - ix * tlSy) >= 0 && (ix * tlEy - iy * tlEx) >= 0;
      if (leftSeg) {
        // 已走：从分界角到顶部缺口下沿
        bool doneSeg = RP.trip > 0.002f &&
                       (iy * tripRsx - ix * tripRsy) >= 0 && (ix * tripRey - iy * tripRex) >= 0;
        // 剩余：从底部缺口上沿到分界角
        bool remSeg = RP.trip < 0.9999f &&
                      (iy * tripSx - ix * tripSy) >= 0 && (ix * tripEy - iy * tripEx) >= 0;
        if (doneSeg) c = ringBlend(c, TRIP_DONE_C, a, ringAlphaOf(190));
        else if (remSeg) c = ringBlend(c, TRIP_LEFT_C, a, ringAlphaOf(190));
      }
    }
  }
  if (RP.bat > 0.002f) {
    a = bandCov64(r64, RING_R - thTrip, RING_R + thTrip);
    if (a && ix >= 0 && (iy * batSx - ix * batSy) >= 0 && (ix * batEy - iy * batEx) >= 0)
      c = ringBlend(c, RP.batCol, a, ringAlphaOf(190));
  }
  if (RP.prog > 0.002f) {
    int h = (int)RP.ph;
    a = bandCov64(r64, RING_R - h, RING_R + h);
    if (a && ix >= 0) {
      // v7.22.13 倒计时弧只走右半圈（12 点 → 6 点）：以前 prog>0.5 会越到左半圈，
      // 把行程进度条整条盖成黄色，用户看到的就是「一条黄色往上长的进度条」。
      bool before = (ix * ringUy - iy * ringUx) >= 0;
      bool in = RP.prog >= 0.9999f ? true : before;
      if (in) c = ringBlend(c, RP.pcol, a, ringAlphaOf(215));
    }
  }
  if (RP.over) { a = bandCov64(r64, 228, 233); if (a) c = ringBlend(c, C_RED, a, ringAlphaOf(200)); }
  *px = c;
#else
  if(ringFastColors && ringFastValid && r64>=RingFastColors::First && r64<=RingFastColors::Last) {
    bool right=ix>=0;int phase=0;
    if(RP.trip>=0) {
      bool before=(ix*tripUy-iy*tripUx)>=0;
      bool done=RP.trip>=0.9999f?true:RP.trip<=0.0001f?false:(RP.trip<=0.5f?(right&&before):(right||before));
      if(done)phase|=2;
    }
    if(RP.prog>0.002f) {
      bool before=(ix*ringUy-iy*ringUx)>=0;
      if(RP.prog>=0.9999f || (RP.prog<=0.5f?(right&&before):(right||before)))phase|=1;
    }
    *px=ringFastColors[phase*RingFastColors::Count+r64-RingFastColors::First];return;
  }
  uint16_t c = *px;
  int a = bandCov64(r64, 211, 240);
  if (a) c = a >= 64 ? C_BLACK : blendF(c, C_BLACK, a * 4);
  if (RP.track) { int th = ringTrackH(); a = bandCov64(r64, RING_R - th, RING_R + th); if (a) c = a >= 64 ? C_TRACK : blendF(c, C_TRACK, a * 4); }
  if (RP.trip >= 0) {                                  // v7.4 行程环：走过的灰，没走的绿
    int th = ringTripH();
    a = bandCov64(r64, RING_R - th, RING_R + th);
    if (a) {
      bool right = ix >= 0;
      bool before = (ix * tripUy - iy * tripUx) >= 0;
      bool done = RP.trip >= 0.9999f ? true : RP.trip <= 0.0001f ? false : (RP.trip <= 0.5f ? (right && before) : (right || before));
      uint16_t tc = done ? TRIP_DONE_C : TRIP_LEFT_C;
      c = a >= 64 ? tc : blendF(c, tc, a * 4);
    }
  }
  if (RP.prog > 0.002f) {
    int h = (int)RP.ph;
    a = bandCov64(r64, RING_R - h, RING_R + h);
    if (a) {
      // 在进度范围内吗：正上方顺时针转到末端方向 (ux, uy)
      bool right = ix >= 0;
      bool before = (ix * ringUy - iy * ringUx) >= 0;
      bool in = RP.prog >= 0.9999f ? true : (RP.prog <= 0.5f ? (right && before) : (right || before));
      if (in) c = a >= 64 ? RP.pcol : blendF(c, RP.pcol, a * 4);
    }
  }
  if (RP.over) { a = bandCov64(r64, 228, 233); if (a) c = a >= 64 ? C_RED : blendF(c, C_RED, a * 4); }
  *px = c;
#endif
}

void __attribute__((optimize("O3"))) ringRows(int y0, int y1, int step) {
  uint16_t *fb = RP.fb;
  const int W = LCD_WIDTH, HW = LCD_WIDTH / 2;
  for (int y = y0; y < y1; y += step) {
    uint16_t *row = fb + y * W;
    int iy = 2 * y + 1 - LCD_HEIGHT;
    long iy2 = (long)iy * iy;
    int ho = ringOutH[y], hi = ringInH[y];
    // 圆外两头：整段清零（黑色 = 0）
    if (HW - ho > 0) memset(row, 0, (HW - ho) * 2);
    if (HW + ho < W) memset(row + HW + ho, 0, (W - HW - ho) * 2);
    // 左边一段 [HW-ho, HW-hi)，右边一段 [HW+hi, HW+ho)
    for (int x = HW - ho; x < HW - hi; x++) ringPixel(row + x, 2 * x + 1 - W, iy2, iy);
    for (int x = HW + hi; x < HW + ho; x++) ringPixel(row + x, 2 * x + 1 - W, iy2, iy);
  }
}

// 画外圈：黑边 + 进度环底（track）+ 进度条（prog 0~1，粗 thick）+ 超速红圈
void drawRingLayer(bool track, float prog, int thick, uint16_t pcol, bool over, float trip, float bat) {
  RP.fb = gfx->getFramebuffer();
  if (!RP.fb) return;
  RP.track = track; RP.prog = prog > 1 ? 1 : prog; RP.ph = thick / 2.0f; RP.pcol = pcol; RP.over = over;
  RP.trip = trip; tripUx = sinf(trip * 2 * PI); tripUy = -cosf(trip * 2 * PI);
  // 左半：trip 从 6 点(180°) 向 12 点(360°) 生长；右半：bat 从 12 点(0°) 向 6 点(180°) 生长。
  // v7.21 两端各留缺口；v7.21.2 顶部 12°、底部 26°（底部缺口给环下的百分比腾位置）。
  const float gT = RING_HALF_GAP_DEG * PI / 180.0f;
  const float gB = RING_BOTTOM_GAP_DEG * PI / 180.0f;
  const float span = PI - gT - gB;                     // 每个半环真正可用的角度（142°）
  gapTopTan = tanf(gT); gapBotTan = tanf(gB);          // v7.22 缺口遮罩用
  // 底轨两段（和两半弧共用同一组缺口边界，缺口才对得上）
  float rgs = gT, rge = PI - gB, lgs = PI + gB, lge = 2.0f * PI - gT;
  trSx = sinf(rgs); trSy = -cosf(rgs);
  trEx = sinf(rge); trEy = -cosf(rge);
  tlSx = sinf(lgs); tlSy = -cosf(lgs);
  tlEx = sinf(lge); tlEy = -cosf(lge);
  float ts = PI + gB;
  tripSx = sinf(ts); tripSy = -cosf(ts);
  float tf = trip > 0 ? (trip > 1 ? 1.0f : trip) : 0.0f;
  // v7.22.13 绿段（剩余）贴底：长度 span×(1-trip)，顶端随行程下降；
  // 分界角由 12 点往 6 点走，灰段（已走）从分界角铺到顶部缺口下沿。
  float ta = ts + span * (1.0f - tf);
  tripEx = sinf(ta); tripEy = -cosf(ta);
  tripRsx = tripEx; tripRsy = tripEy;                 // 灰段起点 = 分界角
  tripRex = -sinf(gT); tripRey = -cosf(gT);           // 灰段终点 = 2π−gT
  RP.bat = bat;
  RP.batCol = bat >= 0.5f ? 0x2689 : (bat >= 0.2f ? 0xFC80 : C_RED);   // 绿 / 橙 / 红
  float bs = gT;
  batSx = sinf(bs); batSy = -cosf(bs);
  float bf = bat > 0 ? (bat > 1 ? 1.0f : bat) : 0.0f;
  float ba = bs + span * bf;
  batEx = sinf(ba); batEy = -cosf(ba);
  if (!ringTablesInit()) {                             // 内存不够：退回老办法
#if !RING_OVERLAY
    fillRingBand(0, 1, 211, 240, C_BLACK);
#endif
    if (trip >= 0) drawTripRing(trip);
    if (track) drawRingTrack();
    if (prog > 0.002f) drawRingProgress(prog, thick, pcol);
    if (over) fillRingBand(0, 1, 228, 233, C_RED);
    return;
  }
  ringUx = sinf(RP.prog * 2 * PI); ringUy = -cosf(RP.prog * 2 * PI);
#if RING_OVERLAY
  // v7.22.13 1.75C 的倒计时弧改成「右半圈满格」：prog=1 正好走完 12 点→6 点那 142°，
  // 不再绕到左半圈去，左半圈固定留给行程进度条。
  ringUx = sinf(RP.prog * PI); ringUy = -cosf(RP.prog * PI);
#endif
#if !RING_OVERLAY
  // 预计算的颜色表是按出厂粗细做的，手机把环调粗/调细以后对不上，改走逐像素慢路径
  if (ringThickPx == ringThickDefault) prepareRingFastColors();
  else ringFastValid = false;
#endif
  parallelRows(ringRows, 0, LCD_HEIGHT);
  if (RP.prog > 0.002f) {                              // 进度条末端的圆头
    // v7.22 起点圆头不再画：它固定落在 12 点正上方，也就是顶部缺口正中，
    // 缺口里冒出一个实心圆点，看着就是“环还连着”。末端落进缺口时同样跳过。
    float h = RP.ph, a = RP.prog * (RING_OVERLAY ? PI : 2.0f * PI);
    if (a > gT && a < (RING_OVERLAY ? PI : 2.0f * PI) - gB)
      aaDisc(CX + RING_R * sinf(a), CX - RING_R * cosf(a), h, pcol);
  }
  if (trip >= 0) drawTripDot(trip);
}

// 边缘渐暗：半径 r0~r1 之间越往外越暗；暗度按 “半径平方” 查表（表放在芯片内部内存）
uint8_t *vigKeep = nullptr;                // 下标 = 半径² - r0²，值 = 保留亮度（1~256 存成 0~255）
int vigK0 = 0, vigK1 = 0, vigCap = 0;
struct { uint16_t *fb; float r0, r1; } VP;

void __attribute__((optimize("O3"))) vignetteRows(int y0, int y1, int step) {
  uint16_t *fb = VP.fb;
  float r0 = VP.r0, r1 = VP.r1, ri2 = r0 * r0, ro2 = r1 * r1;
  for (int y = y0; y < y1; y += step) {
    float dy = y + 0.5f - CX, dy2 = dy * dy;
    if (dy2 >= ro2) continue;
    float ho = sqrtf(ro2 - dy2), hi = dy2 < ri2 ? sqrtf(ri2 - dy2) : -1;
    uint16_t *row = fb + y * LCD_WIDTH;
    for (int side = 0; side < 2; side++) {
      int xa, xb;
      if (hi < 0) { if (side) break; xa = (int)(CX - ho); xb = (int)(CX + ho); }
      else if (side == 0) { xa = (int)(CX - ho); xb = (int)(CX - hi) + 1; }
      else { xa = (int)(CX + hi); xb = (int)(CX + ho) + 1; }
      xa = max(xa, 0); xb = min(xb, LCD_WIDTH - 1);
      for (int x = xa; x <= xb; x++) {
        float dx = x + 0.5f - CX;
        int k = (int)(dx * dx + dy2) - vigK0;
        if (k < 0 || k >= vigK1 - vigK0) continue;
        uint32_t keep = (uint32_t)vigKeep[k] + 1;
        if (keep >= 256) continue;
        uint32_t c = row[x];
        row[x] = (uint16_t)((((c >> 11) * keep >> 8) << 11) | ((((c >> 5) & 63) * keep >> 8) << 5) | ((c & 31) * keep >> 8));
      }
    }
  }
}

void drawVignette(float r0, float r1, int maxDark) {
  VP.fb = gfx->getFramebuffer();
  if (!VP.fb) return;
  if (!vigKeep || vigK0 != (int)(r0 * r0) || vigK1 != (int)(r1 * r1) + 1) {
    vigK0 = (int)(r0 * r0); vigK1 = (int)(r1 * r1) + 1;
    // 表按最外圈那次的半径平方差分配；换更大的范围时要重新分配，否则会越界写。
    int need = vigK1 - vigK0 + 64;
    if (vigCap < need) {
      if (vigKeep) { free(vigKeep); vigKeep = nullptr; vigCap = 0; }
      vigKeep = (uint8_t *)heap_caps_malloc(need, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
      vigCap = vigKeep ? need : 0;
    }
    if (!vigKeep) { radarVignette(r0, r1, maxDark); return; }
    for (int k = 0; k < vigK1 - vigK0; k++) {
      float r = sqrtf((float)(k + vigK0) + 0.5f);
      float t = (r - r0) / (r1 - r0);
      if (t < 0) t = 0;
      if (t > 1) t = 1;
      int dark = (int)(t * t * maxDark);
      vigKeep[k] = (uint8_t)(255 - dark);
    }
  }
  VP.r0 = r0; VP.r1 = r1;
  parallelRows(vignetteRows, (int)(CX - r1) - 1, (int)(CX + r1) + 2);
}

// v7.19 顶部渐变遮罩（宣传图「深色渐变顶遮罩」）：越靠上越暗，y >= SCRIM_Y_END 完全不压。
// 目的和车速暗底一样 —— 白色距离字/转向箭头压在任何底图上都能看清，但比整块暗底自然。
#ifndef SCRIM_Y_END
#define SCRIM_Y_END 126        // 渐变到这一行结束（路口卡 132 之上）
#endif
#ifndef SCRIM_MAX_DARK
#define SCRIM_MAX_DARK 150     // 最顶端压掉的亮度（0~255）
#endif
// v7.19.2 4×4 有序抖动表：逐行整数 keep 在 RGB565 上每 3~5 行才跳一级（蓝通道步进 8、
// 绿通道步进 4），于是整片渐变出现一条条横纹。
// v8.4 抖动方式改掉：原来是把 keep 本身按行偏 ±8，等于**整行亮度**整体上下跳，
// 4 行一个循环。深色卫星底图上（R/B 只有 5 位、G 6 位）同一行里三个通道进位不一致，
// 于是每一道横纹都偏一种颜色 —— 看起来就是「彩色横条」，直路没有路口卡挡住时最明显。
// 现在 keep 只跟 y 连续变化，抖动加到乘完的乘积上（0~240 的舍入偏置，逐像素不同），
// 只影响该像素往哪边舍入，不改变整行亮度，亮度连续、色相不变。
static const uint8_t kScrimBayer[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
void drawTopScrim() {
  uint16_t *fb = gfx->getFramebuffer();
  if (!fb) return;
  const int yEnd = min(SCRIM_Y_END, LCD_HEIGHT);
  for (int y = 0; y < yEnd; y++) {
    float k = 1.0f - (float)y / (float)yEnd;
    int dark = (int)(SCRIM_MAX_DARK * k * k);
    if (dark <= 2) break;
    int keep = 255 - dark;
    float dyp = y + 0.5f - CX;
    float h2 = (float)CX * CX - dyp * dyp;             // 圆内那一段才画
    if (h2 <= 0) continue;
    int half = (int)sqrtf(h2);
    int xa = max(0, (int)CX - half), xb = min(LCD_WIDTH - 1, (int)CX + half);
    uint16_t *row = fb + (size_t)y * LCD_WIDTH;
    const uint8_t *brow = kScrimBayer + (y & 3) * 4;
    for (int x = xa; x <= xb; x++) {
      // 抖动表按行错位，避免竖着也排成固定花纹
      uint32_t dth = (uint32_t)brow[(x + (y >> 2)) & 3] * 16u;   // 0~240
      uint32_t p = row[x];
      // 三个通道必须各算各的：以前用 (p & 0xF81F) * keep 把 R 和 B 打包在一个字里，
      // R 的乘积右移后会溢出到 bit 3~4（属于 B 的 5 位字段），B 就跟着跳 16~20 级 ——
      // 一行一个抖动值，于是深色卫星底上出现一道道带颜色的横条。
      uint32_t r = ((p >> 11) & 0x1F) * (uint32_t)keep + dth;
      uint32_t g = ((p >> 5) & 0x3F) * (uint32_t)keep + dth;
      uint32_t b = (p & 0x1F) * (uint32_t)keep + dth;
      row[x] = (uint16_t)((((r >> 8) & 0x1F) << 11) | (((g >> 8) & 0x3F) << 5) | ((b >> 8) & 0x1F));
    }
  }
}

// ================= v6.1 风格特效 =================
static inline void projXY(float x, float y, float cx, float cy, float sc, float cs, float sn, float &px, float &py) {
  px = CX + sc * ((x - cx) * cs - (y - cy) * sn);
  py = MAP_PY - sc * ((x - cx) * sn + (y - cy) * cs);
}

// 蓝图：跟着地图走的网格，每 50 米一条线
void drawBlueprintGrid(float cx, float cy, float sc, float cs, float sn, float viewR) {
  const float G = 50;
  uint16_t col = nightOn ? 0x1A0F : 0x2AB2;
  float x0 = floorf((cx - viewR) / G) * G, y0 = floorf((cy - viewR) / G) * G;
  for (float g = x0; g <= cx + viewR; g += G) {
    float ax, ay, bx, by;
    projXY(g, cy - viewR, cx, cy, sc, cs, sn, ax, ay); projXY(g, cy + viewR, cx, cy, sc, cs, sn, bx, by);
    gfx->drawLine((int)ax, (int)ay, (int)bx, (int)by, col);
  }
  for (float g = y0; g <= cy + viewR; g += G) {
    float ax, ay, bx, by;
    projXY(cx - viewR, g, cx, cy, sc, cs, sn, ax, ay); projXY(cx + viewR, g, cx, cy, sc, cs, sn, bx, by);
    gfx->drawLine((int)ax, (int)ay, (int)bx, (int)by, col);
  }
}

// 雷达：三圈距离环 + 绕着车转的扫描线（后面拖一串渐暗的线）
void drawRadarSweep() {
  for (int r = 70; r <= 210; r += 70) gfx->drawCircle(CX, MAP_PY, r, 0x0A44);
  float a0 = (millis() % 3200) / 3200.0f * 2 * PI;
  const int TRAIL = 26;
  for (int k = TRAIL - 1; k >= 0; k--) {
    float a = a0 - k * 0.022f;
    uint16_t c = blendF(0x00C1, 0x8FF4, (uint32_t)((TRAIL - k) * 256 / TRAIL));
    gfx->drawLine(CX, MAP_PY, (int)(CX + sinf(a) * 300), (int)(MAP_PY - cosf(a) * 300), c);
  }
}

// 寻宝罗盘：屏幕上一层淡淡的六边形网格（开机第一次用时把网格上的像素位置算好存起来）
uint32_t *hexIdx = nullptr;
int hexN = 0;
bool hexTried = false;
void buildHexGrid() {
  hexTried = true;
  uint8_t *m = (uint8_t *)ps_malloc(LCD_WIDTH * LCD_HEIGHT);
  if (!m) return;
  memset(m, 0, LCD_WIDTH * LCD_HEIGHT);
  const float R = 26, H = R * 1.7320508f;
  auto line = [&](float x0, float y0, float x1, float y1) {
    int n = (int)(fmaxf(fabsf(x1 - x0), fabsf(y1 - y0))) + 1;
    for (int i = 0; i <= n; i++) {
      int x = (int)(x0 + (x1 - x0) * i / n), y = (int)(y0 + (y1 - y0) * i / n);
      if (x >= 0 && x < LCD_WIDTH && y >= 0 && y < LCD_HEIGHT) m[y * LCD_WIDTH + x] = 1;
    }
  };
  for (int col = -1; col * R * 1.5f < LCD_WIDTH + R; col++)
    for (int row = -1; row * H < LCD_HEIGHT + H; row++) {
      float cx = col * R * 1.5f, cy = row * H + ((col & 1) ? H / 2 : 0);
      for (int k = 0; k < 6; k++) {
        float a0 = k * PI / 3, a1 = (k + 1) * PI / 3;
        line(cx + R * cosf(a0), cy + R * sinf(a0), cx + R * cosf(a1), cy + R * sinf(a1));
      }
    }
  int cnt = 0;
  for (int i = 0; i < LCD_WIDTH * LCD_HEIGHT; i++) if (m[i]) cnt++;
  hexIdx = (uint32_t *)ps_malloc(sizeof(uint32_t) * (cnt + 1));
  if (hexIdx) {
    for (int y = 0; y < LCD_HEIGHT; y++) {
      float dy = y + 0.5f - CX;
      for (int x = 0; x < LCD_WIDTH; x++) {
        if (!m[y * LCD_WIDTH + x]) continue;
        float dx = x + 0.5f - CX;
        if (dx * dx + dy * dy < 206.0f * 206.0f) hexIdx[hexN++] = y * LCD_WIDTH + x;
      }
    }
  }
  free(m);
}

void drawHexGrid() {
  if (!hexTried) buildHexGrid();
  if (!hexIdx) return;
  uint16_t *fb = gfx->getFramebuffer();
  for (int i = 0; i < hexN; i++) { uint16_t &p = fb[hexIdx[i]]; p = blendF(p, 0x3A4F, 80); }
}

// 寻宝罗盘：外圈刻度（每 5° 一根，东南西北长一点）+ 方位字母，跟着车头转
void drawCompassRose(float hdgDeg) {
  for (int k = 0; k < 72; k++) {
    float a = (k * 5 - hdgDeg) * PI / 180;
    bool major = k % 18 == 0;
    float r0 = 208, r1 = major ? 192 : (k % 2 == 0 ? 199 : 203);
    float sx = sinf(a), cy = -cosf(a);
    uint16_t c = major ? 0xFD80 : 0x7B48;
    gfx->drawLine((int)(CX + sx * r0), (int)(CX + cy * r0), (int)(CX + sx * r1), (int)(CX + cy * r1), c);
    if (major) gfx->drawLine((int)(CX + sx * r0) + 1, (int)(CX + cy * r0), (int)(CX + sx * r1) + 1, (int)(CX + cy * r1), c);
  }
  const char *L[4] = {"N", "E", "S", "W"};
  for (int k = 0; k < 4; k++) {
    float a = (k * 90 - hdgDeg) * PI / 180;
    float x = CX + sinf(a) * 178, y = CX - cosf(a) * 178;
    if (k == 0) obsAdd(x - 10, y - 10, x + 10, y + 10);
    printOutlined(L[k], (int)x, (int)y - 7, 2, k == 0 ? 0xFD80 : 0x7B48);
  }
}

// 寻宝罗盘：目的地 = 琥珀色菱形 + 往外扩的脉冲圈
void drawCompassBlip(float px, float py, bool outside) {
  if (!outside) {
    float ph = (millis() % 1400) / 1400.0f;
    for (int k = 0; k < 2; k++) {
      float t = fmodf(ph + k * 0.5f, 1.0f);
      int r = (int)(12 + t * 20);
      uint16_t c = blendF(0xFD80, TH.block, (uint32_t)(t * 256));
      gfx->drawCircle((int)px, (int)py, r, c);
      gfx->drawCircle((int)px, (int)py, r + 1, c);
    }
  }
  float s = outside ? 8 : 11;
  gfx->fillTriangle(px, py - s - 2, px + s + 2, py, px - s - 2, py, C_BLACK);
  gfx->fillTriangle(px, py + s + 2, px + s + 2, py, px - s - 2, py, C_BLACK);
  gfx->fillTriangle(px, py - s, px + s, py, px - s, py, 0xFD80);
  gfx->fillTriangle(px, py + s, px + s, py, px - s, py, 0xFD80);
}
