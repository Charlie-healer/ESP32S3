package com.friday.motonav

import android.os.SystemClock

/**
 * 车头朝向 = 地图匹配结果（高德 App 的做法）。
 *
 * 高德导航时车标不跟手机摆放角度走，也不靠陀螺仪"猜"，它的方向只有一个来源：
 * 把定位点吸附到导航路线上（map matching），然后看「路往哪走」。具体三步：
 *   1. 定位引擎给出位置（GPS/惯导融合后仍有 3~10 m 误差）；
 *   2. 位置投影到路线折线，得到「已行驶里程 progress + 距中心线偏移」；
 *   3. 车头朝向 = 该处的**路线方向**，偏航（离路线太远）时才退回 GPS 航迹。
 * 所以手机横放、倒放、斜装在支架上，箭头永远是车头方向。
 *
 * 高德还有两个让箭头"跟手但不抽"的细节，这里都照做：
 *   - **前视预瞄**：方向取「当前位置」到「前方 N 米」的连线，N 随车速增长
 *     （停车 3 m，30 km/h 约 12 m，80 km/h 约 26 m）。车还没进弯，箭头已经
 *     按出弯方向摆过去了 —— 这就是"箭头超前"；如果只看当前路段，箭头永远
 *     慢半拍，到了路口才猛地转 90°，看着就滞后。
 *   - **进度单调**：路线里有回头路、平行辅路时，投影可能跳到几百米外的
 *     反向路段，箭头会突然指反。所以匹配结果不允许大跨度倒退。
 *
 * 高德 SDK 的 `AMapNaviLocation.bearing` 在 11.x 上是**设备朝向**，靠不住；
 * GPS 航迹（CourseHeading）直线上还行，等灯/慢速时抖、路口转弯滞后。
 * 路线切线没有这两个毛病：只取决于「你在路线第几米」，和手机姿态无关。
 */
object RouteSnap {

    /** 距路线超过这个距离就认为已偏航，不再采信路线方向 */
    private const val NEAR_M = 35.0

    /** 没有前视点时，切线采样的前后半径 */
    private const val TANGENT_M = 8.0

    /** 局部搜索窗口（段数）；找不到再全局搜，避免长路线每次都全表扫 */
    private const val WINDOW = 40

    /** 前视预瞄：距离 = LEAD_MIN + 速度 × LEAD_PER（米、米/秒），并限幅 */
    private const val LEAD_MIN_M = 3.0
    private const val LEAD_MAX_M = 26.0
    private const val LEAD_PER_MPS = 1.15

    /** 输出朝向的最大角速度（度/秒）：1 Hz 定位下允许一次走完 90° 弯 */
    private const val MAX_RATE_DPS = 200f

    /** 小偏差低通，抑制定位噪声引起的箭头微抖 */
    private const val SMALL_ERR = 18f
    private const val SMALL_GAIN = 0.55f

    /** 允许的最大倒退里程：掉头/重新规划正常，跳到几百米外的回头路就不正常 */
    private const val BACK_JUMP_M = 120.0

    /** 两次有效匹配间隔超过它，就认为方向已断片，不再做限速平滑而是直接对齐 */
    private const val NOT_CONTINUOUS_MS = 1200L

    private var pts: Array<DoubleArray> = emptyArray()
    private var cum: DoubleArray = DoubleArray(0)
    private var total = 0.0

    /** 上次匹配到的线段索引，作为下次搜索的起点 */
    private var lastSeg = 0

    /** 上次匹配到的里程（单调约束用） */
    private var lastProgress = Double.NaN

    /** 上一次输出的朝向（平滑用） */
    private var outHeading = Float.NaN
    private var outAt = 0L

    data class Fit(
        val heading: Float,     // 路线方向（0 = 正北，顺时针），已含前视预瞄
        val offset: Double,     // 距路线中心的垂直偏移（米）
        val progress: Double    // 沿路线已行驶距离（米）
    )

