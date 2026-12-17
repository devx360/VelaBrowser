// Exercise upstream WTF::PageReservation, the VM substrate used by JSC CLoopStack.
#include "wtf_page_reservation_bridge.h"
#include "vm_api.h"
#include <wtf/PageReservation.h>
#include <stdint.h>

#if !OS(XBOX360) || OS(WINDOWS)
#error Test must use the Xbox WTF OSAllocator backend.
#endif
#if !ENABLE(C_LOOP) || ENABLE(JIT)
#error Gate requires the JSC CLoop path with JIT disabled.
#endif

static bool isZero(const volatile unsigned char* p)
{
    for (unsigned i = 0; i < 128; ++i) {
        if (p[i])
            return false;
    }
    return true;
}

static bool fillPattern(volatile unsigned char* p, unsigned char salt)
{
    for (unsigned i = 0; i < 128; ++i)
        p[i] = static_cast<unsigned char>((i * 13u) ^ salt);
    for (unsigned i = 0; i < 128; ++i) {
        if (p[i] != static_cast<unsigned char>((i * 13u) ^ salt))
            return false;
    }
    return true;
}

extern "C" int xc_wtf_page_reservation_test(xc_wtf_page_reservation_result* out)
{
    if (!out)
        return 0;
    *out = { };
    const size_t page = WTF::pageSize();
    const size_t granularity = xc_rt_vm_allocation_granularity();
    out->page_size = static_cast<unsigned long>(page);
    out->granularity = static_cast<unsigned long>(granularity);
    if (page != xc_rt_vm_page_size() || !page || !granularity || granularity % page)
        return 0;

    const size_t reserveBytes = granularity * 2;
    out->reservation_bytes = static_cast<unsigned long>(reserveBytes);
    WTF::PageReservation region = WTF::PageReservation::tryReserve(reserveBytes);
    if (!region)
        return 0;
    unsigned char* base = static_cast<unsigned char*>(region.base());
    out->reserved_only_ok = region.size() == reserveBytes && !region.committed()
        && !(reinterpret_cast<uintptr_t>(base) % granularity);
    if (!out->reserved_only_ok) {
        region.deallocate();
        return 0;
    }

    // CLoopStack grows down from highAddress. Test both a lower and higher page.
    volatile unsigned char* upper = base + reserveBytes - page;
    volatile unsigned char* lower = base + reserveBytes - 7 * page;
    region.commit(const_cast<unsigned char*>(upper), page);
    out->commit_zero_ok = isZero(upper) && fillPattern(upper, 0x5a);
    region.commit(const_cast<unsigned char*>(lower), page);
    out->partial_commit_ok = region.committed() == 2 * page
        && isZero(lower) && fillPattern(lower, 0xa5);

    region.decommit(const_cast<unsigned char*>(upper), page);
    region.commit(const_cast<unsigned char*>(upper), page);
    out->recommit_zero_ok = isZero(upper) && region.committed() == 2 * page;

    // Test PAGE_READONLY then PAGE_READWRITE without touching the readonly region.
    out->protect_ok = WTF::OSAllocator::tryProtect(const_cast<unsigned char*>(upper), page, true, false)
        && WTF::OSAllocator::tryProtect(const_cast<unsigned char*>(upper), page, true, true)
        && fillPattern(upper, 0x33);

    region.decommit(const_cast<unsigned char*>(lower), page);
    region.decommit(const_cast<unsigned char*>(upper), page);
    if (region.committed())
        return 0;
    region.deallocate();

    WTF::PageReservation guarded = WTF::PageReservation::tryReserveWithGuardPages(granularity);
    if (guarded) {
        unsigned char* guardedBase = static_cast<unsigned char*>(guarded.base());
        out->guard_pages_ok = guarded.size() == granularity &&
            (reinterpret_cast<uintptr_t>(guardedBase) % granularity) == page;
        guarded.commit(guardedBase, page);
        out->guard_pages_ok &= isZero(guardedBase);
        guarded.decommit(guardedBase, page);
        guarded.deallocate();
    }

    void* aligned = WTF::OSAllocator::tryReserveUncommittedAligned(granularity, granularity);
    if (aligned) {
        out->aligned_reserve_ok = !(reinterpret_cast<uintptr_t>(aligned) % granularity);
        WTF::OSAllocator::commit(aligned, page, true, false);
        out->aligned_reserve_ok &= isZero(static_cast<volatile unsigned char*>(aligned));
        WTF::OSAllocator::decommit(aligned, page);
        WTF::OSAllocator::releaseDecommitted(aligned, granularity, 0);
    }

    return out->reserved_only_ok && out->commit_zero_ok && out->partial_commit_ok
        && out->recommit_zero_ok && out->protect_ok && out->guard_pages_ok
        && out->aligned_reserve_ok;
}
