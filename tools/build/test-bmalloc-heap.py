"""Exercise the shared bmalloc allocation domain on the host (not Xbox execution)."""
from pathlib import Path
import json
import os
import subprocess

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'out/bmalloc-heap-host'
OUT.mkdir(parents=True, exist_ok=True)
vc = Path(os.environ.get('XC_HOST_VC', r'C:/Program Files (x86)/Microsoft Visual Studio/2019/Professional/VC/Tools/MSVC/14.29.30133'))
sdk = Path(os.environ.get('XC_HOST_SDK', ROOT / 'toolchain/host-sdk'))
headers = sdk / 'microsoft.windows.sdk.cpp.10.0.22621.3233/c/Include/10.0.22621.0'
libs = sdk / 'microsoft.windows.sdk.cpp.x64.10.0.22621.3233/c'
env = os.environ.copy()
env['PATH'] = str(vc / 'bin/Hostx64/x64') + os.pathsep + env['PATH']
env['INCLUDE'] = os.pathsep.join(str(p) for p in (vc / 'include', headers / 'ucrt', headers / 'shared', headers / 'um'))
env['LIB'] = os.pathsep.join(str(p) for p in (vc / 'lib/x64', libs / 'ucrt/x64', libs / 'um/x64'))
exe = OUT / 'bmalloc-heap-tests.exe'
checks = []
commands = [
    ('compile', [vc / 'bin/Hostx64/x64/cl.exe', '/nologo', '/O2', '/W4', '/WX',
        '/I' + str(ROOT / 'platform/xbox360/runtime'), '/Fo' + str(OUT) + '/',
        ROOT / 'platform/xbox360/runtime/bmalloc_heap.cpp', ROOT / 'tests/bmalloc_heap_test.cpp', '/Fe:' + str(exe)]),
    ('run', [exe]),
]
for name, args in commands:
    command = list(map(str, args))
    result = subprocess.run(command, cwd=OUT, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=90)
    (OUT / (name + '.log')).write_bytes(result.stdout)
    checks.append({'name': name, 'exit': result.returncode, 'command': command})
    print(f'{name}: {result.returncode}', flush=True)
    if result.returncode:
        print(result.stdout.decode(errors='backslashreplace'))
        break
(OUT / 'result.json').write_text(json.dumps({'scope': 'host allocation correctness only', 'checks': checks}, indent=2), encoding='utf-8')
raise SystemExit(int(any(check['exit'] for check in checks)))
