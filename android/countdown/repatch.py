"""Re-anchor the countdown integration onto an alternate build of AMap Auto 9.5.0.600013.

The pinned provider is addressed by exact SHA256 and line numbers.  A different
build of the same version (same package, same versionCode, same engine .so) has
identical classes but different line numbers, so the original edits cannot be
applied.  This module anchors every hook by method signature and neighbouring
instruction instead, then inserts the same CarEngineTap / FusionCarUi calls.
"""
import json
from dataclasses import dataclass, field
from pathlib import Path

TAP = 'Lcom/friday/motonav/countdown/CarEngineTap;'
UI = 'Lcom/friday/motonav/countdown/FusionCarUi;'


@dataclass
class Hook:
    path: str
    method: str                 # unique substring of the ".method" line
    code: list = field(default_factory=list)
    # anchor: ("start",) | ("before", line) | ("after", line) | ("after_move", invoke_line)
    anchor: tuple = ("start",)
    occurrence: int = 0
    note: str = ""


HOOKS = [
    Hook(
        'oo.smali',
        'public b()Lcom/autonavi/amapauto/protocol/model/base/ProtocolBaseModel;',
        code=[f'    invoke-static {{v0}}, {TAP}->guide(Ljava/lang/Object;)V'],
        anchor=('after', '    iget-object v0, p0, Loo;->d:Lcom/autonavi/amapauto/jni/protocol/data/GuideInfoProtocolData;'),
        note='引导信息（路名/转向/剩余里程/限速/电子眼）',
    ),
    Hook(
        'com/autonavi/amapauto/widget/jni/AndroidWidgetNavi.smali',
        'onShowNaviLaneInfo(ILcom/autonavi/amapauto/widget/jni/LaneInfo;)V',
        code=[f'    invoke-static {{p1}}, {TAP}->lane(Ljava/lang/Object;)V'],
        note='车道信息显示',
    ),
    Hook(
        'com/autonavi/amapauto/widget/jni/AndroidWidgetNavi.smali',
        'onHideNaviLaneInfo(I)V',
        code=['    const/4 v0, 0x0',
              f'    invoke-static {{v0}}, {TAP}->lane(Ljava/lang/Object;)V'],
        note='车道信息隐藏',
    ),
    Hook(
        'com/autonavi/amapauto/jni/protocol/AndroidProtocolExe.smali',
        'sendLocationInfo(Lcom/autonavi/amapauto/jni/protocol/data/LocationInfo;)V',
        code=[f'    invoke-static {{p0}}, {TAP}->position(Ljava/lang/Object;)V'],
        note='定位（lat/lon/bearing/speed/accuracy）',
    ),
    Hook(
        'com/autonavi/amapauto/jni/protocol/AndroidProtocolExe.smali',
        'jniResponseCallback(Ljava/lang/Object;)V',
        code=[f'    invoke-static {{p0}}, {TAP}->response(Ljava/lang/Object;)V'],
        note='协议响应（30005 路线信息）',
    ),
    Hook(
        'com/autonavi/amapauto/jni/AndroidDriveNavigation.smali',
        'jniNzpRouteLinkInfoListNotify(Lcom/autonavi/amapauto/jni/protocol/data/NzpRouteLinkInfoData;)V',
        code=[f'    invoke-static {{p0}}, {TAP}->route(Ljava/lang/Object;)V'],
        note='路线几何（getRouteLinkInfos / getPathid）',
    ),
    Hook(
        'com/autonavi/amapauto/jni/AndroidDriveNavigation.smali',
        'jniISLEventNotify(I)V',
        code=[f'    invoke-static {{p0}}, {TAP}->nativeStatus(I)V'],
        note='原生事件码（到达/重算）',
    ),
    Hook(
        'xn.smali',
        'public b()Lcom/autonavi/amapauto/protocol/model/base/ProtocolBaseModel;',
        code=[f'    invoke-static {{v0}}, {TAP}->routeInfo(Ljava/lang/Object;)V'],
        anchor=('after_move', '    invoke-virtual {p0}, Lnc;->j()Lcom/autonavi/amapauto/jni/protocol/data/ALResponeData;'),
        note='路线响应快照（ALResponeData）',
    ),
    Hook(
        'nm.smali',
        'public declared-synchronized d(Landroid/content/Context;I)V',
        code=[f'    invoke-static {{p2, v0}}, {UI}->maskProviderFloat(Landroid/view/View;Landroid/view/WindowManager$LayoutParams;)V'],
        anchor=('before', '    invoke-interface {p1, p2, v0}, Landroid/view/ViewManager;->addView(Landroid/view/View;Landroid/view/ViewGroup$LayoutParams;)V'),
        note='屏蔽高德原生悬浮窗',
    ),
    Hook(
        'com/autonavi/amapauto/background/AutoBackgroundService.smali',
        'public final g()V',
        code=[f'    invoke-static {{p0, v1}}, {UI}->notification(Landroid/content/Context;Landroid/app/Notification;)Landroid/app/Notification;',
              '    move-result-object v1'],
        anchor=('after_move', '    invoke-virtual {v1}, Landroid/app/Notification$Builder;->build()Landroid/app/Notification;'),
        note='前台服务通知改为可返回 MotoNav',
    ),
]


