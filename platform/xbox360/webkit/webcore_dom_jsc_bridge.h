#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*xc_webcore_log_fn)(const char* line);

/*
 * Stage 5: Real upstream WPE WebKit 2.54.0 WebCore + JSC DOM binding test.
 * 1) Loads initial HTML/CSS with <script> enabled.
 * 2) Paints initial frame and records pixel signature.
 * 3) Runs live JS tests via ScriptController:
 *    - document.body.innerHTML mutation
 *    - document.createElement / appendChild / textContent / classList
 *    - getComputedStyle & getBoundingClientRect layout verification
 *    - DOM Event (addEventListener + dispatchEvent)
 *    - HTML5 <canvas> 2D Cairo drawing
 * 4) Re-layouts & repaints into argb32_pixels, verifies pixel delta > 0 and all checks PASS.
 * Returns 0 on full pass, nonzero failure count otherwise.
 */
unsigned xc_webcore_run_stage5_dom_jsc(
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
