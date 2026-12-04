#!/bin/bash
# 编译 → 安装 → 起模拟导航 → 拉两张调试图 → 生成 466 圆屏模拟图
# 用法: bash tools/iter-map.sh 8.3.49
set -e
cd "$(dirname "$0")/.."
VER="$1"
CODE="$2"
python3 - "$VER" "$CODE" <<'EOF'
import re,sys
ver,code=sys.argv[1],sys.argv[2]
p='android/standard/app/build.gradle.kts'
s=open(p).read()
s=re.sub(r'versionCode = \d+','versionCode = '+code,s)
s=re.sub(r'versionName = "[^"]*"','versionName = "'+ver+'-info.1"',s)
open(p,'w').write(s)
p='android/standard/app/src/main/java/com/friday/motonav/MainActivity.kt'
s=open(p).read()
s=re.sub(r'const val APP_VERSION = "[^"]*"','const val APP_VERSION = "v'+ver+'-info.1"',s)
open(p,'w').write(s)
# 标注算法一变就让旧离线缓存失效
p='android/standard/app/src/main/java/com/friday/motonav/MapStylePolicy.java'
s=open(p).read()
m=re.search(r'MARK_VERSION = (\d+)',s)
s=s.replace('MARK_VERSION = '+m.group(1),'MARK_VERSION = '+str(int(m.group(1))+1))
open(p,'w').write(s)
print('mark',m.group(1),'->',int(m.group(1))+1)
EOF
cd android/standard && ./gradlew assembleDebug -q 2>&1 | grep -E "^e:|error:|FAILED" || true
cd ../..
adb -s 192.168.0.167:5555 install -r -d android/standard/app/build/outputs/apk/debug/app-debug.apk 2>&1 | tail -1
adb -s 192.168.0.167:5555 shell "input keyevent KEYCODE_WAKEUP; monkey -p com.friday.motonav -c android.intent.category.LAUNCHER 1" >/dev/null 2>&1
sleep 5
# 有「稍后再填」弹窗时先关掉
adb -s 192.168.0.167:5555 shell "input tap 941 2278" >/dev/null 2>&1 || true
sleep 1
adb -s 192.168.0.167:5555 shell "input tap 720 3035" >/dev/null 2>&1
sleep 25
adb -s 192.168.0.167:5555 logcat -d 2>&1 | grep -a "marks n=" | tail -4
adb -s 192.168.0.167:5555 pull /sdcard/Android/data/com.friday.motonav/files/dbg_out.png /tmp/out.png 2>&1 | tail -1
adb -s 192.168.0.167:5555 pull /sdcard/Android/data/com.friday.motonav/files/dbg_raw.png /tmp/raw.png 2>&1 | tail -1
python3 -c "
from PIL import Image
Image.open('/tmp/out.png').convert('RGB').resize((466,466), Image.NEAREST).save('/tmp/sim.png')
Image.open('/tmp/raw.png').convert('RGB').resize((466,466), Image.NEAREST).save('/tmp/raw466.png')
print('saved /tmp/sim.png /tmp/raw466.png')"
