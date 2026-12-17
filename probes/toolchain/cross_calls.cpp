extern "C" unsigned xdk_mixed_i(unsigned,double,unsigned,float,unsigned);
extern "C" double xdk_mixed_f(unsigned,double,unsigned,float,unsigned);
extern "C" unsigned long long xdk_wide(unsigned,unsigned long long,unsigned);
struct Pair { unsigned a,b; };
struct Triple { unsigned a,b,c; };
extern "C" Pair xdk_pair_return(unsigned);
extern "C" unsigned xdk_pair_arg(Pair,unsigned);
extern "C" Triple xdk_triple_return(unsigned);
extern "C" unsigned xdk_triple_arg(Triple,unsigned);
extern "C" unsigned call_mixed(unsigned x) { return xdk_mixed_i(x,1.25,23,2.5f,29); }
extern "C" double call_mixed_fp(unsigned x) { return xdk_mixed_f(x,1.25,23,2.5f,29); }
extern "C" unsigned long long call_wide(unsigned x,unsigned long long y) { return xdk_wide(x,y,0x80000001u); }
extern "C" unsigned call_pair(unsigned x) { Pair p=xdk_pair_return(x); return xdk_pair_arg(p,19); }
extern "C" unsigned call_triple(unsigned x) { Triple p=xdk_triple_return(x); return xdk_triple_arg(p,23); }
