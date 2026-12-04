package com.friday.motonav

import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.util.Log
import org.json.JSONArray

/**
 * 圆屏右侧 LIGHTS 卡片的上游（普通版）。
 *
 * 普通版拿不到高德导航 SDK 的红绿灯秒数：11.2.100 只有位置和数量
 * （`AMapNaviPath.getLightList()` / `AMapNaviStep.getTrafficLightCount()`），
 * `AMapNaviListener` 里没有任何灯回调，SDK 内部那套 native 倒计时只画在它自己的
 * `AMapNaviView` 上，不对 Java 暴露。唯一合法的秒数来源是高德自家 App 的广播：
 *
 *   action   AUTONAVI_STANDARD_BROADCAST_SEND
 *   KEY_TYPE 60073
 *   载荷     lightsData（JSON 数组，路口多灯）
 *            或 trafficLightStatus + redLightCountDownSeconds + dir（老格式单灯）
 *
 * 所以这里只做「转发 + 相位钟」，绝不猜灯色、绝不估秒数：
 *   · 每收到一帧上游快照 → 整帧替换各方向相位（同一方向只留一条）
 *   · 每 400ms 推一条 `#TLS,1,n,dir,status,ms,wait,show,life` 给圆屏，life=1500ms
 *   · 上游 3 秒不再更新（或退出导航）→ 推 `#TL,0`，卡片收起
 *
 * 手机上没装高德地图/高德车机版、或它没在导航时，卡片根本不会出现 —— 这是设计意图，
 * 圆屏宁可不显示，也不能显示假读秒。
 */
object TrafficLightSync {
    private const val ACTION = "AUTONAVI_STANDARD_BROADCAST_SEND"
    private const val KEY_TYPE_LIGHTS = 60073
    private const val TTL_MS = 3000L          // 上游快照有效期：高德大约每秒一帧
    private const val TICK_MS = 400L          // 下发节拍
    private const val LIFE_MS = 1500          // 固件侧相位 TTL，掉一两帧不至于闪没
    private const val MAX_SECONDS = 999       // 固件 values() 的上限（ms ≤ 999000）

    /** 一个方向的当前相位；deadline 是这一秒数走完的绝对时刻 */
    private class Phase(
        val dir: Int,
        val status: Int,
        val wait: Int,
        val show: Int,
        val deadline: Long,
    )

    private val handler = Handler(Looper.getMainLooper())
    private var receiver: BroadcastReceiver? = null
    private var ctx: Context? = null
    private var at = 0L                                   // 上游最后一帧的时刻
    private val phases = sortedMapOf<Int, Phase>()        // dir → 相位，key 有序（1,4,2,0）
    private var sentFrame = false
    private var lastSig = ""
    private val seenTypes = HashMap<Int, Int>()            // KEY_TYPE → 次数，只用于诊断

    /** App 启动时注册；重复调用无副作用 */
    fun start(context: Context) {
        if (receiver != null) return
        val app = context.applicationContext
        ctx = app
        val r = object : BroadcastReceiver() {
            override fun onReceive(c: Context, i: Intent) = onUpstream(i)
        }
        val filter = IntentFilter(ACTION)
        try {
            if (Build.VERSION.SDK_INT >= 33) app.registerReceiver(r, filter, Context.RECEIVER_EXPORTED)
            else app.registerReceiver(r, filter)
        } catch (_: Throwable) {
            receiver = null
            return
        }
        receiver = r
        handler.removeCallbacks(tick)
        handler.postDelayed(tick, TICK_MS)
    }

    /** App 退出时注销，并让圆屏把卡片收掉 */
    fun stop() {
        receiver?.let { try { ctx?.unregisterReceiver(it) } catch (_: Throwable) {} }
        receiver = null
        handler.removeCallbacks(tick)
        phases.clear()
        at = 0L
        clearBoard("app 退出")
    }

    /** 退出导航时立刻收卡片，不等 TTL 到期 */
    fun onNaviStopped() {
        phases.clear()
        at = 0L
        clearBoard("导航结束")
    }

    // ================= 上游 =================

