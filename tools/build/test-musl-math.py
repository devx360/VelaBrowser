"""Host numeric regression for the actual selected musl sources; no Xbox claim."""
from pathlib import Path
import ctypes
import importlib.util
import json
import math
import os
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'out/musl-math-host'
OUT.mkdir(parents=True, exist_ok=True)
spec = importlib.util.spec_from_file_location('vm_sources', ROOT / 'tools/build/build-jsc-vm.py')
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)
sources = [ROOT / 'third_party/musl-math/src/math' / source[5:] for source in module.SUPPORT if source.startswith('Libm/')]
cc = os.environ.get('CC') or shutil.which('gcc') or r'C:/Ruby40-x64/msys64/ucrt64/bin/gcc.exe'
lib = OUT / ('math-regression.dll' if os.name == 'nt' else 'math-regression.so')
base = ROOT / 'third_party/musl-math'
command = [cc, '-shared', '-O2', '-fno-builtin', '-ffp-contract=off', '-Dhidden=', '-DFLT_EVAL_METHOD=0',
    '-I' + str(ROOT / 'third_party/musl-xbox'), '-I' + str(base / 'include'),
    '-I' + str(base / 'src/internal'), '-I' + str(base / 'arch/generic'), *map(str, sources), '-o', str(lib)]
if os.name != 'nt': command += ['-fPIC', '-lm']
env = os.environ.copy()
env['PATH'] = str(Path(cc).parent) + os.pathsep + env['PATH']
result = subprocess.run(command, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=90)
(OUT / 'compile.log').write_bytes(result.stdout)
if result.returncode:
    print(result.stdout.decode(errors='replace'))
    raise SystemExit(result.returncode)
library = ctypes.CDLL(str(lib))
checks = []
for name in ('acosh', 'asinh', 'atanh', 'cbrt', 'expm1', 'log1p', 'log2', 'round', 'trunc'):
    fn = getattr(library, name)
    fn.argtypes = [ctypes.c_double]
    fn.restype = ctypes.c_double
    values = {
        'acosh': [1.0, 1.00000001, 2.0, 1e100, math.inf],
        'atanh': [-0.999, -1e-20, -0.0, 0.0, 1e-20, 0.999],
        'log1p': [-0.999, -1e-20, -0.0, 0.0, 1e-20, 2.0, 1e100],
        'log2': [5e-324, 0.125, 1.0, 1.000001, 2.0, 1e100, math.inf],
    }.get(name, [-8.0, -1.5, -0.5, -1e-20, -0.0, 0.0, 1e-20, 0.5, 1.5, 8.0])
    for value in values:
        actual = fn(value)
        if name == 'round': expected = math.copysign(math.floor(abs(value) + 0.5), value)
        elif name == 'trunc': expected = math.copysign(abs(math.trunc(value)), value)
        else: expected = getattr(math, name)(value)
        ok = actual == expected or (math.isfinite(expected) and abs(actual - expected) <= 3 * math.ulp(expected))
        if expected == 0: ok &= math.copysign(1, actual) == math.copysign(1, expected)
        checks.append({'function': name, 'input': value, 'actual': actual, 'expected': expected, 'pass': ok})
    checks.append({'function': name, 'input': 'NaN', 'pass': math.isnan(fn(math.nan))})
nextafter = library.nextafter
nextafter.argtypes = [ctypes.c_double, ctypes.c_double]
nextafter.restype = ctypes.c_double
for value, toward in [(0.0, 1.0), (0.0, -1.0), (1.0, math.inf), (math.inf, 0.0), (-0.0, 0.0)]:
    actual = nextafter(value, toward)
    expected = math.nextafter(value, toward)
    checks.append({'function': 'nextafter', 'pass': actual == expected and math.copysign(1, actual) == math.copysign(1, expected)})
(OUT / 'result.json').write_text(json.dumps({'scope': 'host numeric tests; Xenon FPU/ABI require device execution', 'command': command, 'checks': checks}, indent=2), encoding='utf-8')
failed = [check for check in checks if not check['pass']]
print(f'musl host numerical checks: {len(checks) - len(failed)}/{len(checks)}')
for check in failed: print(check)
raise SystemExit(bool(failed))
