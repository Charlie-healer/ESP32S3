#pragma once
// v7.17 路口放大卡（Junction View，固件自绘版）。
//
// 手机上高德给的路口放大图（CrossOverlay.h，bulk type 7）是精确的，但：
//   1) 只在复杂路口才回调，普通丁字/十字路口没有；
//   2) 图是白底绿路，压到夜色/霓虹这类深色主题上很跳。
// 所以这里再做一张“自绘”的兜底卡：只用板子本来就有的路线几何画一张放大图 ——
// 绿色粗带 = 车要走的道路，金色细线 = 导航路线，白点是当前位置。任何主题下配色一致，
// 也不编造不存在的横向路口（只画真实路线，不会把人带错）。
//
// 三档，手机用 "#XJ,<mode>" 调，存 NVS：
//   0 关         —— 路口不出卡片
//   1 自绘       —— 只用这张卡
//   2 自动（默认）—— 有高德放大图就用高德图，没有才自绘
//
// 卡片位置和 CrossOverlay 统一：顶部居中、y = JUNC_Y，两边留一点边距，
// 挡住的是“前方路况”那块，不动车速和底部转向牌。
// v7.20 车速表挪到左侧以后，顶部正中空出来了，卡片整块搬进「顶部渐变」里（0~126）：
// 28~124，渐变就是它的底。
// v7.21 连卡片本身也去掉：不再垫圆角面板、不再画边框，道路带/金色路线/车头箭头/距离字
// 直接压在渐变上（渐变到 126 收尾，正好也是它的下沿）。
// 宽从 210 收到 190，圆屏在 y=28 处半宽只有 115，再宽就被圆边切了。
#define JUNC_W       190
#define JUNC_H       96
#define JUNC_Y       28            // 顶部渐变区内：上沿 28、下沿 124，渐变到 126 收尾
#define JUNC_R       14            // 圆角
#define JUNC_PAD     8             // 内容再往里缩，四角留出圆角，不画直角
// v7.19.2 160 米内才出现（原来 260）：260 米在城市里几乎一直满足，看起来就是“常驻”，
// 和用户期望的“临到路口才跳出来”不符。高德那张 3D 放大图也是在靠近路口时短暂出现。
#define JUNC_SHOW_M  160           // 进路口多少米内显示
#define JUNC_SCALE   2.05f         // 卡片里的比例尺（屏幕像素 / 米）；卡缩小后同比调
#define JUNC_SPAN_M  58.0f         // 卡片里往前、往后各看多少米

// 卡片里用的颜色（和地图主题无关，保证任何主题下都一眼能看清）
#define JC_BAND      0x2E4D        // 道路绿 #2ECC71
#define JC_BAND_D    0x02C5        // 道路描边（深绿）
#define JC_GOLD      0xFD20        // 路线金
#define JC_GOLD_D    0x6A60        // 路线描边（暗金）

// 路线“段号 + 段内比例” → 里程（米）
static inline float juncMetersAtU(float u) {
  if (!routeCum || routeN < 2) return 0;
  int i = (int)u;
  if (i < 0) i = 0;
  if (i >= routeN - 1) return routeCum[routeN - 1];
  float f = u - i;
  return routeCum[i] + (routeCum[i + 1] - routeCum[i]) * f;
}

bool juncShouldShow() {
  if (junctionMode <= 0) return false;
  if (!inNav || cruiseOn || cleanOn) return false;
  if (navDir.length() == 0 || navDir == "S" || navDir == "A") return false;
  if (navDist <= 3 || navDist > JUNC_SHOW_M) return false;   // v7.19.2 只在快到路口这一段出
  if (!routeCum || routeN < 3 || routeFrame != posFrame || routeProg < 0) return false;
  // mode 2：手机已经推来高德那张图就让给高德（那张更准）
  if (junctionMode == 2 && crossValid && crossShow) return false;
  return true;
}

// Liang-Barsky：把一条线段裁到矩形里，完全在外返回 false
static bool juncClipSeg(float &x0, float &y0, float &x1, float &y1,
                        float bx0, float by0, float bx1, float by1) {
  float dx = x1 - x0, dy = y1 - y0, t0 = 0, t1 = 1;
  const float p[4] = {-dx, dx, -dy, dy};
  const float q[4] = {x0 - bx0, bx1 - x0, y0 - by0, by1 - y0};
  for (int i = 0; i < 4; i++) {
    if (fabsf(p[i]) < 1e-6f) {
      if (q[i] < 0) return false;
      continue;
    }
    float r = q[i] / p[i];
    if (p[i] < 0) {
      if (r > t1) return false;
      if (r > t0) t0 = r;
    } else {
      if (r < t0) return false;
      if (r < t1) t1 = r;
    }
  }
  float nx0 = x0 + dx * t0, ny0 = y0 + dy * t0;
  float nx1 = x0 + dx * t1, ny1 = y0 + dy * t1;
  x0 = nx0; y0 = ny0; x1 = nx1; y1 = ny1;
  return true;
}

