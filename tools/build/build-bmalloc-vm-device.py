"""Build the Xbox 360 XEX gate for upstream bmalloc::VMAllocate."""
from pathlib import Path
import hashlib, json, os, struct, subprocess

ROOT = Path(__file__).resolve().parents[2]
WPE = ROOT / 'third_party/wpewebkit'
OUT = ROOT / 'out/bmalloc-vm-device'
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

stage_path = ROOT / 'out/webkit-platform/stage.json'
stage = json.loads(stage_path.read_text(encoding='utf-8'))
staged_names = {Path(item['overlay']).name for item in stage.get('records', [])}
if not {'BPlatform.h', 'VMAllocate.h'}.issubset(staged_names):
    raise SystemExit('WebKit platform overlay is stale; expected Xbox bmalloc VM staging.')

report_path = ROOT / 'out/webkit-prerequisites-libcxx20/report.json'
report = json.loads(report_path.read_text(encoding='utf-8'))
if any(check['exit'] for check in report['checks']):
    raise SystemExit('Modern runtime prerequisite audit has blockers; do not build this gate yet.')
command = next((c['command'] for c in report['checks'] if c['name'] == 'stdlib-thread-use'), None)
if not command or '-c' not in command:
    raise SystemExit('Could not recover Xbox clang command from prerequisite report.')
clang_flags = command[:command.index('-c')]
vfs_overlay = Path(stage.get('clangVFSOverlay', ''))
if not vfs_overlay.is_file():
    raise SystemExit('Missing Clang VFS overlay.')
clang_flags += [
    '-ivfsoverlay', str(vfs_overlay), '-DNDEBUG', '-DBUILDING_JSCONLY=1',
    '-DUSE_SYSTEM_MALLOC=1', '-fno-function-sections', '-fno-data-sections',
    '-I' + str(WPE / 'Source/bmalloc'), '-I' + str(WPE / 'Source/WTF'),
    '-I' + str(ROOT / 'platform/xbox360/webkit'), '-I' + str(ROOT / 'platform/xbox360/runtime'),
]

objects = []
bridge = ROOT / 'platform/xbox360/webkit/bmalloc_vm_bridge.cpp'
obj = OUT / 'bmalloc_vm_bridge.obj'
run('bmalloc_vm_bridge', clang_flags + ['-c', bridge, '-o', obj])
objects.append(obj)

for source in (ROOT / 'platform/xbox360/runtime/vm_api.cpp', ROOT / 'tests/bmalloc_vm_main.cpp'):
    obj = OUT / (source.stem + '.obj')
    run(source.stem, [
        XDK / 'bin/win32/cl.exe', '/nologo', '/c', '/O2', '/MT', '/GS-', '/GR-', '/W4',
        '/D_XBOX', '/DNDEBUG', '/D_CRT_SECURE_NO_WARNINGS',
        '/I' + str(ROOT / 'platform/xbox360/webkit'), '/I' + str(ROOT / 'platform/xbox360/runtime'),
        '/Fo' + str(obj), source,
    ])
    objects.append(obj)

exe = OUT / 'BmallocVMTest.exe'
xex = OUT / 'BmallocVMTest.xex'
link_args = [
    '/NOLOGO', '/XEX:NO', '/SUBSYSTEM:XBOX', '/MACHINE:PPCBE', '/BASE:0x82000000', '/FIXED',
    '/STACK:262144,262144', '/OPT:REF', '/OPT:ICF', '/OUT:' + str(exe),
    '/MAP:' + str(OUT / 'BmallocVMTest.map'), *objects,
    'd3d9.lib', 'xapilib.lib', 'xmcore.lib', 'xboxkrnl.lib',
]
(OUT / 'link.rsp').write_text('\n'.join('"' + str(arg) + '"' for arg in link_args), encoding='utf-8')
run('link', [XDK / 'bin/win32/link.exe', '@' + str(OUT / 'link.rsp')])
run('imagexex', [XDK / 'bin/win32/imagexex.exe', '/config:' + str(ROOT / 'platform/xbox360/shell.xex.xml'), '/out:' + str(xex), exe])
run('imports', [XDK / 'bin/win32/dumpbin.exe', '/imports', exe])
if 'xbdm' in (OUT / 'imports.log').read_text(errors='replace').lower():
    raise SystemExit('Retail gate failed: XBDM import detected.')
pe = exe.read_bytes(); pe_offset = struct.unpack_from('<I', pe, 60)[0]
if pe[pe_offset:pe_offset + 4] != b'PE\0\0' or struct.unpack_from('<H', pe, pe_offset + 4)[0] != 0x1F2:
    raise SystemExit('Unexpected PE machine; expected Xbox 360 PPCBE (0x1F2).')
if xex.read_bytes()[:4] != b'XEX2':
    raise SystemExit('ImageXex output does not have XEX2 magic.')
(OUT / 'result.json').write_text(json.dumps({
    'status':'built-not-device-tested', 'checks':CHECKS, 'xex':str(xex),
    'xexSHA256': hashlib.sha256(xex.read_bytes()).hexdigest(),
    'deviceLog': r'game:\bmalloc-vm.log',
    'scope':['upstream bmalloc::VMAllocate Xbox backend','reserve/commit/decommit/recommit','zero-and-purge','permission revoke','allocation-granularity aligned reservation'],
    'limits':'System-malloc path only; does not validate libpas, ICU, or JavaScriptCore.'
}, indent=2)+'\n', encoding='utf-8')
print('BUILT (not device tested): ' + str(xex))
print(r'DEVICE LOG: game:\bmalloc-vm.log')
