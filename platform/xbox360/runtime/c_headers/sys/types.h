/* Restore legacy CRT aliases hidden by Clang's __STDC__ setting.
 * These match the XDK CRT ABI; in particular off_t remains 32-bit.
 * Large-file support must use an explicit 64-bit platform API.
 */
#ifndef XC_XBOX360_SYS_TYPES_H
#define XC_XBOX360_SYS_TYPES_H
#include_next <sys/types.h>
#if defined(_XBOX) && __STDC__
typedef _ino_t ino_t;
typedef _off_t off_t;
#endif
#endif
