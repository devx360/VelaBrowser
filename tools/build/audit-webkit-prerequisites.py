"""Read-only WebKit source audit and Xbox compile probes; does not build WebKit.

Exit 1 means prerequisites are missing, not that a browser build was attempted.
Generated inputs, diagnostics and JSON remain under out/webkit-prerequisites.
"""
from pathlib import Path
import argparse
import hashlib
import json
import os
import subprocess

ROOT = Path(__file__).resolve().parents[2]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, default=ROOT / 'third_party/wpewebkit')
    parser.add_argument('--modern-runtime', action='store_true', help='Audit the separate libc++20 WPE candidate.')
    parser.add_argument('--toolchain', type=Path, default=Path(os.environ.get(
        'XC_TOOLCHAIN', ROOT / 'toolchain/build-msvc-clean/bin')))
    parser.add_argument('--xdk', type=Path, default=Path(os.environ.get(
        'XEDK', r'C:\Program Files (x86)\Microsoft Xbox 360 SDK')))
    args = parser.parse_args()
    source = args.source.resolve()
    out = ROOT / ('out/webkit-prerequisites-libcxx20' if args.modern_runtime else 'out/webkit-prerequisites')
    out.mkdir(parents=True, exist_ok=True)
    inputs = ['Source/cmake/OptionsCommon.cmake', 'Source/cmake/OptionsWPE.cmake',
              'Source/cmake/OptionsJSCOnly.cmake', 'Source/WTF/wtf/PlatformCPU.h',
              'Source/WTF/wtf/PlatformUse.h', 'Source/WTF/wtf/PlatformEnable.h']
    hashes = {p: hashlib.sha256((source / p).read_bytes()).hexdigest() for p in inputs}
    clang = args.toolchain / 'clang.exe'
    version = subprocess.check_output([clang, '--version'], text=True)
    resource = subprocess.check_output([clang, '-print-resource-dir'], text=True).strip()
    base = [str(clang), '--config=' + str(ROOT / 'tools/build/xbox360-clang.cfg'),
            '-std=c++23', '-ffreestanding', '-nostdinc', '-O2']
    headers = ['-isystem', resource + '/include', '-isystem', str(args.xdk / 'include/xbox'),
               '-I' + str(ROOT / 'third_party/libcxx-xbox/include'), '-D_WIN32', '-D_XBOX',
               '-fms-extensions', '-fshort-wchar', '-DOPENSSL_XBOX360',
               '-D_LIBCPP_NO_VCRUNTIME', '-D_LIBCPP_DISABLE_VISIBILITY_ANNOTATIONS',
               '-I' + str(ROOT / 'platform/xbox360/crypto'), '-ferror-limit=5']
    probes = {
        'cpp23-frontend': ([], '''
template<class T> concept Addable = requires(T value) { value + value; };
consteval int twice(int value) { return value * 2; }
static_assert(Addable<int> && twice(21) == 42);
static_assert(sizeof(void*) == 4);
static_assert(__BYTE_ORDER__ == __ORDER_BIG_ENDIAN__);
extern "C" int webkit_frontend_probe(int value) { return value + twice(21); }
'''),
        # Isolated include deliberately audits CPU detection before any Xbox overrides.
        'wtf-cpu-detection': (['-I' + str(source / 'Source/WTF')], '''
#define WTF_PLATFORM_GUARD_AGAINST_INDIRECT_INCLUSION 1
#include <wtf/PlatformCPU.h>
#if !CPU(PPC) || !CPU(KNOWN) || !CPU(BIG_ENDIAN) || CPU(ADDRESS64)
#error WebKit CPU detection does not match Xbox PPC32 big-endian
#endif
'''),
    }
    if args.modern_runtime:
        headers = [arg.replace('libcxx-xbox', 'libcxx20-xbox') for arg in headers
                   if arg not in ('-DOPENSSL_XBOX360', '-D_LIBCPP_NO_VCRUNTIME',
                                  '-D_LIBCPP_DISABLE_VISIBILITY_ANNOTATIONS')]
        headers += [
            '-DXC_WPE_RUNTIME',
            '-I' + str(ROOT / 'platform/xbox360/runtime/c_headers'),
            '-I' + str(ROOT / 'platform/xbox360/runtime'),
        ]
        overlay = ROOT / 'out/webkit-platform/include'
        if (overlay / 'wtf/PlatformCPU.h').is_file():
            flags, text = probes['wtf-cpu-detection']
            probes['wtf-cpu-detection'] = (['-I' + str(overlay)] + flags, text)
            vfs = ROOT / 'out/webkit-platform/bmalloc-xbox-vfs.json'
            if vfs.is_file():
                probes['stdlib-cmath'] = (headers, r'''
#include <cmath>
#ifndef FP_NAN
#error Xbox C99 math compatibility is missing FP_NAN
#endif
#ifndef FP_INFINITE
#error Xbox C99 math compatibility is missing FP_INFINITE
#endif
#ifndef FP_NORMAL
#error Xbox C99 math compatibility is missing FP_NORMAL
#endif
#ifndef FP_SUBNORMAL
#error Xbox C99 math compatibility is missing FP_SUBNORMAL
#endif
#ifndef FP_ZERO
#error Xbox C99 math compatibility is missing FP_ZERO
#endif
#ifndef INFINITY
#error Xbox C99 math compatibility is missing INFINITY
#endif
#ifndef NAN
#error Xbox C99 math compatibility is missing NAN
#endif
static_assert(FP_NAN != FP_INFINITE);
static_assert(FP_INFINITE != FP_NORMAL);
static_assert(FP_NORMAL != FP_SUBNORMAL);
static_assert(FP_SUBNORMAL != FP_ZERO);
int xbox_cmath_probe(double value)
{
    int category = std::fpclassify(value);
    bool finite = std::isfinite(value);
    bool nan = std::isnan(value);
    bool negative = std::signbit(value);
    double magnitude = std::sqrt(value * value);
    // The Xbox XDK injects classic float/long-double overloads into the
    // global namespace. Verify that the libc++ Xbox profile restores the
    // mixed/integral promotion overloads that upstream <cmath> expects.
    double mixedGlobal = ::fmod(value, 2.0f) + ::atan2(value, 2.0f) + ::pow(2, value);
    double mixedStd = std::fmod(value, 2.0f) + std::atan2(value, 2.0f) + std::pow(2, value);
    double integral = ::sqrt(4) + ::ceil(4) + ::acos(1) + std::truncf(static_cast<float>(value));
    return category + static_cast<int>(finite) + static_cast<int>(nan) + static_cast<int>(negative)
        + static_cast<int>(magnitude != 0.0) + static_cast<int>(mixedGlobal != 0.0)
        + static_cast<int>(mixedStd != 0.0) + static_cast<int>(integral != 0.0);
}
''')
                probes['bmalloc-vm-xbox'] = (headers + [
                    '-ivfsoverlay', str(vfs),
                    '-DNDEBUG', '-DBUILDING_JSCONLY=1', '-DUSE_SYSTEM_MALLOC=1',
                    '-I' + str(source / 'Source/bmalloc'),
                    '-I' + str(source / 'Source/WTF'),
                ], '''
#include <bmalloc/VMAllocate.h>
#if !BOS(XBOX360) || BOS(WINDOWS)
#error bmalloc VMAllocate selected the wrong Xbox platform branch
#endif
static_assert(sizeof(void*) == 4);
void bmalloc_vm_compile_probe()
{
    size_t page = bmalloc::vmPageSize();
    void* memory = bmalloc::tryVMAllocate(page);
    if (memory)
        bmalloc::vmDeallocate(memory, page);
}
''')
                probes['wtf-threading-primitives'] = (headers + [
                    '-ivfsoverlay', str(vfs),
                    '-DNDEBUG', '-DBUILDING_WTF=1', '-DSTATICALLY_LINKED_WITH_WTF=1',
                    '-DUSE_SYSTEM_MALLOC=1', '-DENABLE_C_LOOP=1',
                    '-I' + str(overlay),
                    '-I' + str(source / 'Source/WTF'),
                    '-I' + str(source / 'Source/bmalloc'),
                ], '''
#include <wtf/ThreadingPrimitives.h>
#if !OS(XBOX360) || OS(WINDOWS) || USE(PTHREADS)
#error WTF threading primitives selected the wrong Xbox platform branch
#endif
static_assert(sizeof(WTF::PlatformMutex) == sizeof(void*));
static_assert(sizeof(WTF::PlatformCondition) == sizeof(void*));
static_assert(sizeof(WTF::ThreadSpecificKey) == sizeof(unsigned long));
void wtf_threading_compile_probe(WTF::Mutex& mutex, WTF::ThreadCondition& condition, WTF::ThreadSpecificKey key)
{
    mutex.lock();
    condition.signal();
    WTF::threadSpecificSet(key, nullptr);
    (void)WTF::threadSpecificGet(key);
    mutex.unlock();
}
''')
    for header, include_name, expression in (
        ('inttypes', 'inttypes.h', '''
#ifndef PRIu64
#error Xbox inttypes compatibility header is missing PRIu64
#endif
#ifndef PRIxPTR
#error Xbox inttypes compatibility header is missing PRIxPTR
#endif
static_assert(sizeof(intmax_t) == 8);
static_assert(sizeof(uintmax_t) == 8);
static_assert(sizeof(uintptr_t) == sizeof(void*));
'''),
        ('expected', 'expected', 'std::expected<int, int> value(42);'),
        ('span', 'span', 'std::span<int> value;'),
        ('bit', 'bit', 'static_assert(std::endian::native == std::endian::big);'),
        ('atomic', 'atomic', 'std::atomic<unsigned> value(0);'),
        ('thread', 'thread', 'std::thread::id value;'),
    ):
        probes['stdlib-' + header] = (headers, '#include <' + include_name + '>\n' + expression + '\n')
    if args.modern_runtime:
        probes['stdlib-thread-use'] = (headers, '''
#include <thread>
#include <mutex>
#include <condition_variable>
void runtime_probe(std::mutex &m, std::condition_variable &cv, bool &ready) {
    std::thread t([&] { std::lock_guard<std::mutex> lock(m); ready = true; cv.notify_one(); });
    { std::unique_lock<std::mutex> lock(m); cv.wait(lock, [&] { return ready; }); }
    t.join();
}
''')
    results = []
    for name, (extra, text) in probes.items():
        path = out / (name + '.cpp')
        path.write_text(text, encoding='utf-8')
        command = base + extra + ['-c', str(path), '-o', str(out / (name + '.obj'))]
        result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        (out / (name + '.log')).write_bytes(result.stdout)
        results.append(dict(name=name, exit=result.returncode, command=command))
        print(name + ': ' + ('PASS' if not result.returncode else 'BLOCKED'), flush=True)
        if result.returncode and result.stdout:
            print(result.stdout.decode(errors='replace').rstrip(), flush=True)
    if args.modern_runtime:
        for name in ('mutex.cpp', 'mutex_destructor.cpp', 'condition_variable.cpp',
                     'condition_variable_destructor.cpp', 'thread.cpp'):
            path = ROOT / 'third_party/libcxx20-upstream/src' / name
            command = base + headers + ['-D_LIBCPP_BUILDING_LIBRARY', '-c', str(path),
                                       '-o', str(out / (name + '.obj'))]
            result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            (out / (name + '.log')).write_bytes(result.stdout)
            results.append(dict(name=name, exit=result.returncode, command=command))
            print(name + ': ' + ('PASS' if not result.returncode else 'BLOCKED'), flush=True)
            if result.returncode and result.stdout:
                print(result.stdout.decode(errors='replace').rstrip(), flush=True)
    report = dict(source=str(source), compiler=version, sourceHashes=hashes, checks=results,
                  scope='Compile only; no link, runtime, JSC execution or full WebKit build validated.')
    (out / 'report.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print('Report: ' + str(out / 'report.json'))
    return int(any(r['exit'] for r in results))


if __name__ == '__main__':
    raise SystemExit(main())
