// Xbox 360 OSAllocator platform backend for upstream WTF::PageReservation.
// Real Xbox VM calls are intentionally isolated in vm_api.cpp (XDK-compiled).
#include <wtf/OSAllocator.h>
#include "vm_api.h"
#include <stdint.h>
#include <string.h>

#if !OS(XBOX360) || OS(WINDOWS)
#error OSAllocator Xbox backend must not be selected as desktop Windows
#endif

namespace WTF {

namespace {

[[noreturn]] void vmFailure() { __builtin_trap(); }

bool validRequest(size_t bytes, void* address, bool executable, bool jitCageEnabled, unsigned guards)
{
    (void)executable;
    const size_t page = xc_rt_vm_page_size();
    return bytes && !(bytes % page) && !address && !jitCageEnabled
        && guards <= 1 && bytes <= 0xffffffffu - guards * 2u * page;
}

void* tryReserve(size_t bytes, void* address, bool executable, bool jitCageEnabled, unsigned guards)
{
    if (!validRequest(bytes, address, executable, jitCageEnabled, guards))
        return nullptr;
    size_t page = xc_rt_vm_page_size();
    unsigned long total = static_cast<unsigned long>(bytes + guards * 2u * page);
    void* reservation = executable ? xc_rt_vm_reserve_rwx(total) : xc_rt_vm_reserve(total);
    return reservation ? static_cast<unsigned char*>(reservation) + guards * page : nullptr;
}

} // namespace

void* OSAllocator::tryReserveUncommitted(size_t bytes, Usage, void* address, bool, bool executable, bool jitCageEnabled, unsigned guards)
{
    return tryReserve(bytes, address, executable, jitCageEnabled, guards);
}

void* OSAllocator::reserveUncommitted(size_t bytes, Usage usage, void* address, bool writable, bool executable, bool jitCageEnabled, unsigned guards)
{
    void* result = tryReserveUncommitted(bytes, usage, address, writable, executable, jitCageEnabled, guards);
    if (!result)
        vmFailure();
    return result;
}

void* OSAllocator::tryReserveUncommittedAligned(size_t bytes, size_t alignment, Usage usage, void* address, bool writable, bool executable, bool jitCageEnabled, unsigned guards)
{
    size_t page = xc_rt_vm_page_size();
    size_t granularity = xc_rt_vm_allocation_granularity();
    if (!alignment || (alignment & (alignment - 1)) || alignment < page || alignment > granularity || guards)
        return nullptr;
    void* result = tryReserveUncommitted(bytes, usage, address, writable, executable, jitCageEnabled, 0);
    if (result && reinterpret_cast<uintptr_t>(result) % alignment) {
        if (xc_rt_vm_release(result))
            vmFailure();
        return nullptr;
    }
    return result;
}

void* OSAllocator::tryReserveAndCommit(size_t bytes, Usage usage, void* address, bool writable, bool executable, bool jitCageEnabled, unsigned guards)
{
    void* result = tryReserveUncommitted(bytes, usage, address, writable, executable, jitCageEnabled, guards);
    if (!result)
        return nullptr;
    int rc = executable
        ? xc_rt_vm_commit_rwx(result, static_cast<unsigned long>(bytes))
        : xc_rt_vm_commit(result, static_cast<unsigned long>(bytes));
    if (rc || (!executable && !writable && xc_rt_vm_try_protect(result, static_cast<unsigned long>(bytes), 1, 0))) {
        unsigned char* reservationBase = static_cast<unsigned char*>(result) - guards * xc_rt_vm_page_size();
        if (xc_rt_vm_release(reservationBase))
            vmFailure();
        return nullptr;
    }
    return result;
}

void* OSAllocator::reserveAndCommit(size_t bytes, Usage usage, void* address, bool writable, bool executable, bool jitCageEnabled, unsigned guards)
{
    void* result = tryReserveAndCommit(bytes, usage, address, writable, executable, jitCageEnabled, guards);
    if (!result)
        vmFailure();
    return result;
}

void OSAllocator::commit(void* address, size_t bytes, bool writable, bool executable)
{
    if (!address || !bytes)
        vmFailure();
    int rc = executable
        ? xc_rt_vm_commit_rwx(address, static_cast<unsigned long>(bytes))
        : xc_rt_vm_commit(address, static_cast<unsigned long>(bytes));
    if (rc || (!executable && !writable && xc_rt_vm_try_protect(address, static_cast<unsigned long>(bytes), 1, 0)))
        vmFailure();
}

void OSAllocator::decommit(void* address, size_t bytes)
{
    if (!address || !bytes || xc_rt_vm_decommit(address, static_cast<unsigned long>(bytes)))
        vmFailure();
}

void OSAllocator::releaseDecommitted(void* address, size_t bytes, unsigned guards)
{
    if (!address || !bytes || guards > 1)
        vmFailure();
    unsigned char* base = static_cast<unsigned char*>(address) - guards * xc_rt_vm_page_size();
    // XDK MEM_RELEASE requires the original reservation base and dwSize == 0.
    if (xc_rt_vm_release(base))
        vmFailure();
}

void OSAllocator::hintMemoryNotNeededSoon(void*, size_t) { }

bool OSAllocator::tryProtect(void* address, size_t bytes, bool readable, bool writable)
{
    if (!address || !bytes || (writable && !readable))
        return false;
    return !xc_rt_vm_try_protect(address, static_cast<unsigned long>(bytes), readable, writable);
}

void OSAllocator::protect(void* address, size_t bytes, bool readable, bool writable)
{
    if (!tryProtect(address, bytes, readable, writable))
        vmFailure();
}

void OSAllocator::zeroFill(void* address, size_t bytes)
{
    memset(address, 0, bytes);
}

} // namespace WTF
