#define hypotf _xdk_inline_hypotf
#include <xtl.h>
#include <stdio.h>
#include <stdarg.h>
#include <math.h>
#undef hypotf
#include "c99_api.h"
// XDK va_list is a pointer. Each CRT invocation takes its own copy.
extern "C" int vsnprintf(char *dest,size_t size,const char *format,va_list args) {
  va_list count_args=args;
  int required=_vscprintf(format,count_args);
  if(size) {
    va_list write_args=args;
    int written=_vsnprintf(dest,size,format,write_args);
    if(written<0 || (size_t)written>=size) dest[size-1]=0;
  }
  return required;
}
extern "C" int snprintf(char *dest,size_t size,const char *format,...) {
  va_list args;va_start(args,format);int n=vsnprintf(dest,size,format,args);va_end(args);return n;
}
extern "C" long lroundf(float x) {
  return (x >= 0.0f) ? (long)(x + 0.5f) : (long)(x - 0.5f);
}
extern "C" float copysignf(float x, float y) {
  union { float f; unsigned int u; } ux = { x }, uy = { y };
  ux.u = (ux.u & 0x7FFFFFFFu) | (uy.u & 0x80000000u);
  return ux.f;
}
extern "C" double exp2(double x) {
  return pow(2.0, x);
}
extern "C" float fmaxf(float x, float y) {
  if (x != x) return y;
  if (y != y) return x;
  return (x > y) ? x : y;
}
extern "C" float fminf(float x, float y) {
  if (x != x) return y;
  if (y != y) return x;
  return (x < y) ? x : y;
}
extern "C" float hypotf(float x, float y) {
  return (float)sqrt((double)x * (double)x + (double)y * (double)y);
}
extern "C" float _hypotf(float x, float y) {
  return hypotf(x, y);
}
extern "C" long lround(double x) {
  return (x >= 0.0) ? (long)(x + 0.5) : (long)(x - 0.5);
}
extern "C" long lrintf(float x) {
  return (x >= 0.0f) ? (long)(x + 0.5f) : (long)(x - 0.5f);
}
extern "C" long long strtoll(const char* s, char** endp, int base) {
  return _strtoi64(s, endp, base);
}
extern "C" unsigned long long strtoull(const char* s, char** endp, int base) {
  return _strtoui64(s, endp, base);
}
extern "C" double rint(double x) {
  return (x >= 0.0) ? floor(x + 0.5) : ceil(x - 0.5);
}
extern "C" float rintf(float x) {
  return (x >= 0.0f) ? floorf(x + 0.5f) : ceilf(x - 0.5f);
}
extern "C" int (isnan)(double x) {
  return x != x;
}
extern "C" int (signbit)(double x) {
  union { double d; unsigned long long u; } v = { x };
  return (v.u >> 63) != 0;
}
extern "C" double copysign(double x, double y) {
  union { double d; unsigned long long u; } ux = { x }, uy = { y };
  ux.u = (ux.u & 0x7FFFFFFFFFFFFFFFull) | (uy.u & 0x8000000000000000ull);
  return ux.d;
}
extern "C" float roundf(float x) {
  return (x >= 0.0f) ? floorf(x + 0.5f) : ceilf(x - 0.5f);
}
extern "C" float truncf(float x) {
  return (x >= 0.0f) ? floorf(x) : ceilf(x);
}
extern "C" float remainderf(float x, float y) {
  if (y == 0.0f) return 0.0f;
  float n = roundf(x / y);
  return x - n * y;
}
extern "C" float nextafterf(float x, float y) {
  if (x != x || y != y) return x + y;
  if (x == y) return y;
  union { float f; unsigned int u; } ux = { x };
  if (x == 0.0f) {
    ux.u = (y < 0.0f) ? 0x80000001u : 0x00000001u;
    return ux.f;
  }
  if ((x > 0.0f) == (y > x)) ux.u += 1u;
  else ux.u -= 1u;
  return ux.f;
}
#ifndef XC_WITH_BORINGSSL
extern "C" void EVP_PKEY_free(void* p) {
  (void)p;
}
#endif
#ifdef SecureZeroMemory
#undef SecureZeroMemory
#endif
extern "C" void* SecureZeroMemory(void* ptr, size_t cnt) {
  volatile unsigned char* p = static_cast<volatile unsigned char*>(ptr);
  while (cnt--) *p++ = 0;
  return ptr;
}
// sqlite3_os_init / sqlite3_os_end are implemented in xbox_sqlite_vfs.cpp
