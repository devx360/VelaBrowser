/* XDK CRT format modifiers, limited to the BoringSSL call sites using them.
 * This is deliberately not a replacement implementation of <inttypes.h>. */
#ifndef XC_XBOX360_INTFORMATS_H
#define XC_XBOX360_INTFORMATS_H
#include <stdint.h>
#ifndef PRIu64
#define PRIu64 "I64u"
#endif
#ifndef PRIx32
#define PRIx32 "x"
#endif
#ifndef PRIX32
#define PRIX32 "X"
#endif
#endif
