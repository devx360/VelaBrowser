// LLVM AtomicExpandPass's sized 64-bit libcall ABI, implemented with real
// XDK interlocked operations. Xenon's weak ordering requires full sync here;
// XDK MemoryBarrier is only lwsync. All orders deliberately receive seq_cst
// strength. Sized libcalls require at least eight-byte target alignment.
#if defined(XC_RUNTIME_HOST_TEST)
#include <windows.h>
#define XC_ATOMIC_FULL_BARRIER() MemoryBarrier()
#else
#include <xtl.h>
#define XC_ATOMIC_FULL_BARRIER() __sync()
#endif
#include <stdlib.h>
#include <string.h>

typedef unsigned __int64 AtomicWord;
static volatile LONG64* target(volatile void* p)
{
    if (!p || (reinterpret_cast<size_t>(p) & 7)) abort();
    return static_cast<volatile LONG64*>(p);
}

extern "C" AtomicWord __atomic_load_8(const volatile void* p, int)
{
    if (!p || (reinterpret_cast<size_t>(p) & 7)) abort();
    XC_ATOMIC_FULL_BARRIER();
#if defined(XC_RUNTIME_HOST_TEST)
    AtomicWord value = InterlockedCompareExchange64(target(const_cast<volatile void*>(p)), 0, 0);
#else
    /* Xenon 64-bit aligned ld is natively atomic and safe on read-only mappings (.rdata / PAGE_READONLY). */
    AtomicWord value = *static_cast<const volatile AtomicWord*>(p);
#endif
    XC_ATOMIC_FULL_BARRIER();
    return value;
}
extern "C" void __atomic_store_8(volatile void* p, AtomicWord value, int)
{
    XC_ATOMIC_FULL_BARRIER();
    InterlockedExchange64(target(p), static_cast<LONG64>(value));
    XC_ATOMIC_FULL_BARRIER();
}
extern "C" bool __atomic_compare_exchange_8(volatile void* p, void* expected, AtomicWord desired, int, int)
{
    AtomicWord compare;
    memcpy(&compare, expected, sizeof(compare));
    XC_ATOMIC_FULL_BARRIER();
    AtomicWord previous = InterlockedCompareExchange64(target(p), static_cast<LONG64>(desired), static_cast<LONG64>(compare));
    XC_ATOMIC_FULL_BARRIER();
    if (previous == compare) return true;
    memcpy(expected, &previous, sizeof(previous));
    return false;
}

#define XC_ATOMIC_RMW(name, operation) \
extern "C" AtomicWord name(volatile void* p, AtomicWord value, int) \
{ \
    XC_ATOMIC_FULL_BARRIER(); \
    AtomicWord previous = operation(target(p), static_cast<LONG64>(value)); \
    XC_ATOMIC_FULL_BARRIER(); \
    return previous; \
}
XC_ATOMIC_RMW(__atomic_exchange_8, InterlockedExchange64)
XC_ATOMIC_RMW(__atomic_fetch_add_8, InterlockedExchangeAdd64)
XC_ATOMIC_RMW(__atomic_fetch_and_8, InterlockedAnd64)
XC_ATOMIC_RMW(__atomic_fetch_or_8, InterlockedOr64)
XC_ATOMIC_RMW(__atomic_fetch_xor_8, InterlockedXor64)
#undef XC_ATOMIC_RMW

extern "C" AtomicWord __atomic_fetch_sub_8(volatile void* p, AtomicWord value, int order)
{
    return __atomic_fetch_add_8(p, AtomicWord(0) - value, order);
}
