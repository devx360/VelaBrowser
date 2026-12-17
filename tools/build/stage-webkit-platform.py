"""Stage the narrow Xbox 360 WebKit/WTF platform overlay without editing the WPE archive."""
from pathlib import Path
import difflib
import hashlib
import json
import shutil

ROOT = Path(__file__).resolve().parents[2]
WPE = ROOT / 'third_party/wpewebkit'
SOURCE = WPE / 'Source/WTF/wtf'
OUT = ROOT / 'out/webkit-platform'
INCLUDE_WTF = OUT / 'include/wtf'
SOURCE_WTF = OUT / 'source/wtf'
PATCHDIR = ROOT / 'patches/webkit'

# This directory is entirely generated.  Always rebuild it from scratch so a
# file emitted by an older staging layout (notably include/bmalloc/BPlatform.h)
# cannot shadow the current Clang VFS overlay on incremental builds.
if OUT.exists():
    if OUT.is_symlink() or OUT.resolve() != ROOT.resolve() / 'out' / 'webkit-platform':
        raise RuntimeError('Refusing to remove a redirected staging directory')
    shutil.rmtree(OUT)

INCLUDE_WTF.mkdir(parents=True, exist_ok=True)
SOURCE_WTF.mkdir(parents=True, exist_ok=True)
PATCHDIR.mkdir(parents=True, exist_ok=True)


def stage(relative, edits, destination, patch_name):
    source = SOURCE / relative
    original = source.read_text(encoding='utf-8')
    text = original
    for before, after in edits:
        if text.count(before) != 1:
            raise RuntimeError(f'WebKit patch context mismatch in {relative}: {before[:80]!r}')
        text = text.replace(before, after)
    destination.parent.mkdir(parents=True, exist_ok=True)
    destination.write_text(text, encoding='utf-8')
    (PATCHDIR / patch_name).write_text(''.join(difflib.unified_diff(
        original.splitlines(True), text.splitlines(True),
        fromfile='a/Source/WTF/wtf/' + relative,
        tofile='b/Source/WTF/wtf/' + relative)), encoding='utf-8')
    return {
        'source': str(source),
        'originalSHA256': hashlib.sha256(source.read_bytes()).hexdigest(),
        'overlay': str(destination),
        'overlaySHA256': hashlib.sha256(destination.read_bytes()).hexdigest(),
        'patch': str(PATCHDIR / patch_name),
    }


def stage_absolute(source, display_relative, edits, destination, patch_name):
    original = source.read_text(encoding='utf-8')
    text = original
    for before, after in edits:
        if text.count(before) != 1:
            raise RuntimeError(f'WebKit patch context mismatch in {display_relative}: {before[:80]!r}')
        text = text.replace(before, after)
    destination.parent.mkdir(parents=True, exist_ok=True)
    destination.write_text(text, encoding='utf-8')
    (PATCHDIR / patch_name).write_text(''.join(difflib.unified_diff(
        original.splitlines(True), text.splitlines(True),
        fromfile='a/' + display_relative, tofile='b/' + display_relative)), encoding='utf-8')
    return {
        'source': str(source),
        'originalSHA256': hashlib.sha256(source.read_bytes()).hexdigest(),
        'overlay': str(destination),
        'overlaySHA256': hashlib.sha256(destination.read_bytes()).hexdigest(),
        'patch': str(PATCHDIR / patch_name),
    }


records = []
records.append(stage('PageBlock.h', [
    ('#if OS(DARWIN) || PLATFORM(PLAYSTATION) || CPU(MIPS)',
     '#if OS(XBOX360)\n// Title VirtualAlloc commits/protects 4 KiB pages; 64 KiB is reservation granularity.\nconstexpr size_t CeilingOnPageSize = 4 * KB;\n#elif OS(DARWIN) || PLATFORM(PLAYSTATION) || CPU(MIPS)'),
], INCLUDE_WTF / 'PageBlock.h', 'xbox360-page-ceiling.patch'))

records.append(stage('ProcessID.h', [
    ('#if OS(WINDOWS)\nusing ProcessID = int;', '#if OS(WINDOWS) || OS(XBOX360)\nusing ProcessID = int;'),
    ('#if OS(WINDOWS)\n    return GetCurrentProcessId();',
     '#if OS(XBOX360)\n    // A retail title hosts one process. This is its process-local identity,\n    // not a desktop PID and not an identifier for another title.\n    return 1;\n#elif OS(WINDOWS)\n    return GetCurrentProcessId();'),
], INCLUDE_WTF / 'ProcessID.h', 'xbox360-process-id.patch'))

