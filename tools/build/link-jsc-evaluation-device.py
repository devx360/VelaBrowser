"""Link only the complete upstream JSC evaluation target; never publish a partial-engine XEX."""
from pathlib import Path
import hashlib
import json
import os
import shutil
import struct
import subprocess

ROOT = Path(__file__).resolve().parents[2]
VM = ROOT / 'out/jsc-vm'
OUT = ROOT / 'out/jsc-evaluation-device'
XDK = Path(os.environ.get('XEDK', r'C:/Program Files (x86)/Microsoft Xbox 360 SDK'))
ENV = os.environ.copy()
ENV['INCLUDE'] = str(XDK / 'include/xbox')
ENV['LIB'] = str(XDK / 'lib/xbox')
CHECKS = []

def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def run(name, args):
    command = list(map(str, args))
    with (OUT / (name + '.log')).open('wb') as output:
        result = subprocess.run(command, cwd=ROOT, env=ENV, stdout=output, stderr=subprocess.STDOUT)
    CHECKS.append({'name': name, 'exit': result.returncode, 'command': command})
    print(f'{name}: {result.returncode}', flush=True)
    (OUT / 'result.json').write_text(json.dumps({'status': 'building-not-device-tested', 'checks': CHECKS}, indent=2), encoding='utf-8')
    if result.returncode:
        diagnostic = (OUT / (name + '.log')).read_text(encoding='utf-8', errors='backslashreplace')
        print(diagnostic[-15000:].encode('ascii', errors='backslashreplace').decode(), flush=True)
        raise SystemExit(result.returncode)

def objects_from_report(component):
    report_path = VM / (component + '-compile-report.json')
    if not report_path.is_file():
        raise SystemExit('Missing complete compilation report: ' + str(report_path))
    report = json.loads(report_path.read_text())
    checks = report['checks']
    requested = report.get('requestedSources')
    if not requested or len(checks) != len(requested) or {c['source'] for c in checks} != set(requested):
        raise SystemExit('Rerun the full ' + component + ' compilation to record complete source coverage.')
    result = []
    for check in checks:
        if check['exit']:
            raise SystemExit('Cannot link a partial engine: ' + check['source'])
        obj = Path(check['object'])
        if (not obj.is_file() or obj.read_bytes()[:2] != b'\xf2\x01'
                or digest(obj) != check['sha256']):
            raise SystemExit('Missing/stale/non-PPCBE object: ' + str(obj))
        result.append(obj)
    return result

def response_file(name, args):
    path = OUT / (name + '.rsp')
    path.write_text('\n'.join('"' + str(arg) + '"' for arg in args), encoding='utf-8')
    return '@' + str(path)

