#include "icu_abi_bridge.h"

#include <unicode/utypes.h>
#include <unicode/uversion.h>
#include <unicode/utf8.h>
#include <unicode/utf16.h>

static unsigned long runtime_is_big_endian()
{
    const unsigned int value = 0x01020304u;
    return *reinterpret_cast<const unsigned char*>(&value) == 0x01u ? 1u : 0u;
}

extern "C" int xc_icu_abi_test(struct xc_icu_abi_result* out)
{
    if (!out)
        return 0;

    out->icu_major = U_ICU_VERSION_MAJOR_NUM;
    out->icu_minor = U_ICU_VERSION_MINOR_NUM;
    out->pointer_size = sizeof(void*);
    out->wchar_size = sizeof(wchar_t);
    out->uchar_size = sizeof(UChar);
    out->uchar32_size = sizeof(UChar32);
    out->macro_big_endian = U_IS_BIG_ENDIAN ? 1u : 0u;
    out->runtime_big_endian = runtime_is_big_endian();
    out->charset_ascii = U_CHARSET_FAMILY == U_ASCII_FAMILY ? 1u : 0u;
    out->charset_utf8 = U_CHARSET_IS_UTF8 ? 1u : 0u;

    const unsigned char utf8[] = { 0xf0u, 0x9fu, 0x98u, 0x80u };
    int32_t i = 0;
    UChar32 codePoint = 0;
    U8_NEXT(utf8, i, 4, codePoint);
    out->utf8_decode_ok = (i == 4 && codePoint == 0x1f600) ? 1u : 0u;

    UChar utf16[2] = { 0, 0 };
    int32_t length = 0;
    UBool appendError = false;
    U16_APPEND(utf16, length, 2, 0x1f600, appendError);
    int32_t j = 0;
    UChar32 roundTrip = 0;
    U16_NEXT(utf16, j, length, roundTrip);
    out->utf16_roundtrip_ok = (!appendError && length == 2 && j == 2
        && utf16[0] == 0xd83d && utf16[1] == 0xde00 && roundTrip == 0x1f600) ? 1u : 0u;

    return out->icu_major == 74
        && out->pointer_size == 4
        && out->wchar_size == 2
        && out->uchar_size == 2
        && out->uchar32_size == 4
        && out->macro_big_endian == 1
        && out->runtime_big_endian == 1
        && out->charset_ascii == 1
        && out->charset_utf8 == 1
        && out->utf8_decode_ok == 1
        && out->utf16_roundtrip_ok == 1;
}
