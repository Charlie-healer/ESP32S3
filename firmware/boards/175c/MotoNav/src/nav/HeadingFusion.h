#pragma once
// Short-term heading fusion for the 1.75C handlebar display.
//
// Ported from moto-gps-waveshare-platforms/esp32/main/motion_heading_fusion.hpp
// and motion_heading_axis.hpp (PolyForm Noncommercial 1.0.0, same board).
//
// The phone's GPS course is the absolute, drift-free reference. The onboard
// QMI8658 gyro fills the ~200 ms between phone fixes and keeps turns
// responsive at walking pace. There is no magnetometer here, so this never
// claims to be a north reference on its own: it starts from a phone heading
// and is corrected back towards it whenever the phone reports a moving course.
//
// The rate is projected onto the measured gravity vector. That makes both the
// axis and the sign correct no matter whether the board is mounted flat or
// upright, and independent of the software screen rotation.

#include <math.h>
#include <stdint.h>

class HeadingFusion {
 public:
  void reset() {
    initialized_ = false;
    hasPhone_ = false;
    stationary_ = false;
    heading_ = 0.0f;
    filteredRate_ = 0.0f;
    sinceAnchorDeg_ = 0.0f;
    lastMs_ = 0;
    lastUpdateMs_ = 0;
    mapAnchorAt_ = 0;
  }

  // phoneDeg: 0..360, 0 = north, clockwise. speedMps: from the phone fix.
  //
  // 手机现在给的是**路线切线**（把位置吸附到导航路线后取的路段方向），
  // 不是会跟着手机姿态乱跳的原始 GPS 航向。行驶中它就是平滑、无漂移的绝对基准，
  // 每次锚点直接贴合。
  //
  // 但静止时不一样：位置不动，路线切线就一秒一秒重复同一个值，车把/车身真的转了
  // 它也变不了。这时候如果照旧硬贴，陀螺算出来的角度每次都被抹掉，表现就是
  // 「停车转车把，箭头纹丝不动」。所以静止时只在偏差只有几度（纯零偏）时才贴，
  // 转过的角度保留下来；等重新起步、速度上来之后，再交回锚点对齐。
  void anchor(float phoneDeg, float speedMps, bool usable, uint32_t nowMs) {
    if (!usable || !isfinite(phoneDeg)) return;
    mapAnchorAt_ = nowMs;      // 记下"地图锚点"的时刻，用来压住罗盘兜底
    applyAnchor(phoneDeg, speedMps, nowMs);
  }

  // 罗盘兜底锚点（手机 #C，磁北）：只在**没有定位**时生效。
  // 没有 #p 就没有路线切线，箭头以前会钉在上一次的旧方向上 —— 室内、刚开机、
  // 进隧道、丢星都是这种状态，原地转车把看起来就是"方向不对、不跟手"。
  // 有 #p 时必须让开：路线切线是真北、罗盘是磁北，混进来会把箭头和路线错开几度。
  void anchorAux(float phoneDeg, float speedMps, uint32_t nowMs) {
    if (!isfinite(phoneDeg)) return;
    if (mapAnchorAt_ != 0 && (uint32_t)(nowMs - mapAnchorAt_) < kMapAnchorHoldMs) return;
    applyAnchor(phoneDeg, speedMps, nowMs);
  }

 private:
  void applyAnchor(float phoneDeg, float speedMps, uint32_t nowMs) {
    const float phone = normalize(phoneDeg);
    stationary_ = isfinite(speedMps) && speedMps < kStationaryMps;
    lastUpdateMs_ = nowMs;
    if (!hasPhone_ || !initialized_) {
      heading_ = phone;
      initialized_ = true;
      hasPhone_ = true;
      lastMs_ = nowMs;
      sinceAnchorDeg_ = 0.0f;
      return;
    }
    if (stationary_) {
      // 停车时手机给的还是「路线切线」（或罗盘）。位置没动，切线就一秒一秒地重复
      // 同一个值 —— 车把真的转了它也变不了。所以静止时**不能硬贴**：一贴，陀螺刚
      // 转出来的角度就被抹掉，表现就是「停车转车把，箭头不动」。
      // 只在几乎没差（<= kStillSnapDeg，几度）时才贴回去：那几度是陀螺零偏或罗盘
      // 抖动，贴掉它肉眼看不出；阈值放大就会变成"转了 15° 再弹回来"，比不转更难受。
      const float delta = shortestDelta(phone, heading_);
      if (fabsf(delta) <= kStillSnapDeg) heading_ = phone;
      lastMs_ = nowMs;
      sinceAnchorDeg_ = 0.0f;
      return;
    }
    // 行驶中：手机给的是高德那套「路线前视切线」，已经是平滑、无漂移、且提前量
    // 算好的绝对方向。它就是最终答案，直接贴合（kAnchorGain = 1），不做渐进修正 ——
    // 渐进会让箭头比车头永远慢一帧，正是以前"箭头不超前"的来源。
    // 固件端的观感平滑交给 MapFrame 的按时间限速转动，那里是纯显示层。
    // 陀螺（integrate）只负责补两次定位之间的帧，锚点一到就被覆盖。
    heading_ = phone;
    lastMs_ = nowMs;
    sinceAnchorDeg_ = 0.0f;   // 新的绝对基准：陀螺的补帧额度重新计
  }

 public:

