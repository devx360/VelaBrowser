#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*xc_webcore_log_fn)(const char* line);

/*
 * Stage 6: Real WebCore Resource Loading + BoringSSL HTTPS (XNet + cacert.pem).
 * Runs CA fail-closed, cancel, invalid-host error, live HTTPS fetch (example.com),
 * redirect check, subresource check, and renders the fetched HTTPS HTML through
 * genuine upstream WebCore -> Cairo -> D3D9.
 * Returns 0 on full pass, nonzero failure count otherwise.
 */
unsigned xc_webcore_run_stage6_https(
    void* argb32_pixels,
    int width,
    int height,
    int stride,
    const void* ttf_bytes,
    unsigned ttf_size,
    xc_webcore_log_fn log);

#ifdef __cplusplus
}
#endif