class PatchError(RuntimeError):
    pass


def _method_block(lines, hook):
    hits = [i for i, line in enumerate(lines)
            if line.startswith('.method') and hook.method in line]
    if len(hits) != 1:
        raise PatchError(f'{hook.path}: method {hook.method!r} matched {len(hits)} times')
    start = hits[0]
    end = start
    while end < len(lines) and not lines[end].startswith('.end method'):
        end += 1
    if end >= len(lines):
        raise PatchError(f'{hook.path}: unterminated method {hook.method!r}')
    return start, end


def _insert_index(lines, hook, start, end):
    kind = hook.anchor[0]
    if kind == 'start':
        for i in range(start, end):
            if lines[i].strip().startswith(('.locals', '.registers')):
                # Skip the method header: annotations, .param, .line, labels.
                depth = 0
                j = i + 1
                while j < end:
                    s = lines[j].strip()
                    if s.startswith('.annotation'):
                        depth += 1
                    elif s.startswith('.end annotation'):
                        depth -= 1
                    elif depth == 0 and s and not s.startswith(('.', ':', '#')):
                        break
                    j += 1
                return j
        raise PatchError(f'{hook.path}: no .locals in {hook.method!r}')
    if kind in ('before', 'after'):
        target = hook.anchor[1].strip()
        hits = [i for i in range(start, end) if lines[i].strip() == target]
        if len(hits) != 1:
            raise PatchError(f'{hook.path}: anchor {target!r} matched {len(hits)} times')
        return hits[0] if kind == 'before' else hits[0] + 1
    if kind == 'after_move':
        target = hook.anchor[1].strip()
        hits = [i for i in range(start, end) if lines[i].strip() == target]
        if not hits:
            raise PatchError(f'{hook.path}: invoke {target!r} not found')
        i = hits[min(hook.occurrence, len(hits) - 1)] + 1
        while i < end and (not lines[i].strip() or lines[i].strip().startswith(('.line', '#', '.'))):
            i += 1
        if i >= end or not lines[i].strip().startswith('move-result'):
            raise PatchError(f'{hook.path}: no move-result after {target!r}')
        return i + 1
    raise PatchError(f'unknown anchor kind {kind!r}')


def apply(smali_root, report_path=None):
    root = Path(smali_root)
    applied = []
    by_file = {}
    for hook in HOOKS:
        by_file.setdefault(hook.path, []).append(hook)
    for rel, hooks in by_file.items():
        path = root / rel
        if not path.is_file():
            raise PatchError(f'missing target file: {rel}')
        lines = path.read_text('utf8').splitlines(keepends=True)
        # Insert later hooks first so earlier indices stay valid.
        located = []
        for hook in hooks:
            start, end = _method_block(lines, hook)
            idx = _insert_index(lines, hook, start, end)
            located.append((idx, hook))
        for idx, hook in sorted(located, key=lambda p: p[0], reverse=True):
            block = [line + '\n' if not line.endswith('\n') else line for line in hook.code]
            if any(line.strip() == hook.code[0].strip() for line in lines):
                raise PatchError(f'{rel}: hook already present ({hook.method})')
            lines[idx:idx] = block
            applied.append({'file': rel, 'method': hook.method, 'line': idx + 1, 'note': hook.note})
        path.write_text(''.join(lines), encoding='utf8', newline='\n')
    if report_path:
        Path(report_path).write_text(json.dumps({'mode': 'alternate-provider', 'hooks': applied},
                                                indent=2, ensure_ascii=False) + '\n', 'utf8')
    return applied
