#ifndef XENOWEBKIT_ICU_ABI_BRIDGE_H
#define XENOWEBKIT_ICU_ABI_BRIDGE_H

struct xc_icu_abi_result {
    unsigned long icu_major;
    unsigned long icu_minor;
    unsigned long pointer_size;
    unsigned long wchar_size;
    unsigned long uchar_size;
    unsigned long uchar32_size;
    unsigned long macro_big_endian;
    unsigned long runtime_big_endian;
    unsigned long charset_ascii;
    unsigned long charset_utf8;
    unsigned long utf8_decode_ok;
    unsigned long utf16_roundtrip_ok;
};

extern "C" int xc_icu_abi_test(struct xc_icu_abi_result* out);

#endif
