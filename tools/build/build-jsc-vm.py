"""Compile the real Xbox JSC VM dependency closure; never substitute test stubs.

This developer entry point produces objects/diagnostics only until the complete
engine links. It deliberately has no XEX output for a partial engine.
"""
from __future__ import annotations
import argparse
import concurrent.futures
import hashlib
import json
import os
from pathlib import Path
import subprocess
import difflib
import re
import sys

ROOT = Path(__file__).resolve().parents[2]
WPE = ROOT / 'third_party/wpewebkit'
JSC = WPE / 'Source/JavaScriptCore'
OUT = ROOT / 'out/jsc-vm'
DERIVED = ROOT / 'out/jsc-smoke-device/derived'
SOURCE_OVERRIDES = {}
PRIVATE_TABLE_HEADERS = {
    'parser/LexerUnicodeProperties.cpp': DERIVED / 'LexerUnicodePropertyTables.h',
    'yarr/YarrUnicodeProperties.cpp': DERIVED / 'yarr/UnicodePatternTables.h',
}

INITIAL = [
    'API/JSBase.cpp', 'API/JSContextRef.cpp', 'API/JSStringRef.cpp',
    'API/JSValueRef.cpp', 'runtime/InitializeThreading.cpp', 'runtime/VM.cpp',
    'heap/Heap.cpp', 'interpreter/Interpreter.cpp',
    'bytecompiler/BytecodeGenerator.cpp', 'parser/Parser.cpp',
    'llint/LLIntData.cpp', 'llint/LLIntSlowPaths.cpp',
    'runtime/CommonSlowPaths.cpp',
]
SUPPORT = [
    'Xbox/jsc_evaluation_bridge.cpp', 'Xbox/jsc_icu_data.cpp',
    'Xbox/wtf_file_xbox360.cpp', 'Xbox/wtf_process_xbox360.cpp',
    'Xbox/os_allocator_xbox360.cpp', 'Xbox/wtf_threading_primitives_xbox360.cpp',
    'Runtime/bmalloc_heap.cpp', 'Runtime/runtime_support.cpp', 'Runtime/math_ppc.cpp',
    'llint/LowLevelInterpreter.cpp',
    *('Libcxx/' + name + '.cpp' for name in (
        'string', 'mutex', 'mutex_destructor', 'condition_variable', 'condition_variable_destructor',
        'thread', 'call_once', 'future', 'memory', 'system_error', 'stdexcept', 'error_category', 'algorithm', 'hash')),
    *('Bmalloc/' + name + '.cpp' for name in (
        'bmalloc', 'SystemHeap', 'Environment', 'Gigacage', 'HeapKind', 'Logging',
        'Mutex', 'VMAllocate', 'CryptoRandom', 'TZoneHeap', 'TZoneHeapManager')),
    *('Cxxabi/' + name + '.cpp' for name in (
        'private_typeinfo', 'stdlib_typeinfo', 'abort_message', 'cxa_aux_runtime')),
    'ICU/stubdata/stubdata.cpp',
    *('Libm/' + name + '.c' for name in (
        'acosh', 'acoshf', 'asinh', 'asinhf', 'atanh', 'atanhf', 'cbrt', 'cbrtf',
        'expm1', 'expm1f', 'log1p', 'log1pf', 'log2', 'log2f', 'log2_data', 'log2f_data',
        'nextafter', 'round', 'trunc', 'fmax', '__math_divzero', '__math_divzerof',
        '__math_invalid', '__math_invalidf')),
]


