"""Link an Xbox PE integration probe. Does not emit or deploy an XEX."""
from pathlib import Path
import json
import os
import subprocess

ROOT = Path(__file__).resolve().parents[2]
BASE = ROOT / 'out/boringssl-full'
OUT = BASE / 'link-probe'
OUT.mkdir(exist_ok=True)
xdk = Path(os.environ.get('XEDK', r'C:\Program Files (x86)\Microsoft Xbox 360 SDK'))
env = os.environ.copy()
env['INCLUDE'] = str(xdk / 'include/xbox')
env['LIB'] = str(xdk / 'lib/xbox')
report = json.loads((BASE / 'compile-audit-libcxx.json').read_text(encoding='utf-8'))
selected = {c['source']: c for c in report['checks']}
for path in sorted(BASE.glob('compile-audit-libcxx-*.json'), key=lambda p: p.stat().st_mtime):
    if path.stat().st_mtime <= (BASE / 'compile-audit-libcxx.json').stat().st_mtime:
        continue
    incremental = json.loads(path.read_text(encoding='utf-8'))
    if incremental['libcxx'] == report['libcxx']:
        selected.update({c['source']: c for c in incremental['checks']})
report['checks'] = list(selected.values())
# DNS/connect belong to the already confirmed title worker. Unix fd BIO is
# replaced by socket BIO and shared controls, not silently compiled as Unix.
excluded = {'crypto/bio/connect.c', 'crypto/bio/fd.c', 'crypto/bio/socket_helper.c'}
blocked = [c['source'] for c in report['checks'] if c['exit'] != 0 and c['source'] not in excluded]
if blocked: raise SystemExit('Unexpected compilation blockers: ' + ', '.join(blocked))
checks = []

def run(name, cmd):
    cmd = list(map(str, cmd))
    r = subprocess.run(cmd, cwd=OUT, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    (OUT / (name + '.log')).write_bytes(r.stdout)
    checks.append(dict(name=name, exit=r.returncode, command=cmd))
    print(name + ': ' + str(r.returncode), flush=True)
    if r.returncode: print(r.stdout.decode(errors='replace')[-10000:], flush=True)
    return r.returncode == 0

command = next(c['command'] for c in report['checks'] if c['source'] == 'crypto/mem.c')
command = command[:command.index('-c')] + ['-c', str(ROOT / 'tests/boringssl_link_probe.c'),
    '-o', str(OUT / 'probe.obj')]
ok = run('clang-probe', command)
ok = run('xdk-main', [xdk / 'bin/win32/cl.exe', '/nologo', '/c', '/O2', '/MT',
    '/GS-', '/GR-', '/D_XBOX', '/DNDEBUG', '/I' + str(ROOT / 'platform/xbox360/crypto'),
    '/Fo' + str(OUT / 'main.obj'), ROOT / 'tests/boringssl_link_main.cpp']) and ok
objects = [Path(c['object']) for c in report['checks']
           if c['exit'] == 0 and c['source'] not in excluded]
objects += [BASE / 'thread-bridge' / n for n in ('thread-bridge.obj',
    'boringssl-threads.obj', 'entropy-bridge.obj', 'socket-bridge.obj', 'bio-fd-controls.obj')]
objects += [OUT / 'probe.obj', OUT / 'main.obj']
if ok:
    arguments = ['/NOLOGO', '/XEX:NO', '/SUBSYSTEM:XBOX', '/MACHINE:PPCBE',
        '/BASE:0x82000000', '/FIXED', '/STACK:262144,262144', '/OPT:REF', '/OPT:ICF',
        '/OUT:' + str(OUT / 'BoringSSLProbe.exe'), '/MAP:' + str(OUT / 'BoringSSLProbe.map'),
        *map(str, objects), 'xapilib.lib', 'xmcore.lib', 'xboxkrnl.lib', 'xnet.lib']
    response = OUT / 'link.rsp'
    response.write_text('\n'.join('"' + a + '"' for a in arguments), encoding='utf-8')
    run('link', [xdk / 'bin/win32/link.exe', '@' + str(response)])
(OUT / 'result.json').write_text(json.dumps(dict(status='link-probe-not-device-test',
    excluded=sorted(excluded), checks=checks), indent=2) + '\n', encoding='utf-8')
raise SystemExit(any(c['exit'] != 0 for c in checks))
