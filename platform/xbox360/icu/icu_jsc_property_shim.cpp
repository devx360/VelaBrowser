#include <unicode/uchar.h>
#include <unicode/utypes.h>

// ICU stores ID_Start and ID_Continue as bits 24 and 25 in additional
// properties vector column 1 (uprops.h). JSC 2.54 uses u_hasBinaryProperty()
// only for these two selectors during lexical identifier classification.
// Keep this bootstrap shim deliberately narrow; unsupported selectors return false.
extern "C" uint32_t u_getUnicodeProperties(UChar32 c, int32_t column);

U_CAPI UBool U_EXPORT2 u_hasBinaryProperty(UChar32 c, UProperty which)
{
    constexpr uint32_t kIdStartMask = 1u << 24;
    constexpr uint32_t kIdContinueMask = 1u << 25;
    const uint32_t properties = u_getUnicodeProperties(c, 1);
    switch (which) {
    case UCHAR_ID_START:
        return (properties & kIdStartMask) != 0;
    case UCHAR_ID_CONTINUE:
        return (properties & kIdContinueMask) != 0;
    default:
        return false;
    }
}
