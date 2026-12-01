package com.friday.motonav

/**
 * 车头朝向：只用 GPS 轨迹推算（course over ground），不碰设备朝向。
 *
 * 为什么要单独做这个：高德 11.x 的 `AMapLocation.bearing` / `AMapNaviLocation.bearing`
 * 在不少机型上返回的是**手机物理朝向**——手机横放、倒放、倾斜装在支架上，
 * 报出来的角度就跟着变。直接拿它转地图或转车头箭头，画面会跟着手机摆放角度一起歪，
 * 和车实际走的方向没关系（原本的 MotoNav / M5Stack 那套没这个问题，是因为它用航迹角）。
 *
 * 规则：
 *  - 累计位移够一个基线才算一次有效航迹，用 `Location.distanceBetween` 的初始方位角；
 *    基线按速度分档（≥9 km/h 用 2.5 m，5~9 km/h 用 6 m，<5 km/h 用 12 m）——
 *    骑行常在 5~10 km/h，慢速时只让"确实走出去了"的点参与，避免被定位误差带偏；
 *  - 速度低于 5 km/h 时（等灯、推车）基本不采信，保持上一次的行驶方向；
 *  - 还没走过路时返回 null，调用方自己决定初始值（一般是 0 或保持原值）。
 */
object CourseHeading {
    /**
     * 采信一次航迹所需的累计位移，按速度分三档。
     * 骑行会长时间处在 5~10 km/h（挪车、堵车、爬坡、非机动车道），
     * 原来一刀切「低于 4 km/h 才加长基线」，5~8 km/h 这段只要求 2.5 m，
     * GPS 一个 5 m 的定位误差就能把方向拧 60°。所以中间再加一档：
     *   ≥9 km/h   2.5 m（正常骑行，1 Hz 下两三个点就能定方向）
     *   5~9 km/h  6.0 m（慢速，基线拉长抗噪，5 km/h 约 4 秒更新一次）
     *   <5 km/h   12 m（等灯、推车：GPS 漂移为主，几乎不采信，宁可保持原方向）
     */
    private const val MIN_STEP_M = 2.5f
    private const val MIN_STEP_MID_M = 6.0f
    private const val MIN_STEP_SLOW_M = 12.0f
    private const val SPEED_MID_MPS = 2.5f     // 约 9 km/h
    private const val MIN_SPEED_MPS = 1.4f     // 约 5 km/h

    private var anchorLat = Double.NaN
    private var anchorLng = Double.NaN
    private var heading = Float.NaN

    fun reset() {
        anchorLat = Double.NaN
        anchorLng = Double.NaN
        heading = Float.NaN
    }

    /** 最近一次有效的行驶方向；还没走过路时为 null */
    fun lastOrNull(): Float? = if (heading.isFinite()) heading else null

    /** 当前朝向（未知时返回 0，正北） */
    fun current(): Float = if (heading.isFinite()) heading else 0f

    /**
     * 喂一个定位点。
     * @param speedMps 该点的速度（米/秒），高德/系统都给这个
     * @return 更新后的朝向；null 表示这次不足以下结论，应保持原值
     */
    fun update(lat: Double, lng: Double, speedMps: Double): Float? {
        if (!lat.isFinite() || !lng.isFinite()) return null
        if (!anchorLat.isFinite() || !anchorLng.isFinite()) {
            anchorLat = lat; anchorLng = lng
            return null
        }
        val r = FloatArray(2)
        android.location.Location.distanceBetween(anchorLat, anchorLng, lat, lng, r)
        if (!r[0].isFinite()) return null
        // 按当前速度选基线长度：越慢越容易被打点误差带偏，就要走得越远才算数
        val v: Double = if (speedMps.isFinite()) speedMps else SPEED_MID_MPS.toDouble()
        val need: Float = when {
            v >= SPEED_MID_MPS.toDouble() -> MIN_STEP_M
            v >= MIN_SPEED_MPS.toDouble() -> MIN_STEP_MID_M
            else -> MIN_STEP_SLOW_M
        }
        if (r[0] < need) return null              // 没走够，锚点不动
        val course = r[1]
        if (!course.isFinite()) return null
        anchorLat = lat; anchorLng = lng
        heading = if (heading.isFinite()) blend(heading, course) else course
        return heading
    }

    /** 轻微平滑，避免 1 Hz 的定位让手机地图镜头抖动；真转弯（>75°）直接跟上 */
    private fun blend(prev: Float, next: Float): Float {
        var d = next - prev
        while (d > 180f) d -= 360f
        while (d < -180f) d += 360f
        val k = if (kotlin.math.abs(d) > 75f) 1f else 0.45f
        var out = (prev + d * k) % 360f
        if (out < 0f) out += 360f
        return out
    }
}
