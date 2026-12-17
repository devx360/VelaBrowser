#include <xtl.h>
#include <string.h>
#include "wtf_platform_probe.h"

static unsigned long low_alignment(unsigned long value)
{
    if (!value)
        return 0;
    return value & (~value + 1u);
}

extern "C" unsigned long xc_wtf_probe_vm(xc_wtf_vm_result* out_result)
{
    const SIZE_T reserve_size = 128u * 1024u;
    const SIZE_T commit_size = 64u * 1024u;
    unsigned long failures = 0;
    if (out_result)
        ZeroMemory(out_result, sizeof(*out_result));

    BYTE* base = static_cast<BYTE*>(VirtualAlloc(NULL, reserve_size, MEM_RESERVE, PAGE_READWRITE));
    if (!base) {
        ++failures;
    } else {
        if (out_result) {
            out_result->reserve_address = reinterpret_cast<unsigned long>(base);
            out_result->reserve_alignment = low_alignment(reinterpret_cast<unsigned long>(base));
        }

        BYTE* committed = static_cast<BYTE*>(VirtualAlloc(base, commit_size, MEM_COMMIT, PAGE_READWRITE));
        if (committed != base) {
            ++failures;
        } else {
            bool zero = true;
            for (unsigned i = 0; i < 256; ++i)
                zero = zero && base[i] == 0;
            if (!zero)
                ++failures;

            for (unsigned i = 0; i < 256; ++i)
                base[i] = static_cast<BYTE>(i ^ 0x5a);
            bool pattern = true;
            for (unsigned i = 0; i < 256; ++i)
                pattern = pattern && base[i] == static_cast<BYTE>(i ^ 0x5a);
            if (!pattern)
                ++failures;

            DWORD old_protect = 0;
            if (!VirtualProtect(base, commit_size, PAGE_READONLY, &old_protect))
                ++failures;
            else {
                DWORD ignored = 0;
                if (!VirtualProtect(base, commit_size, PAGE_READWRITE, &ignored))
                    ++failures;
            }

            if (!VirtualFree(base, commit_size, MEM_DECOMMIT)) {
                ++failures;
            } else {
                BYTE* recommitted = static_cast<BYTE*>(VirtualAlloc(base, commit_size, MEM_COMMIT, PAGE_READWRITE));
                if (recommitted != base) {
                    ++failures;
                } else {
                    bool zero_after_recommit = true;
                    for (unsigned i = 0; i < 256; ++i)
                        zero_after_recommit = zero_after_recommit && base[i] == 0;
                    if (!zero_after_recommit)
                        ++failures;
                    if (!VirtualFree(base, commit_size, MEM_DECOMMIT))
                        ++failures;
                }
            }
        }

        /* MEM_RELEASE follows Win32 semantics: size must be zero. */
        if (!VirtualFree(base, 0, MEM_RELEASE))
            ++failures;
    }

    /* A deliberately tiny request records the reservation alignment selected by XDK. */
    BYTE* small = static_cast<BYTE*>(VirtualAlloc(NULL, 1, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    if (!small) {
        ++failures;
    } else {
        if (out_result) {
            out_result->small_address = reinterpret_cast<unsigned long>(small);
            out_result->small_alignment = low_alignment(reinterpret_cast<unsigned long>(small));
        }
        small[0] = 0xa5;
        if (small[0] != 0xa5)
            ++failures;
        if (!VirtualFree(small, 0, MEM_RELEASE))
            ++failures;
    }

    if (out_result)
        out_result->failures = failures;
    return failures;
}
