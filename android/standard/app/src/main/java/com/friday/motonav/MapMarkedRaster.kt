package com.friday.motonav

import android.graphics.Bitmap
import java.io.File
import java.io.FileOutputStream

/**
 * 原图模式（高德默认 / 白昼通透 / 夜色深邃）的栅格编码：16 色中位切分 + 调色板下发。
 *
 * v8.3.53 起这里**不再给任何像素改颜色**。历史上为了让路名在圆屏上活下来，做过两轮「标注保护」：
 *   8.3.43 把路名钉到 14 号槽、POI 图标钉到 15 号槽，统一染成深灰字 / 红点；
 *   8.3.52 量化换成 SSE 后先去掉 POI 槽，8.3.53 连路名槽也去掉。
 * 原因：1280 图上统一染色后，笔画和相邻笔画一起被涂成同一个色，缩到 466 就是一块块墨疙瘩；
 * 彩色招牌（绿字 / 红字 / 橙字）也被一起涂灰。而 SSE 切分本身已经能保住这些颜色 ——
 * 同一帧离线复算，16 色纯切分缩到 466 与高德原图几乎一模一样，于是染色这套彻底删掉。
 *
 * 现在只剩两件事：`countLabels()` 统计标注规模（判断截图带没带标注层），以及调试图。
 *
 * v8.3.52 配色修正（用户反馈「主题颜色跟高德默认不一样」）：
 *   [OriginalMapColors] 的分裂优先级从 `range×√像素数` 改成加权 SSE —— 老算法把 14 个槽里的
 *   9 个分给了只有几十像素的绿地渐变，白底只剩 2 槽，道路黄 / 水蓝 / 图标红全被并掉。
 *
 * v8.3.46 关键修正：文字检测不再依赖「整张图的底色亮度」。
 *   老做法是 `lum <= bgLum - 28`，bgLum 取全图低饱和像素的众数亮度。
 *   高德在夜景主题下给的是**深底浅字**，此时文字比底色**亮**，条件永远不成立 ——
 *   串口实测出现过整帧 `lab=0`，圆屏上就是「时有时无」。
 *   现在改成按**局部对比度**判：把图缩成 4 像素一格的粗网格做 5×5 均值当局部底色，
 *   比周围明显亮或明显暗、且饱和度低的细结构就是文字。深底浅字 / 浅底深字都能抓。
 *
 * v8.3.44 调试图：dbg_raw.png（高德原图）/ dbg_out.png（实际发给圆屏的图），
 * 每 15 秒最多写一次，落在 Android/data/com.friday.motonav/files/ 下，adb pull 即可。
 */
object MapMarkedRaster {

    /** 文字笔画在 2 m/px 的截图上通常几十到几百像素；红色拥堵线一般上千，会被挡在外面。 */
    private const val MARK_MAX_AREA = 800

    /** 统计标注时只认低饱和的细结构，否则彩色图标和绿地会被算进来 */
    private const val SAT_LABEL_MAX = 64
    /** 文字块的外接框上限：一个汉字在 1200 栅格上约 18~24 像素，词组会连成更大的块 */
    private const val LABEL_MAX_BOX = 56

    /** 局部底色的网格步长（原图像素）与均值窗口半径（格） */
    private const val BG_STEP = 4
    private const val BG_R = 2

    /** 与局部底色差多少算「文字笔画」。
     *  高德路面比底色只亮十几级、道路描边暗二十几级，文字都是 60 以上；
     *  门限定在 45 才能既留住笔画又把道路描边挡在外面（低了整张图会爬满白色碎线）。 */
    private const val CONTRAST_MIN = 45

    /** 最近一次编码抓到的标注像素数。AmapSdkRaster 用它判断「这张截图根本没带标注层」。 */
    @Volatile var lastLabelPx = 0

    /** 调试图开关：**默认关闭**。
     *
     *  打开时每 [DUMP_MS] 往 `Android/data/.../files/` 写两张 1200×1200 PNG（raw + 量化结果），
     *  用于离线比对「高德原图 vs 圆屏实际显示」。导航中每帧还要多分配一个 1.44M 的 IntArray，
     *  低端机上有可感知的 I/O 与 GC 抖动，所以只在需要抓图时置 true 并重新编译。 */
    @Volatile var dumpEnabled = false
    private const val DUMP_MS = 15000L

    /** 标注统计日志的节流时刻：导航中每 490ms 编码一帧，30 秒一条够定位，也不刷屏 */
    private var lastLabelLog = 0L
    private fun lum(c: Int): Int =
        (((c shr 16) and 255) * 30 + ((c shr 8) and 255) * 59 + (c and 255) * 11) / 100

    /** 0~255 的饱和度 */
    private fun sat(c: Int): Int {
        val r = (c shr 16) and 255
        val g = (c shr 8) and 255
        val b = c and 255
        val mx = maxOf(r, maxOf(g, b))
        val mn = minOf(r, minOf(g, b))
        return if (mx == 0) 0 else (mx - mn) * 255 / mx
    }

