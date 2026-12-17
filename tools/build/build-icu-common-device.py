"""Build an Xbox 360 XEX that executes a minimal real ICU 74.2 common-core slice."""
from pathlib import Path
import hashlib
import json
import os
import struct
import subprocess

ROOT = Path(__file__).resolve().parents[2]
WPE = ROOT / 'third_party/wpewebkit'
OUT = ROOT / 'out/icu-common-device'
OUT.mkdir(parents=True, exist_ok=True)
XDK = Path(os.environ.get('XEDK', r'C:\Program Files (x86)\Microsoft Xbox 360 SDK'))
ENV = os.environ.copy()
ENV['INCLUDE'] = str(XDK / 'include/xbox')
ENV['LIB'] = str(XDK / 'lib/xbox')
CHECKS = []

ICU_SOURCES = [
    'cmemory.cpp',
    'cstring.cpp',
    'udataswp.cpp',
    'uinvchar.cpp',
    'ustring.cpp',
    'ustrtrns.cpp',
    'utf_impl.cpp',
    'utypes.cpp',
]


def run(name, args):
    args = list(map(str, args))
    result = subprocess.run(args, cwd=OUT, env=ENV, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    (OUT / (name + '.log')).write_bytes(result.stdout)
    CHECKS.append({'name': name, 'exit': result.returncode, 'command': args})
    print(f'{name}: {result.returncode}', flush=True)
    if result.returncode:
        print(result.stdout.decode(errors='replace')[-20000:])
        raise SystemExit(result.returncode)


def find_icu_source_root():
    base = ROOT / 'out/icu74-source'
    candidates = list(base.glob('*/source/common/unicode/uvernum.h'))
    if len(candidates) != 1:
        raise SystemExit('Pinned ICU 74.2 source is missing. Run tools/build/fetch-icu74.py first.')
    version = candidates[0].read_text(encoding='utf-8', errors='replace')
    if '#define U_ICU_VERSION_MAJOR_NUM 74' not in version or '#define U_ICU_VERSION_MINOR_NUM 2' not in version:
        raise SystemExit('ICU source tree is not version 74.2.')
    return candidates[0].parents[3]


for required in (XDK / 'bin/win32/cl.exe', XDK / 'bin/win32/link.exe', XDK / 'bin/win32/imagexex.exe', XDK / 'bin/win32/dumpbin.exe'):
    if not required.is_file():
        raise SystemExit(f'Missing XDK tool: {required}')

icu_root = find_icu_source_root()
common = icu_root / 'source/common'
for name in ICU_SOURCES:
    if not (common / name).is_file():
        raise SystemExit('Missing ICU common source: ' + str(common / name))

# Guard against accidentally mixing a different implementation with WebKit's bundled 74.2 headers.
wpe_version = (WPE / 'Source/WTF/icu/unicode/uvernum.h').read_text(encoding='utf-8', errors='replace')
if '#define U_ICU_VERSION_MAJOR_NUM 74' not in wpe_version or '#define U_ICU_VERSION_MINOR_NUM 2' not in wpe_version:
    raise SystemExit('WebKit ICU header snapshot is no longer the expected 74.2 version.')

report_path = ROOT / 'out/webkit-prerequisites-libcxx20/report.json'
report = json.loads(report_path.read_text(encoding='utf-8'))
if any(check['exit'] for check in report['checks']):
    raise SystemExit('Modern runtime prerequisite audit has blockers; do not build ICU common gate yet.')
command = next((c['command'] for c in report['checks'] if c['name'] == 'stdlib-thread-use'), None)
if not command or '-c' not in command:
    raise SystemExit('Could not recover Xbox clang command from prerequisite report.')
clang_base = command[:command.index('-c')]

# ICU 74 requires C++11 and was tested through C++20. Compile ICU itself as C++17 while
# the WebKit/JSC code remains C++23; the last -std flag wins.
icu_flags = clang_base + [
    '-std=c++17',
    '-DNDEBUG',
    '-DU_STATIC_IMPLEMENTATION=1',
    '-DU_COMMON_IMPLEMENTATION=1',
    '-fno-function-sections', '-fno-data-sections',
    '-include', str(ROOT / 'platform/xbox360/icu/icu_xbox_config.h'),
    '-I' + str(common),
]

objects = []
for source_name in ICU_SOURCES:
    source = common / source_name
    obj = OUT / ('icu_' + source.stem + '.obj')
    run('icu-' + source.stem, icu_flags + ['-c', source, '-o', obj])
    objects.append(obj)

bridge = ROOT / 'platform/xbox360/webkit/icu_common_bridge.cpp'
bridge_obj = OUT / 'icu_common_bridge.obj'
run('icu_common_bridge', icu_flags + ['-I' + str(ROOT / 'platform/xbox360/webkit'), '-c', bridge, '-o', bridge_obj])
objects.append(bridge_obj)

main_source = ROOT / 'tests/icu_common_main.cpp'
main_obj = OUT / 'icu_common_main.obj'
run('icu_common_main', [
    XDK / 'bin/win32/cl.exe', '/nologo', '/c', '/O2', '/MT', '/GS-', '/GR-', '/W4',
    '/D_XBOX', '/DNDEBUG', '/D_CRT_SECURE_NO_WARNINGS',
    '/I' + str(ROOT / 'platform/xbox360/webkit'),
    '/Fo' + str(main_obj), main_source,
])
objects.append(main_obj)

exe = OUT / 'IcuCommonTest.exe'
xex = OUT / 'IcuCommonTest.xex'
link_args = [
    '/NOLOGO', '/XEX:NO', '/SUBSYSTEM:XBOX', '/MACHINE:PPCBE', '/BASE:0x82000000', '/FIXED',
    '/STACK:524288,524288', '/OPT:REF', '/OPT:ICF', '/OUT:' + str(exe),
    '/MAP:' + str(OUT / 'IcuCommonTest.map'),
    *objects,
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
    'icuSource': str(icu_root),
    'icuSources': ICU_SOURCES,
    'xex': str(xex),
    'xexSHA256': hashlib.sha256(xex.read_bytes()).hexdigest(),
    'deviceLog': r'game:\icu-common.log',
    'scope': [
        'real ICU 74.2 common implementation objects, not header-only macros',
        'u_errorName', 'u_strlen', 'u_strcmp', 'u_strToUTF8', 'u_strFromUTF8',
        'PPC32 big-endian UTF-16/UTF-8 round trip',
    ],
    'limits': 'No ICU data package, normalization, Unicode properties, collation or i18n yet.',
}, indent=2) + '\n', encoding='utf-8')
print('BUILT (not device tested): ' + str(xex))
print(r'DEVICE LOG: game:\icu-common.log')
