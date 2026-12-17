/* Standard timeval layout for the Clang-side BoringSSL API boundary.
 * The XDK bridge uses its own headers; do not include both in one unit. */
#ifndef XC_XBOX360_TIMEVAL_H
#define XC_XBOX360_TIMEVAL_H
#if !defined(OPENSSL_XBOX360)
#error "This ABI declaration is for the Xbox target only"
#endif
struct timeval { long tv_sec; long tv_usec; };
#if defined(__cplusplus)
static_assert(sizeof(long) == 4 && sizeof(timeval) == 8, "Xbox timeval ABI");
#endif
#endif
