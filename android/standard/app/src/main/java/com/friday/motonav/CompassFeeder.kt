package com.friday.motonav

import android.annotation.SuppressLint
import android.content.Context
import android.hardware.Sensor
import android.hardware.SensorEvent
import android.hardware.SensorEventListener
import android.hardware.SensorManager
import android.location.Location
import android.location.LocationListener
import android.location.LocationManager
import android.os.Bundle
import android.os.Looper
import android.util.Log

/**
 * 两条输出：
 *   #A,<heading>,<kmh>  地图朝向（没有 #p 时圆屏靠它让箭头/地图跟车把转）
 *   #C,<heading>,<kmh>  第 3 页罗盘的磁方位角（只在罗盘页打开时发）
 *
 * 关键点：地图用的 #A **不读磁力计**。
 * 手机会被磁力计带偏——实测静止不动，磁方位角能在半分钟内漂 70 度（室内钢筋、电机、
 * 支架磁铁都会干扰）。漂多少，地图就歪多少，所以"一开始就跟手机对不上"。
 *
 * 这里只取**相对转动**：
 *   #A = 上一次 #p 的真实车头方向 + (当前陀螺累计角度 - 锚点时刻的累计角度)
 * 绝对基准永远来自 #p（路线前视切线，和手机姿态无关），陀螺只负责回答"从那以后
 * 车把转了多少"。磁偏角、安装角、磁干扰一律不参与。
 *
 * 陀螺优先用 GAME_ROTATION_VECTOR（无磁力计的融合姿态），退而求其次用
 * ROTATION_VECTOR —— 后者绝对值带磁，但我们只用它的差分，短时差分同样由陀螺主导。
 */
@SuppressLint("MissingPermission")
object CompassFeeder {
    private const val TAG = "MotoNavCompass"
    private var ctx: Context? = null
    private var sensorManager: SensorManager? = null
    private var locationManager: LocationManager? = null
    private var sensor: Sensor? = null
    private var running = false
    private var yaw = Float.NaN          // 融合姿态的偏航角（绝对值不可信，只用差分）
    private var speedMps = 0f
    private var lastSend = 0L
    /** 第 3 页罗盘是否打开（由固件 T,C,1 / T,C,0 控制），决定要不要发 #C */
    var compassPage = false

    // 锚点：上一次 #p 的真实车头方向 + 那一刻的偏航角
    private var anchorHdg = Float.NaN
    private var anchorYaw = Float.NaN

    /**
     * #p 发出去时调一次。
     * 只在**行驶中**重锚：静止时路线方向不变（位置没动），重锚会把用户转过的车把角度
     * 一秒一次地抹回路线方向 —— 表现就是"转了又弹回去"。
     * 行驶中重锚是必要的：那时 #p 就是真理，罗盘只是两次 #p 之间的补帧。
     */
    fun onPose(headingDeg: Float, kmh: Int) {
        if (!headingDeg.isFinite() || !yaw.isFinite()) return
        if (anchorHdg.isFinite() && kmh < 3) return
        anchorHdg = headingDeg
        anchorYaw = yaw
    }

    private val sensorListener = object : SensorEventListener {
        override fun onSensorChanged(event: SensorEvent?) {
            val e = event ?: return
            val rot = FloatArray(9)
            SensorManager.getRotationMatrixFromVector(rot, e.values)
            val ori = FloatArray(3)
            SensorManager.getOrientation(rot, ori)
            // azimuth：0=北、90=东的顺时针角（内部 atan2(R[1], R[4])）。GAME 传感器
            // 没有磁参考，这个零点任意；但差分是陀螺算的，完全可用于"转了多少"。
            yaw = Math.toDegrees(ori[0].toDouble()).toFloat()
            send()
        }
        override fun onAccuracyChanged(sensor: Sensor?, accuracy: Int) {}
    }

    private val locationListener = object : LocationListener {
        override fun onLocationChanged(location: Location) {
            if (location.hasSpeed()) speedMps = location.speed
            send()
        }
        @Deprecated("Deprecated in Java")
        override fun onStatusChanged(provider: String?, status: Int, extras: Bundle?) {}
        override fun onProviderEnabled(provider: String) {}
        override fun onProviderDisabled(provider: String) {}
    }

    fun start(context: Context) {
        if (running) return
        ctx = context.applicationContext
        running = true
        sensorManager = ctx!!.getSystemService(Context.SENSOR_SERVICE) as? SensorManager
        sensor = sensorManager?.getDefaultSensor(Sensor.TYPE_GAME_ROTATION_VECTOR)
            ?: sensorManager?.getDefaultSensor(Sensor.TYPE_ROTATION_VECTOR)
        if (sensor != null) sensorManager?.registerListener(sensorListener, sensor, SensorManager.SENSOR_DELAY_GAME)
        locationManager = ctx!!.getSystemService(Context.LOCATION_SERVICE) as? LocationManager
        try {
            for (p in listOf(LocationManager.GPS_PROVIDER, LocationManager.NETWORK_PROVIDER)) {
                if (locationManager?.isProviderEnabled(p) == true) {
                    locationManager?.requestLocationUpdates(p, 1000L, 0f, locationListener, Looper.getMainLooper())
                }
            }
        } catch (e: Exception) {
            Log.w(TAG, "location start failed: ${e.message}")
        }
        Log.i(TAG, "start sensor=${sensor?.name ?: "none"}")
    }

    fun stop() {
        if (!running) return
        running = false
        try { sensorManager?.unregisterListener(sensorListener) } catch (_: Exception) {}
        try { locationManager?.removeUpdates(locationListener) } catch (_: Exception) {}
        sensorManager = null; locationManager = null; sensor = null
        yaw = Float.NaN; speedMps = 0f
        anchorHdg = Float.NaN; anchorYaw = Float.NaN
        Log.i(TAG, "stop")
    }

    private fun send() {
        val now = System.currentTimeMillis()
        // 5 Hz：圆屏地图在没 #p 时靠这条线定方向，转车把要跟手
        if (now - lastSend < 200) return
        lastSend = now
        val kmh = (speedMps * 3.6f).coerceIn(0f, 300f)
        val spd = String.format(java.util.Locale.US, "%.1f", kmh)

        // 地图方向：锚点方向 + 陀螺累计转动。没有锚点（还没收到过 #p）就不发，
        // 让固件继续用 #p 的外推值，别拿一个任意零点去糊弄。
        val rel = relative()
        if (rel.isFinite() && rel >= 0f) BleLink.send("#A,${rel.toInt() % 360},$spd")
        // 第 3 页罗盘的磁方位角，只在那一页打开时发
        if (compassPage && yaw.isFinite()) {
            var abs = yaw % 360f
            if (abs < 0f) abs += 360f
            BleLink.send("#C,${abs.toInt() % 360},$spd")
        }
    }

    /** 锚点方向 + (当前偏航角 - 锚点偏航角)；没有锚点返回 NaN */
    private fun relative(): Float {
        if (!anchorHdg.isFinite() || !anchorYaw.isFinite() || !yaw.isFinite()) return Float.NaN
        var d = yaw - anchorYaw
        while (d > 180f) d -= 360f
        while (d < -180f) d += 360f
        var v = anchorHdg + d
        while (v >= 360f) v -= 360f
        while (v < 0f) v += 360f
        return v
    }
}
