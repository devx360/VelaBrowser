"""Build retail Xbox XEX gate for upstream WTF PageReservation / JSC CLoop VM.

CLoopStack depends on WTF::PageReservation. This gate verifies its genuine
upstream lifecycle, not the full CLoop interpreter or JavaScript evaluation.
"""
from pathlib import Path
import hashlib
import json
import os
import struct
import subprocess

ROOT = Path(__file__).resolve().parents[2]
WPE = ROOT / 'third_party/wpewebkit'
OUT = ROOT / 'out/wtf-page-reservation-device'
OUT.mkdir(parents=True, exist_ok=True)
XDK = Path(os.environ.get('XEDK', r'C:\Program Files (x86)\Microsoft Xbox 360 SDK'))
ENV = os.environ.copy()
ENV['INCLUDE'] = str(XDK / 'include/xbox')
ENV['LIB'] = str(XDK / 'lib/xbox')
CHECKS = []


def run(name, args):
    args = [str(arg) for arg in args]
    result = subprocess.run(args, cwd=OUT, env=ENV,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    (OUT / (name + '.log')).write_bytes(result.stdout)
    CHECKS.append({'name': name, 'exit': result.returncode, 'command': args})
    (OUT / 'result.json').write_text(json.dumps(
        {'status': 'building-not-device-tested', 'checks': CHECKS}, indent=2) + '\n',
        encoding='utf-8')
    print(f'{name}: {result.returncode}', flush=True)
    if result.returncode:
        print(result.stdout.decode(errors='replace')[-25000:], flush=True)
        raise SystemExit(result.returncode)


for binary in ('cl.exe', 'link.exe', 'imagexex.exe', 'dumpbin.exe'):
    path = XDK / 'bin/win32' / binary
    if not path.is_file():
        raise SystemExit(f'Missing XDK tool: {path}')

stage_file = ROOT / 'out/webkit-platform/stage.json'
if not stage_file.is_file():
    raise SystemExit('Missing platform staging; use build.py --wtf-page-reservation-device.')
stage = json.loads(stage_file.read_text(encoding='utf-8'))
if not {'PageBlock.cpp', 'PlatformOS.h', 'PlatformCPU.h', 'BPlatform.h'}.issubset(
        {Path(rec['overlay']).name for rec in stage['records']}):
    raise SystemExit('WTF page block Xbox overlay is missing/stale.')

report_file = ROOT / 'out/webkit-prerequisites-libcxx20/report.json'
if not report_file.is_file():
    raise SystemExit('Missing prerequisite audit.')
report = json.loads(report_file.read_text(encoding='utf-8'))
if any(check['exit'] for check in report['checks']):
    raise SystemExit('Prerequisite audit has blockers; refusing to build device gate.')
cmd = next((c['command'] for c in report['checks'] if c['name'] == 'stdlib-thread-use'), None)
if not cmd or '-c' not in cmd:
    raise SystemExit('Cannot extract audited Xbox clang flags.')
flags = cmd[:cmd.index('-c')]
flags += [
    '-ivfsoverlay', str(stage['clangVFSOverlay']),
    '-DNDEBUG', '-DBUILDING_WTF=1', '-DSTATICALLY_LINKED_WITH_WTF=1',
    '-DUSE_SYSTEM_MALLOC=1', '-DENABLE_C_LOOP=1', '-DENABLE_JIT=0',
    '-DENABLE_WEBASSEMBLY=0',
    # Old XDK linker cannot consume Clang per-function/data COFF COMDAT sections.
    '-fno-function-sections', '-fno-data-sections',
    '-I' + str(ROOT / 'out/webkit-platform/include'),
    '-I' + str(WPE / 'Source/WTF'),
    '-I' + str(WPE / 'Source/bmalloc'),
    '-I' + str(ROOT / 'platform/xbox360/webkit'),
    '-I' + str(ROOT / 'platform/xbox360/runtime'),
]

objects = []
for name, source in (
    ('PageBlock', ROOT / 'out/webkit-platform/source/wtf/PageBlock.cpp'),
    ('os_allocator_xbox360', ROOT / 'platform/xbox360/webkit/os_allocator_xbox360.cpp'),
    ('wtf_page_reservation_bridge', ROOT / 'platform/xbox360/webkit/wtf_page_reservation_bridge.cpp'),
):
    obj = OUT / (name + '.obj')
    run(name, flags + ['-c', source, '-o', obj])
    objects.append(obj)

for source in (
    ROOT / 'platform/xbox360/runtime/vm_api.cpp',
    ROOT / 'tests/wtf_page_reservation_main.cpp',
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

exe = OUT / 'WtfPageReservationTest.exe'
xex = OUT / 'WtfPageReservationTest.xex'
link_args = [
    '/NOLOGO', '/XEX:NO', '/SUBSYSTEM:XBOX', '/MACHINE:PPCBE', '/BASE:0x82000000', '/FIXED',
    '/STACK:262144,262144', '/OPT:REF', '/OPT:ICF', '/OUT:' + str(exe),
    '/MAP:' + str(OUT / 'WtfPageReservationTest.map'), *objects,
    'd3d9.lib', 'xapilib.lib', 'xmcore.lib', 'xboxkrnl.lib',
]
(OUT / 'link.rsp').write_text('\n'.join('"' + str(a) + '"' for a in link_args), encoding='utf-8')
run('link', [XDK / 'bin/win32/link.exe', '@' + str(OUT / 'link.rsp')])
run('imagexex', [XDK / 'bin/win32/imagexex.exe', '/config:' + str(ROOT / 'platform/xbox360/shell.xex.xml'), '/out:' + str(xex), exe])
run('imports', [XDK / 'bin/win32/dumpbin.exe', '/imports', exe])
if 'xbdm' in (OUT / 'imports.log').read_text(errors='replace').lower():
    raise SystemExit('Retail gate failed: XBDM import detected.')
pe = exe.read_bytes()
pe_offset = struct.unpack_from('<I', pe, 60)[0]
if pe[pe_offset:pe_offset + 4] != b'PE\0\0' or struct.unpack_from('<H', pe, pe_offset + 4)[0] != 0x1F2:
    raise SystemExit('Expected PPCBE Xbox 360 PE machine 0x1F2.')
if xex.read_bytes()[:4] != b'XEX2':
    raise SystemExit('ImageXex did not produce an XEX2 image.')
(OUT / 'result.json').write_text(json.dumps({
    'status': 'built-not-device-tested',
    'checks': CHECKS,
    'xex': str(xex),
    'xexSHA256': hashlib.sha256(xex.read_bytes()).hexdigest(),
    'deviceLog': r'game:\wtf-page-reservation.log',
    'scope': [
        'upstream WTF::PageReservation linked against Xbox OSAllocator',
        'upstream WTF::pageSize() uses verified Xbox 4KiB contract',
        'reserve, partial page commit/decommit, recommit and zero-fill',
        'VirtualProtect read-only/read-write transition',
        'guard-page reservation and original-base MEM_RELEASE',
        '64KiB aligned reservation',
    ],
    'limits': 'Not a JavaScript evaluator. CLoopStack/LLInt have not yet been linked.',
}, indent=2) + '\n', encoding='utf-8')
print('BUILT (not device tested): ' + str(xex))
print(r'DEVICE LOG: game:\wtf-page-reservation.log')
