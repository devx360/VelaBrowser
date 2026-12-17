#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef struct xc_jsc_register_stack_result {
    unsigned long register_bytes;
    unsigned long value_bytes;
    unsigned long page_bytes;
    unsigned long capacity_bytes;
    unsigned long initial_committed;
    unsigned long expanded_committed;
    unsigned long reserved_only_ok;
    unsigned long backward_growth_ok;
    unsigned long int_registers_ok;
    unsigned long scalar_registers_ok;
    unsigned long encoded_roundtrip_ok;
    unsigned long shrink_recommit_zero_ok;
    unsigned long stack_boundaries_ok;
} xc_jsc_register_stack_result;

int xc_jsc_register_stack_test(xc_jsc_register_stack_result* out);

#ifdef __cplusplus
}
#endif
