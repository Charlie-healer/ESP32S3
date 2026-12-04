#pragma once
// 版本、诊断选项及路口灯状态，保持原先位于 Arduino.h 之前的顺序。
#define FW_VERSION "v7.22.17-175c.1"
// 1.75C 屏幕 466x466 本来就不大。地图铺满整块圆屏，行程环 / 转弯倒计时环不再铺一圈黑底，
// 改成半透明叠在地图上。半径取 235 和淡出表 RQ_MAX 对齐：环的 memset 只清 235 以外，
// 地图如果只画到 233，中间那 2 像素就会留上一帧的残影。
#define MAP_CLIP_R 235.0f
#define RING_OVERLAY 1
// 环既然压在地图上，就更要细，别去挡路。默认按 5px 总宽起（底轨 ±2、行程环 ±1、
// 进度弧 5/7px）。v7.16 起这个值可以由手机调（#RING），下面的宏只是出厂默认。
#define RING_THICK_DEFAULT 5
#define RING_ALPHA_DEFAULT 100    // 环的不透明度（%）
#define RING_TRIP_DOT_R  3.5f     // 行程环小白点（黑边/白芯），按粗细等比缩放
#define RING_TRIP_DOT_R2 2.0f

// ===== v7.16 统一 HUD 布局 =====
// 以前电量在正上方、PH 在左上、AUTO 在右边中间、GPS 在左边中间，四个角各塞一个。
// 现在收成左右两条竖轨，从同一条顶线开始、同样的高度 / 圆角 / 间距 / 透明度：
//   左轨（板子自己）：电量、AUTO（地图朝向模式）
//   右轨（手机过来的）：PH、GPS、RAIN、FUEL、BUMP
// 中间留给车速、车道、箭头、行程行，导航信息不再被这些标签挤来挤去。
#define HUD_UNIFIED     1         // 打开统一布局（关掉 = 各画各的老位置）
#define HUD_TOP_Y       52        // 两条轨第一行的顶部
#define HUD_CHIP_H      22        // 标签高度
#define HUD_CHIP_GAP    6         // 行间距
#define HUD_RAIL_LX     74        // 左轨左边界
#define HUD_RAIL_RX     392       // 右轨右边界
#define HUD_ALPHA_DEFAULT 45      // 出厂透明度：0 最实、100 最透（只留字和描边）
#include "../../TrafficLightLab.h"
TrafficLightLab trafficLightLab;
TrafficLightFrame trafficLightFrame;
uint32_t trafficLightPreviewUntil=0;
#define FPS_SELFTEST 0
#define FPS_SERIAL_DIAGNOSTICS 1

// 调试时想在串口监视器里看到每条收到的文字指令，把 0 改成 1
#define DEBUG_SERIAL 0

// 地图朝向排查用：1 时每 1.5 秒打印一行
//   MAP src=.. hdg=.. view=.. hPred=.. a=.. kmh=.. move=.. poseAge=.. aAge=..
// src=0 运动用 #p、src=1 罗盘 #A、src=2 兜底。平时关掉，不给串口添噪声。
#define DIR_SERIAL_DEBUG 0

// 导航中超过这么久没收到任何消息（含心跳），就提示数据中断
#define STALE_MS 6000

// 三阶段的分界距离（米），可按需要调整
#define STAGE_FAR_M  500   // 超过这个距离：远处预告画面
#define STAGE_NEAR_M 100   // 小于等于这个距离：橙色警示
