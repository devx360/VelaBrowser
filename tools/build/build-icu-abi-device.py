"""Build the Xbox 360 XEX gate for ICU 74.2 target ABI/header semantics."""
from pathlib import Path
import hashlib
import json
import os
import struct
import subprocess

ROOT = Path(__file__).resolve().parents[2]
WPE = ROOT / 'third_party/wpewebkit'
OUT = ROOT / 'out/icu-abi-device'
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
    print(f'{name}: {result.returncode}', flush=True)
    if result.returncode:
        print(result.stdout.decode(errors='replace')[-16000:])
        raise SystemExit(result.returncode)


for required in (XDK / 'bin/win32/cl.exe', XDK / 'bin/win32/link.exe', XDK / 'bin/win32/imagexex.exe', XDK / 'bin/win32/dumpbin.exe'):
    if not required.is_file():
        raise SystemExit(f'Missing XDK tool: {required}')

icu_headers = WPE / 'Source/WTF/icu'
version_header = icu_headers / 'unicode/uvernum.h'
if not version_header.is_file():
    raise SystemExit('Missing WebKit ICU header snapshot: ' + str(version_header))
version_text = version_header.read_text(encoding='utf-8', errors='replace')
if '#define U_ICU_VERSION_MAJOR_NUM 74' not in version_text or '#define U_ICU_VERSION_MINOR_NUM 2' not in version_text:
    raise SystemExit('This gate is pinned to the WebKit ICU 74.2 header snapshot.')

report_path = ROOT / 'out/webkit-prerequisites-libcxx20/report.json'
report = json.loads(report_path.read_text(encoding='utf-8'))
if any(check['exit'] for check in report['checks']):
    raise SystemExit('Modern runtime prerequisite audit has blockers; do not build ICU ABI gate yet.')
command = next((c['command'] for c in report['checks'] if c['name'] == 'stdlib-thread-use'), None)
if not command or '-c' not in command:
    raise SystemExit('Could not recover Xbox clang command from prerequisite report.')
clang_flags = command[:command.index('-c')]
clang_flags += [
    '-DNDEBUG', '-fno-function-sections', '-fno-data-sections',
    '-include', str(ROOT / 'platform/xbox360/icu/icu_xbox_config.h'),
    '-I' + str(icu_headers),
    '-I' + str(ROOT / 'platform/xbox360/webkit'),
]

bridge = ROOT / 'platform/xbox360/webkit/icu_abi_bridge.cpp'
bridge_obj = OUT / 'icu_abi_bridge.obj'
run('icu_abi_bridge', clang_flags + ['-c', bridge, '-o', bridge_obj])

main_source = ROOT / 'tests/icu_abi_main.cpp'
main_obj = OUT / 'icu_abi_main.obj'
run('icu_abi_main', [
    XDK / 'bin/win32/cl.exe', '/nologo', '/c', '/O2', '/MT', '/GS-', '/GR-', '/W4',
    '/D_XBOX', '/DNDEBUG', '/D_CRT_SECURE_NO_WARNINGS',
    '/I' + str(ROOT / 'platform/xbox360/webkit'),
    '/Fo' + str(main_obj), main_source,
])

exe = OUT / 'IcuAbiTest.exe'
xex = OUT / 'IcuAbiTest.xex'
link_args = [
    '/NOLOGO', '/XEX:NO', '/SUBSYSTEM:XBOX', '/MACHINE:PPCBE', '/BASE:0x82000000', '/FIXED',
    '/STACK:262144,262144', '/OPT:REF', '/OPT:ICF', '/OUT:' + str(exe),
    '/MAP:' + str(OUT / 'IcuAbiTest.map'), bridge_obj, main_obj,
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
    'xex': str(xex),
    'xexSHA256': hashlib.sha256(xex.read_bytes()).hexdigest(),
    'deviceLog': r'game:\icu-abi.log',
    'scope': [
        'WebKit bundled ICU 74.2 header snapshot',
        'PPC32/wchar/UChar ABI',
        'compile-time and runtime big-endian agreement',
        'UTF-8 and UTF-16 header macro behavior',
        'Xbox ICU target configuration contract',
    ],
    'limits': 'Header/ABI gate only. It does not yet link ICU common/i18n libraries or ICU data.',
}, indent=2) + '\n', encoding='utf-8')
print('BUILT (not device tested): ' + str(xex))
print(r'DEVICE LOG: game:\icu-abi.log')