def configuration():
    candidates = [ROOT / ('out/jsc-smoke-device/logs/' + name + '.command.json') for name in ('cloop', 'offsets')]
    candidates = [path for path in candidates if path.is_file()]
    if not candidates:
        raise SystemExit('Prepare the Xbox target headers/offsets with compile-jsc-llint-target-offsets.py first.')
    # Extractor-only preparation may be newer than an earlier CLoop gate.
    command = max(candidates, key=lambda path: path.stat().st_mtime_ns)
    flags = json.loads(command.read_text(encoding='utf-8'))
    flags = flags[:flags.index('-c')]
    # The exported headers and source-local includes must share physical
    # identity: #pragma once cannot deduplicate independent file copies.
    manifest = json.loads((DERIVED / 'jsc-header-exports.json').read_text())
    vfs = OUT / 'jsc-headers-vfs.json'
    roots = []
    for record in manifest['headers']:
        roots.append({'type': 'file',
            'name': (DERIVED / 'include/JavaScriptCore' / record['name']).as_posix(),
            'external-contents': (JSC / record['source']).as_posix()})
    # Inspector headers are generated after the original source-header export.
    # Alias them to their real files rather than making duplicate copies.
    for header in (DERIVED / 'inspector').glob('*.h'):
        roots.append({'type': 'file',
            'name': (DERIVED / 'include/JavaScriptCore' / header.name).as_posix(),
            'external-contents': header.as_posix()})
    source = JSC / 'API/JSBase.cpp'
    original = source.read_text(encoding='utf-8')
    before = '#if !OS(DARWIN) && !OS(WINDOWS)\nbool JSConfigureSignalForGC'
    if original.count(before) != 1:
        raise RuntimeError('JSBase signal API patch context changed')
    edited = original.replace(before, '#if USE(PTHREADS) && !OS(DARWIN)\nbool JSConfigureSignalForGC')
    staged = OUT / 'JSBase.cpp'
    if not staged.exists() or staged.read_text(encoding='utf-8') != edited:
        staged.write_text(edited, encoding='utf-8')
    (ROOT / 'patches/webkit/xbox360-jsc-signal-api.patch').write_text(''.join(difflib.unified_diff(
        original.splitlines(True), edited.splitlines(True),
        fromfile='a/Source/JavaScriptCore/API/JSBase.cpp', tofile='b/Source/JavaScriptCore/API/JSBase.cpp')), encoding='utf-8')
    roots.append({'type': 'file', 'name': source.as_posix(), 'external-contents': staged.as_posix(), 'use-external-name': False})
    source = JSC / 'runtime/Options.cpp'
    original = source.read_text(encoding='utf-8')
    before = '#if OS(WINDOWS)\n// FIXME: Use equalLettersIgnoringASCIICase.'
    if original.count(before) != 1:
        raise RuntimeError('Options case comparison patch context changed')
    edited = original.replace(before, '#if OS(WINDOWS) || OS(XBOX360)\n// FIXME: Use equalLettersIgnoringASCIICase.')
    target = OUT / 'xbox-Options.cpp'
    if not target.exists() or target.read_text(encoding='utf-8') != edited:
        target.write_text(edited, encoding='utf-8')
    roots.append({'type': 'file', 'name': source.as_posix(), 'external-contents': target.as_posix(), 'use-external-name': False})
    (ROOT / 'patches/webkit/xbox360-jsc-options.patch').write_text(''.join(difflib.unified_diff(
        original.splitlines(True), edited.splitlines(True), fromfile='a/Source/JavaScriptCore/runtime/Options.cpp',
        tofile='b/Source/JavaScriptCore/runtime/Options.cpp')), encoding='utf-8')
    source = JSC / 'runtime/LiteralParser.cpp'
    original = source.read_text(encoding='utf-8')
    edited = original
    before = '            using UnsignedType = SameSizeUnsignedInteger<CharType>;'
    if edited.count(before) != 2:
        raise RuntimeError('LiteralParser vector scan declarations changed')
    edited = edited.replace(before, '#if !OS(XBOX360)\n' + before)
    before = '            auto scalarMatch ='
    if edited.count(before) != 2:
        raise RuntimeError('LiteralParser scalar scan predicates changed')
    edited = edited.replace(before, '#endif\n' + before)
    before = '            m_ptr = SIMD::find(std::span { m_ptr, m_end }, vectorMatch, scalarMatch);'
    if edited.count(before) != 2:
        raise RuntimeError('LiteralParser scan dispatch changed')
    edited = edited.replace(before,
        '#if OS(XBOX360)\n'
        '            // Use the exact upstream scalar predicate. Emulated NEON\n'
        '            // force-inlining at -O0 otherwise creates enormous frames.\n'
        '            while (m_ptr < m_end && !scalarMatch(*m_ptr))\n'
        '                ++m_ptr;\n'
        '#else\n' + before + '\n#endif')
    target = OUT / 'xbox-LiteralParser.cpp'
    if not target.exists() or target.read_text(encoding='utf-8') != edited:
        target.write_text(edited, encoding='utf-8')
    roots.append({'type': 'file', 'name': source.as_posix(), 'external-contents': target.as_posix(), 'use-external-name': False})
    (ROOT / 'patches/webkit/xbox360-jsc-literal-scalar-scan.patch').write_text(''.join(difflib.unified_diff(
        original.splitlines(True), edited.splitlines(True), fromfile='a/Source/JavaScriptCore/runtime/LiteralParser.cpp',
        tofile='b/Source/JavaScriptCore/runtime/LiteralParser.cpp')), encoding='utf-8')
    # Additional WTF runtime integrations, isolated from the green device gates.
    wtf_edits = {
        'SafeStrerror.cpp': [('#if OS(WINDOWS)\n    strerror_s', '#if OS(WINDOWS) || OS(XBOX360)\n    strerror_s', 1)],
        'Lock.cpp': [
            ('#else\n#include <unistd.h>', '#elif OS(XBOX360)\n#include "thread_api.h"\n#else\n#include <unistd.h>', 1),
            ('#else\n        ::sleep(1);', '#elif OS(XBOX360)\n        xc_rt_sleep_ns(1000000000LL);\n#else\n        ::sleep(1);', 1)],
        # libc++ localization/iostream support is intentionally disabled. Keep
        # all 128-bit arithmetic and WTF PrintStream formatting; omit only the
        # optional std::ostream overloads instead of inventing stream behavior.
        'Int128.cpp': [
            ('namespace {\n\nstatic std::string UInt128ToFormattedString', '#if !OS(XBOX360)\nnamespace {\n\nstatic std::string UInt128ToFormattedString', 1),
            ('namespace {\n\nstatic UInt128Impl NODELETE UnsignedAbsoluteValue', '#endif\nnamespace {\n\nstatic UInt128Impl NODELETE UnsignedAbsoluteValue', 1),
            ('std::ostream& operator<<(std::ostream& os, Int128Impl v) {', '#if !OS(XBOX360)\nstd::ostream& operator<<(std::ostream& os, Int128Impl v) {', 1),
            ('void printInternal(PrintStream& out, UInt128 value)', '#endif\nvoid printInternal(PrintStream& out, UInt128 value)', 1)],
        'FileHandle.h': [('#elif OS(UNIX)\n#include <sys/types.h>', '#elif OS(UNIX) || OS(XBOX360)\n#include <sys/types.h>', 1)],
        'FileSystem.cpp': [
            ('#if !OS(WINDOWS)\n#include <fcntl.h>', '#if OS(UNIX)\n#include <fcntl.h>', 1),
            ('    auto* map = mappedFileData.mutableSpan().data();\n#if OS(WINDOWS)',
             '#if OS(XBOX360)\n    UNUSED_PARAM(mappedFileData);\n    UNUSED_PARAM(bytesSize);\n    RELEASE_ASSERT_NOT_REACHED(); // Shared file mappings are not supported by the Xbox backend.\n#else\n    auto* map = mappedFileData.mutableSpan().data();\n#if OS(WINDOWS)', 1),
            ('    msync(map, bytesSize, MS_ASYNC);\n#endif', '    msync(map, bytesSize, MS_ASYNC);\n#endif\n#endif', 1)],
        'MappedFileData.h': [
            ('#include <wtf/Forward.h>', '#include <wtf/Forward.h>\n#if OS(XBOX360)\n#include <wtf/Vector.h>\n#endif', 1),
            ('#if HAVE(MMAP)\n    explicit MappedFileData', '#if OS(XBOX360)\n    explicit MappedFileData(Vector<uint8_t>&& data) : m_xboxData(WTF::move(data)), m_isValid(true) { }\n    size_t size() const { return m_xboxData.size(); }\n    std::span<const uint8_t> span() const { return m_xboxData.span(); }\n    std::span<uint8_t> mutableSpan() { return m_xboxData.mutableSpan(); }\n#elif HAVE(MMAP)\n    explicit MappedFileData', 1),
            ('private:\n#if HAVE(MMAP)', 'private:\n#if OS(XBOX360)\n    Vector<uint8_t> m_xboxData;\n#elif HAVE(MMAP)', 1)],
        'DateMath.cpp': [
            ('    localtime_s(localTime, localTM);', '#if OS(XBOX360)\n    localtime_s(localTM, localTime);\n#else\n    localtime_s(localTime, localTM);\n#endif', 1)],
        'GregorianDateTime.cpp': [
            ('    localtime_s(&localTime, &localTM);', '#if OS(XBOX360)\n    localtime_s(&localTM, &localTime);\n#else\n    localtime_s(&localTime, &localTM);\n#endif', 1)],
        'RandomDevice.h': [
            ('OS(DARWIN) || OS(FUCHSIA) || OS(WINDOWS)', 'OS(DARWIN) || OS(FUCHSIA) || OS(WINDOWS) || OS(XBOX360)', 2)],
        'Threading.cpp': [
            ('#include <bmalloc/pas_process.h>', '#if BENABLE(LIBPAS)\n#include <bmalloc/pas_process.h>\n#endif', 1),
            ('    if (pas_process_is_shutting_down())\n        return;', '#if BENABLE(LIBPAS)\n    if (pas_process_is_shutting_down())\n        return;\n#endif', 1)],
    }
    for relative, edits in wtf_edits.items():
        original_path = WPE / 'Source/WTF/wtf' / relative
        original_text = original_path.read_text(encoding='utf-8')
        contents = original_text
        for before, after, expected in edits:
            if contents.count(before) != expected:
                raise RuntimeError(f'WTF runtime patch mismatch: {relative}')
            contents = contents.replace(before, after)
        target = OUT / ('wtf-' + relative)
        if not target.exists() or target.read_text(encoding='utf-8') != contents:
            target.write_text(contents, encoding='utf-8')
        roots.append({'type': 'file', 'name': original_path.as_posix(), 'external-contents': target.as_posix(), 'use-external-name': False})
        (ROOT / 'patches/webkit' / ('xbox360-vm-' + relative + '.patch')).write_text(''.join(difflib.unified_diff(
            original_text.splitlines(True), contents.splitlines(True), fromfile='a/Source/WTF/wtf/' + relative,
            tofile='b/Source/WTF/wtf/' + relative)), encoding='utf-8')
    # Aligned allocations cannot be paired with CRT free on Xbox. Route the
    # complete bmalloc system-heap family through one ownership domain.
    for relative in ('bmalloc.h', 'bmalloc.cpp', 'SystemHeap.cpp'):
        source = WPE / 'Source/bmalloc/bmalloc' / relative
        original = source.read_text(encoding='utf-8')
        edited = original
        for before, after in (('::aligned_alloc(', '::xc_bmalloc_aligned('),
                              ('::malloc(', '::xc_bmalloc_alloc('),
                              ('::calloc(', '::xc_bmalloc_zero('),
                              ('::realloc(', '::xc_bmalloc_realloc('),
                              ('::free(', '::xc_bmalloc_free(')):
            edited = re.sub(r'(?<![A-Za-z0-9_:])' + re.escape(before), lambda match: after, edited)
        edited = '#include "bmalloc_heap.h"\n' + edited
        target = OUT / ('xbox-' + relative)
        if not target.exists() or target.read_text(encoding='utf-8') != edited:
            target.write_text(edited, encoding='utf-8')
        roots.append({'type': 'file', 'name': source.as_posix(), 'external-contents': target.as_posix(), 'use-external-name': False})
        (ROOT / 'patches/webkit' / ('xbox360-vm-' + relative + '.patch')).write_text(''.join(difflib.unified_diff(
            original.splitlines(True), edited.splitlines(True), fromfile='a/Source/bmalloc/bmalloc/' + relative,
            tofile='b/Source/bmalloc/bmalloc/' + relative)), encoding='utf-8')
    source = WPE / 'Source/bmalloc/bmalloc/SpinBackoff.h'
    original = source.read_text(encoding='utf-8')
    edited = original.replace('#include "BPlatform.h"', '#include "BPlatform.h"\n#if BOS(XBOX360)\n#include "thread_api.h"\n#endif')
    before = '#else\n        struct timespec minimalSleep'
    if edited.count(before) != 1:
        raise RuntimeError('Bmalloc spin/yield context changed')
    edited = edited.replace(before, '#elif BOS(XBOX360)\n        xc_rt_yield();\n#else\n        struct timespec minimalSleep')
    target = OUT / 'xbox-SpinBackoff.h'
    if not target.exists() or target.read_text(encoding='utf-8') != edited:
        target.write_text(edited, encoding='utf-8')
    roots.append({'type': 'file', 'name': source.as_posix(), 'external-contents': target.as_posix(), 'use-external-name': False})
    (ROOT / 'patches/webkit/xbox360-vm-SpinBackoff.h.patch').write_text(''.join(difflib.unified_diff(
        original.splitlines(True), edited.splitlines(True), fromfile='a/Source/bmalloc/bmalloc/SpinBackoff.h',
        tofile='b/Source/bmalloc/bmalloc/SpinBackoff.h')), encoding='utf-8')
    icu_putil = ROOT / 'out/icu74-source/icu/source/common/putil.cpp'
    if icu_putil.is_file():
        original = icu_putil.read_text(encoding='utf-8')
        before = '#if !U_PLATFORM_USES_ONLY_WIN32_API\n#include <sys/time.h>'
        if original.count(before) != 1:
            raise RuntimeError('ICU non-POSIX include context changed')
        edited = original.replace(before, '#if U_PLATFORM_IMPLEMENTS_POSIX\n#include <sys/time.h>')
        before = '#if U_PLATFORM_USES_ONLY_WIN32_API || U_PLATFORM == U_PF_OS400\n#   undef U_POSIX_LOCALE'
        if edited.count(before) != 1:
            raise RuntimeError('ICU POSIX locale selection context changed')
        edited = edited.replace(before, '#if U_PLATFORM_USES_ONLY_WIN32_API || U_PLATFORM == U_PF_OS400 || defined(_XBOX)\n#   undef U_POSIX_LOCALE')
        before = 'uprv_getDefaultLocaleID()\n{\n#if U_POSIX_LOCALE'
        if edited.count(before) != 1:
            raise RuntimeError('ICU native locale entry point context changed')
        edited = edited.replace(before, 'uprv_getDefaultLocaleID()\n{\n#if defined(_XBOX)\n    return xc_runtime_default_locale();\n#elif U_POSIX_LOCALE')
        edited = edited.replace('#include "unicode/platform.h"', '#include "unicode/platform.h"\n#if defined(_XBOX)\n#include "locale_api.h"\n#endif', 1)
        target = OUT / 'icu-putil.cpp'
        if not target.exists() or target.read_text(encoding='utf-8') != edited:
            target.write_text(edited, encoding='utf-8')
        roots.append({'type': 'file', 'name': icu_putil.as_posix(), 'external-contents': target.as_posix(), 'use-external-name': False})
        (ROOT / 'patches/webkit/xbox360-icu-putil.patch').write_text(''.join(difflib.unified_diff(
            original.splitlines(True), edited.splitlines(True), fromfile='a/icu/source/common/putil.cpp',
            tofile='b/icu/source/common/putil.cpp')), encoding='utf-8')
    # The engine needs basic_string's real exported implementation. Numeric
    # std::sto*/to_string helpers additionally require an unported C99 CRT
    # conversion surface; omit those exports rather than approximate parsing.
    # JSC and ICU use their own numeric conversion implementations.
    source = ROOT / 'third_party/libcxx20-upstream/src/string.cpp'
    original = source.read_text(encoding='utf-8')
    before = 'template string operator+ <char, char_traits<char>, allocator<char>>(char const*, string const&);\n\nnamespace {'
    if original.count(before) != 1 or original.count('_LIBCPP_END_NAMESPACE_STD') != 1:
        raise RuntimeError('libc++ string export layout changed')
    edited = original.replace(before, before.replace('\n\nnamespace {', '\n\n#if !defined(_XBOX)\nnamespace {'))
    edited = edited.replace('_LIBCPP_END_NAMESPACE_STD', '#endif // Numeric string conversion exports remain unavailable on Xbox.\n_LIBCPP_END_NAMESPACE_STD')
    target = OUT / 'libcxx-string.cpp'
    if not target.exists() or target.read_text(encoding='utf-8') != edited:
        target.write_text(edited, encoding='utf-8')
    roots.append({'type': 'file', 'name': source.as_posix(), 'external-contents': target.as_posix(), 'use-external-name': False})
    (ROOT / 'patches/webkit/xbox360-libcxx-string-core.patch').write_text(''.join(difflib.unified_diff(
        original.splitlines(True), edited.splitlines(True), fromfile='a/libcxx/src/string.cpp',
        tofile='b/libcxx/src/string.cpp')), encoding='utf-8')
    vfs_contents = json.dumps({'version': 0, 'roots': roots}, indent=2)
    if not vfs.exists() or vfs.read_text(encoding='utf-8') != vfs_contents:
        vfs.write_text(vfs_contents, encoding='utf-8')
    SOURCE_OVERRIDES.clear()
    SOURCE_OVERRIDES.update((os.path.normcase(str(Path(item['name']))), Path(item['external-contents']))
                            for item in roots if Path(item['name']).suffix in ('.cpp', '.cc'))
    return flags + ['-ivfsoverlay', str(vfs), '-Wno-ignored-attributes',
        '-DHAVE_STD_FILESYSTEM=0', '-DHAVE_STD_EXPERIMENTAL_FILESYSTEM=0',
        '-include', str(ROOT / 'platform/xbox360/runtime/c99_api.h'), '-I' + str(JSC),
        '-I' + str(DERIVED / 'inspector'), '-I' + str(DERIVED / 'yarr')]


