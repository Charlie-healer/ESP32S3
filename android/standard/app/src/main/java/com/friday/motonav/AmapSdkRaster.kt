package com.friday.motonav

import android.graphics.Bitmap
import android.os.Handler
import android.os.Looper
import java.io.IOException
import java.util.concurrent.CancellationException
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicReference
import java.util.concurrent.locks.ReentrantLock
import kotlin.math.roundToInt

/** 普通底图保持原采样，楼块另用近景取图拼接，不改变底图道路精度。 */
object AmapSdkRaster {
    /**
     * 高德底图每像素代表的米数（v8.3.55）。
     *
     * 原来是 2.0：1200 像素 → 视野 2.4km 见方。用户反馈「POI 显示的内容很少」——
     * 2.4km 的城市视野在高德 zoom≈15，只画得下大商场/地标，小店和路口名的密度很低，
     * 缩到 466 圆屏后图标只有 8px、文字 10px，看着就是「没几个 POI」。
     * 改成 1.5（视野 1.8km 见方，面积只有原来的 56%）：同一片区域的 POI 数量约 1.8 倍，
     * 图标/文字在圆屏上分别放大到 11px / 14px，能读出来。
     * 视野变近的代价是看不到 1.8km 外的路，但行程环 + 剩余里程已经把全局信息表达完了。
     *
     * 改这个值必须同步 [MapFeeder.HALF]（半边长 = MPP × 1200 / 2），
     * 否则 [build] 里 `require(n == 1200)` 会直接抛「采样范围不正确」。
     */
    const val MPP = 1.5
    /** 下发协议里的 mm 字段（毫米/像素），固件按它换算 rasMpp。
     *  **所有**编码路径都必须用它 —— MapMarkedRaster / OriginalRaster / BuildingContinuity
     *  以前各自硬编码 2000，改 MPP 时漏掉它们会让固件按 2 米/像素摆放 1.5 米/像素的图，
     *  表现就是「路线跑到路外面，越远偏得越多」（2026-12-04 用户实测踩到）。 */
    const val MM = 1500
    /** 楼块近景 tile 的边长（米）= 600 像素 × MPP */
    private const val TILE_M = 900

    /** 分类统计日志的节流时刻：这条每帧都会算，30 秒一条够用 */
    private var lastClsLog = 0L

