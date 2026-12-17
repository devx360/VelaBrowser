"""Build the first XEX that links real WebKit 2.54.0 WTF code; no deployment."""
from pathlib import Path
import hashlib
import json
import os
import struct
import subprocess

ROOT = Path(__file__).resolve().parents[2]
WPE = ROOT / 'third_party/wpewebkit'
OUT = ROOT / 'out/wtf-upstream-device'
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

stage = ROOT / 'out/webkit-platform/stage.json'
if not stage.is_file():
    raise SystemExit('Missing WebKit platform overlay; run through build.py so staging executes first.')
stage_data = json.loads(stage.read_text(encoding='utf-8'))
needed = {'PlatformCPU.h', 'PlatformOS.h', 'PlatformHave.h', 'ThreadingPrimitives.h', 'StackBounds.h', 'StackBounds.cpp', 'BPlatform.h'}
staged_names = {Path(item['overlay']).name for item in stage_data.get('records', [])}
if not needed.issubset(staged_names):
    raise SystemExit('WebKit platform overlay is stale; expected Xbox OS/thread/StackBounds/bmalloc staging.')

report_path = ROOT / 'out/webkit-prerequisites-libcxx20/report.json'
if not report_path.is_file():
    raise SystemExit('Missing prerequisite report; run through build.py so modern runtime audit executes first.')
report = json.loads(report_path.read_text(encoding='utf-8'))
command = next((c['command'] for c in report['checks'] if c['name'] == 'stdlib-thread-use'), None)
if not command or '-c' not in command:
    raise SystemExit('Could not recover the modern Xbox clang command from prerequisite report.')
clang_flags = command[:command.index('-c')]
vfs_overlay = Path(stage_data.get('clangVFSOverlay', ''))
if not vfs_overlay.is_file():
    raise SystemExit('Missing Clang VFS overlay for the Xbox bmalloc platform header.')

clang_flags += [
    '-ivfsoverlay', str(vfs_overlay),
    '-DNDEBUG',
    '-DBUILDING_WTF=1',
    '-DSTATICALLY_LINKED_WITH_WTF=1',
    '-DUSE_SYSTEM_MALLOC=1',
    '-DENABLE_C_LOOP=1',
    '-I' + str(ROOT / 'out/webkit-platform/include'),
    '-I' + str(WPE / 'Source/WTF'),
    '-I' + str(WPE / 'Source/bmalloc'),
    '-I' + str(ROOT / 'platform/xbox360/webkit'),
]

objects = []
for name, source in (
    ('StackBounds', ROOT / 'out/webkit-platform/source/wtf/StackBounds.cpp'),
    ('wtf_upstream_bridge', ROOT / 'platform/xbox360/webkit/wtf_upstream_bridge.cpp'),
):
    obj = OUT / (name + '.obj')
    run(name, clang_flags + ['-c', source, '-o', obj])
    objects.append(obj)

main_source = ROOT / 'tests/wtf_upstream_main.cpp'
main_obj = OUT / 'wtf_upstream_main.obj'
run('wtf_upstream_main', [
    XDK / 'bin/win32/cl.exe', '/nologo', '/c', '/O2', '/MT', '/GS-', '/GR-', '/W4',
    '/D_XBOX', '/DNDEBUG', '/D_CRT_SECURE_NO_WARNINGS',
    '/I' + str(ROOT / 'platform/xbox360/webkit'),
    '/Fo' + str(main_obj), main_source,
])
objects.append(main_obj)

exe = OUT / 'WtfUpstreamTest.exe'
xex = OUT / 'WtfUpstreamTest.xex'
link_args = [
    '/NOLOGO', '/XEX:NO', '/SUBSYSTEM:XBOX', '/MACHINE:PPCBE', '/BASE:0x82000000', '/FIXED',
    '/STACK:262144,262144', '/OPT:REF', '/OPT:ICF', '/OUT:' + str(exe),
    '/MAP:' + str(OUT / 'WtfUpstreamTest.map'), *objects,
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
    'deviceLog': r'game:\wtf-upstream.log',
    'scope': [
        'real WebKit 2.54.0 WTF::StackBounds class',
        'explicit OS(XBOX360) platform detection',
        'Xbox r13/KPCR StackBounds backend',
        'main title thread and 256 KiB worker thread StackBounds checks',
    ],
    'limits': 'This is the first real upstream-WTF link gate. It does not yet link full WTF threading, bmalloc allocator, ICU, or JavaScriptCore.',
}
(OUT / 'result.json').write_text(json.dumps(result, indent=2) + '\n', encoding='utf-8')
print('BUILT (not device tested): ' + str(xex))
print(r'DEVICE LOG: game:\wtf-upstream.log')
