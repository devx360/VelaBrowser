/* Xbox 360/XDK C99 <math.h> compatibility for the WPE libc++ profile.
 *
 * The XDK CRT math header predates parts of the C99 floating-point surface
 * expected by modern libc++.  libc++'s <math.h> wrapper uses #include_next to
 * reach this target header, so preserve all XDK declarations first and only
 * provide definitions that the platform header did not supply.
 */
#ifndef XC_XBOX360_C_MATH_H
#define XC_XBOX360_C_MATH_H

#if defined(__has_include_next)
#  if __has_include_next(<math.h>)
#    include_next <math.h>
#  else
#    error "Xbox 360 math compatibility header could not find the XDK <math.h>"
#  endif
#else
#  include_next <math.h>
#endif

/* C99 fpclassify categories.  __builtin_fpclassify returns exactly the value
 * corresponding to the detected category, so only stable, distinct integer
 * constants are required.  These match the conventional C99/GNU numbering. */
#ifndef FP_NAN
#  define FP_NAN 0
#endif
#ifndef FP_INFINITE
#  define FP_INFINITE 1
#endif
#ifndef FP_ZERO
#  define FP_ZERO 2
#endif
#ifndef FP_SUBNORMAL
#  define FP_SUBNORMAL 3
#endif
#ifndef FP_NORMAL
#  define FP_NORMAL 4
#endif

/* C99 ilogb exceptional results. */
#ifndef FP_ILOGB0
#  define FP_ILOGB0 (-2147483647 - 1)
#endif
#ifndef FP_ILOGBNAN
#  define FP_ILOGBNAN (-2147483647 - 1)
#endif

/* C99 floating constants.  Clang's target builtins produce values in the
 * target floating-point format without depending on a newer CRT. */
#ifndef HUGE_VAL
#  define HUGE_VAL (__builtin_huge_val())
#endif
#ifndef HUGE_VALF
#  define HUGE_VALF (__builtin_huge_valf())
#endif
#ifndef HUGE_VALL
#  define HUGE_VALL (__builtin_huge_vall())
#endif
#ifndef INFINITY
#  define INFINITY (__builtin_inff())
#endif
#ifndef NAN
#  define NAN (__builtin_nanf(""))
#endif

#ifndef MATH_ERRNO
#  define MATH_ERRNO 1
#endif
#ifndef MATH_ERREXCEPT
#  define MATH_ERREXCEPT 2
#endif
/* The legacy XDK CRT does not expose fenv exception reporting as C99
 * math_errhandling.  Advertising errno is the conservative compatibility
 * contract when the CRT did not already define its own value. */
#ifndef math_errhandling
#  define math_errhandling MATH_ERRNO
#endif

/* XDK has modf but no C99 truncf. Preserve signed zero, NaN and infinity
 * without introducing a missing truncf CRT symbol through a builtin. */
#if defined(_XBOX)
static inline float truncf(float value)
{
    double integral;
    (void)modf((double)value, &integral);
    return (float)integral;
}
#endif

#endif /* XC_XBOX360_C_MATH_H */
