#ifndef XENOWEBKIT_ICU_JSC_UNICODE_BRIDGE_H
#define XENOWEBKIT_ICU_JSC_UNICODE_BRIDGE_H

struct xc_icu_jsc_unicode_result {
    unsigned long unicode_version_ok;
    unsigned long property_ok;
    unsigned long identifier_property_ok;
    unsigned long simple_case_ok;
    unsigned long full_casefold_ok;
    unsigned long nfc_instance_ok;
    unsigned long nfd_instance_ok;
    unsigned long nfc_normalize_ok;
    unsigned long nfd_normalize_ok;
    unsigned long normalization_check_ok;
};

extern "C" int xc_icu_jsc_unicode_test(struct xc_icu_jsc_unicode_result* out);

#endif
