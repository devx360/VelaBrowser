#pragma once
#ifdef __cplusplus
extern "C" {
#endif

typedef void (*xc_webcore_log_fn)(const char*);

/* Initializes ICU + JSC + WebCore, loads an actual HTML document through WebCore's
 * Page / LocalFrame / HTMLDocumentParser / StyleResolver / Layout / GraphicsContextCairo
 * into the caller's CAIRO_FORMAT_ARGB32 buffer (PPC32BE byte order: A,R,G,B).
 * Returns 0 on pass, or positive failure count. */
unsigned xc_webcore_render_static_html(
    void* argb32_pixels,
    int width,
    int height,
    int stride,
    const char* html_utf8,
    unsigned html_bytes,
    const void* ttf_bytes,
    unsigned ttf_size,
    xc_webcore_log_fn log);

#ifdef __cplusplus
}
#endif
