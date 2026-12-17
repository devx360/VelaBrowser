"""Compile the native Xbox runtime bridge and stress its lifecycle on Windows.

No BoringSSL dependency; no claim of Xbox execution or full std::thread linkage.
"""
from pathlib import Path
import json
import os
import subprocess

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'out/wpe-runtime-threads'
OUT.mkdir(parents=True, exist_ok=True)
xdk = Path(os.environ.get('XEDK', r'C:\Program Files (x86)\Microsoft Xbox 360 SDK'))
vc = Path(os.environ.get('XC_HOST_VC', r'C:\Program Files (x86)\Microsoft Visual Studio\2019\Professional\VC\Tools\MSVC\14.29.30133'))
sdk = Path(os.environ.get('XC_HOST_SDK', ROOT / 'toolchain/host-sdk'))
headers = sdk / 'microsoft.windows.sdk.cpp.10.0.22621.3233/c/Include/10.0.22621.0'
libs = sdk / 'microsoft.windows.sdk.cpp.x64.10.0.22621.3233/c'
bridge = ROOT / 'platform/xbox360/runtime'
checks = []


def run(name, command, env):
    command = list(map(str, command))
    result = subprocess.run(command, env=env, cwd=OUT, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, timeout=90)
    (OUT / (name + '.log')).write_bytes(result.stdout)
    checks.append(dict(name=name, exit=result.returncode, command=command))
    print(name + ': ' + str(result.returncode), flush=True)
    if result.returncode or name.startswith('host-run'):
        print(result.stdout.decode(errors='replace'), flush=True)
    return result.returncode == 0


env = os.environ.copy()
env['INCLUDE'] = str(xdk / 'include/xbox')
run('xdk-compile', [xdk / 'bin/win32/cl.exe', '/nologo', '/c', '/O2', '/MT', '/GS-', '/GR-',
    '/W4', '/WX', '/D_XBOX', '/DNDEBUG', bridge / 'thread_api.cpp', '/Fo' + str(OUT / 'thread-api.obj')], env)
env['PATH'] = str(vc / 'bin/Hostx64/x64') + ';' + env['PATH']
env['INCLUDE'] = ';'.join(str(p) for p in (vc / 'include', headers / 'ucrt', headers / 'shared', headers / 'um'))
env['LIB'] = ';'.join(str(p) for p in (vc / 'lib/x64', libs / 'ucrt/x64', libs / 'um/x64'))
host = OUT / 'host'
host.mkdir(exist_ok=True)
if run('host-build', [vc / 'bin/Hostx64/x64/cl.exe', '/nologo', '/O2', '/W4', '/WX',
    '/DXC_RUNTIME_HOST_TEST', '/I' + str(bridge), '/Fo' + str(host) + '/', bridge / 'thread_api.cpp',
    ROOT / 'tests/runtime_threads_test.cpp', '/Fe:' + str(host / 'runtime-tests.exe')], env):
    for i in range(3):
        if not run('host-run-' + str(i), [host / 'runtime-tests.exe'], env):
            break
(OUT / 'result.json').write_text(json.dumps(dict(status='host-test-and-Xdk-compile-only', checks=checks), indent=2)+'\n')
raise SystemExit(int(any(c['exit'] for c in checks)))
