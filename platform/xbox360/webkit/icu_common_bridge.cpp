#include "icu_common_bridge.h"

#include <unicode/ustring.h>
#include <unicode/utypes.h>

static bool bytes_equal(const char* left, const unsigned char* right, int length)
{
    for (int i = 0; i < length; ++i) {
        if (static_cast<unsigned char>(left[i]) != right[i])
            return false;
    }
    return true;
}

static bool ascii_equal(const char* left, const char* right)
{
    if (!left || !right)
        return false;
    while (*left && *right) {
        if (*left++ != *right++)
            return false;
    }
    return *left == *right;
}

extern "C" int xc_icu_common_test(struct xc_icu_common_result* out)
{
    if (!out)
        return 0;

    out->error_name_ok = 0;
    out->strlen_ok = 0;
    out->strcmp_ok = 0;
    out->to_utf8_ok = 0;
    out->from_utf8_ok = 0;
    out->roundtrip_ok = 0;

    out->error_name_ok = ascii_equal(u_errorName(U_ZERO_ERROR), "U_ZERO_ERROR") ? 1u : 0u;

    // 'A' followed by U+1F600 (UTF-16 surrogate pair), then NUL.
    const UChar source[] = { 0x0041, 0xd83d, 0xde00, 0x0000 };
    const UChar same[] = { 0x0041, 0xd83d, 0xde00, 0x0000 };
    const UChar different[] = { 0x0042, 0x0000 };
    out->strlen_ok = u_strlen(source) == 3 ? 1u : 0u;
    out->strcmp_ok = (u_strcmp(source, same) == 0 && u_strcmp(source, different) < 0) ? 1u : 0u;

    char utf8[16] = { 0 };
    int32_t utf8Length = -1;
    UErrorCode status = U_ZERO_ERROR;
    u_strToUTF8(utf8, static_cast<int32_t>(sizeof(utf8)), &utf8Length, source, 3, &status);
    const unsigned char expected[] = { 0x41, 0xf0, 0x9f, 0x98, 0x80 };
    out->to_utf8_ok = (U_SUCCESS(status) && utf8Length == 5 && bytes_equal(utf8, expected, 5)) ? 1u : 0u;

    UChar decoded[8] = { 0 };
    int32_t decodedLength = -1;
    status = U_ZERO_ERROR;
    u_strFromUTF8(decoded, 8, &decodedLength, utf8, utf8Length, &status);
    out->from_utf8_ok = (U_SUCCESS(status) && decodedLength == 3) ? 1u : 0u;
    out->roundtrip_ok = (out->from_utf8_ok && u_strcmp(source, decoded) == 0) ? 1u : 0u;

    return out->error_name_ok
        && out->strlen_ok
        && out->strcmp_ok
        && out->to_utf8_ok
        && out->from_utf8_ok
        && out->roundtrip_ok;
}