records.append(stage('Atomics.h', [
    ('    asm volatile("" : "+r"(value) ::);\n    return value;',
     '''#if OS(XBOX360)
    // PPC register constraints need a word-sized value, not an i1/i8/i16.
    if constexpr (sizeof(T) < sizeof(uint32_t)) {
        uint32_t word = static_cast<uint32_t>(value);
        asm volatile("" : "+r"(word) ::);
        return static_cast<T>(word);
    } else
#endif
    {
        asm volatile("" : "+r"(value) ::);
        return value;
    }'''),
], INCLUDE_WTF / 'Atomics.h', 'xbox360-opaque-word.patch'))

records.append(stage('Threading.h', [
    ('#elif USE(PTHREADS)\n    using PlatformSuspendError = int;',
     '#elif USE(PTHREADS) || OS(XBOX360)\n    using PlatformSuspendError = int;'),
], INCLUDE_WTF / 'Threading.h', 'xbox360-threading-types.patch'))

records.append(stage('ThreadSpecific.h', [
    ('#elif OS(WINDOWS)\n    int m_key;',
     '#elif OS(XBOX360)\n    ThreadSpecificKey m_key { InvalidThreadSpecificKey };\n#elif OS(WINDOWS)\n    int m_key;'),
    ('#elif OS(WINDOWS)\n\ntemplate<typename T, CanBeGCThread canBeGCThread>',
     '''#elif OS(XBOX360)

template<typename T, CanBeGCThread canBeGCThread>
inline ThreadSpecific<T, canBeGCThread>::ThreadSpecific()
{
    threadSpecificKeyCreate(&m_key, destroy);
}

template<typename T, CanBeGCThread canBeGCThread>
inline T* ThreadSpecific<T, canBeGCThread>::get()
{
    auto* data = static_cast<Data*>(threadSpecificGet(m_key));
    return data ? data->storagePointer() : nullptr;
}

template<typename T, CanBeGCThread canBeGCThread>
inline void ThreadSpecific<T, canBeGCThread>::setInTLS(Data* data)
{
    threadSpecificSet(m_key, data);
}

#elif OS(WINDOWS)

template<typename T, CanBeGCThread canBeGCThread>'''),
    ('    pthread_setspecific(data->owner->m_key, ptr);\n#endif',
     '    pthread_setspecific(data->owner->m_key, ptr);\n#elif OS(XBOX360)\n    // Runtime clears TLS before invoking destructors, as pthreads does.\n    threadSpecificSet(data->owner->m_key, ptr);\n#endif'),
], INCLUDE_WTF / 'ThreadSpecific.h', 'xbox360-thread-specific.patch'))

records.append(stage('PlatformCPU.h', [
    ('    && CPU(BIG_ENDIAN)\n#define WTF_CPU_PPC 1',
     '    && defined(__BYTE_ORDER__) \\\n    && (__BYTE_ORDER__ == __ORDER_BIG_ENDIAN__)\n#define WTF_CPU_PPC 1'),
    ('#if CPU(ARM) || CPU(MIPS) || CPU(RISCV64) || CPU(UNKNOWN)',
     '#if CPU(ARM) || CPU(MIPS) || CPU(PPC) || CPU(RISCV64) || CPU(UNKNOWN)'),
], INCLUDE_WTF / 'PlatformCPU.h', 'ppc32-cpu.patch'))

records.append(stage('PlatformOS.h', [
    ('''/* OS(WINDOWS) - Any version of Windows */
#if defined(WIN32) || defined(_WIN32)
#define WTF_OS_WINDOWS 1
#endif''',
     '''/* OS(XBOX360) - Xbox 360 title environment. XDK/Clang also define _WIN32,
   so Xbox must be identified before and excluded from desktop Windows. */
#if defined(_XBOX)
#define WTF_OS_XBOX360 1
#endif

/* OS(WINDOWS) - Desktop Windows, excluding Xbox 360 title code. */
#if (defined(WIN32) || defined(_WIN32)) && !OS(XBOX360)
#define WTF_OS_WINDOWS 1
#endif'''),
], INCLUDE_WTF / 'PlatformOS.h', 'xbox360-os.patch'))