    val isReady: Boolean get() = pts.size >= 2

    fun setRoute(points: List<DoubleArray>?) {
        if (points == null || points.size < 2) { clear(); return }
        val list = ArrayList<DoubleArray>(points.size)
        for (p in points) {
            if (p.size < 2 || !p[0].isFinite() || !p[1].isFinite()) continue
            // 丢掉与前一点重合的点（高德偶尔给重复坐标，会让方向算成 0）
            val last = list.lastOrNull()
            if (last != null && Math.abs(last[0] - p[0]) < 1e-7 && Math.abs(last[1] - p[1]) < 1e-7) continue
            list.add(p)
        }
        if (list.size < 2) { clear(); return }
        val arr = list.toTypedArray()
        val c = DoubleArray(arr.size)
        for (i in 1 until arr.size) {
            c[i] = c[i - 1] + MotorTrack.distance(arr[i - 1][0], arr[i - 1][1], arr[i][0], arr[i][1])
        }
        if (c[c.size - 1] < 5.0) { clear(); return }
        pts = arr; cum = c; total = c[c.size - 1]; lastSeg = 0
        lastProgress = Double.NaN
        outHeading = Float.NaN; outAt = 0L
    }

    fun clear() {
        pts = emptyArray(); cum = DoubleArray(0); total = 0.0; lastSeg = 0
        lastProgress = Double.NaN; outHeading = Float.NaN; outAt = 0L
    }

    /**
     * 当前位置的路线朝向。
     * @param speedMps 当前速度，用来定前视距离；未知传 NaN
     * @return null 表示没路线、或已偏航（调用方应退回 GPS 航迹）
     */
    fun fit(lat: Double, lng: Double, speedMps: Double = Double.NaN): Fit? {
        if (pts.size < 2 || !lat.isFinite() || !lng.isFinite()) return null
        val hit = search(lat, lng, lastSeg) ?: search(lat, lng, -1) ?: return null
        val seg = hit[0].toInt()
        val t = hit[1]
        val offset = hit[2]
        if (offset > NEAR_M) return null          // 偏航：路线方向不再代表车头
        val progress = cum[seg] + t * (cum[seg + 1] - cum[seg])
        // 进度单调：投影跳到身后的反向/平行路段时，宁可用 GPS 航迹，也不要箭头指反
        if (lastProgress.isFinite() && progress < lastProgress - BACK_JUMP_M) return null
        val raw = lookAhead(progress, speedMps) ?: return null
        // 先确认这一帧真的能用，再推进匹配状态。否则 lookAhead 失败时留下的 lastSeg /
        // lastProgress 会污染下一次搜索的起点和单调判据。
        lastSeg = seg
        lastProgress = progress
        return Fit(smooth(raw), offset, progress)
    }

    /**
     * 前视预瞄方向：当前位置 → 前方 lead 米处。
     * 这是"箭头超前"的来源：还没到路口，方向已经是出弯后的方向。
     */
    private fun lookAhead(progress: Double, speedMps: Double): Float? {
        val lead = if (speedMps.isFinite()) {
            (LEAD_MIN_M + speedMps * LEAD_PER_MPS).coerceIn(LEAD_MIN_M, LEAD_MAX_M)
        } else {
            LEAD_MIN_M * 2
        }
        val p0 = at(progress) ?: return null
        // 先往前一点点再取终点：起点的定位误差不参与方向计算
        val p1 = at((progress + lead).coerceAtMost(total)) ?: return null
        val d = MotorTrack.distance(p0[0], p0[1], p1[0], p1[1])
        if (d < 2.0) return tangent(progress)     // 已到终点或路线太短
        return MotorTrack.bearing(p0[0], p0[1], p1[0], p1[1])
    }

