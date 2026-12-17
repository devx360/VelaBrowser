#include "icu_jsc_unicode_bridge.h"

#include <unicode/uchar.h>
#include <unicode/ustring.h>
#include <unicode/unorm2.h>
#include <unicode/uversion.h>

static bool equal_u16(const UChar* a, int32_t aLength, const UChar* b, int32_t bLength)
{
    if (aLength != bLength)
        return false;
    for (int32_t i = 0; i < aLength; ++i) {
        if (a[i] != b[i])
            return false;
    }
    return true;
}

extern "C" int xc_icu_jsc_unicode_test(struct xc_icu_jsc_unicode_result* out)
{
    if (!out)
        return 0;

    *out = {};

    UVersionInfo unicodeVersion = { 0, 0, 0, 0 };
    u_getUnicodeVersion(unicodeVersion);
    out->unicode_version_ok = unicodeVersion[0] == 15 && unicodeVersion[1] == 1;

    out->property_ok =
        u_charType(0x0041) == U_UPPERCASE_LETTER
        && u_charType(0x0061) == U_LOWERCASE_LETTER
        && u_charType(0x1f600) == U_OTHER_SYMBOL
        && u_isUWhiteSpace(0x2003)
        && !u_isUWhiteSpace(0x0041);

    // These two binary properties are directly used by JSC's lexer.
    out->identifier_property_ok =
        u_hasBinaryProperty(0x0041, UCHAR_ID_START)
        && u_hasBinaryProperty(0x03a9, UCHAR_ID_START)
        && !u_hasBinaryProperty(0x0030, UCHAR_ID_START)
        && u_hasBinaryProperty(0x0030, UCHAR_ID_CONTINUE)
        && u_hasBinaryProperty(0x005f, UCHAR_ID_CONTINUE);

    out->simple_case_ok =
        u_tolower(0x0041) == 0x0061
        && u_toupper(0x0061) == 0x0041
        && u_tolower(0x03a9) == 0x03c9
        && u_toupper(0x03c9) == 0x03a9;

    // Full case folding proves that ICU's multi-code-point case data is active:
    // U+00DF LATIN SMALL LETTER SHARP S folds to "ss".
    const UChar sharpS[] = { 0x00df };
    UChar folded[8] = {};
    UErrorCode status = U_ZERO_ERROR;
    int32_t foldedLength = u_strFoldCase(folded, 8, sharpS, 1, U_FOLD_CASE_DEFAULT, &status);
    const UChar expectedFolded[] = { 0x0073, 0x0073 };
    out->full_casefold_ok = U_SUCCESS(status) && equal_u16(folded, foldedLength, expectedFolded, 2);

    status = U_ZERO_ERROR;
    const UNormalizer2* nfc = unorm2_getNFCInstance(&status);
    out->nfc_instance_ok = U_SUCCESS(status) && nfc;

    status = U_ZERO_ERROR;
    const UNormalizer2* nfd = unorm2_getNFDInstance(&status);
    out->nfd_instance_ok = U_SUCCESS(status) && nfd;

    // e + COMBINING ACUTE ACCENT -> U+00E9 under NFC.
    const UChar decomposed[] = { 0x0065, 0x0301 };
    const UChar composed[] = { 0x00e9 };
    UChar normalized[8] = {};
    status = U_ZERO_ERROR;
    int32_t normalizedLength = nfc ? unorm2_normalize(nfc, decomposed, 2, normalized, 8, &status) : 0;
    out->nfc_normalize_ok = U_SUCCESS(status) && equal_u16(normalized, normalizedLength, composed, 1);

    // U+00E9 -> e + COMBINING ACUTE ACCENT under NFD.
    for (unsigned i = 0; i < 8; ++i)
        normalized[i] = 0;
    status = U_ZERO_ERROR;
    normalizedLength = nfd ? unorm2_normalize(nfd, composed, 1, normalized, 8, &status) : 0;
    out->nfd_normalize_ok = U_SUCCESS(status) && equal_u16(normalized, normalizedLength, decomposed, 2);

    status = U_ZERO_ERROR;
    const UBool composedIsNFC = nfc ? unorm2_isNormalized(nfc, composed, 1, &status) : false;
    const UBool decomposedIsNFC = nfc ? unorm2_isNormalized(nfc, decomposed, 2, &status) : true;
    out->normalization_check_ok = U_SUCCESS(status) && composedIsNFC && !decomposedIsNFC;

    return out->unicode_version_ok
        && out->property_ok
        && out->identifier_property_ok
        && out->simple_case_ok
        && out->full_casefold_ok
        && out->nfc_instance_ok
        && out->nfd_instance_ok
        && out->nfc_normalize_ok
        && out->nfd_normalize_ok
        && out->normalization_check_ok;
}
