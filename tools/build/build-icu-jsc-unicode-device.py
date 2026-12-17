"""Build an Xbox 360 XEX exercising the ICU Unicode core that JSC actually needs."""
from pathlib import Path
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess

ROOT = Path(__file__).resolve().parents[2]
WPE = ROOT / 'third_party/wpewebkit'
OUT = ROOT / 'out/icu-jsc-unicode-device'
OUT.mkdir(parents=True, exist_ok=True)
XDK = Path(os.environ.get('XEDK', r'C:\Program Files (x86)\Microsoft Xbox 360 SDK'))
ENV = os.environ.copy()
ENV['INCLUDE'] = str(XDK / 'include/xbox')
ENV['LIB'] = str(XDK / 'lib/xbox')
CHECKS = []

# Dependency closure for the ICU 74.2 objects reached by:
#   Unicode properties + simple/full case fold + NFC/NFD normalizer2.
# This deliberately excludes putil.cpp; UnicodeString's one required checked-add
# primitive is supplied by icu_xbox_port_shims.cpp so Unix dlopen/fs/timezone
# surfaces are not pulled into the Xbox build.
ICU_SOURCES = [
    'appendable.cpp',
    'bmpset.cpp',
    'bytesinkutil.cpp',
    'bytestream.cpp',
    'charstr.cpp',
    'cmemory.cpp',
    'cstring.cpp',
    'edits.cpp',
    'normalizer2.cpp',
    'normalizer2impl.cpp',
    'patternprops.cpp',
    'stringpiece.cpp',
    'uarrsort.cpp',
    'ucase.cpp',
    'uchar.cpp',
    'ucln_cmn.cpp',
    'ucptrie.cpp',
    'udataswp.cpp',
    'uinvchar.cpp',
    'umutablecptrie.cpp',
    'umutex.cpp',
    'unifilt.cpp',
    'unifunct.cpp',
    'uniset.cpp',
    'unisetspan.cpp',
    'unistr.cpp',
    'uobject.cpp',
    'ustrcase.cpp',
    'ustring.cpp',
    'ustrtrns.cpp',
    'utf_impl.cpp',
    'util.cpp',
    'utrace.cpp',
    'utrie2.cpp',
    'utrie_swap.cpp',
    'uvector.cpp',
]

GENERATED_DATA_HEADERS = [
    'uchar_props_data.h',
    'ucase_props_data.h',
    'norm2_nfc_data.h',
]

LIBCXX_RUNTIME_SOURCES = [
    'mutex.cpp', 'mutex_destructor.cpp',
    'condition_variable.cpp', 'condition_variable_destructor.cpp',
    'thread.cpp', 'call_once.cpp', 'future.cpp', 'memory.cpp',
    'system_error.cpp', 'stdexcept.cpp', 'error_category.cpp',
]


