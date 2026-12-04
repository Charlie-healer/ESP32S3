#!/usr/bin/env python3
"""诊断一个已合并的读秒版 APK，判断它能否作为免 provider 的重建基线。

用法：
    python3 tools/diagnose-fusion.py <完整版.apk>

只读，不修改任何文件。输出各 dex 的特征计数，用于判定哪些 dex 属于车机侧、
哪些属于 moto 侧。

判定依据（来自 pack.py 的合并约定）：
  - 车机侧 smali 被整体改名：androidx -> carxlibx，android/support -> carolds/support
  - moto 侧保留原名：androidx、android.support、kotlinx/coroutines
  - 两侧类定义互不重叠（pack.py 中 assert not dup）
"""
import struct
import sys
import zipfile
from collections import Counter
from pathlib import Path

FEATURES = [
    ('motonav', 'Lcom/friday/motonav/'),
    ('androidx', 'Landroidx/'),
    ('support', 'Landroid/support/'),
    ('carxlibx', 'Lcarxlibx/'),
    ('carolds', 'Lcarolds/'),
    ('kotlinx_coro', 'Lkotlinx/coroutines/'),
    ('amap', 'Lcom/amap/'),
    ('autonavi', 'Lcom/autonavi/'),
    ('kotlin_', 'Lkotlin/'),
]


def u32(b, off):
    return struct.unpack_from('<I', b, off)[0]


def dex_classes(b):
    """读 dex 的 defined-class 列表。"""
    str_off, type_off = u32(b, 60), u32(b, 68)
    n_type, class_off = u32(b, 96), u32(b, 100)
    out = []
    for i in range(n_type):
        p = u32(b, str_off + 4 * u32(b, type_off + 4 * u32(b, class_off + 32 * i)))
        while b[p] & 128:
            p += 1
        p += 1
        out.append(b[p:b.index(b'\0', p)].decode('utf8', 'replace'))
    return out


def count_features(classes):
    return {name: sum(1 for c in classes if c.startswith(prefix))
            for name, prefix in FEATURES}


def guess_side(feat):
    """返回 car / moto / unknown。moto 优先用独有特征判定。"""
    if feat['motonav']:
        return 'moto'
    # 车机侧 androidx 已改名，出现原名即 moto
    if feat['androidx'] or feat['support'] or feat['kotlinx_coro']:
        return 'moto'
    if feat['carxlibx'] or feat['carolds']:
        return 'car'
    return 'unknown'


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    apk = Path(sys.argv[1])
    if not apk.is_file():
        print(f'找不到文件：{apk}')
        return 2

    print(f'文件: {apk}')
    print(f'大小: {apk.stat().st_size:,} 字节')
    print()

    with zipfile.ZipFile(apk) as z:
        names = z.namelist()
        dexes = sorted((n for n in names if n.startswith('classes') and n.endswith('.dex')),
                       key=lambda n: (len(n), n))
        print(f'dex 数量: {len(dexes)}')
        rows = []
        all_classes = Counter()
        for n in dexes:
            cl = dex_classes(z.read(n))
            feat = count_features(cl)
            side = guess_side(feat)
            rows.append((n, len(cl), feat, side))
            all_classes.update(cl)

            cells = ' '.join(f'{k}={v}' for k, v in feat.items() if v)
            print(f'  {n:<14} 类={len(cl):<6} 判定={side:<8} {cells}')

        dup = {k: v for k, v in all_classes.items() if v > 1}
        print()
        print(f'类定义总数 {len(all_classes)}，重复定义 {len(dup)}')
        if dup:
            sample = list(dup)[:5]
            print(f'  重复示例: {sample}')

        # 侧别汇总
        for side in ('car', 'moto', 'unknown'):
            names_side = [r[0] for r in rows if r[3] == side]
            if names_side:
                print(f'  {side}: {len(names_side)} 个 dex -> {names_side}')

        if any(r[3] == 'unknown' for r in rows):
            print()
            print('!! 存在 unknown dex，需人工确认归属后再动手：')
            for r in rows:
                if r[3] == 'unknown':
                    print(f'   {r[0]}: 类={r[1]} 特征={ {k: v for k, v in r[2].items() if v} }')

        # 资源与 so
        print()
        motonav_res = [n for n in names if n.startswith('res/motonav/')]
        print(f'res/motonav/ 条目: {len(motonav_res)}')
        libs = sorted(n for n in names if n.startswith('lib/arm64-v8a/'))
        print(f'lib/arm64-v8a/: {len(libs)} 个')
        for n in libs:
            if 'moto' in n or 'neonui' in n:
                print(f'   {n}  {z.getinfo(n).file_size:,} 字节')
        print(f'resources.arsc: {"有" if "resources.arsc" in names else "缺失"}'
              f'  {z.getinfo("resources.arsc").file_size:,} 字节' if 'resources.arsc' in names else '')
        sig = [n for n in names if n.upper().startswith('META-INF/')
               and n.upper().endswith(('.SF', '.RSA', '.DSA', '.EC'))]
        print(f'签名文件: {sig if sig else "无"}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
