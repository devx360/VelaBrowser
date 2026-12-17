"""Compile Xbox bridge + Clang adapter; exercise OS lifecycle on Windows host."""
from pathlib import Path
import json
import os
import subprocess

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'out/boringssl-full/thread-bridge'
OUT.mkdir(parents=True, exist_ok=True)
bridge = ROOT / 'platform/xbox360/crypto'
vc = Path(os.environ.get('XC_HOST_VC',r'C:\Program Files (x86)\Microsoft Visual Studio\2019\Professional\VC\Tools\MSVC\14.29.30133'))
xdk = Path(os.environ.get('XEDK', r'C:\Program Files (x86)\Microsoft Xbox 360 SDK'))
sdk = Path(os.environ.get('XC_HOST_SDK',ROOT / 'toolchain/host-sdk'))
headers = sdk / 'microsoft.windows.sdk.cpp.10.0.22621.3233/c/Include/10.0.22621.0'
libs = sdk / 'microsoft.windows.sdk.cpp.x64.10.0.22621.3233/c'
checks = []

def run(name, cmd, env):
    cmd = list(map(str, cmd))
    r = subprocess.run(cmd, env=env, cwd=OUT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    (OUT / (name + '.log')).write_bytes(r.stdout)
    checks.append(dict(name=name, exit=r.returncode, command=cmd))
    print(name + ': ' + str(r.returncode), flush=True)
    if r.returncode or name == 'host-run': print(r.stdout.decode(errors='replace'), flush=True)
    return r.returncode == 0

env = os.environ.copy()
env['INCLUDE'] = str(xdk / 'include/xbox')
run('xdk-bridge', [xdk / 'bin/win32/cl.exe', '/nologo', '/c', '/O2', '/MT',
    '/GS-', '/GR-', '/W4', '/D_XBOX', '/DNDEBUG', '/Fo' + str(OUT / 'thread-bridge.obj'),
    bridge / 'thread_bridge.cpp'], env)
run('xdk-entropy', [xdk / 'bin/win32/cl.exe', '/nologo', '/c', '/O2', '/MT',
    '/GS-', '/GR-', '/W4', '/D_XBOX', '/DNDEBUG', '/Fo' + str(OUT / 'entropy-bridge.obj'),
    bridge / 'entropy_bridge.cpp'], env)
run('xdk-socket', [xdk / 'bin/win32/cl.exe', '/nologo', '/c', '/O2', '/MT',
    '/GS-', '/GR-', '/W4', '/D_XBOX', '/DNDEBUG', '/Fo' + str(OUT / 'socket-bridge.obj'),
    bridge / 'socket_bridge.cpp'], env)
report = json.loads((ROOT / 'out/boringssl-full/compile-audit-libcxx.json').read_text())
command = next(c['command'] for c in report['checks'] if c['source'] == 'crypto/mem.c')
command = command[:command.index('-c')] + ['-c', str(bridge / 'boringssl_threads.c'),
    '-o', str(OUT / 'boringssl-threads.obj')]
run('clang-adapter', command, env)
command = command[:command.index('-c')] + ['-c', str(bridge / 'bio_fd_controls.c'),
    '-o', str(OUT / 'bio-fd-controls.obj')]
run('clang-bio-controls', command, env)
env['PATH'] = str(vc / 'bin/Hostx64/x64') + ';' + env['PATH']
env['INCLUDE'] = ';'.join(str(p) for p in (vc / 'include', headers / 'ucrt', headers / 'shared', headers / 'um'))
env['LIB'] = ';'.join(str(p) for p in (vc / 'lib/x64', libs / 'ucrt/x64', libs / 'um/x64'))
host = OUT / 'host'
host.mkdir(exist_ok=True)
if run('host-build', [vc / 'bin/Hostx64/x64/cl.exe', '/nologo', '/O2', '/W4',
        '/DXC_CRYPTO_HOST_THREADS', '/I' + str(bridge), '/Fo' + str(host) + '/',
        bridge / 'thread_bridge.cpp', ROOT / 'tests/crypto_thread_bridge_test.cpp',
        '/Fe:' + str(host / 'thread-tests.exe')], env):
    run('host-run', [host / 'thread-tests.exe'], env)
(OUT / 'result.json').write_text(json.dumps(dict(status='host-tested-device-unverified',
    checks=checks), indent=2) + '\n', encoding='utf-8')
raise SystemExit(any(c['exit'] != 0 for c in checks))
