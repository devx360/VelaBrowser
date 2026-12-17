// XDK side: C ABI only. No STL, allocation ownership or C++ objects cross it.
extern "C" unsigned modern_entry(unsigned);
extern "C" double modern_fp(double, float);
extern "C" unsigned modern_args(unsigned,unsigned,unsigned,unsigned,unsigned,
    unsigned,unsigned,unsigned,unsigned,unsigned);
extern "C" unsigned xdk_callback(unsigned a, unsigned b) { return a ^ b; }
extern "C" unsigned xdk_touch(volatile unsigned char* p,unsigned n) { return p[0]+p[n-1]; }
extern "C" unsigned xdk_args12(unsigned a,unsigned b,unsigned c,unsigned d,
    unsigned e,unsigned f,unsigned g,unsigned h,unsigned i,unsigned j,
    unsigned k,unsigned l) { return a+i+2*j+3*k+4*l; }
// Satisfy the compiler's FP marker without introducing a second CRT.
extern "C" { int _fltused = 0; }
volatile unsigned toolchain_result = 0;
void __cdecl main() {
    unsigned failures = 0;
    if (modern_entry(7) != (62u ^ 10u)) failures |= 1;
    if (modern_fp(1.5, 2.25f) != 3.75) failures |= 2;
    if (modern_args(1,2,3,4,5,6,7,8,9,10) != 385) failures |= 4;
    toolchain_result = 0x36000000u | failures;
    // Packaging corpus only: no display or deployment. Never claim runtime pass
    // from a successful link. Runtime reporting will join the integrated shell.
}