    /** 输出平滑：小偏差低通防抖，大偏差按最大角速度走，避免箭头瞬移 */
    private fun smooth(next: Float): Float {
        val now = SystemClock.elapsedRealtime()
        if (!outHeading.isFinite()) {
            outHeading = next; outAt = now
            return next
        }
        val gap = now - outAt
        outAt = now
        // 上一帧之后断了很久（偏航、还没上路线），中间没有可平滑的连续性，
        // 直接对齐。否则 dt 会被钳到上限，等于允许一次 300° 的瞬移。
        if (gap > NOT_CONTINUOUS_MS) {
            outHeading = next
            return next
        }
        val dt = gap.coerceIn(30L, 400L)
        var d = next - outHeading
        while (d > 180f) d -= 360f
        while (d < -180f) d += 360f
        var step = if (kotlin.math.abs(d) <= SMALL_ERR) d * SMALL_GAIN else d
        val maxStep = MAX_RATE_DPS * dt / 1000f
        if (step > maxStep) step = maxStep
        if (step < -maxStep) step = -maxStep
        var out = (outHeading + step) % 360f
        if (out < 0f) out += 360f
        outHeading = out
        return out
    }

    /**
     * 在某段附近找最近的投影。
     * @param center <0 表示全局搜索，否则只搜 center 附近的窗口
     * @return [段索引, 段内比例 t, 偏移距离]；没命中返回 null
     */
    private fun search(lat: Double, lng: Double, center: Int): DoubleArray? {
        val last = pts.size - 2
        var from = 0
        var to = last
        if (center >= 0) {
            from = (center - WINDOW).coerceAtLeast(0)
            to = (center + WINDOW).coerceAtMost(last)
        }
        val kx = 111320.0 * Math.cos(Math.toRadians(lat))
        val ky = 110540.0
        var bestSeg = -1
        var bestT = 0.0
        var bestD = Double.MAX_VALUE
        for (i in from..to) {
            val ax = (pts[i][1] - lng) * kx
            val ay = (pts[i][0] - lat) * ky
            val bx = (pts[i + 1][1] - lng) * kx
            val by = (pts[i + 1][0] - lat) * ky
            val dx = bx - ax
            val dy = by - ay
            val len2 = dx * dx + dy * dy
            if (len2 < 1e-9) continue
            var t = -(ax * dx + ay * dy) / len2
            if (t < 0.0) t = 0.0 else if (t > 1.0) t = 1.0
            val cx = ax + dx * t
            val cy = ay + dy * t
            val d = Math.hypot(cx, cy)
            if (d < bestD) { bestD = d; bestSeg = i; bestT = t }
        }
        if (bestSeg < 0) return null
        return doubleArrayOf(bestSeg.toDouble(), bestT, bestD)
    }

    /** progress 处前后各 TANGENT_M 米的平均方向 */
    private fun tangent(progress: Double): Float? {
        val p1 = at((progress - TANGENT_M).coerceAtLeast(0.0))
        val p2 = at((progress + TANGENT_M).coerceAtMost(total))
        if (p1 == null || p2 == null) return null
        val d = MotorTrack.distance(p1[0], p1[1], p2[0], p2[1])
        if (d < 1.0) {
            // 路线太短或已在端点：退回该段的原始方向
            val i = lastSeg.coerceIn(0, pts.size - 2)
            return MotorTrack.bearing(pts[i][0], pts[i][1], pts[i + 1][0], pts[i + 1][1])
        }
        return MotorTrack.bearing(p1[0], p1[1], p2[0], p2[1])
    }

    /** 沿路线第 p 米处的坐标 */
    private fun at(p: Double): DoubleArray? {
        if (pts.size < 2) return null
        val q = p.coerceIn(0.0, total)
        var i = 1
        while (i < cum.size - 1 && cum[i] < q) i++
        val segLen = cum[i] - cum[i - 1]
        val t = if (segLen > 1e-6) (q - cum[i - 1]) / segLen else 0.0
        val a = pts[i - 1]
        val b = pts[i]
        return doubleArrayOf(a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t)
    }
}
