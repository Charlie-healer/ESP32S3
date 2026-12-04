#!/usr/bin/env python3
"""Build the countdown edition, automatically fetching its pinned dependency if needed."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
from provider_download import resolve_provider

ROOT=Path(__file__).resolve().parent
VERSION='8.3.26-single.31'
sha=lambda b:hashlib.sha256(b).hexdigest()

def patch_dependency():
    spec=json.loads((ROOT/'provider-integration-deltas.json').read_text('utf8'))
    for item in spec['files']:
        path=ROOT/'car-code/smali'/item['path']
        text=path.read_text('utf8')
        if sha(text.encode())==item['afterSHA256']:continue
        if sha(text.encode())!=item['beforeSHA256']:
            raise ValueError('Unsupported dependency preimage: '+item['path'])
        lines=text.splitlines(keepends=True)
        for edit in reversed(item['edits']):
            if lines[edit['start']:edit['end']]!=edit['old']:
                raise ValueError('Dependency patch context mismatch: '+item['path'])
            lines[edit['start']:edit['end']]=edit['new']
        result=''.join(lines)
        if sha(result.encode())!=item['afterSHA256']:raise ValueError('Dependency patch result mismatch')
        path.write_text(result,encoding='utf8',newline='\n')

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--provider',type=Path,help='Optional existing APK; otherwise download to inputs/provider.apk')
    parser.add_argument('--apktool',required=True,type=Path)
    parser.add_argument('--gradle',required=True,type=Path)
    parser.add_argument('--sdk',required=True,type=Path)
    parser.add_argument('--java-home',required=True,type=Path)
    parser.add_argument('--jni-home',type=Path,help='JDK providing include/jni.h when --java-home is a JRE (e.g. Android Studio JBR)')
    parser.add_argument('--zig',required=True,type=Path,help='Zig 0.13.0 executable')
    parser.add_argument('--offline',action='store_true')
    parser.add_argument('--alternate-provider',action='store_true',
        help='Accept another build of the same AMap Auto version (same package/version/engine .so) '
             'and re-anchor the integration hooks by method signature instead of exact line numbers')
    args=parser.parse_args()
    nt=os.name=='nt'   # Windows keeps its original toolchain; POSIX uses the same steps via build.sh
    spec=json.loads((ROOT/'provider-integration-deltas.json').read_text('utf8'))
    if args.alternate_provider:
        if args.provider is None or not Path(args.provider).is_file():
            parser.error('--alternate-provider requires --provider pointing at an existing APK')
        args.provider=Path(args.provider).resolve()
        print(f'Alternate provider: {args.provider} ({args.provider.stat().st_size} bytes, sha256 {sha(args.provider.read_bytes())[:16]}…)',flush=True)
    else:
        try:
            args.provider=resolve_provider(args.provider,offline=args.offline)
        except (ValueError,OSError) as error:
            parser.error(str(error))
    os.environ['JAVA_HOME']=str(args.java_home.resolve())
    os.environ['ANDROID_SDK_ROOT']=str(args.sdk.resolve())
    os.environ['ANDROID_HOME']=os.environ['ANDROID_SDK_ROOT']
    java=args.java_home.resolve()/('bin/java.exe' if nt else 'bin/java')
    bt=args.sdk.resolve()/'build-tools/35.0.0'
    zipalign=bt/('zipalign.exe' if nt else 'zipalign')
    apksigner=bt/('apksigner.bat' if nt else 'apksigner')
    def run(argv,cwd=ROOT):subprocess.run([str(v) for v in argv],cwd=cwd,check=True)
    def tool(*argv):run([java,'-Xmx1024m','-jar',args.apktool.resolve(),*argv])
    inputs=ROOT/'inputs'
    if not inputs.is_dir():inputs.mkdir(parents=True)
    provider=inputs/'provider.apk'
    if args.provider.resolve()!=provider.resolve():shutil.copy2(args.provider,provider)
    tool('d','-f',provider,'-o',ROOT/'car-resources','-p',ROOT/'framework')
    tool('d','-r','-f',provider,'-o',ROOT/'car-code','-p',ROOT/'framework')
    smali=ROOT/'car-code/smali'
    for path in smali.rglob('*.smali'):
        text=path.read_text('utf8').replace('androidx/','carxlibx/').replace('androidx.','carxlibx.')
        text=text.replace('android/support/','carolds/support/').replace('android.support.','carolds.support.')
        path.write_text(text,encoding='utf8',newline='\n')
    (smali/'androidx').rename(smali/'carxlibx')
    if (smali/'android/support').exists():
        if not (smali/'carolds').is_dir():(smali/'carolds').mkdir(parents=True)
        (smali/'android/support').rename(smali/'carolds/support')
    if args.alternate_provider:
        import repatch
        if not (ROOT/'output').is_dir():(ROOT/'output').mkdir(parents=True)
        applied=repatch.apply(smali,ROOT/'output/alternate-hooks.json')
        print(f'Alternate provider: re-anchored {len(applied)} hooks',flush=True)
    else:
        patch_dependency()
    if nt:
        run(['powershell.exe','-NoProfile','-ExecutionPolicy','Bypass','-File',ROOT/'native-route/build.ps1',
             '-ZigPath',args.zig.resolve(),'-JavaHome',args.java_home.resolve()])
    else:
        run(['bash',ROOT/'native-route/build.sh',args.zig.resolve(),args.java_home.resolve(),
             (args.jni_home or args.java_home).resolve()])
    # Local SDK paths and generated identities are ignored by Git.
    (ROOT/'local.properties').write_text('sdk.dir='+str(args.sdk.resolve()).replace('\\','/').replace(':','\\:')+'\n','utf8')
    flags=['--no-daemon','--max-workers=2','-Dorg.gradle.jvmargs=-Xmx1536m -Dfile.encoding=UTF-8','-Pkotlin.compiler.execution.strategy=in-process']
    if args.offline:flags.append('--offline')
    run([args.gradle.resolve(),*flags,'assembleDebug'])
    moto=ROOT/'app/build/outputs/apk/debug/app-debug.apk'
    tool('d','-r','-f',moto,'-o',ROOT/'moto-code','-p',ROOT/'framework')
    for name in ['moto-code','car-code']:tool('b',ROOT/name,'-o',ROOT/(name+'.apk'),'-p',ROOT/'framework')
    for name in ['prepare-merge.py','compile-manifest.py','pack.py']:run([sys.executable,ROOT/name])
    key=ROOT/'.local/debug.keystore';out=ROOT/'output'
    if not out.is_dir():out.mkdir(parents=True)
    aligned=out/'countdown-aligned.apk';final=out/f'MotoNav-{VERSION}-countdown.apk'
    run([zipalign,'-f','4',ROOT/'fusion-unsigned.apk',aligned])
    run([apksigner,'sign','--ks',key,'--ks-pass','pass:android','--key-pass','pass:android',
         '--ks-key-alias','androiddebugkey','--out',final,aligned])
    result=subprocess.check_output([str(apksigner),'verify','--print-certs',str(final)],cwd=ROOT).decode('utf8','replace')
    print(result)
    run([zipalign,'-c','4',final])
    (out/'Application-info.txt').write_text('Package: com.autonavi.amapauto\n'+result,'utf8')
    (out/'build-result.json').write_text(json.dumps({'version':VERSION,'package':'com.autonavi.amapauto',
        'apk':final.name,'sha256':sha(final.read_bytes()),
        'providerInputSHA256':sha(provider.read_bytes()),
        'providerMode':'alternate' if args.alternate_provider else 'pinned',
        'privateKeysIncludedInSource':False,'deviceInstalled':False},indent=2)+'\n','utf8')
    print('Package: com.autonavi.amapauto; apply for your own AMap Android Key using the certificate SHA1 above.')
    print('Keep .local/debug.keystore private and reuse it for future updates. Do not share inputs/ or generated dependency code.')
    print(final)

if __name__=='__main__':main()