  // rateDps: clockwise-positive yaw rate from the gyro. Returns true when the
  // heading actually advanced.
  bool integrate(float rateDps, uint32_t nowMs) {
    if (!isfinite(rateDps)) return false;
    // 注意：这里**不能**刷新 lastUpdateMs_。它记录的是"最后一次手机锚点的时间"，
    // fresh() 靠它判断手机是否还在喂数据。以前 integrate 也写它，导致只要陀螺在跑
    // fresh() 就永远为真 —— 手机断连后固件不再回退 predictPose，画面停在旧方向。
    // 静止时照样积分：停车转车把/掉头是真实转动，手机那边看不出（位置没动），
    // 只有陀螺能给。零漂靠下面的"静止死区"挡，不靠停积分。
    if (!initialized_) {
      initialized_ = true;
      heading_ = 0.0f;
    }
    if (lastMs_ == 0) {
      lastMs_ = nowMs;
      return false;
    }
    if (nowMs <= lastMs_) return false;
    const uint32_t dtMs = nowMs - lastMs_;
    lastMs_ = nowMs;
    if (dtMs > kMaxGapMs) {
      filteredRate_ = 0.0f;
      return false;
    }
    const float bounded = constrainf(rateDps, -500.0f, 500.0f);
    // ~30 ms of smoothing at the 50 Hz leanRead cadence (原版按 125 Hz 用 0.24)：
    // 抑制震动，又不会像等手机下一次定位那样迟钝。
    filteredRate_ += (bounded - filteredRate_) * 0.50f;
    // 死区：直线骑行时车把一直在做很小的左右修正（1~3°/s），陀螺会把它们当成转向，
    // 箭头就会持续小幅左右摆 —— 这是"乱转"的另一半来源。
    // 骑行时 5°/s，真过弯 20~40°/s 切不掉；静止时放宽到 12°/s，因为这时候没有
    // 锚点能修零偏，只要陀螺有点偏就会肉眼可见地慢慢转（"停着自己转"就是这么来的）。
    // 而停车转车把是 20~40°/s，12°/s 一样挡不住真实转动。
    const float deadband = stationary_ ? kDeadbandStillDps : kDeadbandDps;
    const float active = fabsf(filteredRate_) < deadband ? 0.0f : filteredRate_;
    if (active == 0.0f) return false;
    // 两次定位之间最多补 60°：陀螺只负责把 1 Hz 的阶梯抹平，
    // 不允许它在没有锚点的情况下自己走远（丢星、隧道里也不会转飞）。
    const float step = active * (float)dtMs / 1000.0f;
    if (sinceAnchorDeg_ + fabsf(step) > kMaxDriftDeg) return false;
    sinceAnchorDeg_ += fabsf(step);
    heading_ = normalize(heading_ + step);
    return true;
  }

  bool initialized() const { return initialized_; }

  bool fresh(uint32_t nowMs, uint32_t maxAgeMs = 700) const {
    return initialized_ && lastUpdateMs_ != 0 &&
           (uint32_t)(nowMs - lastUpdateMs_) <= maxAgeMs;
  }

  float heading() const { return heading_; }

 private:
  static constexpr float kStationaryMps = 0.6f;
  static constexpr float kDeadbandDps = 5.0f;        // 骑行中
  static constexpr float kDeadbandStillDps = 12.0f;  // 静止：零偏不能靠锚点修，只能靠死区挡
  static constexpr float kStillSnapDeg = 6.0f;       // 静止时只有几度以内才算零偏、可以贴掉
  static constexpr float kMaxDriftDeg = 60.0f;
  static constexpr uint32_t kMaxGapMs = 160;
  // 多久没收到 #p 才允许罗盘接手。定位是 1 Hz，留三倍余量，
  // 免得正常导航时在两次定位之间被磁罗盘插进来抢方向。
  static constexpr uint32_t kMapAnchorHoldMs = 3000;

  static float normalize(float value) {
    float r = fmodf(value, 360.0f);
    if (r < 0.0f) r += 360.0f;
    return r;
  }

  static float shortestDelta(float target, float current) {
    float d = normalize(target) - normalize(current);
    if (d > 180.0f) d -= 360.0f;
    if (d < -180.0f) d += 360.0f;
    return d;
  }

  static float constrainf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
  }

  bool initialized_ = false;
  bool hasPhone_ = false;
  bool stationary_ = false;
  float heading_ = 0.0f;
  float filteredRate_ = 0.0f;
  float sinceAnchorDeg_ = 0.0f;   // 上次锚点之后陀螺累计补了多少度
  uint32_t lastMs_ = 0;
  uint32_t lastUpdateMs_ = 0;
  uint32_t mapAnchorAt_ = 0;      // 最后一次 #p（路线切线）锚点的时刻
};

// Single translation unit: these headers are included once from MotoNav.ino.
static HeadingFusion headingFusion;

// The signed projection of angular velocity onto gravity is the clockwise
// heading rate. See moto-gps motion_heading_axis.hpp for the derivation notes.
static inline float clockwiseHeadingRate(float ax, float ay, float az,
                                         float gx, float gy, float gz) {
  const float len = sqrtf(ax * ax + ay * ay + az * az);
  if (!isfinite(len) || len < 0.01f) return 0.0f;
  return -(gx * ax + gy * ay + gz * az) / len;
}

// Reuse the accel/gyro sample leanRead() already pulled (50 Hz): poll only when
// imuSeq advanced, so the fusion never doubles the I2C traffic or the dt.
static inline void headingFusionPoll(uint32_t nowMs) {
  if (!imuOK) return;
  static uint32_t lastSeq = 0;
  if (imuSeq == lastSeq) return;
  lastSeq = imuSeq;
  headingFusion.integrate(
      clockwiseHeadingRate(imuAx, imuAy, imuAz, gyroX, gyroY, gyroZ),
      nowMs);
}
