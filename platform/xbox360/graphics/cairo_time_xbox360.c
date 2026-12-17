#include "cairoint.h"
#include "cairo-time-private.h"

extern long long xc_runtime_clock_ns(int steady);

cairo_time_t
_cairo_time_get (void)
{
    return (cairo_time_t) xc_runtime_clock_ns(1);
}

int
_cairo_time_cmp (const void *a, const void *b)
{
    const cairo_time_t *ta = (const cairo_time_t *) a;
    const cairo_time_t *tb = (const cairo_time_t *) b;
    return _cairo_int64_cmp (*ta, *tb);
}

double
_cairo_time_to_s (cairo_time_t t)
{
    return _cairo_int64_to_double (t) * 1e-9;
}

cairo_time_t
_cairo_time_from_s (double t)
{
    return _cairo_double_to_int64 (t * 1e9);
}