def compile_one(source, flags, header_stamp):
    if source.startswith('WTF/'):
        relative = source[4:]
        path = ROOT / 'out/webkit-platform/source/wtf' / relative
        if not path.is_file():
            path = WPE / 'Source/WTF/wtf' / relative
        flags = [flags[0], '-iquote', str(WPE / 'Source/WTF'), *flags[1:]]
        replacements = {'CurrentTime.cpp': 'wtf_current_time_xbox360.cpp', 'RandomDevice.cpp': 'wtf_random_xbox360.cpp',
                        'generic/MainThreadGeneric.cpp': 'wtf_main_thread_xbox360.cpp'}
        if relative in replacements:
            path = ROOT / 'platform/xbox360/webkit' / replacements[relative]
    elif source.startswith('Xbox/'):
        path = ROOT / 'platform/xbox360/webkit' / source[5:]
    elif source.startswith('Runtime/'):
        path = ROOT / 'platform/xbox360/runtime' / source[8:]
        if source == 'Runtime/runtime_support.cpp':
            flags = [*flags, '-frtti'] # Defines std::exception's RTTI used by libc++abi.
    elif source.startswith('Libcxx/'):
        path = ROOT / 'third_party/libcxx20-upstream/src' / source[7:]
        flags = [*flags, '-frtti', '-D_LIBCPP_BUILDING_LIBRARY']
    elif source.startswith('Bmalloc/'):
        path = WPE / 'Source/bmalloc/bmalloc' / source[8:]
        if source == 'Bmalloc/CryptoRandom.cpp':
            path = ROOT / 'platform/xbox360/webkit/bmalloc_random_xbox360.cpp'
    elif source.startswith('Cxxabi/'):
        path = ROOT / 'third_party/libcxxabi20-upstream/src' / source[7:]
        flags = [*flags, '-frtti', '-D_LIBCXXABI_BUILDING_LIBRARY', '-D_LIBCXXABI_DISABLE_VISIBILITY_ANNOTATIONS',
                 '-I' + str(ROOT / 'third_party/libcxxabi20-upstream/include')]
    elif source.startswith('Libm/'):
        libm = ROOT / 'third_party/musl-math'
        path = libm / 'src/math' / source[5:]
        flags = [flags[0], '-I' + str(ROOT / 'third_party/musl-xbox'),
                 '-I' + str(libm / 'include'), '-I' + str(libm / 'src/internal'),
                 '-I' + str(libm / 'arch/generic'),
                 *(flag for flag in flags[1:] if not flag.startswith('-std=')),
                 '-x', 'c', '-std=c11', '-O2', '-ffp-contract=off', '-fno-builtin',
                 '-DFLT_EVAL_METHOD=0', '-Dhidden=']
    elif source.startswith('ICU/'):
        icu = ROOT / 'out/icu74-source/icu/source'
        relative = Path(source[4:])
        if relative.parts[0] not in ('common', 'i18n', 'stubdata'):
            raise ValueError('Unsupported ICU source component: ' + source)
        path = icu / relative
        # uvernum.h tests #ifdef U_HAVE_LIB_SUFFIX, not its numeric value.
        # Defining it to zero still creates _74U_LIB_SUFFIX_C_NAME symbols,
        # incompatible with the _74 API names used by JSC.
        flags = [*flags, '-frtti', '-DU_ENABLE_DYLOAD=0',
                 '-DU_TZSET=_tzset', '-DU_TIMEZONE=_timezone', '-DU_TZNAME=_tzname',
                 '-DU_HAVE_NL_LANGINFO_CODESET=0', '-DU_HAVE_MMAP=0', '-DU_HAVE_POPEN=0', '-DU_HAVE_DIRENT_H=0',
                 '-D' + {'common': 'U_COMMON_IMPLEMENTATION', 'i18n': 'U_I18N_IMPLEMENTATION',
                         'stubdata': 'U_DATA_IMPLEMENTATION'}[relative.parts[0]],
                 '-I' + str(icu / 'common'), '-I' + str(icu / 'i18n')]
    else:
        path = JSC / source
    if not path.is_file():
        path = DERIVED / source
    if not path.is_file():
        raise FileNotFoundError(path)
    # Pass tracing of the >13 CPU-minute LiteralParser compile identified
    # PowerPC MI Peephole Optimization on the reviver-enabled parse function.
    # Disable that optional cleanup only for this TU/unity bundle. This is a
    # compiler workaround, not a JSC JIT or interpreter algorithm change.
    if source == 'runtime/LiteralParser.cpp' or (source.startswith('unified-sources/')
            and re.search(r'#include "runtime[\\/]LiteralParser\.cpp"', path.read_text())):
        # Keep the existing -O0 contract: -O1 additionally triggers unsupported
        # half16ds COFF fixups in this experimental PPC32/64-register backend.
        flags = [*flags, '-mllvm', '-disable-ppc-peephole']
    if path.suffix == '.c' and not source.startswith('Libm/'):
        # These Sources.txt entries are disassemblers whose bodies are disabled
        # on PPC/no-JIT. Parse their shared JSC config under the C++ profile.
        flags = [*flags, '-x', 'c++']
    stem = source.replace('/', '__').replace('.cpp', '')
    obj = OUT / 'obj' / (stem + '.obj')
    log = OUT / 'logs' / (stem + '.log')
    cmd = [*flags, '-c', str(path), '-o', str(obj)]
    command_file = OUT / 'logs' / (stem + '.command.json')
    source_stamp = path.stat().st_mtime_ns
    if source.startswith('Libm/'):
        for root in (ROOT / 'third_party/musl-math', ROOT / 'third_party/musl-xbox'):
            source_stamp = max(source_stamp, *(header.stat().st_mtime_ns for header in root.rglob('*.h')))
    members = {source}
    if source.startswith('unified-sources/'):
        members.update(member.replace('\\', '/') for member in re.findall(r'#include "([^"]+)"', path.read_text()))
        # A bundle's own timestamp is unchanged when one included .cpp changes.
        # Track both upstream members and their Xbox VFS replacements.
        for member in members - {source}:
            member_path = JSC / member
            if not member_path.is_file():
                member_path = DERIVED / member
            if not member_path.is_file():
                raise FileNotFoundError(member_path)
            source_stamp = max(source_stamp, member_path.stat().st_mtime_ns)
            member_override = SOURCE_OVERRIDES.get(os.path.normcase(str(member_path)))
            if member_override:
                source_stamp = max(source_stamp, member_override.stat().st_mtime_ns)
    for owner, header in PRIVATE_TABLE_HEADERS.items():
        if owner in members:
            if not header.is_file():
                raise RuntimeError('Generate private Unicode table first: ' + str(header))
            source_stamp = max(source_stamp, header.stat().st_mtime_ns)
    override = SOURCE_OVERRIDES.get(os.path.normcase(str(path)))
    if override:
        source_stamp = max(source_stamp, override.stat().st_mtime_ns)
    # Conservative header cache plus this TU's staged source. CLI/reporting
    # edits alone do not alter machine code; changed flags are compared exactly.
    if obj.is_file() and log.is_file() and command_file.is_file():
        old = json.loads(command_file.read_text(encoding='utf-8'))
        if (old == cmd and obj.stat().st_mtime_ns >= max(header_stamp, source_stamp)
                and obj.read_bytes()[:2] == b'\xf2\x01' and 'error:' not in log.read_text(encoding='utf-8', errors='replace')):
            return {'source': source, 'exit': 0, 'cached': True, 'object': str(obj),
                    'sha256': hashlib.sha256(obj.read_bytes()).hexdigest()}
    command_file.write_text(json.dumps(cmd, indent=2), encoding='utf-8')
    obj.unlink(missing_ok=True)
    with log.open('wb') as output:
        result = subprocess.run(cmd, cwd=DERIVED, stdout=output, stderr=subprocess.STDOUT)
    diagnostics = log.read_text(encoding='utf-8', errors='replace')
    errors = [line for line in diagnostics.splitlines() if 'error:' in line]
    record = {'source': source, 'exit': result.returncode, 'log': str(log), 'errors': errors}
    if not result.returncode:
        if obj.read_bytes()[:2] != b'\xf2\x01':
            raise RuntimeError(f'Not PPCBE COFF: {obj}')
        record.update(object=str(obj), sha256=hashlib.sha256(obj.read_bytes()).hexdigest())
    print(f'{source}: {result.returncode}', flush=True)
    for error in errors[:3]:
        print(error.encode('ascii', errors='backslashreplace').decode(), flush=True)
    (OUT / 'logs' / (stem + '.result.json')).write_text(json.dumps(record, indent=2), encoding='utf-8')
    return record


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', action='append', help='JSC-relative .cpp; repeat to select units')
    parser.add_argument('--all-jsc', action='store_true', help='Compile the authoritative upstream Sources.txt list')
    parser.add_argument('--all-wtf', action='store_true', help='Compile the upstream common WTF source list and Xbox adapters')
    parser.add_argument('--all-icu', action='store_true', help='Compile the real ICU common/i18n sources with RTTI')
    parser.add_argument('--support', action='store_true', help='Compile evaluation bridges, LLInt, allocator, libc++ and RTTI runtime')
    parser.add_argument('--unified', action='store_true', help='Use upstream eight-source bundles with --all-jsc')
    parser.add_argument('--jobs', type=int, default=min(2, os.cpu_count() or 1))
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error('--jobs must be positive')
    if args.unified and not args.all_jsc:
        parser.error('--unified requires --all-jsc')
    if sum(bool(value) for value in (args.source, args.all_jsc, args.all_wtf, args.all_icu, args.support)) > 1:
        parser.error('Select one source scope per invocation')
    for name in ('obj', 'logs'):
        (OUT / name).mkdir(parents=True, exist_ok=True)
    flags = configuration()
    stamp_roots = [JSC, WPE / 'Source/WTF', WPE / 'Source/bmalloc',
                   ROOT / 'platform/xbox360', ROOT / 'third_party/libcxx20-xbox/include',
                   ROOT / 'third_party/libcxx20-upstream/src', ROOT / 'third_party/libcxxabi20-upstream',
                   ROOT / 'out/icu74-source/icu/source',
                   ROOT / 'out/webkit-platform', DERIVED, OUT]
    # These data-only tables have exactly one .cpp owner each (or its upstream
    # unity bundle). Their timestamps belong to that TU, not every ICU/WTF/JSC
    # object. ABI/public headers retain the conservative global invalidation.
    private_tables = set(PRIVATE_TABLE_HEADERS.values())
    header_stamp = max(path.stat().st_mtime_ns for root in stamp_roots for path in root.rglob('*.h') if path not in private_tables)
    header_stamp = max(header_stamp, Path(flags[0]).stat().st_mtime_ns,
                       (ROOT / 'tools/build/xbox360-clang.cfg').stat().st_mtime_ns)
    records = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, args.jobs)) as pool:
        sources = SUPPORT if args.support else args.source or INITIAL
        if args.all_jsc:
            sources = [line.split()[0] for line in (JSC / 'Sources.txt').read_text().splitlines()
                       if re.match(r'^[A-Za-z0-9_/]+\.cpp(?:\s|$)', line)]
            if args.unified:
                # Use WebKit's generator so @no-unify / @cost rules are kept.
                generated = subprocess.check_output([sys.executable,
                    str(WPE / 'Source/WTF/Scripts/generate-unified-source-bundles.py'),
                    '--source-tree-path', str(JSC), '--derived-sources-path', str(DERIVED),
                    '--max-bundle-size', '8', str(JSC / 'Sources.txt')], text=True)
                sources = []
                for item in generated.strip().split(';'):
                    if not item:
                        continue
                    path = Path(item)
                    if path.is_absolute():
                        path = path.relative_to(DERIVED)
                    if path.suffix == '.h':
                        continue # CMake treats standalone header entries as headers.
                    if path.suffix not in ('.cpp', '.c'):
                        raise RuntimeError('Unexpected JSC bundle input: ' + item)
                    sources.append(path.as_posix())
            sources += ['JSCBuiltins.cpp', 'inspector/InspectorBackendDispatchers.cpp',
                        'inspector/InspectorFrontendDispatchers.cpp', 'inspector/InspectorProtocolObjects.cpp']
        if args.all_wtf:
            if args.all_jsc or args.source:
                parser.error('--all-wtf must be used without --all-jsc or --source')
            cmake = (WPE / 'Source/WTF/wtf/CMakeLists.txt').read_text()
            block = re.search(r'set\(WTF_SOURCES\s+(.*?)\n\)', cmake, re.S)
            if not block:
                raise RuntimeError('Upstream common WTF source list not found')
            sources = ['WTF/' + path for path in block.group(1).split()]
            if any(not re.fullmatch(r'WTF/[A-Za-z0-9_/.-]+\.(cpp|cc)', path) for path in sources):
                raise RuntimeError('Unrecognized entry in upstream WTF source list')
            sources += ['WTF/generic/RunLoopGeneric.cpp', 'WTF/generic/WorkQueueGeneric.cpp',
                        'WTF/generic/MainThreadGeneric.cpp',
                        'WTF/generic/MemoryPressureHandlerGeneric.cpp', 'Xbox/wtf_thread_xbox360.cpp']
        if args.all_icu:
            sources = []
            for component in ('common', 'i18n'):
                listing = ROOT / 'out/icu74-source/icu/source' / component / 'sources.txt'
                for filename in listing.read_text().split():
                    if not re.fullmatch(r'[A-Za-z0-9_-]+\.cpp', filename):
                        raise RuntimeError('Unrecognized ICU source entry: ' + filename)
                    sources.append('ICU/' + component + '/' + filename)
        futures = [pool.submit(compile_one, source, flags, header_stamp) for source in sources]
        for future in concurrent.futures.as_completed(futures):
            records.append(future.result())
    report_name = 'support-compile-report.json' if args.support else 'icu-compile-report.json' if args.all_icu else 'wtf-compile-report.json' if args.all_wtf else 'jsc-compile-report.json' if args.all_jsc else 'compile-report.json'
    (OUT / report_name).write_text(json.dumps({
        'scope': 'real target source compilation; not a linked VM or JS execution',
        'requestedSources': sources,
        'checks': records}, indent=2) + '\n', encoding='utf-8')
    return int(any(record['exit'] for record in records))


if __name__ == '__main__':
    raise SystemExit(main())
