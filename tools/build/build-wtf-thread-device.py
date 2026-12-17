"""Build the Xbox 360 XEX gate for real WTF mutex/condition/TLS primitives."""
from pathlib import Path
import hashlib
import json
import os
import struct
import subprocess

ROOT = Path(__file__).resolve().parents[2]
WPE = ROOT / 'third_party/wpewebkit'
OUT = ROOT / 'out/wtf-thread-device'
OUT.mkdir(parents=True, exist_ok=True)
XDK = Path(os.environ.get('XEDK', r'C:\Program Files (x86)\Microsoft Xbox 360 SDK'))
ENV = os.environ.copy()
ENV['INCLUDE'] = str(XDK / 'include/xbox')
ENV['LIB'] = str(XDK / 'lib/xbox')
CHECKS = []


def run(name, args):
    args = list(map(str, args))
    result = subprocess.run(args, cwd=OUT, env=ENV, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    (OUT / (name + '.log')).write_bytes(result.stdout)
    CHECKS.append({'name': name, 'exit': result.returncode, 'command': args})
    (OUT / 'result.json').write_text(json.dumps({'status': 'building-not-device-tested', 'checks': CHECKS}, indent=2) + '\n', encoding='utf-8')
    print(f'{name}: {result.returncode}', flush=True)
    if result.returncode:
        print(result.stdout.decode(errors='replace')[-16000:])
        raise SystemExit(result.returncode)


for required in (XDK / 'bin/win32/cl.exe', XDK / 'bin/win32/link.exe', XDK / 'bin/win32/imagexex.exe', XDK / 'bin/win32/dumpbin.exe'):
    if not required.is_file():
        raise SystemExit(f'Missing XDK tool: {required}')

stage_path = ROOT / 'out/webkit-platform/stage.json'
if not stage_path.is_file():
    raise SystemExit('Missing WebKit platform overlay; run through build.py so staging executes first.')
stage = json.loads(stage_path.read_text(encoding='utf-8'))
staged_names = {Path(item['overlay']).name for item in stage.get('records', [])}
needed = {'PlatformCPU.h', 'PlatformOS.h', 'PlatformHave.h', 'ThreadingPrimitives.h', 'StackBounds.h', 'StackBounds.cpp', 'BPlatform.h'}
if not needed.issubset(staged_names):
    raise SystemExit('WebKit platform overlay is stale; expected Xbox OS/thread/StackBounds/bmalloc staging.')

report_path = ROOT / 'out/webkit-prerequisites-libcxx20/report.json'
if not report_path.is_file():
    raise SystemExit('Missing prerequisite report; run through build.py.')
report = json.loads(report_path.read_text(encoding='utf-8'))
if any(check['exit'] for check in report['checks']):
    raise SystemExit('Modern runtime prerequisite audit has blockers; do not build this gate yet.')
command = next((c['command'] for c in report['checks'] if c['name'] == 'stdlib-thread-use'), None)
if not command or '-c' not in command:
    raise SystemExit('Could not recover the modern Xbox clang command from prerequisite report.')
clang_flags = command[:command.index('-c')]
vfs_overlay = Path(stage.get('clangVFSOverlay', ''))
if not vfs_overlay.is_file():
    raise SystemExit('Missing Clang VFS overlay for Xbox bmalloc platform detection.')
clang_flags += [
    '-ivfsoverlay', str(vfs_overlay),
    '-DNDEBUG',
    '-DBUILDING_WTF=1',
    '-DSTATICALLY_LINKED_WITH_WTF=1',
    '-DUSE_SYSTEM_MALLOC=1',
    '-DENABLE_C_LOOP=1',
    # XDK's legacy PPCBE linker rejects Clang's per-function/data COFF COMDAT
    # layout (LNK1143: no symbol for COMDAT section). The earlier upstream WTF
    # StackBounds gate linked the same source successfully without section
    # splitting, so keep the Xbox WebKit objects monolithic here as well.
    '-fno-function-sections',
    '-fno-data-sections',
    '-I' + str(ROOT / 'out/webkit-platform/include'),
    '-I' + str(WPE / 'Source/WTF'),
    '-I' + str(WPE / 'Source/bmalloc'),
    '-I' + str(ROOT / 'platform/xbox360/webkit'),
    '-I' + str(ROOT / 'platform/xbox360/runtime'),
]

objects = []
for name, source in (
    ('StackBounds', ROOT / 'out/webkit-platform/source/wtf/StackBounds.cpp'),
    ('wtf_upstream_bridge', ROOT / 'platform/xbox360/webkit/wtf_upstream_bridge.cpp'),
    ('wtf_threading_primitives_xbox360', ROOT / 'platform/xbox360/webkit/wtf_threading_primitives_xbox360.cpp'),
    ('wtf_thread_bridge', ROOT / 'platform/xbox360/webkit/wtf_thread_bridge.cpp'),
):
    obj = OUT / (name + '.obj')
    run(name, clang_flags + ['-c', source, '-o', obj])
    objects.append(obj)

for source in (
    ROOT / 'platform/xbox360/runtime/thread_api.cpp',
    ROOT / 'tests/wtf_thread_main.cpp',
):
    obj = OUT / (source.stem + '.obj')
    run(source.stem, [
        XDK / 'bin/win32/cl.exe', '/nologo', '/c', '/O2', '/MT', '/GS-', '/GR-', '/W4',
        '/D_XBOX', '/DNDEBUG', '/D_CRT_SECURE_NO_WARNINGS',
        '/I' + str(ROOT / 'platform/xbox360/webkit'),
        '/I' + str(ROOT / 'platform/xbox360/runtime'),
        '/Fo' + str(obj), source,
    ])
    objects.append(obj)

exe = OUT / 'WtfThreadTest.exe'
xex = OUT / 'WtfThreadTest.xex'
link_args = [
    '/NOLOGO', '/XEX:NO', '/SUBSYSTEM:XBOX', '/MACHINE:PPCBE', '/BASE:0x82000000', '/FIXED',
    '/STACK:262144,262144', '/OPT:REF', '/OPT:ICF', '/OUT:' + str(exe),
    '/MAP:' + str(OUT / 'WtfThreadTest.map'), *objects,
    'd3d9.lib', 'xapilib.lib', 'xmcore.lib', 'xboxkrnl.lib',
]
(OUT / 'link.rsp').write_text('\n'.join('"' + str(arg) + '"' for arg in link_args), encoding='utf-8')
run('link', [XDK / 'bin/win32/link.exe', '@' + str(OUT / 'link.rsp')])
run('imagexex', [XDK / 'bin/win32/imagexex.exe', '/config:' + str(ROOT / 'platform/xbox360/shell.xex.xml'), '/out:' + str(xex), exe])
run('headers', [XDK / 'bin/win32/imagexex.exe', '/dump', xex])
run('imports', [XDK / 'bin/win32/dumpbin.exe', '/imports', exe])

if 'xbdm' in (OUT / 'imports.log').read_text(errors='replace').lower():
    raise SystemExit('Retail gate failed: XBDM import detected.')
pe = exe.read_bytes()
pe_offset = struct.unpack_from('<I', pe, 60)[0]
if pe[pe_offset:pe_offset + 4] != b'PE\0\0' or struct.unpack_from('<H', pe, pe_offset + 4)[0] != 0x1F2:
    raise SystemExit('Unexpected PE machine; expected Xbox 360 PPCBE (0x1F2).')
if xex.read_bytes()[:4] != b'XEX2':
    raise SystemExit('ImageXex output does not have XEX2 magic.')

result = {
    'status': 'built-not-device-tested',
    'checks': CHECKS,
    'xex': str(xex),
    'xexSHA256': hashlib.sha256(xex.read_bytes()).hexdigest(),
    'deviceLog': r'game:\wtf-thread.log',
    'scope': [
        'real WTF::Mutex methods over xc_rt_mutex_*',
        'real WTF::ThreadCondition wait/signal/broadcast/timedWait over xc_rt_cond_*',
        'WTF ThreadSpecificKey primitives over xc_rt_tls_* with per-thread destructors',
        'non-recursive WTF::Mutex tryLock semantics',
        'upstream WTF::StackBounds regression check',
    ],
    'limits': 'Does not yet build full WTF::Thread/ThreadSpecific<T>, bmalloc allocator, ICU, or JavaScriptCore.',
}
(OUT / 'result.json').write_text(json.dumps(result, indent=2) + '\n', encoding='utf-8')
print('BUILT (not device tested): ' + str(xex))
print(r'DEVICE LOG: game:\wtf-thread.log')
