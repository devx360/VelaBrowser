// Compiled independently by Clang and XDK; only Clang copy joins the image.
extern "C" unsigned args9(unsigned a,unsigned b,unsigned c,unsigned d,
    unsigned e,unsigned f,unsigned g,unsigned h,unsigned i) { return i; }
extern "C" unsigned args12(unsigned a,unsigned b,unsigned c,unsigned d,
    unsigned e,unsigned f,unsigned g,unsigned h,unsigned i,unsigned j,
    unsigned k,unsigned l) { return i+2*j+3*k+4*l; }
extern "C" unsigned args16(unsigned a,unsigned b,unsigned c,unsigned d,
    unsigned e,unsigned f,unsigned g,unsigned h,unsigned i,unsigned j,
    unsigned k,unsigned l,unsigned m,unsigned n,unsigned o,unsigned p) {
    return i+2*j+3*k+4*l+5*m+6*n+7*o+8*p;
}
extern "C" unsigned xdk_args12(unsigned,unsigned,unsigned,unsigned,unsigned,
    unsigned,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned);
extern "C" unsigned args_outbound(unsigned seed) {
    return xdk_args12(seed,2,3,4,5,6,7,8,9,10,11,12);
}
