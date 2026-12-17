// Header-free, shared XDK/Clang calling convention reference.
extern "C" unsigned mixed_i(unsigned a, double b, unsigned c, float d, unsigned e) { return a+c+e; }
extern "C" double mixed_f(unsigned a, double b, unsigned c, float d, unsigned e) { return b+d; }
extern "C" unsigned long long wide(unsigned a, unsigned long long b, unsigned c) { return b+c+a; }
extern "C" double floats9(double a,double b,double c,double d,double e,double f,double g,double h,double i) { return a+i; }
extern "C" unsigned tail_i(unsigned a,double b,unsigned c,float d,unsigned e,double f,unsigned g,float h,unsigned i) { return i; }
struct Pair { unsigned a,b; };
struct Triple { unsigned a,b,c; };
extern "C" Pair pair_return(unsigned a) { Pair p={a,a+1}; return p; }
extern "C" unsigned pair_arg(Pair p, unsigned x) { return p.a+p.b+x; }
extern "C" Triple triple_return(unsigned a) { Triple p={a,a+1,a+2}; return p; }
extern "C" unsigned triple_arg(Triple p, unsigned x) { return p.a+p.b+p.c+x; }
extern "C" unsigned byte_args(signed char a,unsigned char b,short c,unsigned short d) { return a+b+c+d; }
extern "C" unsigned xdk_callback(unsigned,unsigned);
extern "C" unsigned fp_live(unsigned x) { return xdk_callback(x,7)+x; }
struct Bytes3 { unsigned char a[3]; };
struct Bytes5 { unsigned char a[5]; };
extern "C" Bytes3 bytes3_return(unsigned char a) { Bytes3 p={{a,2,3}}; return p; }
extern "C" unsigned bytes3_arg(Bytes3 p, unsigned x) { return p.a[0]+p.a[2]+x; }
extern "C" Bytes5 bytes5_return(unsigned char a) { Bytes5 p={{a,2,3,4,5}}; return p; }
extern "C" unsigned bytes5_arg(Bytes5 p, unsigned x) { return p.a[0]+p.a[4]+x; }
extern "C" Triple triple_nested(unsigned a) {
    Triple p={a,xdk_callback(a,7),xdk_callback(a,11)}; return p;
}
struct One { unsigned char a; };
struct Two { unsigned short a; };
struct Four { unsigned a; };
extern "C" One one_return(unsigned a) { One p={(unsigned char)a}; return p; }
extern "C" Two two_return(unsigned a) { Two p={(unsigned short)a}; return p; }
extern "C" Four four_return(unsigned a) { Four p={a}; return p; }
extern "C" double floats14(double a,double b,double c,double d,double e,double f,double g,
    double h,double i,double j,double k,double l,double m,double n) { return a+m+n; }
typedef unsigned (*Callback)(unsigned,unsigned);
extern "C" unsigned indirect_call(Callback p,unsigned a,unsigned b) { return p(a,b); }
extern "C" unsigned type_layout() {
    return sizeof(void*) | (sizeof(long)<<4) | (sizeof(long long)<<8) |
        (sizeof(long double)<<12) | (sizeof(wchar_t)<<16) | (sizeof(bool)<<20);
}
extern "C" unsigned char_signed() { return (char)0xff < 0; }
