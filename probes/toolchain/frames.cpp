// Same source is compiled by Clang and the local XDK. No SDK headers required.
extern "C" unsigned xdk_callback(unsigned, unsigned);
extern "C" unsigned frame_leaf(unsigned x) { return x + 1; }
extern "C" unsigned frame_call(unsigned x) { return xdk_callback(x, 17); }
extern "C" unsigned frame_locals(unsigned x) {
    volatile unsigned local[8];
    local[0] = x;
    local[7] = x + 19;
    unsigned y = xdk_callback(x, 23);
    return y + local[0] + local[7];
}
extern "C" unsigned frame_retained(unsigned a, unsigned b, unsigned c,
                                    unsigned d, unsigned e, unsigned f) {
    unsigned y = xdk_callback(a, 29);
    return y + a + 2*b + 3*c + 4*d + 5*e + 6*f;
}
