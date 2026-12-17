"""Compile upstream WebKit CLoop settings, offsets, and interpreter for Xbox PPCBE.

Real target objects are generated only from audited Xbox Clang flags; host
ELF offsets are never accepted. The interpreter .obj is *not* a complete JSC
VM and must not be described as executing JavaScript.
"""
from __future__ import annotations
import json
import hashlib
import subprocess
import sys
import argparse
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
JSC = ROOT / 'third_party/wpewebkit/Source/JavaScriptCore'
WPE = JSC.parent
DERIVED = ROOT / 'out/jsc-smoke-device/derived'
OBJDIR = ROOT / 'out/jsc-smoke-device/obj'
LOGDIR = ROOT / 'out/jsc-smoke-device/logs'
OBJDIR.mkdir(parents=True, exist_ok=True)
LOGDIR.mkdir(parents=True, exist_ok=True)


def print_subprocess_failure(output: bytes, log_path: Path, limit: int = 25000) -> None:
    """Show the original failure without crashing on Turkish Windows cp1254.

    Keep raw bytes in the stage log; Python 3.14's Windows stdout may use
    cp1254, which cannot print U+FFFD or some Unicode diagnostic characters.
    Decode unknown child bytes using escapes, then escape characters that the
    current console encoder cannot represent. No replacement data is lost.
    """
    decoded = output.decode('utf-8', errors='backslashreplace')
    # Warnings after the first error can exceed the tail budget. Keep actual
    # error locations visible as well as the full original log on disk.
    errors = [line for line in decoded.splitlines() if 'error:' in line]
    text = '\n'.join(errors) + '\n' + decoded[-limit:]
    encoding = sys.stdout.encoding or 'utf-8'
    try:
        safe_text = text.encode(encoding, errors='backslashreplace').decode(encoding)
    except LookupError:
        safe_text = text.encode('ascii', errors='backslashreplace').decode('ascii')
    print(safe_text, flush=True)
    print(f'Full original diagnostic: {log_path}', flush=True)


