"""Build retail Xbox XEX for upstream JSC::Register slots on WTF::PageReservation.

This is a native JSC register-stack substrate gate, NOT a CLoopStack/LLInt
interpreter execution gate. It intentionally preserves the upstream sources.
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
OUT = ROOT / 'out/jsc-register-stack-device'
OUT.mkdir(parents=True, exist_ok=True)
XDK = Path(os.environ.get('XEDK', r'C:\Program Files (x86)\Microsoft Xbox 360 SDK'))
ENV = os.environ.copy()
ENV['INCLUDE'] = str(XDK / 'include/xbox')
ENV['LIB'] = str(XDK / 'lib/xbox')
CHECKS = []


def run(name, args):
    args = [str(x) for x in args]
    result = subprocess.run(args, cwd=OUT, env=ENV, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    (OUT / (name + '.log')).write_bytes(result.stdout)
    CHECKS.append({'name': name, 'exit': result.returncode, 'command': args})
    (OUT / 'result.json').write_text(json.dumps({'status': 'building-not-device-tested', 'checks': CHECKS}, indent=2) + '\n', encoding='utf-8')
    print(f'{name}: {result.returncode}', flush=True)
    if result.returncode:
        print(result.stdout.decode(errors='replace')[-30000:], flush=True)
        raise SystemExit(result.returncode)


for name in ('cl.exe', 'link.exe', 'imagexex.exe', 'dumpbin.exe'):
    tool = XDK / 'bin/win32' / name
    if not tool.is_file():
        raise SystemExit('Missing XDK tool: ' + str(tool))

stage = json.loads((ROOT / 'out/webkit-platform/stage.json').read_text(encoding='utf-8'))
source_names = {Path(row['overlay']).name for row in stage['records']}
if not {'PageBlock.cpp', 'PlatformOS.h', 'PlatformCPU.h', 'BPlatform.h'}.issubset(source_names):
    raise SystemExit('Xbox WTF staging missing PageBlock and platform overlay.')
report = json.loads((ROOT / 'out/webkit-prerequisites-libcxx20/report.json').read_text(encoding='utf-8'))
if any(check['exit'] for check in report['checks']):
    raise SystemExit('WebKit prerequisite audit reported a compiler failure.')
command = next((x['command'] for x in report['checks'] if x['name'] == 'stdlib-thread-use'), None)
if not command or '-c' not in command:
    raise SystemExit('Cannot recover audited Xbox PPC Clang flags.')
clang_flags = command[:command.index('-c')]

# Reproduce the stock WebKit CMake <JavaScriptCore/...> export layout for only
# these five upstream headers; do not mutate the WPE source archive.
include_dir = OUT / 'include/JavaScriptCore'
shutil.rmtree(include_dir, ignore_errors=True)
include_dir.mkdir(parents=True, exist_ok=True)
headers = {}
for name, subdir in (
    ('EncodedValueDescriptor.h', 'runtime'),
    ('JSExportMacros.h', 'runtime'),
    ('PureNaN.h', 'runtime'),
    ('JSCJSValue.h', 'runtime'),
    ('Register.h', 'interpreter'),
):
    source = WPE / 'Source/JavaScriptCore' / subdir / name
    contents = source.read_bytes()
    (include_dir / name).write_bytes(contents)
    headers[name] = hashlib.sha256(contents).hexdigest()
(OUT / 'headers.json').write_text(json.dumps(headers, indent=2) + '\n', encoding='utf-8')

vfs = Path(stage.get('clangVFSOverlay', ''))
if not vfs.is_file():
    raise SystemExit('Missing WebKit VFS overlay.')
clang_flags += [
    '-ivfsoverlay', str(vfs), '-DNDEBUG',
    '-DBUILDING_WTF=1', '-DSTATICALLY_LINKED_WITH_WTF=1',
    '-DSTATICALLY_LINKED_WITH_JavaScriptCore=1',
    '-DUSE_SYSTEM_MALLOC=1', '-DENABLE_C_LOOP=1', '-DENABLE_JIT=0',
    '-DENABLE_WEBASSEMBLY=0',
    '-fno-function-sections', '-fno-data-sections',
    '-I' + str(OUT / 'include'),
    '-I' + str(ROOT / 'out/webkit-platform/include'),
    '-I' + str(WPE / 'Source/WTF'),
    '-I' + str(WPE / 'Source/WTF/icu'),
    '-I' + str(WPE / 'Source/bmalloc'),
    '-I' + str(ROOT / 'platform/xbox360/webkit'),
    '-I' + str(ROOT / 'platform/xbox360/runtime'),
    '-include', str(ROOT / 'platform/xbox360/icu/icu_xbox_config.h'),
]

objects = []
for name, source in (
    ('PageBlock', ROOT / 'out/webkit-platform/source/wtf/PageBlock.cpp'),
    ('os_allocator_xbox360', ROOT / 'platform/xbox360/webkit/os_allocator_xbox360.cpp'),
    ('jsc_register_stack_bridge', ROOT / 'platform/xbox360/webkit/jsc_register_stack_bridge.cpp'),
):
    obj = OUT / (name + '.obj')
    run(name, clang_flags + ['-c', source, '-o', obj])
    objects.append(obj)

for source in (
    ROOT / 'platform/xbox360/runtime/vm_api.cpp',
    ROOT / 'tests/jsc_register_stack_main.cpp',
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

exe = OUT / 'JscRegisterStackTest.exe'
xex = OUT / 'JscRegisterStackTest.xex'
link_args = [
    '/NOLOGO', '/XEX:NO', '/SUBSYSTEM:XBOX', '/MACHINE:PPCBE', '/BASE:0x82000000', '/FIXED',
    '/STACK:262144,262144', '/OPT:REF', '/OPT:ICF', '/OUT:' + str(exe),
    '/MAP:' + str(OUT / 'JscRegisterStackTest.map'), *objects,
    'd3d9.lib', 'xapilib.lib', 'xmcore.lib', 'xboxkrnl.lib',
]
(OUT / 'link.rsp').write_text('\n'.join('"' + str(a) + '"' for a in link_args), encoding='utf-8')
run('link', [XDK / 'bin/win32/link.exe', '@' + str(OUT / 'link.rsp')])
run('imagexex', [XDK / 'bin/win32/imagexex.exe', '/config:' + str(ROOT / 'platform/xbox360/shell.xex.xml'), '/out:' + str(xex), exe])
run('imports', [XDK / 'bin/win32/dumpbin.exe', '/imports', exe])
if 'xbdm' in (OUT / 'imports.log').read_text(errors='replace').lower():
    raise SystemExit('Retail XEX gate failed: unexpected XBDM dependency.')
pe = exe.read_bytes()
pe_offset = struct.unpack_from('<I', pe, 60)[0]
if pe[pe_offset:pe_offset + 4] != b'PE\0\0' or struct.unpack_from('<H', pe, pe_offset + 4)[0] != 0x1F2:
    raise SystemExit('Expected Xbox PPCBE PE machine 0x1F2.')
if xex.read_bytes()[:4] != b'XEX2':
    raise SystemExit('ImageXex did not produce XEX2 magic.')

(OUT / 'result.json').write_text(json.dumps({
    'status': 'built-not-device-tested',
    'checks': CHECKS, 'upstreamJSCHeadersSHA256': headers,
    'xex': str(xex), 'xexSHA256': hashlib.sha256(xex.read_bytes()).hexdigest(),
    'deviceLog': r'game:\jsc-register-stack.log',
    'scope': [
        'unmodified JSC Register and JSValue compiled for PPC32 32_64 layout',
        '1024 JSC Register slot objects on upstream WTF PageReservation',
        'downward stack growth, chunk commit/decommit and recommit zero fill',
        'scalar JSValue encodings through real Register storage',
    ],
    'limits': 'This is not CLoopStack, VM, LLInt or JavaScript execution.',
}, indent=2) + '\n', encoding='utf-8')
print('BUILT (not device tested): ' + str(xex))
print(r'DEVICE LOG: game:\jsc-register-stack.log')