    /** RGB888 → RGB565（协议里的调色板项就是这个格式） */
    private fun rgb565(c: Int): Int {
        val r = (c shr 16) and 255
        val g = (c shr 8) and 255
        val b = c and 255
        return ((r * 31 / 255) shl 11) or ((g * 63 / 255) shl 5) or (b * 31 / 255)
    }

    /**
     * 4 像素一格的粗网格局部底色：先累加，再做可分离 5×5 均值。
     * @return 粗网格上的平均亮度，长度 mw*mh
     */
    private fun localBackground(lum: ByteArray, w: Int, h: Int): IntArray {
        val mw = (w + BG_STEP - 1) / BG_STEP
        val mh = (h + BG_STEP - 1) / BG_STEP
        val sum = IntArray(mw * mh)
        val cnt = IntArray(mw * mh)
        for (y in 0 until h) {
            val row = y * w
            val srow = (y / BG_STEP) * mw
            for (x in 0 until w) {
                val k = srow + x / BG_STEP
                sum[k] += lum[row + x].toInt() and 255
                cnt[k]++
            }
        }
        for (i in sum.indices) if (cnt[i] > 0) sum[i] /= cnt[i]
        // 横向均值
        val tmp = IntArray(mw * mh)
        for (y in 0 until mh) {
            val row = y * mw
            for (x in 0 until mw) {
                val x0 = if (x - BG_R < 0) 0 else x - BG_R
                val x1 = if (x + BG_R > mw - 1) mw - 1 else x + BG_R
                var s = 0
                for (k in x0..x1) s += sum[row + k]
                tmp[row + x] = s / (x1 - x0 + 1)
            }
        }
        // 纵向均值
        val out = IntArray(mw * mh)
        for (y in 0 until mh) {
            val y0 = if (y - BG_R < 0) 0 else y - BG_R
            val y1 = if (y + BG_R > mh - 1) mh - 1 else y + BG_R
            for (x in 0 until mw) {
                var s = 0
                for (k in y0..y1) s += tmp[k * mw + x]
                out[y * mw + x] = s / (y1 - y0 + 1)
            }
        }
        return out
    }

    /**
     * 把「同一类且相邻」的像素连成块，交给 [onComp] 决定要不要钉到某个槽位。
     * @param same 两个像素是否属于同一块
     */
    private inline fun forEachComp(w: Int, h: Int, same: (Int, Int) -> Boolean,
                                   onComp: (comp: IntArray, count: Int, boxW: Int, boxH: Int) -> Unit) {
        val n = w * h
        val seen = BooleanArray(n)
        val stack = IntArray(n)
        val comp = IntArray(n)
        for (start in 0 until n) {
            if (seen[start]) continue
            // 只从「自己就满足条件」的像素起块，否则每个普通像素都会变成 1 像素的块
            if (!same(start, start)) { seen[start] = true; continue }
            var sp = 0
            var cn = 0
            var minX = w
            var maxX = -1
            var minY = h
            var maxY = -1
            stack[sp++] = start
            seen[start] = true
            val seed = start
            while (sp > 0) {
                val k = stack[--sp]
                comp[cn++] = k
                val x = k % w
                val y = k / w
                if (x < minX) minX = x
                if (x > maxX) maxX = x
                if (y < minY) minY = y
                if (y > maxY) maxY = y
                if (cn > 4096) break                      // 大块直接放弃，别把栈撑爆
                if (x > 0 && !seen[k - 1] && same(seed, k - 1)) { seen[k - 1] = true; stack[sp++] = k - 1 }
                if (x < w - 1 && !seen[k + 1] && same(seed, k + 1)) { seen[k + 1] = true; stack[sp++] = k + 1 }
                if (y > 0 && !seen[k - w] && same(seed, k - w)) { seen[k - w] = true; stack[sp++] = k - w }
                if (y < h - 1 && !seen[k + w] && same(seed, k + w)) { seen[k + w] = true; stack[sp++] = k + w }
            }
            onComp(comp, cn, maxX - minX + 1, maxY - minY + 1)
        }
    }

