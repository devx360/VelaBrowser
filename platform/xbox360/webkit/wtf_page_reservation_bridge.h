#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef struct xc_wtf_page_reservation_result {
    unsigned long page_size;
    unsigned long granularity;
    unsigned long reservation_bytes;
    unsigned long reserved_only_ok;
    unsigned long commit_zero_ok;
    unsigned long partial_commit_ok;
    unsigned long recommit_zero_ok;
    unsigned long protect_ok;
    unsigned long guard_pages_ok;
    unsigned long aligned_reserve_ok;
} xc_wtf_page_reservation_result;

int xc_wtf_page_reservation_test(xc_wtf_page_reservation_result* out);

#ifdef __cplusplus
}
#endif
