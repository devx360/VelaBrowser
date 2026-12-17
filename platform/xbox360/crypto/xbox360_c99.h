/* Missing C99 runtime interface for libc++ header bring-up.
 * No implementation or successful-link claim: reachable calls must resolve
 * to a tested Xbox backend, never a no-op or an incompatible CRT alias. */
#ifndef XC_XBOX360_C99_H
#define XC_XBOX360_C99_H
#include <stddef.h>
#include <stdarg.h>
#include <stdio.h>
#ifdef __cplusplus
extern "C" {
#endif
long long atoll(const char *s);
long long strtoll(const char *s, char **end, int base);
unsigned long long strtoull(const char *s, char **end, int base);
float strtof(const char *s, char **end);
long double strtold(const char *s, char **end);
void _Exit(int status);
int snprintf(char *out, size_t size, const char *format, ...);
int vfscanf(FILE *stream, const char *format, va_list ap);
int vsscanf(const char *str, const char *format, va_list ap);
#ifdef __cplusplus
}
#endif
#endif
