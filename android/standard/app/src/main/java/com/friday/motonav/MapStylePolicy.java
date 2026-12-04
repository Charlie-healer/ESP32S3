package com.friday.motonav;

/** Map content policy, independent of Android so every style can be tested. */
public final class MapStylePolicy {
    public static final int ORIGINAL = 0, VICE_CITY = 1, GTA5 = 2, NEON = 3, PAPER = 4;
    public static final int MINIMAL = 5, BLUEPRINT = 6, PIXEL = 7, RADAR = 8, COMPASS = 9;
    public static final int SATELLITE = 10, DRAGON_RADAR = 11;
    /** v7.19 白昼通透 / 夜色深邃：宣传图那套青绿海岸配色，昼夜各一版（底图都抓白天普通图，由固件调色）。 */
    public static final int DAY = 12, NIGHT = 13;
    /** 标注识别算法版本：改 MapMarkedRaster 的判定就要 +1，旧离线缓存自动失效 */
    public static final int MARK_VERSION = 9;
    private MapStylePolicy() {}
    /** All fourteen styles are rendered by the firmware palette; the phone only
     *  chooses which base raster to capture (VICE/ORIG/MINIMAL/satellite/night). */
    public static boolean isValid(int theme) { return theme >= 0 && theme <= 13; }
    public static int normalize(int theme) {
        // v7.19 旧的青绿海岸编号（14/15）并到白昼通透 / 夜色深邃（12/13），老设置不会丢
        if(theme == 14) return DAY;
        if(theme == 15) return NIGHT;
        return isValid(theme) ? theme : VICE_CITY;
    }
    public static String cacheKey(int theme, boolean buildings, boolean detail) {
        String key;
        // v8.3.55 底图比例尺 2.0 → 1.5 米/像素（视野 2.4km → 1.8km 见方，POI 密度约 1.8 倍）。
        // 块坐标和每像素米数都变了，所有矢量底图 key 一起换，避免读到旧比例的缓存图。
        if(theme==ORIGINAL)key="amap-original-v6";
        else if(theme==MINIMAL)key="amap-roads-only-v3";
        else if(theme==SATELLITE)key="amap-sat-v2";
        else if(theme==DRAGON_RADAR)key="dragon";
        // v8.3.43 白昼通透 / 夜色深邃 改回矢量底图（卫星影像糊掉 POI/路名），换 key 避免读到旧卫星缓存
        // v8.3.52 白昼通透不再按天黑自动压暗（配色回到高德默认），换 key 丢掉旧的深蓝缓存
        else if(theme==DAY)key="amap-day-v6";
        else if(theme==NIGHT)key="amap-night-v5";
        else if(theme==VICE_CITY)key=buildings ? "amap-buildings-v4" : "amap-sdk-v6";
        // 2/3/4/6/7/8/9 reuse the VICE base; the firmware recolours it.
        else key="amap-sdk-v6";
        // v8.3.42 「地图信息」开关决定截图里有没有 POI/路名/楼块，两种底图必须分开缓存
        key += (detail ? "-d1" : "-d0") + "-m" + MARK_VERSION;
        return key;
    }
    public static boolean usesBasemap(int theme) { return theme != DRAGON_RADAR; }
    public static boolean usesAmapCapture(int theme) { return usesBasemap(theme); }
}