def run(stage, args):
    print(f'== {stage} ==', flush=True)
    (LOGDIR / f'{stage}.command.json').write_text(
        json.dumps([str(v) for v in args], indent=2) + '\n', encoding='utf-8')
    p = subprocess.run([str(v) for v in args], cwd=DERIVED, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    log_path = LOGDIR / f'{stage}.log'
    log_path.write_bytes(p.stdout)
    print(f'{stage}: {p.returncode}', flush=True)
    if p.returncode:
        print_subprocess_failure(p.stdout, log_path)
        raise SystemExit(p.returncode)


def target_xbox_object(path: Path) -> bool:
    """Require *Xbox PPCBE COFF*, not merely a PPC ELF built with another ABI.

    ELF PPC may have matching pointer size and endianness but different struct
    packing, C++ ABI and bool/wchar rules.  Using its LLInt offsets in an XEX
    would corrupt JSC VM state.  Only the compiler audited for the actual XDK
    toolchain is permitted to produce the offsets extractor inputs.
    """
    if not path.is_file() or path.stat().st_size < 20:
        return False
    with path.open('rb') as f:
        header = f.read(20)
    # PPCBE COFF machine ID = 0x01F2, as in the successful Xbox gates.
    return header[:2] == b'\xf2\x01' and header[:4] != b'\x7fELF'


def stage_simde_fenv_overlay() -> Path:
    """Stage narrow Xbox-only header fixes as one Clang VFS overlay.

    Xbox libc++ exposes a forwarding <fenv.h> without the C99 functions
    SIMDe expects. Upstream WTF also assumes every non-Windows, non-QNX OS
    ships POSIX <sys/ucontext.h>, but a retail Xbox title does not.
    The overlay uses upstream's existing PlatformRegisters fallback and
    does not modify imported WebKit sources or previous green gate files.
    """
    source = WPE / 'WTF/wtf/simde/arm/neon.h'
    upstream = source.read_bytes()
    before = b'''#if defined(FE_ALL_EXCEPT)
  #define SIMDE_HAVE_FENV_H
#elif defined(__has_include)
  #if __has_include(<fenv.h>)
    #include <fenv.h>
    #define SIMDE_HAVE_FENV_H
  #endif
#elif SIMDE_STDC_HOSTED == 1
  #include <fenv.h>
  #define SIMDE_HAVE_FENV_H
#endif'''
    after = b'''/* A libc++ forwarding <fenv.h> may exist without C99 fenv support. */
#if defined(FE_ALL_EXCEPT) && defined(FE_TONEAREST)
  #define SIMDE_HAVE_FENV_H
#elif defined(__has_include)
  #if __has_include(<fenv.h>)
    #include <fenv.h>
    #if defined(FE_ALL_EXCEPT) && defined(FE_TONEAREST)
      #define SIMDE_HAVE_FENV_H
    #endif
  #endif
#elif SIMDE_STDC_HOSTED == 1
  #include <fenv.h>
  #if defined(FE_ALL_EXCEPT) && defined(FE_TONEAREST)
    #define SIMDE_HAVE_FENV_H
  #endif
#endif'''
    if upstream.count(before) != 1:
        raise SystemExit('Unexpected upstream SIMDe fenv detection; refusing an unverified target patch.')
    staged_dir = DERIVED / 'xbox-simde'
    staged_dir.mkdir(parents=True, exist_ok=True)
    staged = staged_dir / 'neon.h'
    changed = upstream.replace(before, after, 1)
    if not staged.is_file() or staged.read_bytes() != changed:
        staged.write_bytes(changed)

    # Xbox is neither desktop Windows nor POSIX. HAVE(MACHINE_CONTEXT)=0
    # selects WebKit's already-existing `struct { void* stackPointer; }`.
    # Only prevent the POSIX-only header include; never fake ucontext_t.
    registers_source = WPE / 'WTF/wtf/PlatformRegisters.h'
    registers_upstream = registers_source.read_bytes()
    registers_before = b'''#elif OS(QNX)
#include <ucontext.h>
#else
#include <sys/ucontext.h>
#endif'''
    registers_after = b'''#elif OS(QNX)
#include <ucontext.h>
#elif OS(XBOX360)
// Xbox 360 retail has no POSIX ucontext. Use upstream's register fallback.
#if HAVE(MACHINE_CONTEXT)
#error Xbox 360 requires HAVE(MACHINE_CONTEXT) == 0 until native XDK support exists
#endif
#else
#include <sys/ucontext.h>
#endif'''
    if registers_upstream.count(registers_before) != 1:
        raise SystemExit('Unexpected upstream WTF PlatformRegisters.h; refusing an unverified target patch.')
    registers_staged = staged_dir / 'PlatformRegisters.h'
    registers_changed = registers_upstream.replace(registers_before, registers_after, 1)
    if not registers_staged.is_file() or registers_staged.read_bytes() != registers_changed:
        registers_staged.write_bytes(registers_changed)

    overlay = staged_dir / 'xbox-simde-fenv-vfs.json'
    overlay.write_text(json.dumps({
        'version': 0,
        'roots': [
            {
                'type': 'file',
                'name': str(source.resolve()).replace('\\', '/'),
                'external-contents': str(staged.resolve()).replace('\\', '/'),
            },
            {
                'type': 'file',
                'name': str(registers_source.resolve()).replace('\\', '/'),
                'external-contents': str(registers_staged.resolve()).replace('\\', '/'),
            },
        ],
    }, indent=2) + '\n', encoding='utf-8')
    print('SIMDe fenv: Xbox fallback enabled; upstream SHA256 '
          + hashlib.sha256(upstream).hexdigest()[:16], flush=True)
    print('WTF registers: Xbox non-POSIX fallback; upstream SHA256 '
          + hashlib.sha256(registers_upstream).hexdigest()[:16], flush=True)
    return overlay


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--extractors-only', action='store_true', help='Generate target assembly; full VM build compiles CLoop once with its own profile')
    args = parser.parse_args()
    # A failed rebuild must not leave a previous success report consumable.
    (ROOT / 'out/jsc-smoke-device/target-cloop.json').unlink(missing_ok=True)
    # The audited Xbox Clang flags include the customized Xbox PPCBE ABI patch.
    report = ROOT / 'out/webkit-prerequisites-libcxx20/report.json'
    if not report.is_file():
        raise SystemExit('Run the WebKit prerequisite audit before target offsets build.')
    checks = json.loads(report.read_text(encoding='utf-8'))['checks']
    check = next((item for item in checks if item['name'] == 'stdlib-thread-use'), None)
    if not check or check['exit'] or '-c' not in check['command']:
        raise SystemExit('Audited Xbox PPC32 frontend command unavailable or blocked.')
    flags = check['command'][:check['command'].index('-c')]
    # Source .h files are unmodified, staged to avoid requiring Windows symlink support.
    stage = ROOT / 'out/webkit-platform/stage.json'
    if not stage.is_file():
        raise SystemExit('Xbox WTF platform stage missing.')
    vfs = Path(json.loads(stage.read_text(encoding='utf-8'))['clangVFSOverlay'])
    if not vfs.is_file():
        raise SystemExit('Xbox VFS overlay missing.')
    # JSC headers are already faithfully exported in include/JavaScriptCore.
    # Also adding each JSC source subdirectory would mix identical physical
    # and copied headers (many have #pragma once), causing ODR/redefinition
    # failures in LLIntOffsetsExtractor.cpp.
    include = [
        DERIVED, DERIVED / 'include', DERIVED / 'include/JavaScriptCore',
        ROOT / 'out/webkit-platform/include', WPE / 'WTF', WPE / 'WTF/icu', WPE / 'bmalloc',
    ]
    simde_vfs = stage_simde_fenv_overlay()
    flags += [
        # Extractors contain very large constant tables, not runtime code.
        # -O0 avoids multi-minute optimizer passes / memory pressure.
        '-ivfsoverlay', str(vfs), '-ivfsoverlay', str(simde_vfs), '-O0', '-DNDEBUG',
        '-DRELEASE_WITHOUT_OPTIMIZATIONS=1',
        '-fno-function-sections', '-fno-data-sections',
        '-DSTATICALLY_LINKED_WITH_WTF=1',
        '-DSTATICALLY_LINKED_WITH_JavaScriptCore=1',
        '-DUSE_SYSTEM_MALLOC=1', '-DENABLE_C_LOOP=1', '-DENABLE_JIT=0',
        '-DENABLE_WEBASSEMBLY=0', '-DENABLE_WEBASSEMBLY_BBQJIT=0',
        '-DENABLE_SAMPLING_PROFILER=0',
        '-include', str(ROOT / 'platform/xbox360/icu/icu_xbox_config.h'),
        *(('-I' + str(p)) for p in include),
    ]
    settings = OBJDIR / 'LLIntSettingsExtractor.obj'
    offsets = OBJDIR / 'LLIntOffsetsExtractor.obj'
    prepare = ROOT / 'tools/build/prepare-jsc-llint-codegen.py'
    # The very first subprocess uses DERIVED as cwd. On a clean Windows
    # checkout this directory does not exist yet, so CreateProcess fails
    # with WinError 267 before prepare-jsc-llint-codegen.py can create it.
    DERIVED.mkdir(parents=True, exist_ok=True)
    run('prepare-upstream', [sys.executable, prepare])
    run('stage-headers', [sys.executable, ROOT / 'tools/build/stage-jsc-target-headers.py'])
    run('settings', [*flags, '-c', JSC / 'llint/LLIntSettingsExtractor.cpp', '-o', settings])
    if not target_xbox_object(settings):
        raise SystemExit('Settings object must be Xbox PPCBE COFF (machine 0x01F2); foreign PPC ELF ABI rejected.')
    run('derive-offsets', [sys.executable, prepare, '--settings-object', settings])
    run('offsets', [*flags, '-c', JSC / 'llint/LLIntOffsetsExtractor.cpp', '-o', offsets])
    if not target_xbox_object(offsets):
        raise SystemExit('Offsets object must be Xbox PPCBE COFF (machine 0x01F2); foreign PPC ELF ABI rejected.')
    run('derive-assembly', [sys.executable, prepare, '--settings-object', settings, '--offsets-object', offsets])
    assembly = DERIVED / 'LLIntAssembly.h'
    if not assembly.is_file() or assembly.stat().st_size < 10000:
        raise SystemExit('Real CLoop assembly not generated.')
    if args.extractors_only:
        print('Target settings, offsets and assembly prepared; CLoop object belongs to the full VM support build.')
        return
    # This is the actual 4 MiB upstream LLInt CLoop translation unit.  Its
    # build is required for the next XEX gate, but the object is not linked
    # until the full JSC VM/GC and ~180 slow paths have been supplied.
    cloop = OBJDIR / 'LowLevelInterpreter.obj'
    run('cloop', [*flags, '-c', JSC / 'llint/LowLevelInterpreter.cpp', '-o', cloop])
    if not target_xbox_object(cloop) or cloop.stat().st_size < 65536:
        raise SystemExit('Actual LLInt CLoop object missing, too small, or not Xbox PPCBE COFF.')
    import hashlib
    report_out = ROOT / 'out/jsc-smoke-device/target-cloop.json'
    report_out.write_text(json.dumps({
        'status': 'target CLoop object built, NOT JavaScript execution',
        'abi': 'PPCBE COFF/Xbox audited clang',
        'settingsObjectSHA256': hashlib.sha256(settings.read_bytes()).hexdigest(),
        'offsetsObjectSHA256': hashlib.sha256(offsets.read_bytes()).hexdigest(),
        'cloopObjectSHA256': hashlib.sha256(cloop.read_bytes()).hexdigest(),
        'assemblySHA256': hashlib.sha256(assembly.read_bytes()).hexdigest(),
        'assemblyBytes': assembly.stat().st_size,
        'cloopObjectBytes': cloop.stat().st_size,
    }, indent=2) + '\n', encoding='utf-8')
    print('TARGET CLoop object compiled (NOT linked or executed):', cloop)
    print('REPORT:', report_out)


if __name__ == '__main__':
    main()
