#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Narrow C ABI used by the WTF platform capability XEX.
 *
 * This is intentionally not a WebKit ABI.  The probe exists to measure the
 * Xbox 360 primitives before they are wired into WTF/bmalloc.
 */
typedef struct xc_wtf_stack_info {
    unsigned long stack_pointer;
    unsigned long pcr_pointer;
    unsigned long pcr_self;
    unsigned long current_thread;
    unsigned long stack_base;
    unsigned long stack_limit;
} xc_wtf_stack_info;

typedef struct xc_wtf_vm_result {
    unsigned long reserve_address;
    unsigned long reserve_alignment;
    unsigned long small_address;
    unsigned long small_alignment;
    unsigned long failures;
} xc_wtf_vm_result;

/* Reads r1/r13 and the stack fields exposed by the Xbox per-thread PCR. */
int xc_wtf_probe_stack(xc_wtf_stack_info* out_info);

/* Exercises the exact reserve/commit/protect/decommit/release primitives WTF needs. */
unsigned long xc_wtf_probe_vm(xc_wtf_vm_result* out_result);

#ifdef __cplusplus
}
#endif
