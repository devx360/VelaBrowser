#pragma once
#ifdef __cplusplus
extern "C" {
#endif

typedef void (*xc_cairo_log_fn)(const char*);

/* Renders the Stage 3 verification scene (colors, alpha, vectors, FreeType UTF-8 text)
 * into a caller-owned CAIRO_FORMAT_ARGB32 buffer (PPC32BE byte order: A,R,G,B).
 * Returns 0 on pass, or a positive failure count. */
unsigned xc_cairo_render_test_frame(
    void* argb32_pixels,
    int width,
    int height,
    int stride,
    const void* ttf_bytes,
    unsigned ttf_size,
    xc_cairo_log_fn log);

#ifdef __cplusplus
}
#endif