def run(name, args):
    args = list(map(str, args))
    result = subprocess.run(args, cwd=OUT, env=ENV, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    (OUT / (name + '.log')).write_bytes(result.stdout)
    CHECKS.append({'name': name, 'exit': result.returncode, 'command': args})
    print(f'{name}: {result.returncode}', flush=True)
    if result.returncode:
        print(result.stdout.decode(errors='replace')[-30000:])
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
for name in GENERATED_DATA_HEADERS:
    if not (common / name).is_file():
        raise SystemExit('ICU generated Unicode data header is missing: ' + str(common / name))

wpe_version = (WPE / 'Source/WTF/icu/unicode/uvernum.h').read_text(encoding='utf-8', errors='replace')
if '#define U_ICU_VERSION_MAJOR_NUM 74' not in wpe_version or '#define U_ICU_VERSION_MINOR_NUM 2' not in wpe_version:
    raise SystemExit('WebKit ICU header snapshot is no longer the expected 74.2 version.')

report_path = ROOT / 'out/webkit-prerequisites-libcxx20/report.json'
report = json.loads(report_path.read_text(encoding='utf-8'))
if any(check['exit'] for check in report['checks']):
    raise SystemExit('Modern runtime prerequisite audit has blockers; do not build ICU/JSC Unicode gate yet.')
command = next((c['command'] for c in report['checks'] if c['name'] == 'stdlib-thread-use'), None)
if not command or '-c' not in command:
    raise SystemExit('Could not recover Xbox clang command from prerequisite report.')
clang_base = command[:command.index('-c')]

# ICU 74 is C++11+ code. Keep the target's no-EH/no-RTTI profile and hard-code
# only the NFC/NFD normalization table. NFKC/NFKD still require the later ICU
# data-package gate.
icu_flags = clang_base + [
    '-std=c++17',
    '-DNDEBUG',
    '-DU_STATIC_IMPLEMENTATION=1',
    '-DU_COMMON_IMPLEMENTATION=1',
    '-DNORM2_HARDCODE_NFC_DATA=1',
    '-fno-function-sections', '-fno-data-sections',
    '-include', str(ROOT / 'platform/xbox360/icu/icu_xbox_config.h'),
    '-I' + str(common),
]

# normalizer2.cpp contains two RTTI dynamic_casts in generic C wrappers. The
# Xbox runtime profile intentionally has -fno-rtti. JSC only obtains built-in
# NFC/NFD Normalizer2WithImpl singletons here, so stage a narrow source overlay
# where that checked cast is a static_cast. Upstream source remains untouched.
staged = OUT / 'staged-icu'
shutil.rmtree(staged, ignore_errors=True)
staged.mkdir(parents=True, exist_ok=True)
normalizer_source = (common / 'normalizer2.cpp').read_text(encoding='utf-8')
cast_pattern = re.compile(r'dynamic_cast\s*<\s*const\s+Normalizer2WithImpl\s*\*\s*>\s*\(\s*n2\s*\)')
normalizer_source, cast_count = cast_pattern.subn('static_cast<const Normalizer2WithImpl*>(n2)', normalizer_source)
if cast_count != 2:
    raise SystemExit(f'Unexpected ICU normalizer2.cpp RTTI shape ({cast_count} casts); refusing to apply Xbox bootstrap overlay.')
(staged / 'normalizer2.cpp').write_text(normalizer_source, encoding='utf-8')

objects = []
for source_name in ICU_SOURCES:
    source = staged / source_name if source_name == 'normalizer2.cpp' else common / source_name
    obj = OUT / ('icu_' + source.stem + '.obj')
    run('icu-' + source.stem, icu_flags + ['-c', source, '-o', obj])
    objects.append(obj)

for source in [
    ROOT / 'platform/xbox360/icu/icu_xbox_port_shims.cpp',
    ROOT / 'platform/xbox360/icu/icu_jsc_property_shim.cpp',
    ROOT / 'platform/xbox360/webkit/icu_jsc_unicode_bridge.cpp',
]:
    obj = OUT / (source.stem + '.obj')
    run(source.stem, icu_flags + ['-I' + str(ROOT / 'platform/xbox360/webkit'), '-c', source, '-o', obj])
    objects.append(obj)

# ICU's UInitOnce/umutex implementation uses libc++ mutex/condition_variable.
# Link the same device-proven libc++ runtime slice used by WpeRuntimeTest.xex.
libcxx_flags = clang_base + [
    '-DNDEBUG', '-fno-function-sections', '-fno-data-sections',
    '-include', str(ROOT / 'platform/xbox360/runtime/c99_api.h'),
]
for filename in LIBCXX_RUNTIME_SOURCES:
    source = ROOT / 'third_party/libcxx20-upstream/src' / filename
    if not source.is_file():
        raise SystemExit('Missing staged libc++20 runtime source: ' + str(source))
    obj = OUT / ('libcxx_' + source.stem + '.obj')
    run('libcxx-' + source.stem, libcxx_flags + ['-D_LIBCPP_BUILDING_LIBRARY', '-c', source, '-o', obj])
    objects.append(obj)

runtime_support = ROOT / 'platform/xbox360/runtime/runtime_support.cpp'
runtime_support_obj = OUT / 'runtime_support.obj'
run('runtime_support', libcxx_flags + ['-c', runtime_support, '-o', runtime_support_obj])
objects.append(runtime_support_obj)

# XDK-compiled bridge for the low-level runtime ABI.
thread_api = ROOT / 'platform/xbox360/runtime/thread_api.cpp'
thread_obj = OUT / 'thread_api.obj'
run('thread_api', [
    XDK / 'bin/win32/cl.exe', '/nologo', '/c', '/O2', '/MT', '/GS-', '/GR-', '/W4',
    '/D_XBOX', '/DNDEBUG', '/D_CRT_SECURE_NO_WARNINGS',
    '/I' + str(ROOT / 'platform/xbox360/runtime'),
    '/Fo' + str(thread_obj), thread_api,
])
objects.append(thread_obj)

c99_api = ROOT / 'platform/xbox360/runtime/c99_api.cpp'
c99_obj = OUT / 'c99_api.obj'
run('c99_api', [
    XDK / 'bin/win32/cl.exe', '/nologo', '/c', '/O2', '/MT', '/GS-', '/GR-', '/W4',
    '/D_XBOX', '/DNDEBUG', '/D_CRT_SECURE_NO_WARNINGS',
    '/I' + str(ROOT / 'platform/xbox360/runtime'),
    '/Fo' + str(c99_obj), c99_api,
])
objects.append(c99_obj)

main_source = ROOT / 'tests/icu_jsc_unicode_main.cpp'
main_obj = OUT / 'icu_jsc_unicode_main.obj'
run('icu_jsc_unicode_main', [
    XDK / 'bin/win32/cl.exe', '/nologo', '/c', '/O2', '/MT', '/GS-', '/GR-', '/W4',
    '/D_XBOX', '/DNDEBUG', '/D_CRT_SECURE_NO_WARNINGS',
    '/I' + str(ROOT / 'platform/xbox360/webkit'),
    '/Fo' + str(main_obj), main_source,
])
objects.append(main_obj)

exe = OUT / 'IcuJSCUnicodeTest.exe'
xex = OUT / 'IcuJSCUnicodeTest.xex'
link_args = [
    '/NOLOGO', '/XEX:NO', '/SUBSYSTEM:XBOX', '/MACHINE:PPCBE', '/BASE:0x82000000', '/FIXED',
    '/STACK:524288,524288', '/OPT:REF', '/OPT:ICF', '/OUT:' + str(exe),
    '/MAP:' + str(OUT / 'IcuJSCUnicodeTest.map'),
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
    'embeddedDataHeaders': GENERATED_DATA_HEADERS,
    'xex': str(xex),
    'xexSHA256': hashlib.sha256(xex.read_bytes()).hexdigest(),
    'deviceLog': r'game:\icu-jsc-unicode.log',
    'scope': [
        'Unicode 15.1 property/category tables',
        'JSC lexer ID_Start/ID_Continue bootstrap backed by ICU uchar property vector column 1',
        'simple case mapping and full case folding (U+00DF -> ss)',
        'hard-coded ICU NFC/NFD Normalizer2 data and normalization',
    ],
    'limits': [
        'u_hasBinaryProperty bootstrap intentionally supports only UCHAR_ID_START and UCHAR_ID_CONTINUE; full ICU uprops remains later work.',
        'NFKC/NFKD are not in the hard-coded NFC table and remain for the ICU data-package step.',
        'ICU i18n (collation/break/date/number) is not part of this gate.',
        'normalizer2.cpp source overlay replaces two dynamic_casts with static_casts only for built-in NFC/NFD singletons because Xbox runtime profile has RTTI disabled.',
    ],
}, indent=2) + '\n', encoding='utf-8')
print('BUILT (not device tested): ' + str(xex))
print(r'DEVICE LOG: game:\icu-jsc-unicode.log')
