"""Build a retail XEX gated on actual PPCBE LLInt/CLoop target compilation.

This gate ensures upstream CLoop was generated and compiled for Xbox PPCBE.
The interpreter object is NOT linked; full JSC VM/GC slow paths remain work.
The XEX executes real JSC opcode decoding + records compiled-target evidence,
not arbitrary JavaScript.
"""
from pathlib import Path
import hashlib
import json
import os
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
WPE = ROOT / 'third_party/wpewebkit'
OUT = ROOT / 'out/jsc-cloop-target-device'
OUT.mkdir(parents=True, exist_ok=True)
XDK = Path(os.environ.get('XEDK', r'C:\Program Files (x86)\Microsoft Xbox 360 SDK'))
ENV = os.environ.copy()
ENV['INCLUDE'] = str(XDK / 'include/xbox')
ENV['LIB'] = str(XDK / 'lib/xbox')
CHECKS = []


def sha256(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()


def run(name, args):
    args = [str(a) for a in args]
    proc = subprocess.run(args, cwd=OUT, env=ENV, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    (OUT / (name + '.log')).write_bytes(proc.stdout)
    CHECKS.append({'name': name, 'exit': proc.returncode, 'command': args})
    (OUT / 'result.json').write_text(json.dumps({
        'status': 'building-not-device-tested', 'checks': CHECKS}, indent=2) + '\n', encoding='utf-8')
    print(f'{name}: {proc.returncode}', flush=True)
    if proc.returncode:
        # Child diagnostics may contain UTF-8 or non-UTF-8 bytes. Windows
        # cp1254 stdout cannot encode U+FFFD; preserve the raw stage log.
        message = proc.stdout[-40000:].decode('utf-8', errors='backslashreplace')
        encoding = sys.stdout.encoding or 'utf-8'
        try:
            message = message.encode(encoding, errors='backslashreplace').decode(encoding)
        except LookupError:
            message = message.encode('ascii', errors='backslashreplace').decode('ascii')
        print(message, flush=True)
        print('Full original diagnostic:', OUT / (name + '.log'), flush=True)
        raise SystemExit(proc.returncode)


for tool in ('cl.exe', 'link.exe', 'imagexex.exe', 'dumpbin.exe'):
    path = XDK / 'bin/win32' / tool
    if not path.is_file():
        raise SystemExit('Missing XDK tool: ' + str(path))

stage_path = ROOT / 'out/webkit-platform/stage.json'
if not stage_path.is_file():
    raise SystemExit('Run build.py --jsc-cloop-target-device to stage the Xbox WTF overlay.')
stage = json.loads(stage_path.read_text(encoding='utf-8'))
vfs = Path(stage['clangVFSOverlay'])
if not vfs.is_file():
    raise SystemExit('Xbox Clang VFS overlay missing: ' + str(vfs))
report = json.loads((ROOT / 'out/webkit-prerequisites-libcxx20/report.json').read_text(encoding='utf-8'))
if any(x['exit'] for x in report['checks']):
    raise SystemExit('Prerequisite audit has blockers; refusing to run CLoop target compiler.')
cmd = next((x['command'] for x in report['checks'] if x['name'] == 'stdlib-thread-use'), None)
if not cmd or '-c' not in cmd:
    raise SystemExit('Missing audited target Xbox Clang flags.')
flags = cmd[:cmd.index('-c')] + [
    '-ivfsoverlay', str(vfs), '-O0', '-DNDEBUG',
    '-DRELEASE_WITHOUT_OPTIMIZATIONS=1',
    '-DSTATICALLY_LINKED_WITH_WTF=1', '-DSTATICALLY_LINKED_WITH_JavaScriptCore=1',
    '-DUSE_SYSTEM_MALLOC=1', '-DENABLE_C_LOOP=1', '-DENABLE_JIT=0',
    '-DENABLE_WEBASSEMBLY=0', '-DENABLE_WEBASSEMBLY_BBQJIT=0',
    '-fno-function-sections', '-fno-data-sections',
    '-include', str(ROOT / 'platform/xbox360/icu/icu_xbox_config.h'),
    '-I' + str(ROOT / 'out/jsc-smoke-device/derived/include'),
    '-I' + str(ROOT / 'out/jsc-smoke-device/derived/include/JavaScriptCore'),
    '-I' + str(ROOT / 'out/webkit-platform/include'),
    '-I' + str(WPE / 'Source/WTF'),
    '-I' + str(WPE / 'Source/WTF/icu'),
    '-I' + str(WPE / 'Source/bmalloc'),
    '-I' + str(ROOT / 'platform/xbox360/webkit'),
]

# No XEX should be produced if an actual target CLoop object has not compiled.
run('compile-upstream-ppc-cloop', [sys.executable, ROOT / 'tools/build/compile-jsc-llint-target-offsets.py'])
# Match the upstream CLoop's Xbox fenv-detection overlay for the opcode
# bridge. The source tree and previously green build gates remain untouched.
simde_vfs = ROOT / 'out/jsc-smoke-device/derived/xbox-simde/xbox-simde-fenv-vfs.json'
if not simde_vfs.is_file():
    raise SystemExit('Missing target SIMDe fenv overlay after upstream CLoop compilation.')
flags += ['-ivfsoverlay', str(simde_vfs)]
proof_path = ROOT / 'out/jsc-smoke-device/target-cloop.json'
proof = json.loads(proof_path.read_text(encoding='utf-8'))
obj = ROOT / 'out/jsc-smoke-device/obj/LowLevelInterpreter.obj'
assembly = ROOT / 'out/jsc-smoke-device/derived/LLIntAssembly.h'
if (not obj.is_file() or obj.read_bytes()[:2] != b'\xf2\x01'
        or proof['cloopObjectSHA256'] != sha256(obj)
        or proof['assemblySHA256'] != sha256(assembly)):
    raise SystemExit('Target CLoop proof missing, stale or wrong COFF machine.')

manifest = OUT / 'cloop-target-manifest.h'
manifest.write_text(
    '// Generated only AFTER the audited Xbox PPCBE CLoop compiled successfully.\n'
    '#pragma once\n'
    f'#define XC_LLINT_ASSEMBLY_BYTES {proof["assemblyBytes"]}UL\n'
    f'#define XC_LLINT_OBJECT_BYTES {proof["cloopObjectBytes"]}UL\n'
    f'#define XC_LLINT_OBJECT_SHA256 "{proof["cloopObjectSHA256"]}"\n',
    encoding='ascii'
)

opcode_obj = OUT / 'jsc_opcode_bridge.obj'
run('jsc_opcode_bridge', [*flags, '-c', ROOT / 'platform/xbox360/webkit/jsc_opcode_bridge.cpp', '-o', opcode_obj])
main_obj = OUT / 'jsc_cloop_target_main.obj'
run('jsc_cloop_target_main', [
    XDK / 'bin/win32/cl.exe', '/nologo', '/c', '/O2', '/MT', '/GS-', '/GR-', '/W4',
    '/D_XBOX', '/DNDEBUG', '/D_CRT_SECURE_NO_WARNINGS',
    '/I' + str(OUT),
    '/I' + str(ROOT / 'platform/xbox360/webkit'),
    '/Fo' + str(main_obj), ROOT / 'tests/jsc_cloop_target_main.cpp',
])
exe = OUT / 'JscCLoopTargetTest.exe'
xex = OUT / 'JscCLoopTargetTest.xex'
link_args = [
    '/NOLOGO', '/XEX:NO', '/SUBSYSTEM:XBOX', '/MACHINE:PPCBE',
    '/BASE:0x82000000', '/FIXED', '/STACK:262144,262144',
    '/OPT:REF', '/OPT:ICF', '/OUT:' + str(exe),
    '/MAP:' + str(OUT / 'JscCLoopTargetTest.map'),
    opcode_obj, main_obj, 'd3d9.lib', 'xapilib.lib', 'xmcore.lib', 'xboxkrnl.lib',
]
(OUT / 'link.rsp').write_text('\n'.join('"' + str(a) + '"' for a in link_args), encoding='utf-8')
run('link', [XDK / 'bin/win32/link.exe', '@' + str(OUT / 'link.rsp')])
run('imagexex', [XDK / 'bin/win32/imagexex.exe',
    '/config:' + str(ROOT / 'platform/xbox360/shell.xex.xml'),
    '/out:' + str(xex), exe])
run('imports', [XDK / 'bin/win32/dumpbin.exe', '/imports', exe])
if 'xbdm' in (OUT / 'imports.log').read_text(errors='replace').lower():
    raise SystemExit('Retail XEX must not import XBDM.')
pe = exe.read_bytes()
pe_offset = struct.unpack_from('<I', pe, 60)[0]
if (pe[pe_offset:pe_offset + 4] != b'PE\0\0'
        or struct.unpack_from('<H', pe, pe_offset + 4)[0] != 0x1f2
        or xex.read_bytes()[:4] != b'XEX2'):
    raise SystemExit('Invalid PPCBE PE/XEX2 output.')
(OUT / 'result.json').write_text(json.dumps({
    'status': 'built-not-device-tested',
    'checks': CHECKS, 'targetCLoopCompilation': proof,
    'xex': str(xex), 'xexSHA256': sha256(xex),
    'deviceLog': r'game:\jsc-cloop-target.log',
    'limits': 'CLoop.obj was compiled for PPCBE but NOT linked. VM/GC slow paths and JS execution are NOT tested.',
}, indent=2) + '\n', encoding='utf-8')
print('BUILT (not device tested): ' + str(xex))
print(r'DEVICE LOG: game:\jsc-cloop-target.log')
