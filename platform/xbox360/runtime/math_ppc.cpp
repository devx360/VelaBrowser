// The sized Xenon ABI has 32-bit long and IEEE binary64 double. Implement the
// missing operations that have exact native instructions, without replacing
// fma by separately rounded multiplication/addition or lrint by truncation.
#include <stdint.h>
static_assert(sizeof(long) == 4 && sizeof(double) == 8);
extern "C" double fma(double x, double y, double z)
{
    double result;
    __asm__ volatile("fmadd %0,%1,%2,%3" : "=f"(result) : "f"(x), "f"(y), "f"(z));
    return result;
}
extern "C" long lrint(double value)
{
    union { double floating; uint64_t bits; } converted;
    // fctiw follows FPSCR rounding and sets the real FPU exception flags.
    __asm__ volatile("fctiw %0,%1" : "=f"(converted.floating) : "f"(value));
    return static_cast<long>(static_cast<unsigned long>(converted.bits));
}