    /** 统计「低饱和 + 与局部底色强反差」的细结构像素数，只做诊断用。
     *
     *  v8.3.53 起不再拿它给像素染色。中位切分换成 SSE 之后 16 色本身就保得住路名和图标
     *  （同一帧实测缩到 466 与高德原图几乎一致），而统一染色会把彩色招牌（绿字 / 红字）
     *  涂成一坨深灰块 —— 用户看到的就是「字体和标识有色块，不好辨认」。
     *  这里留统计只是为了判断「这张高德截图到底带没带标注层」。
     */
    private fun countLabels(raw: IntArray, w: Int, h: Int, stop: () -> Boolean): Int {
        val n = w * h
        val lumArr = ByteArray(n)
        val satArr = ByteArray(n)
        for (i in 0 until n) {
            if ((i and 65535) == 0 && stop()) throw java.util.concurrent.CancellationException()
            val c = raw[i]
            lumArr[i] = lum(c).toByte()
            satArr[i] = sat(c).toByte()
        }
        // 深底浅字（高德夜景）和浅底深字都成立，按局部底色反差判，不依赖整张图的亮度统计
        val bgGrid = localBackground(lumArr, w, h)
        val mw = (w + BG_STEP - 1) / BG_STEP
        val isText = BooleanArray(n)
        for (y in 0 until h) {
            val row = y * w
            val brow = (y / BG_STEP) * mw
            for (x in 0 until w) {
                val i = row + x
                if ((satArr[i].toInt() and 255) > SAT_LABEL_MAX) continue
                val d = (lumArr[i].toInt() and 255) - bgGrid[brow + x / BG_STEP]
                if (d >= CONTRAST_MIN || d <= -CONTRAST_MIN) isText[i] = true
            }
        }
        var count = 0
        forEachComp(w, h, { a, b -> isText[a] && isText[b] }) { _, cn, bw, bh ->
            // 长条形（道路描边、游程断裂的白线）靠长宽比挡掉：文字的每块外接框都接近方形
            if (cn in 6..MARK_MAX_AREA && bw <= LABEL_MAX_BOX && bh <= LABEL_MAX_BOX && compact(bw, bh)) count += cn
        }
        return count
    }

    /** 外接框是否接近方形（长宽比不超过 1:3）：文字是，道路描边不是 */
    private fun compact(bw: Int, bh: Int): Boolean {
        val a = if (bw > bh) bw else bh
        val b = if (bw > bh) bh else bw
        return b > 0 && a <= b * 3
    }

    /** 调试图：raw / out 必须来自**同一帧**才能做离线对比。
     *  原来两个 tag 各自 15 秒限流，经常一个是上一帧的图，配对就废了（v8.3.53 改） */
    private var lastPairDump = 0L

    /** 该不该存这一帧的调试图（先判开关再做任何分配） */
    private fun dumpDue(now: Long): Boolean {
        if (!dumpEnabled || now - lastPairDump < DUMP_MS) return false
        lastPairDump = now
        return true
    }

    private fun dumpPair(raw: IntArray, shown: IntArray, n: Int) {
        try {
            val dir = MapFeeder.appContext()?.getExternalFilesDir(null) ?: return
            writePng(File(dir, "dbg_raw.png"), raw, n)
            writePng(File(dir, "dbg_out.png"), shown, n)
        } catch (_: Throwable) {
            // 调试用的，失败无所谓
        }
    }

    /** 固定存 1200：圆屏是按 3:1 最近邻采样这张图的，缩成 400 就看不出字的死活了 */
    private fun writePng(f: File, argb: IntArray, n: Int) {
        val p = 1200
        val px = IntArray(p * p) { i ->
            argb[((i / p) * n / p) * n + (i % p) * n / p]
        }
        val bmp = Bitmap.createBitmap(px, p, p, Bitmap.Config.ARGB_8888)
        FileOutputStream(f).use { bmp.compress(Bitmap.CompressFormat.PNG, 92, it) }
        bmp.recycle()
    }

    /** @return 编码好的栅格包（16 项调色板，全部来自中位切分，不做任何颜色替换） */
    fun encode(f: MapGeo.Frame, x0: Int, y0: Int, n: Int, raw: IntArray,
               stop: () -> Boolean, tone: ((IntArray) -> IntArray)? = null): ByteArray {
        lastLabelPx = countLabels(raw, n, n, stop)
        val nowLog = System.currentTimeMillis()
        if (nowLog - lastLabelLog >= 30000) {
            lastLabelLog = nowLog
            android.util.Log.i("MotoNavMap", "marks n=$n label=$lastLabelPx")
        }
        val q = OriginalMapColors.quantize(raw, { stop() }, 16)
        val indices = q.indices
        var palette = q.palette
        if (tone != null) palette = tone(palette)
        // v8.3.44 调试图：先存高德原图，再存实际下发的量化结果（默认关，见 dumpEnabled）
        if (f.id >= 0 && dumpDue(System.currentTimeMillis())) {
            val shown = IntArray(indices.size) { k ->
                val idx = indices[k].toInt() and 15
                val c = palette[idx]
                val r = (c shr 11) and 31
                val g = (c shr 5) and 63
                val b = c and 31
                0xFF000000.toInt() or ((r shl 3) shl 16) or ((g shl 2) shl 8) or (b shl 3)
            }
            dumpPair(raw, shown, n)
        }
        return MapGeo.encodeRaster(f.id, x0, y0, n, n, AmapSdkRaster.MM, indices, palette)
    }
}
