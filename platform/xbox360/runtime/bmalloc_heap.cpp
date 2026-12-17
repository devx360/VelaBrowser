#include "bmalloc_heap.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

namespace {
struct Header { void* base; size_t size; size_t alignment; };
Header* header(void* pointer) { return static_cast<Header*>(pointer) - 1; }
}

extern "C" void* xc_bmalloc_aligned(size_t alignment, size_t size)
{
    if (!alignment || (alignment & (alignment - 1)))
        return NULL;
    if (alignment < 16)
        alignment = 16;
    const size_t payload = size ? size : 1;
    const size_t overhead = sizeof(Header) + alignment - 1;
    if (overhead < alignment || payload > SIZE_MAX - overhead)
        return NULL;
    void* base = malloc(payload + overhead);
    if (!base)
        return NULL;
    uintptr_t address = (reinterpret_cast<uintptr_t>(base) + sizeof(Header) + alignment - 1) & ~(uintptr_t(alignment) - 1);
    void* result = reinterpret_cast<void*>(address);
    Header* h = header(result);
    h->base = base;
    h->size = size;
    h->alignment = alignment;
    return result;
}

extern "C" void* xc_bmalloc_alloc(size_t size) { return xc_bmalloc_aligned(16, size); }
extern "C" void xc_bmalloc_free(void* pointer) { if (pointer) free(header(pointer)->base); }
extern "C" void* xc_bmalloc_zero(size_t count, size_t size)
{
    if (count && size > SIZE_MAX / count)
        return NULL;
    const size_t bytes = count * size;
    void* pointer = xc_bmalloc_alloc(bytes);
    if (pointer) memset(pointer, 0, bytes);
    return pointer;
}
extern "C" void* xc_bmalloc_realloc(void* pointer, size_t size)
{
    if (!pointer) return xc_bmalloc_alloc(size);
    const Header old = *header(pointer);
    void* result = xc_bmalloc_aligned(old.alignment, size);
    if (!result) return NULL; // Failed realloc preserves the original allocation.
    memcpy(result, pointer, old.size < size ? old.size : size);
    xc_bmalloc_free(pointer);
    return result;
}
