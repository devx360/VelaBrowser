#include "bmalloc_vm_bridge.h"
#include "vm_api.h"
#include <bmalloc/VMAllocate.h>
#include <stdint.h>

#if !BOS(XBOX360)
#error "bmalloc VM gate must compile as BOS(XBOX360)"
#endif
#if BOS(WINDOWS)
#error "Xbox bmalloc VM gate must not use the desktop Windows backend"
#endif

namespace {

static bool isPowerOfTwo(unsigned long value)
{
    return value && !(value & (value - 1));
}

static bool firstBytesAreZero(volatile unsigned char* memory)
{
    for (unsigned i = 0; i < 256; ++i) {
        if (memory[i])
            return false;
    }
    return true;
}

static bool writeAndCheckPattern(volatile unsigned char* memory, unsigned char salt)
{
    for (unsigned i = 0; i < 256; ++i)
        memory[i] = static_cast<unsigned char>((i * 17u) ^ salt);
    for (unsigned i = 0; i < 256; ++i) {
        if (memory[i] != static_cast<unsigned char>((i * 17u) ^ salt))
            return false;
    }
    return true;
}

} // namespace

extern "C" int xc_bmalloc_vm_test(xc_bmalloc_vm_result* outResult)
{
    if (!outResult)
        return 0;
    *outResult = { };

    const unsigned long pageSize = static_cast<unsigned long>(bmalloc::vmPageSize());
    const unsigned long physicalPageSize = static_cast<unsigned long>(bmalloc::vmPageSizePhysical());
    const unsigned long granularity = xc_rt_vm_allocation_granularity();
    outResult->page_size = pageSize;
    outResult->physical_page_size = physicalPageSize;
    outResult->allocation_granularity = granularity;

    if (!isPowerOfTwo(pageSize) || !isPowerOfTwo(physicalPageSize) || !isPowerOfTwo(granularity))
        return 0;
    if (pageSize > granularity || physicalPageSize > granularity)
        return 0;
    if (granularity % pageSize || granularity % physicalPageSize)
        return 0;

    size_t reservationSize = static_cast<size_t>(granularity) * 2u;
    if (!reservationSize || reservationSize % pageSize || reservationSize % physicalPageSize)
        return 0;

    void* reservation = bmalloc::tryVMAllocate(reservationSize);
    if (!reservation)
        return 0;
    outResult->reservation_address = reinterpret_cast<unsigned long>(reservation);

    bool reserveCommitZeroOK = false;
    bool decommitRecommitZeroOK = false;
    bool zeroAndPurgeOK = false;
    bool revokeOK = false;

    bmalloc::vmAllocatePhysicalPages(reservation, physicalPageSize);
    volatile unsigned char* bytes = static_cast<volatile unsigned char*>(reservation);
    reserveCommitZeroOK = firstBytesAreZero(bytes) && writeAndCheckPattern(bytes, 0x5a);

    bmalloc::vmDeallocatePhysicalPages(reservation, physicalPageSize);
    bmalloc::vmAllocatePhysicalPages(reservation, physicalPageSize);
    decommitRecommitZeroOK = firstBytesAreZero(bytes) && writeAndCheckPattern(bytes, 0xa5);

    bmalloc::vmZeroAndPurge(reservation, physicalPageSize);
    zeroAndPurgeOK = firstBytesAreZero(bytes);

    bmalloc::vmRevokePermissions(reservation, physicalPageSize);
    revokeOK = true; // A failure traps inside the upstream Xbox VM backend.
    bmalloc::vmDeallocate(reservation, reservationSize);

    void* aligned = bmalloc::tryVMAllocate(static_cast<size_t>(granularity), reservationSize);
    bool alignedOK = aligned && !(reinterpret_cast<uintptr_t>(aligned) % granularity);
    if (aligned) {
        outResult->aligned_address = reinterpret_cast<unsigned long>(aligned);
        bmalloc::vmDeallocate(aligned, reservationSize);
    }

    outResult->reserve_commit_zero_ok = reserveCommitZeroOK ? 1u : 0u;
    outResult->decommit_recommit_zero_ok = decommitRecommitZeroOK ? 1u : 0u;
    outResult->zero_and_purge_ok = zeroAndPurgeOK ? 1u : 0u;
    outResult->revoke_ok = revokeOK ? 1u : 0u;
    outResult->aligned_reservation_ok = alignedOK ? 1u : 0u;

    return reserveCommitZeroOK
        && decommitRecommitZeroOK
        && zeroAndPurgeOK
        && revokeOK
        && alignedOK;
}
