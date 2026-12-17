#if defined(__clang__)
typedef __builtin_va_list local_va_list;
#define LOCAL_START(ap, last) __builtin_va_start(ap, last)
#define LOCAL_ARG(ap, type) __builtin_va_arg(ap, type)
#define LOCAL_END(ap) __builtin_va_end(ap)
#else
#include <stdarg.h>
typedef va_list local_va_list;
#define LOCAL_START(ap, last) va_start(ap, last)
#define LOCAL_ARG(ap, type) va_arg(ap, type)
#define LOCAL_END(ap) va_end(ap)
#endif
extern "C" unsigned var_i(unsigned first, ...) {
    local_va_list ap; LOCAL_START(ap,first);
    unsigned a=LOCAL_ARG(ap,unsigned);
    unsigned b=LOCAL_ARG(ap,unsigned);
    LOCAL_END(ap); return first+a+b;
}
extern "C" double var_f(unsigned first, ...) {
    local_va_list ap; LOCAL_START(ap,first);
    double a=LOCAL_ARG(ap,double);
    double b=LOCAL_ARG(ap,double);
    LOCAL_END(ap); return a+b;
}
extern "C" unsigned var_call_i(unsigned x) { return var_i(x, 11u, 17u); }
extern "C" double var_call_f(unsigned x,double a,double b) { return var_f(x,a,b); }
extern "C" double var_fixed_f(double first, ...) {
    local_va_list ap; LOCAL_START(ap,first);
    double a=LOCAL_ARG(ap,double); LOCAL_END(ap); return first+a;
}
extern "C" double var_call_fixed(double a,double b) { return var_fixed_f(a,b); }
extern "C" unsigned var_ten(unsigned first, ...) {
    local_va_list ap; LOCAL_START(ap,first);
    unsigned total=first;
    for(unsigned i=0;i<10;++i) total+=LOCAL_ARG(ap,unsigned);
    LOCAL_END(ap); return total;
}
extern "C" unsigned var_call_ten(unsigned x) { return var_ten(x,1u,2u,3u,4u,5u,6u,7u,8u,9u,10u); }
