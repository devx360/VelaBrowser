/* Xbox title applications have no inherited process environment. */
#ifndef XC_XBOX360_C_STDLIB_H
#define XC_XBOX360_C_STDLIB_H
#include_next <stdlib.h>
#if defined(_XBOX)
#ifdef __cplusplus
extern "C" {
#endif
static inline char* getenv(const char* name)
{
    (void)name;
    return 0; /* All environment variable names are absent. */
}
#ifdef __cplusplus
}
#endif
#endif
#endif