// 把已经变换到卡片坐标的一串点按线段裁进矩形后逐段画（w 是线宽）
static void juncDrawClipped(const float *px, const float *py, int n, float w, uint16_t c,
                            float bx0, float by0, float bx1, float by1) {
  static float ax[2], ay[2];
  for (int i = 0; i + 1 < n; i++) {
    float x0 = px[i], y0 = py[i], x1 = px[i + 1], y1 = py[i + 1];
    if (!juncClipSeg(x0, y0, x1, y1, bx0, by0, bx1, by1)) continue;
    ax[0] = x0; ax[1] = x1;
    ay[0] = y0; ay[1] = y1;
    mapPolyline(ax, ay, 2, w, c, true);
  }
}

// 卡片里的路线几何（一次变换，四遍描边复用）
static float juncPx[256], juncPy[256];
static int juncPn = 0;

static bool juncBuildGeometry() {
  juncPn = 0;
  float m0 = juncMetersAtU(routeProg);
  float mTurn = m0 + (float)navDist;
  float ua = routeUAt(mTurn - JUNC_SPAN_M);
  float ub = routeUAt(mTurn + JUNC_SPAN_M);
  int ia = (int)floorf(ua), ib = (int)ceilf(ub);
  if (ia < 0) ia = 0;
  if (ib > routeN - 1) ib = routeN - 1;
  if (ib <= ia) return false;

  float jx = 0, jy = 0;
  int it = (int)floorf(routeUAt(mTurn));
  it = constrain(it, 0, routeN - 2);
  float ft = routeUAt(mTurn) - it;
  jx = routeX[it] + (routeX[it + 1] - routeX[it]) * ft;
  jy = routeY[it] + (routeY[it + 1] - routeY[it]) * ft;

  const float cs = cosf(viewHdg * PI / 180), sn = sinf(viewHdg * PI / 180);
  const float ox = CX, oy = JUNC_Y + JUNC_H * 0.70f;      // 路口放在卡片偏下，前面留得远
  int step = (ib - ia) / 240 + 1;                          // 点太密时隔几个取一个，别把缓冲撑爆
  int last = ia;
  for (int i = ia; i <= ib && juncPn < 254; i += step) {
    float dx = routeX[i] - jx, dy = routeY[i] - jy;
    juncPx[juncPn] = ox + JUNC_SCALE * (dx * cs - dy * sn);
    juncPy[juncPn] = oy - JUNC_SCALE * (dx * sn + dy * cs);
    juncPn++;
    last = i;
  }
  if (last != ib && juncPn < 255) {                        // 补上末端点，别让最后一段缺一截
    float dx = routeX[ib] - jx, dy = routeY[ib] - jy;
    juncPx[juncPn] = ox + JUNC_SCALE * (dx * cs - dy * sn);
    juncPy[juncPn] = oy - JUNC_SCALE * (dx * sn + dy * cs);
    juncPn++;
  }
  return juncPn >= 2;
}

void drawJunctionCard() {
  if (!junctionCardOn) return;
  if (!juncBuildGeometry()) return;

  // v7.21 顶部不再垫卡片：圆角面板和两道边框都去掉，几何直接画在顶部渐变上，
  // 渐变本身就是它的底（再压一层实心底反而把宣传图那种“暗带 + 图形”的层次盖掉了）。
  const int x = CX - JUNC_W / 2, y = JUNC_Y, w = JUNC_W, h = JUNC_H;

  const float bx0 = x + JUNC_PAD, by0 = y + JUNC_PAD;
  const float bx1 = x + w - JUNC_PAD - 1, by1 = y + h - JUNC_PAD - 1;

  // 先画道路带（深色描边 + 绿色芯），再压金色路线
  juncDrawClipped(juncPx, juncPy, juncPn, 19.0f, JC_BAND_D, bx0, by0, bx1, by1);
  juncDrawClipped(juncPx, juncPy, juncPn, 15.0f, JC_BAND, bx0, by0, bx1, by1);
  juncDrawClipped(juncPx, juncPy, juncPn, 8.0f, JC_GOLD_D, bx0, by0, bx1, by1);
  juncDrawClipped(juncPx, juncPy, juncPn, 4.5f, JC_GOLD, bx0, by0, bx1, by1);

  // 当前位置（卡片底部中间的小箭头）
  drawPlayer(CX, y + h - 15);

  // 距离：左上角直接压带描边的白字（原来那块小暗底也去掉，只剩字）
  printOutlinedO(distText(navDist), x + 34, y + 20, 3, C_WHITE, 2);
}
