#ifndef XC_XBOX360_C_TIME_H
#define XC_XBOX360_C_TIME_H
#include_next <time.h>
#if defined(_XBOX)
#ifdef __cplusplus
extern "C" {
#endif
/* Reentrant POSIX signatures, backed by the XDK's caller-owned secure CRT. */
static inline struct tm* localtime_r(const time_t* source, struct tm* result)
{
    return localtime_s(result, source) ? 0 : result;
}
static inline struct tm* gmtime_r(const time_t* source, struct tm* result)
{
    return gmtime_s(result, source) ? 0 : result;
}
#ifdef __cplusplus
}
#endif
#endif
#endif
