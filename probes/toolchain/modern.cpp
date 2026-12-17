// Header-free C++14 frontend / target / C-boundary corpus, not a browser.
static_assert(sizeof(void*) == 4, "Xbox pointer model");
static_assert(sizeof(long) == 4, "Xbox long model");
static_assert(sizeof(long long) == 8, "64-bit integer");
#if !defined(__BYTE_ORDER__) || __BYTE_ORDER__ != __ORDER_BIG_ENDIAN__
#error Expected a big-endian target
#endif
template<class T> constexpr T sum(T value) { return value; }
template<class T, class... Rest>
constexpr T sum(T value, Rest... rest) { return value + sum<T>(rest...); }
constexpr unsigned triangular(unsigned n) {
    unsigned result = 0;
    for (unsigned i = 1; i <= n; ++i) result += i;
    return result;
}
static_assert(sum(1, 2, 3, 4) == 10, "variadic templates");
static_assert(triangular(10) == 55, "C++14 constexpr loop");
extern "C" unsigned xdk_callback(unsigned a, unsigned b);
extern "C" unsigned modern_entry(unsigned value) noexcept {
    auto add = [bias = triangular(10)](auto x) { return x + bias; };
    return xdk_callback(add(value), sum(1u, 2u, 3u, 4u));
}
extern "C" double modern_fp(double a, float b) { return a + b; }
extern "C" unsigned modern_args(unsigned a, unsigned b, unsigned c, unsigned d,
    unsigned e, unsigned f, unsigned g, unsigned h, unsigned i, unsigned j) {
    return a + 2*b + 3*c + 4*d + 5*e + 6*f + 7*g + 8*h + 9*i + 10*j;
}
extern "C" {
    unsigned relocation_data = 0x12345678;
    unsigned* relocation_pointer = &relocation_data;
    unsigned (*relocation_function)(unsigned) = modern_entry;
}
