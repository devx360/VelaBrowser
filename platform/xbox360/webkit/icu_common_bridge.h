#ifndef XENOWEBKIT_ICU_COMMON_BRIDGE_H
#define XENOWEBKIT_ICU_COMMON_BRIDGE_H

struct xc_icu_common_result {
    unsigned long error_name_ok;
    unsigned long strlen_ok;
    unsigned long strcmp_ok;
    unsigned long to_utf8_ok;
    unsigned long from_utf8_ok;
    unsigned long roundtrip_ok;
};

extern "C" int xc_icu_common_test(struct xc_icu_common_result* out);

#endif
