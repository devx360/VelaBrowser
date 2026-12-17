#pragma once
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
/* One ownership domain for bmalloc's normal AND aligned system allocations. */
void* xc_bmalloc_alloc(size_t size);
void* xc_bmalloc_zero(size_t count, size_t size);
void* xc_bmalloc_aligned(size_t alignment, size_t size);
void* xc_bmalloc_realloc(void* pointer, size_t size);
void xc_bmalloc_free(void* pointer);
#ifdef __cplusplus
}
#endif
