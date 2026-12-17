#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef struct xc_bmalloc_vm_result {
    unsigned long page_size;
    unsigned long physical_page_size;
    unsigned long allocation_granularity;
    unsigned long reservation_address;
    unsigned long aligned_address;
    unsigned long reserve_commit_zero_ok;
    unsigned long decommit_recommit_zero_ok;
    unsigned long zero_and_purge_ok;
    unsigned long revoke_ok;
    unsigned long aligned_reservation_ok;
} xc_bmalloc_vm_result;

int xc_bmalloc_vm_test(xc_bmalloc_vm_result* out_result);

#ifdef __cplusplus
}
#endif
