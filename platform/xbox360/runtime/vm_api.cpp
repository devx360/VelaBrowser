#include <xtl.h>
#include <malloc.h>
#include <ppcintrinsics.h>
#include <string.h>
#include "vm_api.h"

namespace {

// Xbox 360 title virtual memory uses 4 KiB pages for normal VirtualAlloc
// mappings.  Reservations are placed on 64 KiB boundaries.  The device gate
// validates both values by exercising commit/decommit at vmPageSize() and by
// checking the returned reservation alignment before this contract is used by
// JavaScriptCore.
static const unsigned long kXbox360VMPageSize = 4u * 1024u;
static const unsigned long kXbox360VMAllocationGranularity = 64u * 1024u;

} // namespace

extern "C" unsigned long xc_rt_vm_page_size(void)
{
    return kXbox360VMPageSize;
}

extern "C" unsigned long xc_rt_vm_allocation_granularity(void)
{
    return kXbox360VMAllocationGranularity;
}

extern "C" void* xc_rt_vm_reserve(unsigned long size)
{
    if (!size)
        return 0;
    return VirtualAlloc(0, size, MEM_RESERVE, PAGE_READWRITE);
}

extern "C" int xc_rt_vm_release(void* address)
{
    if (!address)
        return 0;
    return VirtualFree(address, 0, MEM_RELEASE) ? 0 : -1;
}

extern "C" int xc_rt_vm_commit(void* address, unsigned long size)
{
    if (!address || !size)
        return -1;
    return VirtualAlloc(address, size, MEM_COMMIT, PAGE_READWRITE) == address ? 0 : -1;
}

extern "C" int xc_rt_vm_decommit(void* address, unsigned long size)
{
    if (!address || !size)
        return -1;
    return VirtualFree(address, size, MEM_DECOMMIT) ? 0 : -1;
}

extern "C" int xc_rt_vm_protect_none(void* address, unsigned long size)
{
    if (!address || !size)
        return -1;
    DWORD oldProtection = 0;
    return VirtualProtect(address, size, PAGE_NOACCESS, &oldProtection) ? 0 : -1;
}

extern "C" int xc_rt_vm_try_protect(void* address, unsigned long size, int readable, int writable)
{
    if (!address || !size || (writable && !readable))
        return -1;
    DWORD oldProtection = 0;
    DWORD protection = !readable ? PAGE_NOACCESS : writable ? PAGE_READWRITE : PAGE_READONLY;
    return VirtualProtect(address, size, protection, &oldProtection) ? 0 : -1;
}

extern "C" int xc_rt_vm_zero_and_purge(void* address, unsigned long size)
{
    if (!address || !size)
        return -1;
    if (!VirtualFree(address, size, MEM_DECOMMIT))
        return -1;
    if (VirtualAlloc(address, size, MEM_COMMIT, PAGE_READWRITE) != address)
        return -1;
    ZeroMemory(address, size);
    return 0;
}

extern "C" void* xc_rt_vm_reserve_rwx(unsigned long size)
{
    if (!size)
        return 0;
    return VirtualAlloc(0, size, MEM_RESERVE, PAGE_EXECUTE_READWRITE);
}

extern "C" int xc_rt_vm_commit_rwx(void* address, unsigned long size)
{
    if (!address || !size)
        return -1;
    return VirtualAlloc(address, size, MEM_COMMIT, PAGE_EXECUTE_READWRITE) == address ? 0 : -1;
}

static void* g_phys_rwx_slots[16] = { 0 };

extern "C" void* xc_rt_vm_alloc_rwx(unsigned long size)
{
    if (!size)
        return 0;
    void* p = VirtualAlloc(0, size, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    if (!p) {
        /* Fallback for modded kernels that prefer XPhysicalAlloc with PAGE_EXECUTE_READWRITE */
        p = XPhysicalAlloc(size, MAXULONG_PTR, 4096, PAGE_EXECUTE_READWRITE);
        if (p) {
            for (int i = 0; i < 16; ++i) {
                if (InterlockedCompareExchangePointer(&g_phys_rwx_slots[i], p, NULL) == NULL)
                    break;
            }
        }
    }
    return p;
}

extern "C" int xc_rt_vm_protect_rwx(void* address, unsigned long size)
{
    if (!address || !size)
        return -1;
    DWORD oldProtection = 0;
    return VirtualProtect(address, size, PAGE_EXECUTE_READWRITE, &oldProtection) ? 0 : -1;
}

extern "C" int xc_rt_vm_free_rwx(void* address)
{
    if (!address)
        return 0;
    for (int i = 0; i < 16; ++i) {
        if (InterlockedCompareExchangePointer(&g_phys_rwx_slots[i], NULL, address) == address) {
            XPhysicalFree(address);
            return 0;
        }
    }
    return VirtualFree(address, 0, MEM_RELEASE) ? 0 : -1;
}

static volatile const void* g_icbi_sink = NULL;

extern "C" __declspec(noinline) void xc_ppc_icbi_r3(const void* addr)
{
    /* PowerPC ABI passes first argument of extern "C" noinline fn in r3;
     * emit icbi 0, r3 (0x7C001FAC) at entry, then sink addr so /O2 keeps r3 live. */
    __emit(0x7C001FAC);
    g_icbi_sink = addr;
}

extern "C" void xc_rt_vm_flush_icache(void* address, unsigned long size)
{
    if (!address || !size)
        return;
    /* Step by 32 bytes (covers both 32-byte PowerPC and 128-byte Xenon L1/L2 lines safely) */
    uintptr_t start = reinterpret_cast<uintptr_t>(address) & ~static_cast<uintptr_t>(31u);
    uintptr_t end = reinterpret_cast<uintptr_t>(address) + size;
    for (uintptr_t p = start; p < end; p += 32u)
        __dcbst(0, reinterpret_cast<void*>(p));
    __sync();
    for (uintptr_t p = start; p < end; p += 32u)
        xc_ppc_icbi_r3(reinterpret_cast<const void*>(p));
    __sync();
    /* isync: opcode=19, xo=150 -> 0x4C00012C */
    __emit(0x4C00012C);
}

extern "C" unsigned long xc_rt_heap_compact(void)
{
    int rc = _heapmin();
    return (rc == 0) ? 1ul : 0ul;
}

extern "C" unsigned long xc_rt_avail_phys_mb(void)
{
    MEMORYSTATUS ms;
    ZeroMemory(&ms, sizeof(ms));
    ms.dwLength = sizeof(ms);
    GlobalMemoryStatus(&ms);
    return static_cast<unsigned long>(ms.dwAvailPhys / (1024ul * 1024ul));
}

extern "C" int xc_rt_mkdir(const char* path)
{
    if (!path || !*path)
        return 0;
    return CreateDirectoryA(path, NULL) ? 1 : 0;
}