records.append(stage('PlatformHave.h', [
    ('#if !OS(WINDOWS) && !PLATFORM(PLAYSTATION)\n#define HAVE_MEMMEM 1',
     '#if !OS(WINDOWS) && !PLATFORM(PLAYSTATION) && !OS(XBOX360)\n#define HAVE_MEMMEM 1'),
    ('#if !OS(WINDOWS) && !OS(QNX)\n#define HAVE_STACK_BOUNDS_FOR_NEW_THREAD 1\n#endif',
     '#if !OS(WINDOWS) && !OS(QNX) && !OS(XBOX360)\n#define HAVE_STACK_BOUNDS_FOR_NEW_THREAD 1\n#endif'),
], INCLUDE_WTF / 'PlatformHave.h', 'xbox360-platform-have.patch'))

records.append(stage('ThreadingPrimitives.h', [
    ('''#elif OS(WINDOWS)
using ThreadIdentifier = uint32_t;
using PlatformThreadHandle = HANDLE;
using PlatformMutex = SRWLOCK;
using PlatformCondition = CONDITION_VARIABLE;
using ThreadSpecificKey = DWORD;''',
     '''#elif OS(XBOX360)
struct Xbox360ThreadHandle {
    void* handle;
    unsigned long id;
};
using ThreadIdentifier = unsigned long;
using PlatformThreadHandle = Xbox360ThreadHandle;
using PlatformMutex = void*;
using PlatformCondition = void*;
using ThreadSpecificKey = unsigned long;
#elif OS(WINDOWS)
using ThreadIdentifier = uint32_t;
using PlatformThreadHandle = HANDLE;
using PlatformMutex = SRWLOCK;
using PlatformCondition = CONDITION_VARIABLE;
using ThreadSpecificKey = DWORD;'''),
    ('''#elif OS(WINDOWS)
    PlatformMutex m_mutex = SRWLOCK_INIT;
#endif''',
     '''#elif OS(XBOX360)
    PlatformMutex m_mutex = nullptr;
#elif OS(WINDOWS)
    PlatformMutex m_mutex = SRWLOCK_INIT;
#endif'''),
    ('''#elif OS(WINDOWS)
    PlatformCondition m_condition = CONDITION_VARIABLE_INIT;
#endif''',
     '''#elif OS(XBOX360)
    PlatformCondition m_condition = nullptr;
#elif OS(WINDOWS)
    PlatformCondition m_condition = CONDITION_VARIABLE_INIT;
#endif'''),
    ('''#endif

} // namespace WTF

using WTF::Mutex;''',
     '''#elif OS(XBOX360)

static constexpr ThreadSpecificKey InvalidThreadSpecificKey = ULONG_MAX;

WTF_EXPORT_PRIVATE void threadSpecificKeyCreate(ThreadSpecificKey*, void (*destructor)(void*));
WTF_EXPORT_PRIVATE void threadSpecificKeyDelete(ThreadSpecificKey);
WTF_EXPORT_PRIVATE void threadSpecificSet(ThreadSpecificKey, void*);
WTF_EXPORT_PRIVATE void* threadSpecificGet(ThreadSpecificKey);

#endif

} // namespace WTF

using WTF::Mutex;'''),
], INCLUDE_WTF / 'ThreadingPrimitives.h', 'xbox360-threading-primitives.patch'))

records.append(stage('StackBounds.h', [
    ('#include <wtf/StackPointer.h>\n#include <wtf/ThreadingPrimitives.h>',
     '#include <wtf/StackPointer.h>\n#if OS(XBOX360)\n#include <wtf/FastMalloc.h>\n#else\n#include <wtf/ThreadingPrimitives.h>\n#endif'),
], INCLUDE_WTF / 'StackBounds.h', 'xbox360-stackbounds-header.patch'))

