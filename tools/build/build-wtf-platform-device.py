"""Build the isolated WTF/Xbox 360 platform capability XEX; no deployment."""
from pathlib import Path
import hashlib
import json
import os
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'out/wtf-platform-device'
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
        print(result.stdout.decode(errors='replace')[-12000:])
        raise SystemExit(result.returncode)


for required in (
    XDK / 'bin/win32/cl.exe',
    XDK / 'bin/win32/link.exe',
    XDK / 'bin/win32/imagexex.exe',
    XDK / 'bin/win32/dumpbin.exe',
):
    if not required.is_file():
        raise SystemExit(f'Missing XDK tool: {required}')

report_path = ROOT / 'out/webkit-prerequisites-libcxx20/report.json'
if not report_path.is_file():
    raise SystemExit('Missing prerequisite report; run build.py --wtf-platform-device so staging/audits run first.')
report = json.loads(report_path.read_text(encoding='utf-8'))
command = next((c['command'] for c in report['checks'] if c['name'] == 'stdlib-thread-use'), None)
if not command or '-c' not in command:
    raise SystemExit('Could not recover the modern Xbox clang command from prerequisite report.')
clang_flags = command[:command.index('-c')]
clang_flags += ['-I' + str(ROOT / 'platform/xbox360/webkit')]

objects = []
clang_source = ROOT / 'platform/xbox360/webkit/wtf_platform_probe_clang.cpp'
clang_object = OUT / 'wtf_platform_probe_clang.obj'
run('wtf-platform-probe-clang', clang_flags + ['-c', clang_source, '-o', clang_object])
objects.append(clang_object)

xdk_sources = (
    ROOT / 'platform/xbox360/webkit/wtf_platform_probe_xdk.cpp',
    ROOT / 'tests/wtf_platform_device.cpp',
    ROOT / 'tests/wtf_platform_main.cpp',
)
for source in xdk_sources:
    obj = OUT / (source.stem + '.obj')
    run(source.stem, [
        XDK / 'bin/win32/cl.exe', '/nologo', '/c', '/O2', '/MT', '/GS-', '/GR-', '/W4',
        '/D_XBOX', '/DNDEBUG', '/D_CRT_SECURE_NO_WARNINGS',
        '/I' + str(ROOT / 'platform/xbox360/webkit'),
        '/Fo' + str(obj), source,
    ])
    objects.append(obj)

exe = OUT / 'WtfPlatformTest.exe'
xex = OUT / 'WtfPlatformTest.xex'
link_args = [
    '/NOLOGO', '/XEX:NO', '/SUBSYSTEM:XBOX', '/MACHINE:PPCBE', '/BASE:0x82000000', '/FIXED',
    '/STACK:262144,262144', '/OPT:REF', '/OPT:ICF', '/OUT:' + str(exe),
    '/MAP:' + str(OUT / 'WtfPlatformTest.map'), *objects,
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
    'deviceLog': r'game:\wtf-platform.log',
    'scope': [
        'r1/r13 PCR stack-base and stack-limit capability probe',
        '256 KiB Xbox thread stack sanity',
        'VirtualAlloc reserve/commit zero-fill',
        'VirtualProtect read-only/read-write transition',
        'VirtualFree decommit and release',
        'recommit zero-fill',
        'small-allocation reservation alignment observation',
    ],
    'limits': 'No WebKit/JSC is linked. This gate validates primitives needed before the WTF/bmalloc port.',
}
(OUT / 'result.json').write_text(json.dumps(result, indent=2) + '\n', encoding='utf-8')
print('BUILT (not device tested): ' + str(xex))
print('DEVICE LOG: game:\\wtf-platform.log')
