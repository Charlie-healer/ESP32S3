#pragma once
// 高德路口放大图（Junction View）小窗。
// 手机通过 bulk type 7 推送，包格式与专辑封面一致：
//   u16 w, u16 h, u16 flags, 16 × u16 RGB565 调色板, u32 rawRleLen, deflate(RLE 数据)
// 显示/隐藏由 "#X,1" / "#X,0" 控制，过路口后手机发 hideCross，这里自动收起。
#include <Arduino.h>
#include <miniz.h>

#define CROSS_MAX_W 150
#define CROSS_MAX_H 96
#define CROSS_BULK_MAX (32 * 1024)

uint16_t *crossBuf = nullptr;
uint16_t crossPalette[16];
int crossW = 0, crossH = 0;
bool crossValid = false;      // 已收到一张可用的放大图
bool crossShow = false;       // 当前是否显示
bool crossWant = false;       // 手机要求显示（#X,1 置真 / #X,0 置假）
static tinfl_decompressor *crossInflater = nullptr;

// 小窗固定在顶部居中（y 和板子自绘的路口卡一致，两种模式看着是同一个位置），
// 不再压右下角：那里被行程行和转弯小牌占着，4 行红绿灯时还会顶掉一截。
void crossBox(int &x, int &y, int &w, int &h) {
  w = crossW; h = crossH;
  x = CX - w / 2;
  y = 28;                                              // v7.20 跟着自绘卡挪进顶部渐变区（原 132）
  if (y + h > 300) y = 300 - h;
  if (x < 6) x = 6;
  if (x + w > LCD_WIDTH - 6) x = LCD_WIDTH - 6 - w;
}

// 半透明深色底板（CrossOverlay 在 MapHud.h 之前包含，这里自己实现一份）
static void crossPanel(int x, int y, int w, int h, int r, int keep) {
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

bool parseCross(const uint8_t *d, uint32_t total) {
  if (!d || total < 42) return false;
  int w = d[0] | (d[1] << 8);
  int h = d[2] | (d[3] << 8);
  if (w <= 0 || w > CROSS_MAX_W || h <= 0 || h > CROSS_MAX_H) return false;

  for (int i = 0; i < 16; i++) {
    crossPalette[i] = d[6 + i * 2] | (d[7 + i * 2] << 8);
  }

  uint32_t rawRleLen = (uint32_t)d[38] | ((uint32_t)d[39] << 8) |
                       ((uint32_t)d[40] << 16) | ((uint32_t)d[41] << 24);
  if (rawRleLen == 0 || rawRleLen > (uint32_t)w * h * 2) return false;

  size_t packed = total - 42;
  if (packed == 0) return false;
  uint8_t *rleBuf = (uint8_t *)malloc(rawRleLen);
  if (!rleBuf) return false;

  if (!crossInflater) crossInflater = (tinfl_decompressor *)malloc(sizeof(tinfl_decompressor));
  if (!crossInflater) { free(rleBuf); return false; }
  tinfl_init(crossInflater);

  size_t inBytes = packed, outBytes = rawRleLen;
  tinfl_status res = tinfl_decompress(crossInflater, d + 42, &inBytes,
      rleBuf, rleBuf, &outBytes,
      TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
  if (res != TINFL_STATUS_DONE && outBytes != rawRleLen) {
    tinfl_init(crossInflater);
    inBytes = packed; outBytes = rawRleLen;
    tinfl_decompress(crossInflater, d + 42, &inBytes,
        rleBuf, rleBuf, &outBytes,
        TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
  }
  if (outBytes != rawRleLen) { free(rleBuf); return false; }

  if (!crossBuf) crossBuf = (uint16_t *)ps_malloc(CROSS_MAX_W * CROSS_MAX_H * 2);
  if (!crossBuf) { free(rleBuf); return false; }

  int totalPix = w * h;
  int outIdx = 0;
  size_t p = 0;
  while (p < outBytes && outIdx < totalPix) {
    uint8_t tag = rleBuf[p++];
    if (tag < 16) {
      crossBuf[outIdx++] = crossPalette[tag];
    } else {
      int cIdx = tag & 0x0F;
      int len = ((tag >> 4) & 0x0F) + 1;
      if (len == 16 && p < outBytes) len += rleBuf[p++];
      uint16_t c = crossPalette[cIdx];
      for (int k = 0; k < len && outIdx < totalPix; k++) crossBuf[outIdx++] = c;
    }
  }
  free(rleBuf);

  if (outIdx < totalPix) {
    // 解出来的像素不够一整张：crossBuf 已经是新旧混合的垃圾，
    // 不能再让界面按旧尺寸去读它，否则小窗会花一块。宁可暂时收起。
    crossValid = false; crossShow = false;
    return false;
  }
  crossW = w; crossH = h;
  crossValid = true;
  // 显示与否完全听手机的：图可能比 #X,1 先到，也可能比 #X,0 晚到。
  // 以前这里无条件置 true，过路口后迟到的包会把已经收起的小窗重新弹出来。
  crossShow = crossWant;
  Serial.printf("CROSS ok %dx%d %u bytes\n", w, h, (unsigned)total);
  return true;
}

void clearCross(bool dropImage = false) {
  crossWant = false;
  crossShow = false;
  if (dropImage) { crossValid = false; crossW = crossH = 0; }
}

// 叠加绘制：圆角黑底 + 白边，直接写帧缓冲，避免逐像素 API 开销。
void drawCrossOverlay() {
  if (!crossValid || !crossShow || !crossBuf) return;
  uint16_t *fb = gfx->getFramebuffer();
  if (!fb) return;
  int x, y, w, h;
  crossBox(x, y, w, h);
  const int R = 10;
  // v7.17 边框从“纯黑+白粗线”换成和自绘卡一致的半透明深底 + 细灰边，
  // 高德图本身是白底，压一圈白框在深色主题上太跳。
  crossPanel(x - 4, y - 4, w + 8, h + 8, R + 4, 46);
  gfx->drawRoundRect(x - 4, y - 4, w + 8, h + 8, R + 4, 0x7BEF);
  for (int r = 0; r < h; r++) {
    int yy = y + r;
    if (yy < 0 || yy >= LCD_HEIGHT) break;
    // 图片本身是矩形，直接 memcpy 会把上面的圆角黑底盖成直角。
    // 按圆形方程算出这一行左右各要让出多少像素，四角就保持圆角。
    int d = r < h - 1 - r ? r : h - 1 - r;
    int cut = 0;
    if (d < R) {
      const int dy = R - d;
      cut = R - (int)(sqrtf((float)(R * R - dy * dy)) + 0.5f);
    }
    if (cut * 2 >= w) continue;
    memcpy(fb + (size_t)yy * LCD_WIDTH + x + cut,
           crossBuf + (size_t)r * w + cut, (size_t)(w - 2 * cut) * 2);
  }
}