    interface Host {
        fun capture(f: MapGeo.Frame,x0: Int,y0: Int,size: Int,satellite: Boolean,style: Int,done: (Shot?,String?) -> Unit)
        fun cancelCapture()
    }
    class Shot @JvmOverloads constructor(val pixels: IntArray,val width: Int,val height: Int,
               val left: Double,val top: Double,val right: Double,val bottom: Double,val withoutBuildings: IntArray?=null)
    private val main=Handler(Looper.getMainLooper())
    private val lease=ReentrantLock(true)
    private var host: Host?=null
    private var backgroundProvider: (() -> Host?)?=null
    private val buildingTiles=object: LinkedHashMap<String,ByteArray>(8,0.75f,true) {
        override fun removeEldestEntry(eldest: MutableMap.MutableEntry<String,ByteArray>?)=size>8
    }
    @Volatile var state="等待地图取图器就绪"
        internal set
    /**
     * v8.3.50 高德刚启动 / 相机刚跳到新位置时，截图里常常**一条路名都没有**（标注层还没渲染完）。
     * 这种图一旦发出去或写进离线缓存，整趟骑行都看不到 POI —— 就是「时有时无」的来源。
     * 所以这里检查一下：没有标注就抛错，让外层 5 秒后重截，旧底图继续留在圆屏上。
     * 连续三次都没有（荒郊野外本来就没什么标注）就放行，避免永远出不了图。
     */
    private var labelMiss=0
    private fun requireLabels() {
        if (!MapFeeder.mapDetail) return
        // v8.3.58 阈值 1200 → 2500：1200 只相当于 1200×1200 的 0.08%，几张路名就够，
        // 但那种「只有两三个字」的帧在圆屏上跟没有标注差不多。重试次数 3 → 4 次仍无标注才放行，
        // 避免真正的荒郊野外（本来就没标注）卡住不出图。
        if (MapMarkedRaster.lastLabelPx >= 2500) { labelMiss = 0; return }
        if (++labelMiss >= 4) { labelMiss = 0; return }
        throw IOException("高德标注层还没渲染完（本次截图无路名/POI），稍后重试")
    }
    fun attach(value: Host) { check(Looper.myLooper()==Looper.getMainLooper()); host=value }
    fun setBackgroundProvider(provider: (() -> Host?)?) {
        check(Looper.myLooper()==Looper.getMainLooper());backgroundProvider=provider
    }
    fun detach(value: Host) {
        check(Looper.myLooper()==Looper.getMainLooper())
        if(host===value){host=null;value.cancelCapture();state="地图取图器切换中，已离线的地图仍可继续使用"}
    }
    fun build(f: MapGeo.Frame,cx: Double,cy: Double,half: Double,makePreview: Boolean=true,
              shouldCancel: () -> Boolean = { false },includeBuildings: Boolean=false,onBaseReady: ((ByteArray)->Unit)?=null,satellite: Boolean=false,style: Int=MapStylePolicy.VICE_CITY): RasterResult {
        check(Looper.myLooper()!=Looper.getMainLooper())
        fun cancelled(){if(Thread.currentThread().isInterrupted || shouldCancel())throw CancellationException()}
        var locked=false
        val active=AtomicReference<AtomicBoolean?>()
        val owner=AtomicReference<Host?>()
        fun take(x: Int,y: Int,n: Int,timeout: Int): IntArray {
            cancelled()
            val ended=AtomicBoolean(false);active.set(ended)
            val latch=CountDownLatch(1);val shot=AtomicReference<Shot?>()
            val error=AtomicReference("高德取图超时，保留当前地图等待重试")
            main.post {
                if(!ended.get()) {
                    val h=host ?: backgroundProvider?.invoke();owner.set(h)
                    if(h==null){error.set("地图取图器未就绪，请确认后台服务已开启");ended.set(true);latch.countDown()}
                    else try {
                        h.capture(f,x,y,n,satellite,style){image,reason->
                            if(ended.compareAndSet(false,true)){shot.set(image);if(reason!=null)error.set(reason);latch.countDown()}
                        }
                    }catch(e: Exception){error.set(e.message ?: "高德取图失败");ended.set(true);latch.countDown()}
                }
            }
            var waited=0
            try {
                while(!latch.await(150,TimeUnit.MILLISECONDS)){cancelled();waited+=150;if(waited>=timeout)throw IOException(error.get())}
                cancelled()
                val s=shot.get() ?: throw IOException(error.get())
                s.withoutBuildings?.let{BuildingDifference.mark(it,s.pixels)}
                return AmapSampleGrid.resample(s.pixels,s.width,s.height,s.left,s.top,s.right,s.bottom,
                    f.lat(y.toDouble()),f.lat(y-n*(if(satellite)3.5 else MPP)),n)
            }finally{ended.set(true)}
        }
        try {
            while(!locked){cancelled();locked=lease.tryLock(150,TimeUnit.MILLISECONDS)}
            cancelled()
            val n=(2*half/(if(satellite)3.5 else MPP)).roundToInt();require(n==(if(satellite)400 else 1200)){"高德底图采样范围不正确"}
            val x0=(cx-half).roundToInt();val y0=(cy+half).roundToInt()
            val raw=take(x0,y0,n,45000)
            var different=false
            for(i in raw.indices step 7)if(raw[i]!=raw[0]){different=true;break}
            if(!different)throw IOException("高德返回纯色图片，保留当前底图")
            if(satellite){
                // 纯「卫星图」风格：官方影像原样下发，压暗交给固件按 nightOn 统一做
                // （RasterRenderer 的 appToned）。v8.3.43 起「白昼通透 / 夜色深邃」已改回
                // 矢量底图，不再走这里，所以手机侧不需要再按主题二次压暗 —— 原来那句
                // phoneTone = style==DAY || style==NIGHT 是死逻辑：进这个分支时 style 恒定
                // 为 VICE_CITY（build 的默认值），两个条件永远不成立。
                return SatelliteRaster.encode(f,cx,cy,half,raw,shouldCancel,false)
            }
            // Each style starts from the captured SDK pixels, never another style's output.
            if(style==MapStylePolicy.ORIGINAL || style==MapStylePolicy.MINIMAL) {
                val mask=if(style==MapStylePolicy.MINIMAL)MinimalRoadRaster.indices(raw,n)else null
                val bytes=if(mask==null)MapMarkedRaster.encode(f,x0,y0,n,raw,{ cancelled(); false })
                    else MapGeo.encodeRaster(f.id,x0,y0,n,n,MM,mask!!)
                if(mask==null)requireLabels()
                if(!RasterPacket.valid(bytes,f.id,x0,y0))throw IOException("独立风格地图包不完整")
                onBaseReady?.invoke(bytes)
                val pv=300;val p=IntArray(pv*pv){i->val k=(i/pv*n/pv)*n+(i%pv*n/pv);if(mask==null)raw[k]else if(mask[k].toInt()==1)0xff808080.toInt()else 0xff000000.toInt()}
                val preview=if(makePreview)Bitmap.createBitmap(p,pv,pv,Bitmap.Config.ARGB_8888)else null
                return RasterResult(bytes,1,0,preview,null)
            }
            // v8.3.38 白昼通透 / 夜色深邃：
            //   开「高德原生细节」→ 直接发高德那张原图（16 色量化）。路名、POI 图标、楼块都在，
            //   和手机高德一个观感；夜色深邃 / 夜间模式再把调色板整体压暗，文字反过来提亮。
            //   关「高德原生细节」→ 分类索引图、不带调色板，固件用主题的青绿配色重画。
            // v7.19.2 那版把原生档也做成了分类图 + 米白调色板（0xF79D 底 / 0xFFFF 路），
            // 两者亮度只差 3%，在圆屏上糊成一片白 —— 这就是「跟没绘制一样」的原因。
            if(style==MapStylePolicy.DAY || style==MapStylePolicy.NIGHT) {
                // v8.3.52 「白昼通透」不再跟随天黑自动压暗。
                // 老逻辑是 style==DAY 时也算上 MapFeeder.nightNow（夜间模式设为「自动」），
                // 晚上拍出来的高德白底会被 toneNight 整张压成深蓝，路名变成发白的碎片，
                // 和手机高德默认配色差得远 —— 用户的原话是「这个主题颜色跟高德默认的不一样」。
                // 现在：白昼通透 = 高德默认配色，任何时间都一样；要夜间效果请选「夜色深邃」。
                val dark = style==MapStylePolicy.NIGHT
                if(MapFeeder.mapDetail) {
                    // v8.3.43 同样走「标注保护」：路名和 POI 图标单独占两个调色板槽，
                    // 剩下的颜色才做中位切分。纯 16 色切分会把只占 2% 的文字并进背景。
                    val bytes = MapMarkedRaster.encode(f,x0,y0,n,raw,{ cancelled(); false },
                        if (dark) { p -> toneNight(p) } else null)
                    requireLabels()
                    if(!RasterPacket.valid(bytes,f.id,x0,y0))throw IOException("高德原色底图编码不完整")
                    onBaseReady?.invoke(bytes)
                    val pv=300
                    val p=IntArray(pv*pv){i->val k=(i/pv*n/pv)*n+(i%pv*n/pv);raw[k]}
                    val preview=if(makePreview)Bitmap.createBitmap(p,pv,pv,Bitmap.Config.ARGB_8888)else null
                    return RasterResult(bytes,1,0,preview,null)
                }
                val bgLum=AmapRasterColors.ROAD_REFERENCE_LUM
                val cache=HashMap<Int,Int>()
                val indices=ByteArray(n*n){i->cache.getOrPut(raw[i]){MapGeo.classifyPixel(raw[i],bgLum)}.toByte()}
                val roads=MapGeo.dilateRoads(MapGeo.cleanRaster(indices,n,n,raw=raw,bgLum=bgLum),n,n)
                for(i in raw.indices) if(roads[i].toInt()==MapGeo.PX_ROAD && warmRoad(raw[i])) roads[i]=4
                val bytes=MapGeo.encodeRaster(f.id,x0,y0,n,n,MM,roads)
                if(!RasterPacket.valid(bytes,f.id,x0,y0))throw IOException("白昼底图编码不完整")
                onBaseReady?.invoke(bytes)
                val pv=300
                val p=IntArray(pv*pv){i->
                    val k=(i/pv*n/pv)*n+(i%pv*n/pv)
                    when{ roads[k].toInt()==4->if(dark)0xffc4651a.toInt()else 0xffffd54f.toInt()
                          roads[k].toInt()==1->if(dark)0xff5B666E.toInt()else 0xffffffff.toInt()
                          roads[k].toInt()==2->if(dark)0xff1e3b2d.toInt()else 0xffcfe8c9.toInt()
                          roads[k].toInt()==3->if(dark)0xff0a2430.toInt()else 0xffb3ddf2.toInt()
                          roads[k].toInt()==MapGeo.PX_LABEL->if(dark)0xffb9c2c8.toInt()else 0xff5a5f63.toInt()
                          else->if(dark)0xff14191c.toInt()else 0xfff2f1ec.toInt() }
                }
                val preview=if(makePreview)Bitmap.createBitmap(p,pv,pv,Bitmap.Config.ARGB_8888)else null
                return RasterResult(bytes,1,0,preview,null)
            }
            val bg=AmapRasterColors.ROAD_REFERENCE_LUM;val colors=HashMap<Int,Int>()
            val indices=ByteArray(n*n){i->colors.getOrPut(raw[i]){MapGeo.classifyPixel(raw[i],bg)}.toByte()}
            val roads=MapGeo.dilateRoads(MapGeo.cleanRaster(indices,n,n,raw=raw,bgLum=bg),n,n)
            // v8.3.40 诊断：分类图里各类别各有多少像素，用来确认路名/POI 真的进来了。
            // 只打前 3 帧 —— 这条在导航中每帧都会走到，常开等于给 logcat 灌水。
            val nowCls=System.currentTimeMillis()
            if(nowCls-lastClsLog>=30000){
                lastClsLog=nowCls
                val c=IntArray(16)
                for(v in roads)c[v.toInt() and 15]++
                android.util.Log.i("MotoNavMap","cls n=$n block=${c[0]} road=${c[1]} park=${c[2]} water=${c[3]} label=${c[MapGeo.PX_LABEL]} poi=${c[MapGeo.PX_POI]}")
            }
            val baseBytes=MapGeo.encodeRaster(f.id,x0,y0,n,n,MM,roads)
            if(!RasterPacket.valid(baseBytes,f.id,x0,y0))throw IOException("高德普通底图编码不完整")
            onBaseReady?.invoke(baseBytes)
            var marked: IntArray?=null
            var complete=false
            if(includeBuildings) {
                try {
                    val roofs=raw.clone()
                    for(ty in 0..1)for(tx in 0..1) {
                        cancelled()
                        val x=x0+tx*TILE_M;val y=y0-ty*TILE_M
                        val key="${f.refLat}_${f.refLng}_${x}_${y}"
                        val mask=buildingTiles[key] ?: run {
                            val tile=take(x,y,600,9000)
                            ByteArray(tile.size){i->if(AmapBuildings.marked(tile[i]))1 else 0}.also{buildingTiles[key]=it}
                        }
                        for(j in 0 until 600)for(i in 0 until 600)
                            if(mask[j*600+i].toInt()!=0)roofs[(ty*600+j)*n+tx*600+i]=0xffff00ff.toInt()
                    }
                    marked=roofs;complete=true
                }catch(e: CancellationException){throw e}
                catch(_: IOException){state="楼块尚未就绪，先显示普通底图"}
                catch(_: IllegalArgumentException){state="楼块图不完整，先显示普通底图"}
                catch(_: OutOfMemoryError){state="楼块处理内存不足，先显示普通底图"}
            }
            cancelled()
            var buildings: AmapBuildings.Result?=null
            if(complete)try{buildings=AmapBuildings.apply(marked!!,roads,n,n)}
            catch(_:IllegalArgumentException){complete=false;state="楼块图层异常，先显示普通底图"}
            catch(_:OutOfMemoryError){complete=false;state="楼块处理内存不足，先显示普通底图"}
            val display=buildings?.pixels ?: roads
            if(buildings!=null)state="高德楼块：${buildings.buildings} 片轮廓（该地图块）"
            val candidate=if(complete)MapGeo.encodeRaster(f.id,x0,y0,n,n,MM or AmapBuildings.FLAG,display)else baseBytes
            val bytes=if(RasterPacket.valid(candidate,f.id,x0,y0))candidate else baseBytes.also{state="楼块数据过大，先显示普通底图"}
            if(!makePreview)return RasterResult(bytes,1,0,null,null)
            val pv=300;val pr=IntArray(pv*pv);val pc=IntArray(pv*pv)
            val pal=intArrayOf(0xffdcdcdc.toInt(),0xff303030.toInt(),0xff5bbf5b.toInt(),0xff4a90d9.toInt(),0xffa0a0a0.toInt(),0xff787878.toInt(),0xffa0a0a0.toInt(),0xff787878.toInt())
            val preview=if(bytes===candidate)display else roads
            for(y in 0 until pv)for(x in 0 until pv){val k=(y*n/pv)*n+x*n/pv;pr[y*pv+x]=(marked ?: raw)[k];pc[y*pv+x]=pal[preview[k].toInt() and 15]}
            return RasterResult(bytes,1,0,Bitmap.createBitmap(pr,pv,pv,Bitmap.Config.ARGB_8888),Bitmap.createBitmap(pc,pv,pv,Bitmap.Config.ARGB_8888))
        }catch(_:InterruptedException){Thread.currentThread().interrupt();throw CancellationException()}
        finally {
            active.get()?.set(true)
            // 取消先入主线程队列，再释放锁，防止旧请求取消下一次取图。
            main.post{owner.get()?.let{if(host===it)it.cancelCapture()}}
            if(locked)lease.unlock()
        }
    }
}

