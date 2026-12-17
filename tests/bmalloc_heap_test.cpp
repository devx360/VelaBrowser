#include "bmalloc_heap.h"
#include <assert.h>
#include <stdint.h>
#include <string.h>

int main()
{
    for (size_t alignment = 1; alignment <= 65536; alignment *= 2) {
        unsigned char* p = static_cast<unsigned char*>(xc_bmalloc_aligned(alignment, 257));
        assert(p && !(reinterpret_cast<uintptr_t>(p) & (alignment - 1)));
        memset(p, 0xA7, 257);
        assert(!xc_bmalloc_realloc(p, SIZE_MAX));
        for (size_t i = 0; i < 257; ++i) assert(p[i] == 0xA7);
        p = static_cast<unsigned char*>(xc_bmalloc_realloc(p, 4097));
        assert(p && !(reinterpret_cast<uintptr_t>(p) & (alignment - 1)));
        for (size_t i = 0; i < 257; ++i) assert(p[i] == 0xA7);
        p = static_cast<unsigned char*>(xc_bmalloc_realloc(p, 17));
        assert(p);
        for (size_t i = 0; i < 17; ++i) assert(p[i] == 0xA7);
        xc_bmalloc_free(p);
    }
    assert(!xc_bmalloc_aligned(0, 16));
    assert(!xc_bmalloc_aligned(3, 16));
    assert(!xc_bmalloc_zero(SIZE_MAX, 2));
    assert(!xc_bmalloc_aligned(size_t(1) << (sizeof(size_t) * 8 - 1), SIZE_MAX));
    unsigned char* zero = static_cast<unsigned char*>(xc_bmalloc_zero(31, 7));
    assert(zero);
    for (size_t i = 0; i < 217; ++i) assert(!zero[i]);
    xc_bmalloc_free(zero);
    void* empty = xc_bmalloc_alloc(0);
    assert(empty);
    xc_bmalloc_free(empty);
    xc_bmalloc_free(NULL);
    return 0;
}
