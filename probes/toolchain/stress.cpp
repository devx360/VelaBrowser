extern "C" unsigned xdk_callback(unsigned,unsigned);
extern "C" unsigned xdk_touch(volatile unsigned char*,unsigned);
extern "C" unsigned large_frame(unsigned x) {
    volatile unsigned char bytes[40000];
    bytes[0]=(unsigned char)x; bytes[39999]=17;
    return xdk_touch(bytes,40000)+x;
}
#if defined(__clang__)
#define ALLOC(n) __builtin_alloca(n)
#define ALIGN32 alignas(32)
#else
extern "C" void* _alloca(unsigned);
#pragma intrinsic(_alloca)
#define ALLOC(n) _alloca(n)
#define ALIGN32 __declspec(align(32))
#endif
extern "C" unsigned dynamic_frame(unsigned x) {
    unsigned n=(x&255)+32;
    volatile unsigned char* p=(volatile unsigned char*)ALLOC(n);
    p[0]=11; p[n-1]=17;
    return xdk_touch(p,n)+x;
}
extern "C" unsigned aligned_frame(unsigned x) {
    ALIGN32 volatile unsigned char bytes[64];
    bytes[0]=13; bytes[63]=19;
    return xdk_touch(bytes,64)+x;
}
extern "C" double fp_retained(double a,double b,double c,double d) {
    xdk_callback(1,2);
    return a+b+c+d;
}
extern "C" unsigned clobber_nonvolatile(unsigned x) {
#if defined(__clang__)
    asm volatile("crxor 8,8,8\ncrxor 12,12,12\ncrxor 16,16,16" ::: "r14","r15","r16","r17","r18","r19","r20","r21",
        "r22","r23","r24","r25","r26","r27","r28","r29","r30","cr2","cr3","cr4");
#endif
    return xdk_callback(x,11);
}
extern "C" unsigned char address_data[131080];
extern "C" unsigned char* address_low() { return address_data+0x7ffc; }
extern "C" unsigned char* address_carry() { return address_data+0x8000; }
extern "C" unsigned char* address_high() { return address_data+0x10000; }
extern "C" unsigned char* address_negative() { return address_data-4; }
extern "C" { unsigned char address_data[131080]={1}; }
