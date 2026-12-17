"""Build retail Xbox XEX gate for upstream JSC::JSValue PPC32/CLoop representation.

This gate does NOT evaluate scripts or claim a complete JavaScriptCore link.
"""
from pathlib import Path
import hashlib
import json
import os
import shutil
import struct
import subprocess

ROOT = Path(__file__).resolve().parents[2]
WPE = ROOT / 'third_party/wpewebkit'
OUT = ROOT / 'out/jsc-value-device'
OUT.mkdir(parents=True, exist_ok=True)
XDK = Path(os.environ.get('XEDK', r'C:\Program Files (x86)\Microsoft Xbox 360 SDK'))
ENV = os.environ.copy()
ENV['INCLUDE'] = str(XDK / 'include/xbox')
ENV['LIB'] = str(XDK / 'lib/xbox')
CHECKS = []


def run(name, args):
    args = [str(a) for a in args]
    result = subprocess.run(args, cwd=OUT, env=ENV, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    (OUT / (name + '.log')).write_bytes(result.stdout)
    CHECKS.append({'name': name, 'exit': result.returncode, 'command': args})
    (OUT / 'result.json').write_text(json.dumps({'status': 'building-not-device-tested', 'checks': CHECKS}, indent=2) + '\n', encoding='utf-8')
    print(f'{name}: {result.returncode}', flush=True)
    if result.returncode:
        print(result.stdout.decode(errors='replace')[-24000:], flush=True)
        raise SystemExit(result.returncode)


for required in ('cl.exe', 'link.exe', 'imagexex.exe', 'dumpbin.exe'):
    path = XDK / 'bin/win32' / required
    if not path.is_file():
        raise SystemExit(f'Missing XDK tool: {path}')

stage_file = ROOT / 'out/webkit-platform/stage.json'
if not stage_file.is_file():
    raise SystemExit('Missing WebKit platform staging. Use build.py --jsc-value-device.')
stage = json.loads(stage_file.read_text(encoding='utf-8'))
staged_names = {Path(item['overlay']).name for item in stage['records']}
if not {'PlatformCPU.h', 'PlatformOS.h', 'PlatformHave.h', 'BPlatform.h'}.issubset(staged_names):
    raise SystemExit('Xbox WebKit platform staging is incomplete.')
report_path = ROOT / 'out/webkit-prerequisites-libcxx20/report.json'
if not report_path.is_file():
    raise SystemExit('Missing prerequisite audit. Use build.py --jsc-value-device.')
report = json.loads(report_path.read_text(encoding='utf-8'))
if any(check['exit'] for check in report['checks']):
    raise SystemExit('Prerequisite audit has blocked checks; not building JSC value gate.')
command = next((check['command'] for check in report['checks'] if check['name'] == 'stdlib-thread-use'), None)
if not command or '-c' not in command:
    raise SystemExit('Cannot recover audited Xbox PPC Clang command.')
clang_flags = command[:command.index('-c')]

# Stage only unmodified, hash-tracked JavaScriptCore headers. On the regular
# WebKit build, CMake exports these under <JavaScriptCore/...>. Avoid placing
# symlinks into the ZIP or mutating the imported upstream source tree.
include_root = OUT / 'include/JavaScriptCore'
shutil.rmtree(include_root, ignore_errors=True)
include_root.mkdir(parents=True, exist_ok=True)
headers = {}
for name in ('EncodedValueDescriptor.h', 'JSExportMacros.h', 'PureNaN.h', 'JSCJSValue.h'):
    source = WPE / 'Source/JavaScriptCore/runtime' / name
    if not source.is_file():
        raise SystemExit('Missing upstream JavaScriptCore header: ' + str(source))
    contents = source.read_bytes()
    (include_root / name).write_bytes(contents)
    headers[name] = hashlib.sha256(contents).hexdigest()
(OUT / 'headers.json').write_text(json.dumps(headers, indent=2) + '\n', encoding='utf-8')

vfs = Path(stage.get('clangVFSOverlay', ''))
if not vfs.is_file():
    raise SystemExit('Missing staged bmalloc VFS header overlay.')
clang_flags += [
    '-ivfsoverlay', str(vfs),
    '-DNDEBUG', '-DSTATICALLY_LINKED_WITH_JavaScriptCore=1',
    '-DSTATICALLY_LINKED_WITH_WTF=1',
    '-DENABLE_C_LOOP=1', '-DENABLE_JIT=0', '-DENABLE_WEBASSEMBLY=0',
    '-DUSE_SYSTEM_MALLOC=1',
    '-fno-function-sections', '-fno-data-sections',
    '-I' + str(OUT / 'include'),
    '-I' + str(ROOT / 'out/webkit-platform/include'),
    '-I' + str(WPE / 'Source/WTF'),
    # JSCJSValue.h -> WTF StringHasher.h includes <unicode/utypes.h>.
    # Match the ICU 74.2 header/configuration profile already device-tested
    # by the ICU ABI and common gates; this gate does not link ICU code.
    '-I' + str(WPE / 'Source/WTF/icu'),
    '-include', str(ROOT / 'platform/xbox360/icu/icu_xbox_config.h'),
    '-I' + str(WPE / 'Source/bmalloc'),
    '-I' + str(ROOT / 'platform/xbox360/webkit'),
]
bridge = ROOT / 'platform/xbox360/webkit/jsc_value_bridge.cpp'
bridge_obj = OUT / 'jsc_value_bridge.obj'
run('jsc_value_bridge', clang_flags + ['-c', bridge, '-o', bridge_obj])

main_src = ROOT / 'tests/jsc_value_main.cpp'
main_obj = OUT / 'jsc_value_main.obj'
run('jsc_value_main', [
    XDK / 'bin/win32/cl.exe', '/nologo', '/c', '/O2', '/MT', '/GS-', '/GR-', '/W4',
    '/D_XBOX', '/DNDEBUG', '/D_CRT_SECURE_NO_WARNINGS',
    '/I' + str(ROOT / 'platform/xbox360/webkit'),
    '/Fo' + str(main_obj), main_src,
])

exe = OUT / 'JscValueTest.exe'
xex = OUT / 'JscValueTest.xex'
link_args = [
    '/NOLOGO', '/XEX:NO', '/SUBSYSTEM:XBOX', '/MACHINE:PPCBE', '/BASE:0x82000000', '/FIXED',
    '/STACK:262144,262144', '/OPT:REF', '/OPT:ICF', '/OUT:' + str(exe),
    '/MAP:' + str(OUT / 'JscValueTest.map'), bridge_obj, main_obj,
    'd3d9.lib', 'xapilib.lib', 'xmcore.lib', 'xboxkrnl.lib',
]
(OUT / 'link.rsp').write_text('\n'.join('"' + str(arg) + '"' for arg in link_args), encoding='utf-8')
run('link', [XDK / 'bin/win32/link.exe', '@' + str(OUT / 'link.rsp')])
run('imagexex', [XDK / 'bin/win32/imagexex.exe', '/config:' + str(ROOT / 'platform/xbox360/shell.xex.xml'), '/out:' + str(xex), exe])
run('imports', [XDK / 'bin/win32/dumpbin.exe', '/imports', exe])
if 'xbdm' in (OUT / 'imports.log').read_text(errors='replace').lower():
    raise SystemExit('Retail gate failed: XBDM import detected.')
pe = exe.read_bytes()
pe_offset = struct.unpack_from('<I', pe, 60)[0]
if pe[pe_offset:pe_offset + 4] != b'PE\0\0' or struct.unpack_from('<H', pe, pe_offset + 4)[0] != 0x1F2:
    raise SystemExit('Unexpected PE machine; expected Xbox 360 PPCBE (0x1F2).')
if xex.read_bytes()[:4] != b'XEX2':
    raise SystemExit('ImageXex output does not have XEX2 magic.')
(OUT / 'result.json').write_text(json.dumps({
    'status': 'built-not-device-tested',
    'checks': CHECKS,
    'upstreamJSCHeadersSHA256': headers,
    'xex': str(xex), 'xexSHA256': hashlib.sha256(xex.read_bytes()).hexdigest(),
    'deviceLog': r'game:\jsc-value.log',
    'scope': ['upstream JSC::JSValue scalar constructors and type accessors',
              'PPC32 big-endian 32_64 tagged value layout', 'encode/decode of 32-bit integers and doubles',
              'null/undefined/boolean tags, negative zero and NaN purification',
              'CLoop-on, JIT-off feature configuration'],
    'limits': 'This is the upstream JSC scalar ABI gate, not a JSC engine link, LLInt execution, or JS evaluator.',
}, indent=2) + '\n', encoding='utf-8')
print('BUILT (not device tested): ' + str(xex))
print(r'DEVICE LOG: game:\jsc-value.log')
