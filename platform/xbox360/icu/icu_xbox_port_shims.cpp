#include <unicode/utypes.h>
#include <stdint.h>

// Pulling all of ICU putil.cpp into the JSC Unicode bootstrap would also pull
// Unix filesystem/timezone/dlopen surfaces which do not exist on Xbox 360.
// UnicodeString only needs the checked 32-bit addition helper from that TU.
U_CAPI UBool U_EXPORT2 uprv_add32_overflow(int32_t a, int32_t b, int32_t* result)
{
    const int64_t sum = static_cast<int64_t>(a) + static_cast<int64_t>(b);
    *result = static_cast<int32_t>(sum);
    return sum != static_cast<int64_t>(*result);
}