records.append(stage('PageBlock.cpp', [
    ('#include "config.h"\n#include <wtf/PageBlock.h>',
     '#include "config.h"\n#include <wtf/PageBlock.h>\n#if OS(XBOX360)\n#include "vm_api.h"\n#endif'),
    ('#if OS(UNIX)\n\ninline size_t systemPageSize()',
     '#if OS(XBOX360)\n\ninline size_t systemPageSize()\n{\n    return xc_rt_vm_page_size();\n}\n\n#elif OS(UNIX)\n\ninline size_t systemPageSize()'),
], SOURCE_WTF / 'PageBlock.cpp', 'xbox360-pageblock.patch'))

records.append(stage('StackBounds.cpp', [
    ('''#if OS(DARWIN)

#include <pthread.h>''',
     '''#if OS(XBOX360)

/* Xbox stack bounds come from the per-thread processor control region in r13. */

#elif OS(DARWIN)

#include <pthread.h>'''),
    ('''namespace WTF {

#if OS(DARWIN)''',
     '''namespace WTF {

#if OS(XBOX360)

StackBounds StackBounds::currentThreadStackBoundsInternal()
{
    unsigned long pcrPointer = 0;
    __asm__ volatile("mr %0, 13" : "=r"(pcrPointer));
    if (!pcrPointer || (pcrPointer & 3u))
        __builtin_trap();

    volatile const unsigned char* pcr = reinterpret_cast<volatile const unsigned char*>(pcrPointer);
    const unsigned long stackBase = *reinterpret_cast<volatile const unsigned long*>(pcr + 0x70);
    const unsigned long stackLimit = *reinterpret_cast<volatile const unsigned long*>(pcr + 0x74);
    const unsigned long currentThread = *reinterpret_cast<volatile const unsigned long*>(pcr + 0x100);

    if (!currentThread || (currentThread & 3u) || stackBase <= stackLimit)
        __builtin_trap();
    const unsigned long span = stackBase - stackLimit;
    if (span < 64u * 1024u || span > 16u * 1024u * 1024u)
        __builtin_trap();
    if ((stackBase & 0xffffu) || (stackLimit & 0xffffu))
        __builtin_trap();

    return StackBounds { reinterpret_cast<void*>(stackBase), reinterpret_cast<void*>(stackLimit) };
}

#elif OS(DARWIN)'''),
], SOURCE_WTF / 'StackBounds.cpp', 'xbox360-stackbounds.patch'))