    private fun onUpstream(i: Intent) {
        val type = i.getIntExtra("KEY_TYPE", -1)
        if (seenTypes.size < 12 || seenTypes.containsKey(type)) {
            val n = (seenTypes[type] ?: 0) + 1
            // 每种 KEY_TYPE 只报一次，带 extra 键名：一眼看出「高德没发 60073」
            // 还是「发了但字段改名了（lightsData → lightList 之类）」，不用再猜
            if (n == 1) {
                val keys = i.extras?.keySet()?.sorted() ?: emptySet<String>()
                Log.i("MotoNavLight", "upstream KEY_TYPE=$type keys=$keys")
            }
            seenTypes[type] = n
        }
        if (type != KEY_TYPE_LIGHTS) return

        val json = i.getStringExtra("lightsData")
        val empty = i.getBooleanExtra("clearLights", false) ||
                i.getBooleanExtra("EXTRA_CLEAR_LIGHTS", false) ||
                (i.hasExtra("lightsCount") && i.getIntExtra("lightsCount", -1) == 0)
        if (empty) {
            phases.clear()
            at = 0L
            return
        }

        val now = SystemClock.elapsedRealtime()
        val fresh = ArrayList<Phase>(4)
        try {
            if (json != null) {
                // 相机灯列表：dir 用 CameraLightInfo 的枚举，和 60073 单灯格式不是一套
                val arr = JSONArray(json)
                for (k in 0 until arr.length()) {
                    val o = arr.optJSONObject(k) ?: continue
                    val left = o.optInt("countdown", 0).coerceIn(0, MAX_SECONDS)
                    fresh += Phase(
                        cameraDir(o.optInt("dir", -1)),
                        o.optInt("status", 999),
                        o.optInt("waitNum", 0).coerceIn(0, 999),
                        o.optInt("showType", 0).coerceIn(0, 255),
                        now + left * 1000L,
                    )
                }
            } else {
                val left = i.getIntExtra("redLightCountDownSeconds", -1).coerceIn(0, MAX_SECONDS)
                fresh += Phase(
                    standardDir(i.getIntExtra("dir", -1)),
                    i.getIntExtra("trafficLightStatus", 999),
                    i.getIntExtra("waitRound", 0).coerceIn(0, 999),
                    0,
                    now + left * 1000L,
                )
            }
        } catch (_: Throwable) {
            phases.clear()
            at = 0L
            return
        }

        // 整帧替换：上游是权威快照，不跨帧累计，也不做相位预测
        phases.clear()
        for (p in fresh) {
            if (p.status < -1 || p.status > 255) continue     // 未知状态(999/-999)直接丢，别画灰灯
            if (p.dir < 0) continue
            phases[p.dir] = p                                  // 同方向后到的覆盖先到的
        }
        at = if (phases.isEmpty()) 0L else now
    }

    /** 相机灯列表的方向枚举 → 固件方向（1 左 / 4 直 / 2 右 / 0 其它） */
    private fun cameraDir(raw: Int): Int = when (raw) {
        1 -> 1
        2 -> 4
        3 -> 2
        else -> 0
    }

    /** 60073 老格式的方向码本身就是 1/2/4，其它值当「未提供」 */
    private fun standardDir(raw: Int): Int = if (raw == 1 || raw == 2 || raw == 4) raw else 0

    // ================= 下发 =================

    private val tick = object : Runnable {
        override fun run() {
            if (receiver == null) return
            push()
            handler.postDelayed(this, TICK_MS)
        }
    }

    private fun push() {
        val now = SystemClock.elapsedRealtime()
        val fresh = phases.isNotEmpty() && at > 0 && now - at < TTL_MS && NaviBridge.navigating
        if (!fresh) {
            clearBoard(if (phases.isEmpty()) "无上游数据" else "上游过期")
            return
        }
        val b = StringBuilder("#TLS,1,").append(phases.size)
        for (p in phases.values) {
            val left = (p.deadline - now).coerceIn(0L, MAX_SECONDS * 1000L)
            b.append(',').append(p.dir).append(',').append(p.status)
                .append(',').append(left).append(',').append(p.wait).append(',').append(p.show)
                .append(',').append(LIFE_MS)
        }
        // 只在「灯色/方向集合」变化时打一条：秒数每秒都在变，跟着打会刷屏
        val sig = phases.values.joinToString(",") { "${it.dir}:${it.status}" }
        if (sig != lastSig) {
            lastSig = sig
            Log.i("MotoNavLight", "card " + phases.values.joinToString(" ") {
                "${if (it.dir == 1) "L" else if (it.dir == 4) "S" else if (it.dir == 2) "R" else "O"}" +
                        "${it.status}=${(it.deadline - now).coerceAtLeast(0) / 1000}s"
            } + " wire=" + b)
        }
        // 秒数必须持续刷新，life 到期卡片就会掉；同内容重发也只是一条 40 字节的控制报文
        BleLink.sendTransient(b.toString())
        sentFrame = true
    }

    private fun clearBoard(reason: String) {
        if (!sentFrame) return
        sentFrame = false
        lastSig = ""
        BleLink.sendTransient("#TL,0")
        Log.i("MotoNavLight", "clear ($reason)")
    }
}