def main():
    offset_report = VM / 'offset-verification.json'
    if not offset_report.is_file():
        raise SystemExit('Verify the actual VM/CLoop field offsets before linking.')
    offsets = json.loads(offset_report.read_text())
    assembly = ROOT / 'out/jsc-smoke-device/derived/LLIntAssembly.h'
    if not offsets.get('match') or digest(assembly) != offsets['assemblySHA256']:
        raise SystemExit('CLoop assembly changed since VM offset verification.')
    for record in offsets['objects']:
        if digest(Path(record['path'])) != record['sha256']:
            raise SystemExit('Target offset object changed since verification.')
    groups = {name: objects_from_report(name) for name in ('jsc', 'wtf', 'icu', 'support')}
    for name in ('cl.exe', 'lib.exe', 'link.exe', 'imagexex.exe', 'dumpbin.exe'):
        if not (XDK / 'bin/win32' / name).is_file():
            raise SystemExit('Missing local XDK tool: ' + name)
    data = ROOT / 'resources/icu/icudt74b.dat'
    stamp = json.loads((data.parent / 'FETCH.json').read_text())
    if digest(data) != stamp['dataSHA256'] or stamp['endianness'] != 'big':
        raise SystemExit('ICU data does not match its verified big-endian package.')
    OUT.mkdir(parents=True, exist_ok=True)
    xex = OUT / 'JscEvaluationTest.xex'
    # This path is this target's generated output, never an existing user source.
    xex.unlink(missing_ok=True)
    libraries = []
    for name, objects in groups.items():
        library = OUT / (name + '.lib')
        run('archive-' + name, [XDK / 'bin/win32/lib.exe', response_file('archive-' + name,
            ['/NOLOGO', '/MACHINE:PPCBE', '/OUT:' + str(library), *objects])])
        libraries.append(library)
    native_sources = [
        ROOT / 'tests/jsc_evaluation_main.cpp',
        *(ROOT / 'platform/xbox360/runtime' / (name + '.cpp') for name in
          ('thread_api', 'vm_api', 'c99_api', 'locale_api', 'process_api', 'atomic8')),
        ROOT / 'platform/xbox360/crypto/entropy_bridge.cpp',
    ]
    natives = []
    for source in native_sources:
        obj = OUT / (source.stem + '.obj')
        run('native-' + source.stem, [XDK / 'bin/win32/cl.exe', '/nologo', '/c', '/O2', '/MT', '/GS-', '/GR-', '/W4',
            '/D_XBOX', '/DNDEBUG', '/D_CRT_SECURE_NO_WARNINGS',
            '/I' + str(ROOT / 'platform/xbox360/runtime'), '/I' + str(ROOT / 'platform/xbox360/webkit'),
            '/Fo' + str(obj), source])
        natives.append(obj)
    exe = OUT / 'JscEvaluationTest.exe'
    args = ['/NOLOGO', '/XEX:NO', '/SUBSYSTEM:XBOX', '/MACHINE:PPCBE', '/BASE:0x82000000', '/FIXED',
            '/STACK:2097152,2097152', '/ALIGN:4096', '/OPT:REF', '/OPT:ICF', '/OUT:' + str(exe),
            '/MAP:' + str(OUT / 'JscEvaluationTest.map'), *natives, *libraries,
            'd3d9.lib', 'xapilib.lib', 'xmcore.lib', 'xboxkrnl.lib', 'xnet.lib']
    run('link', [XDK / 'bin/win32/link.exe', response_file('link', args)])
    run('imports', [XDK / 'bin/win32/dumpbin.exe', '/imports', exe])
    if 'xbdm' in (OUT / 'imports.log').read_text(errors='replace').lower():
        raise SystemExit('Retail target must not import XBDM.')
    pe = exe.read_bytes()
    offset = struct.unpack_from('<I', pe, 60)[0]
    if pe[offset:offset + 4] != b'PE\0\0' or struct.unpack_from('<H', pe, offset + 4)[0] != 0x1f2:
        raise SystemExit('Linker output is not PPCBE PE.')
    run('imagexex', [XDK / 'bin/win32/imagexex.exe', '/config:' + str(ROOT / 'platform/xbox360/shell.xex.xml'),
        '/out:' + str(xex), exe])
    if xex.read_bytes()[:4] != b'XEX2':
        raise SystemExit('Invalid XEX output.')
    shutil.copyfile(data, OUT / data.name)
    shutil.copyfile(data.parent / 'LICENSE.txt', OUT / 'ICU-LICENSE.txt')
    shutil.copyfile(ROOT / 'third_party/musl-math/COPYRIGHT', OUT / 'MUSL-COPYRIGHT.txt')
    (OUT / 'result.json').write_text(json.dumps({
        'status': 'built-not-device-tested', 'checks': CHECKS,
        'targetOffsetVerification': offsets,
        'xex': str(xex), 'xexSHA256': digest(xex), 'icuDataSHA256': digest(data),
        'deviceLog': r'game:\jsc-evaluation.log',
        'scope': 'Real JSC global context and JSEvaluateScript; device execution still required.',
    }, indent=2), encoding='utf-8')
    print('BUILT (not device tested):', xex)

if __name__ == '__main__':
    main()
