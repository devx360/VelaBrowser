"""Compile every upstream library translation unit, recording all blockers.

This is not a linker test or a working TLS build. Platform-gated empty units
are counted as compiler successes, not implementations of Xbox services.
"""
from pathlib import Path
import concurrent.futures
import argparse
import hashlib
import json
import os
import re
import subprocess

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'out/boringssl-full'
STAGE = ROOT / 'third_party/boringssl'


def units(part):
    text = (STAGE / part / 'CMakeLists.txt').read_text(encoding='utf-8')
    block = re.search(r'add_library\(\s*' + part + r'\s+(.*?)\n\)', text, re.S)
    if not block:
        raise RuntimeError('Pinned CMake target missing: ' + part)
    return [(STAGE / part / name).resolve() for name in
            re.findall(r'^\s*([\w./-]+\.(?:c|cc))\s*$', block[1], re.M)]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--libcxx', type=Path, help='Optional genuine libc++ include directory for C++ audit')
    parser.add_argument('--only', help='Compile only units whose relative path contains this string')
    args = parser.parse_args()
    clang = Path(os.environ.get('XC_TOOLCHAIN',ROOT / 'toolchain/build-msvc-clean/bin'))/'clang.exe'
    sdk = Path(os.environ.get('XEDK', r'C:\Program Files (x86)\Microsoft Xbox 360 SDK'))
    resource = subprocess.check_output([clang, '--print-resource-dir'], text=True).strip()
    flags = [str(clang), '--config=' + str(ROOT / 'tools/build/xbox360-clang.cfg'),
             '-O2', '-ffreestanding', '-nostdinc', '-isystem', resource + '/include',
             '-isystem', str(sdk / 'include/xbox'), '-D_WIN32', '-D_XBOX',
             '-DOPENSSL_XBOX360', '-DOPENSSL_NO_ASM', '-fms-extensions',
             '-ferror-limit=8', '-I' + str(STAGE / 'include'), '-I' + str(STAGE),
             '-I' + str(ROOT / 'platform/xbox360/crypto')]
    output = OUT / ('audit-libcxx' if args.libcxx else 'audit')
    output.mkdir(parents=True,exist_ok=True)
    files = units('crypto') + [STAGE / 'crypto/fipsmodule/bcm.c'] + units('ssl')
    if args.only:
        files = [p for p in files if args.only in p.relative_to(STAGE).as_posix()]
        if not files:
            raise RuntimeError('No matching translation units')

    def compile_one(path):
        name = path.relative_to(STAGE).as_posix()
        stem = name.replace('/', '__')
        obj = output / (stem + '.obj')
        command = flags + (['-std=c++14'] if path.suffix == '.cc' else
                           ['-std=c11', '-DBORINGSSL_NO_CXX'])
        if path.suffix == '.cc' and args.libcxx:
            command += ['-I' + str(args.libcxx), '-D_LIBCPP_HAS_NO_THREADS',
                        '-U__STDCPP_THREADS__',
                        '-D_LIBCPP_NO_VCRUNTIME', '-D_LIBCPP_DISABLE_VISIBILITY_ANNOTATIONS']
        command += ['-c', str(path), '-o', str(obj)]
        if not path.exists():
            return dict(source=name, exit=None, status='missing-generated-source', command=command)
        result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        (output / (stem + '.log')).write_bytes(result.stdout)
        errors = [s for s in result.stdout.decode(errors='replace').splitlines()
                  if 'error:' in s][:8]
        return dict(source=name, exit=result.returncode, errors=errors,
                    command=command, object=str(obj) if result.returncode == 0 else None)

    # Independent compiler processes; no output objects are shared.
    with concurrent.futures.ThreadPoolExecutor(max_workers=min(20, os.cpu_count() or 1)) as pool:
        results = list(pool.map(compile_one, files))
    passed = sum(r['exit'] == 0 for r in results)
    report = dict(status='compile-audit-only-not-linked-not-TLS',
                  translationUnits=len(results), compiled=passed,
                  blocked=len(results) - passed, checks=results)
    report['libcxx'] = str(args.libcxx) if args.libcxx else None
    report['filter'] = args.only
    report['cppProfile'] = ('libcxx-header-probe-no-std-threads-not-production-runtime'
                            if args.libcxx else 'xdk-headers')
    suffix = ('-libcxx' if args.libcxx else '')
    if args.only:
        suffix += '-' + hashlib.sha256(args.only.encode()).hexdigest()[:10]
    report_name = 'compile-audit' + suffix + '.json'
    (OUT / report_name).write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print('%d/%d translation units compiled; %d blocked. No library linked.' %
          (passed, len(results), len(results) - passed))
    for r in results:
        if r['exit'] != 0:
            print(r['source'] + ': ' + (r.get('errors') or [r.get('status', 'error')])[0])
    return int(passed != len(results))


if __name__ == '__main__':
    raise SystemExit(main())