/** v7.19.2 暖色（黄/橙）主路：高德主干道就是这种颜色，分类里和其它道路一样是 PX_ROAD，
 *  单独挑出来给索引 4，免得配色把主次干道画成一个样。 */
private fun warmRoad(c: Int): Boolean {
    val r=(c shr 16) and 255; val g=(c shr 8) and 255; val b=c and 255
    return r>150 && r-b>30 && g>=b
}

/** v8.3.38 夜色压暗：16 色原图整体调暗，但**文字类（很暗的颜色）反过来提亮** ——
 *  否则高德的深灰路名压完就彻底看不见了。压暗同时轻微偏蓝，夜里不刺眼。 */
private fun toneNight(colors: IntArray): IntArray = IntArray(colors.size) { i ->
    val c = colors[i]
    val r8 = ((c shr 11) and 31) * 255 / 31
    val g8 = ((c shr 5) and 63) * 255 / 63
    val b8 = (c and 31) * 255 / 31
    val lum = (r8 * 30 + g8 * 59 + b8 * 11) / 100
    if (lum < 96) {
        // 路名 / POI 描边这类深色：夜里必须亮起来才读得到
        pack565(168, 176, 184)
    } else {
        pack565(
            (r8 * 0.40f).toInt(),
            ((g8 * 0.42f).toInt() + 6).coerceAtMost(255),
            ((b8 * 0.52f).toInt() + 16).coerceAtMost(255)
        )
    }
}

/** RGB888 → RGB565 */
private fun pack565(r: Int, g: Int, b: Int): Int =
    ((r.coerceIn(0,255) shr 3) shl 11) or ((g.coerceIn(0,255) shr 2) shl 5) or (b.coerceIn(0,255) shr 3)