vmallocate = WPE / 'Source/bmalloc/bmalloc/VMAllocate.h'
vmallocate_overlay = OUT / 'overlay/bmalloc/VMAllocate.h'
records.append(stage_absolute(
    vmallocate,
    'Source/bmalloc/bmalloc/VMAllocate.h',
    [
        (
            '#if BOS(WINDOWS)\n#include <windows.h>\n#else\n#include <sys/mman.h>\n#include <unistd.h>\n#endif',
            '#if BOS(XBOX360)\n#include "vm_api.h"\n#elif BOS(WINDOWS)\n#include <windows.h>\n#else\n#include <sys/mman.h>\n#include <unistd.h>\n#endif'
        ),
        (
            '    size_t mappedSize = vmAlignment + vmSize;\n    if (mappedSize < vmAlignment || mappedSize < vmSize) // Check for overflow\n        return nullptr;\n\n    char* mapped = static_cast<char*>(tryVMAllocate(mappedSize, usage));',
            '#if BOS(XBOX360)\n    // VirtualAlloc reservations on Xbox cannot be partially MEM_RELEASEd.\n    // Reservation bases are aligned to the allocation granularity, so the\n    // common JSC/WTF case can allocate the final range directly.\n    size_t allocationGranularity = xc_rt_vm_allocation_granularity();\n    if (!allocationGranularity || vmAlignment > allocationGranularity)\n        return nullptr;\n    void* direct = tryVMAllocate(vmSize, usage);\n    if (!direct)\n        return nullptr;\n    if (reinterpret_cast<uintptr_t>(direct) % vmAlignment) {\n        vmDeallocate(direct, vmSize);\n        return nullptr;\n    }\n    return direct;\n#else\n    size_t mappedSize = vmAlignment + vmSize;\n    if (mappedSize < vmAlignment || mappedSize < vmSize) // Check for overflow\n        return nullptr;\n\n    char* mapped = static_cast<char*>(tryVMAllocate(mappedSize, usage));'
        ),
        (
            '    return aligned;\n}\n\ninline void* vmAllocate(size_t vmAlignment, size_t vmSize, VMTag usage = VMTag::Malloc)',
            '    return aligned;\n#endif\n}\n\ninline void* vmAllocate(size_t vmAlignment, size_t vmSize, VMTag usage = VMTag::Malloc)'
        ),
        (
            '#if !BOS(WINDOWS)\n// POSIX',
            '#if BOS(XBOX360)\n\ninline size_t vmPageSize()\n{\n    return xc_rt_vm_page_size();\n}\n\ninline size_t vmPageSizePhysical()\n{\n    return xc_rt_vm_page_size();\n}\n\ninline void* tryVMAllocate(size_t vmSize, VMTag usage)\n{\n    BUNUSED_PARAM(usage);\n    vmValidate(vmSize);\n    return xc_rt_vm_reserve(static_cast<unsigned long>(vmSize));\n}\n\ninline void vmDeallocate(void* p, size_t vmSize)\n{\n    vmValidate(p, vmSize);\n    if (xc_rt_vm_release(p))\n        BCRASH();\n}\n\ninline void vmRevokePermissions(void* p, size_t vmSize)\n{\n    vmValidate(p, vmSize);\n    if (xc_rt_vm_protect_none(p, static_cast<unsigned long>(vmSize)))\n        BCRASH();\n}\n\ninline void vmZeroAndPurge(void* p, size_t vmSize, VMTag usage)\n{\n    BUNUSED_PARAM(usage);\n    vmValidate(p, vmSize);\n    if (xc_rt_vm_zero_and_purge(p, static_cast<unsigned long>(vmSize)))\n        BCRASH();\n}\n\ninline void vmDeallocatePhysicalPages(void* p, size_t vmSize)\n{\n    vmValidatePhysical(p, vmSize);\n    if (xc_rt_vm_decommit(p, static_cast<unsigned long>(vmSize)))\n        BCRASH();\n}\n\ninline void vmAllocatePhysicalPages(void* p, size_t vmSize)\n{\n    vmValidatePhysical(p, vmSize);\n    if (xc_rt_vm_commit(p, static_cast<unsigned long>(vmSize)))\n        BCRASH();\n}\n\n#elif !BOS(WINDOWS)\n// POSIX'
        ),
    ],
    vmallocate_overlay,
    'xbox360-bmalloc-vm.patch',
))


bplatform = WPE / 'Source/bmalloc/bmalloc/BPlatform.h'
bplatform_overlay = OUT / 'overlay/bmalloc/BPlatform.h'
records.append(stage_absolute(
    bplatform,
    'Source/bmalloc/bmalloc/BPlatform.h',
    [(
        '#if defined(WIN32) || defined(_WIN32)\n#define BOS_WINDOWS 1\n#endif',
        '#if defined(_XBOX)\n#define BOS_XBOX360 1\n#endif\n\n#if (defined(WIN32) || defined(_WIN32)) && !BOS(XBOX360)\n#define BOS_WINDOWS 1\n#endif'
    )],
    bplatform_overlay,
    'xbox360-bmalloc-platform.patch',
))

# BPlatform.h uses quoted sibling includes (for example "BCompiler.h").
# A normal -I overlay causes those to resolve beside the staged copy, forcing us
# to duplicate the bmalloc header tree.  Clang VFS overlays instead replace the
# file at its original path, so sibling includes continue to resolve from the
# pristine WebKit source directory while the Xbox-specific BPlatform contents
# are seen by every direct and quoted include.
def clang_path(path):
    return str(path.resolve()).replace('\\', '/')

vfs_overlay = OUT / 'bmalloc-xbox-vfs.json'
vfs_overlay.write_text(json.dumps({
    'version': 0,
    'roots': [
        {
            'type': 'file',
            'name': clang_path(bplatform),
            'external-contents': clang_path(bplatform_overlay),
        },
        {
            'type': 'file',
            'name': clang_path(vmallocate),
            'external-contents': clang_path(vmallocate_overlay),
        },
    ],
}, indent=2) + '\n', encoding='utf-8')


(OUT / 'stage.json').write_text(json.dumps({
    'scope': 'PPC32 CPU detection plus the first explicit Xbox 360 WTF OS/thread type/StackBounds overlay.',
    'records': records,
    'clangVFSOverlay': str(vfs_overlay),
}, indent=2) + '\n', encoding='utf-8')
print(OUT)
