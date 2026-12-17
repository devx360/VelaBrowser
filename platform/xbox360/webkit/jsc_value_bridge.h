#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef struct xc_jsc_value_result {
    unsigned long encoded_size;
    unsigned long descriptor_size;
    unsigned long value_size;
    unsigned long tag_offset;
    unsigned long payload_offset;
    unsigned long endian_bytes_ok;
    unsigned long int32_ok;
    unsigned long negative_int32_ok;
    unsigned long encoded_int32_ok;
    unsigned long boolean_ok;
    unsigned long null_undefined_ok;
    unsigned long double_ok;
    unsigned long negative_zero_ok;
    unsigned long nan_purification_ok;
} xc_jsc_value_result;

int xc_jsc_value_test(xc_jsc_value_result* result);

#ifdef __cplusplus
}
#endif
