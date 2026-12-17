#pragma once

#include "browser_shell_state.h"
#include "browser_chrome_cairo.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*xc_webcore_log_fn)(const char* line);
typedef void (*xc_early_paint_fn)(void);

/* Register global diagnostic logger (used across HTTP, subresources, HTML parse, layout, paint, JS errors) */
void xc_set_diag_logger(xc_webcore_log_fn fn);
void xc_diag_log(const char* line);

/* Register callback invoked right after HTML_ADDDATA_DONE for instant early skeleton first paint */
void xc_browser_engine_set_early_paint_cb(xc_early_paint_fn fn);

/* Queue a JS <form> GET/POST submission or location redirect to execute on next engine tick */
void xc_queue_form_navigation(const char* method, const char* url, const char* body);

/* Initialize WebCore single-Page browser engine (ICU, FreeType/Cairo, JSC, Page) */
int xc_browser_engine_init(const void* ttf_bytes, unsigned ttf_size, xc_webcore_log_fn log);

/* Load active tab's URL into the single WebCore::Page (about:home or live BoringSSL HTTPS) */
void xc_browser_engine_load_active(XcBrowserState* st, xc_webcore_log_fn log);

/* Immediately cancel any in-flight HTTP/HTTPS main or subresource fetch */
void xc_browser_engine_cancel_load(void);

/* Query active subresource fetch count (for keeping GPU loading bar visible) */
int xc_subresource_active_count(void);

/* Render WebCore viewport at current viewport size and composite full 1280x720 frame */
void xc_browser_engine_render_frame(
    const XcBrowserState* st,
    void* out_argb32,
    int out_w,
    int out_h,
    int out_stride);

/* Scroll active WebCore viewport by (dx, dy) pixels, or jump directly to absolute scroll_y */
void xc_browser_engine_scroll(XcBrowserState* st, int dx, int dy);
void xc_browser_engine_scroll_to(XcBrowserState* st, int abs_y);

/* Handle viewport click at viewport-local (vx, vy); out_want_osk: 1=omnibox, 2=page form input */
int xc_browser_engine_click_viewport(XcBrowserState* st, int vx, int vy, int* out_want_osk, xc_webcore_log_fn log);

/* Dispatch genuine WebCore mousemove/pointermove/hover (pass vx<0 or vy<0 on viewport exit) */
void xc_browser_engine_mouse_move(XcBrowserState* st, int vx, int vy, int buttons_mask);

/* Inject OSK-typed UTF-8 text into focused <input>/<textarea> and fire input/change events */
void xc_browser_engine_submit_input_text(const char* utf8_text);

/* Pump WebCore Event Loop: returns 1 if viewport became dirty and should repaint */
int xc_browser_engine_tick(void);

/* Returns 1 if viewport needs repainting (e.g. after hover CSS change) */
int xc_browser_engine_is_dirty(void);

/* Enable/disable hardware GPU cursor (when 1, Cairo chrome skips software cursor) */
void xc_chrome_set_hw_cursor(int enabled);

/* Apply settings (JS toggle, page zoom, viewport resize, cookie policy, mobile UA) */
void xc_browser_engine_apply_settings(const XcBrowserState* st);

/* Translate active webpage DOM text nodes into current UI language (toggles back on 2nd click) */
void xc_browser_engine_translate_page(const XcBrowserState* st);

/* Switch libcurl cookies.txt, SQLite localStorage, and IndexedDB paths to active profile */
void xc_browser_engine_sync_profile_paths(const XcBrowserState* st);

/* Controlled Close All Tabs + MemoryCache eviction + full JSC GC + clean about:home */
void xc_browser_engine_close_all_and_purge(XcBrowserState* st, xc_webcore_log_fn log);

/* Automatic low-memory trim (evicts MemoryCache + subres cache + full JSC GC when free RAM drops low) */
void xc_browser_engine_low_memory_trim(void);

/* Read current value of focused <input>/<textarea> to pre-populate Xbox 360 OSK */
void xc_browser_engine_get_focused_input_value(char* out_utf8, unsigned cap);

/* Inspect link href & selected text at viewport-local (vx, vy) before opening context menu */
void xc_browser_engine_inspect_at(XcBrowserState* st, int vx, int vy);

/* Execute floating context menu action (Copy, Paste, Select All, Open New Tab, Copy Link, Reload) */
void xc_browser_engine_context_action(XcBrowserState* st, int action, xc_webcore_log_fn log);

/* Capture 4 in-browser 1280x720 UI showcase screenshots (Dark Home, Light Settings, Bottom-bar History, Unsafe Warning) */
unsigned xc_browser_run_ui_showcase(
    XcBrowserState* st,
    void* out_argb32,
    int out_w,
    int out_h,
    int out_stride,
    xc_webcore_log_fn log);

/*
 * Run automated Stage 7 verification suite (Omnibox Google vs URL, 3 tabs + auto-suspend,
 * Back/Forward/Reload/Home, TR & EN external .lang packs, Settings & storage persistence,
 * and saves 3 full 1280x720 PPM frames: normal TR, settings EN, fullscreen 1280x720).
 * Returns 0 on full pass, nonzero failure count otherwise.
 */
unsigned xc_browser_run_stage7_selftest(
    XcBrowserState* st,
    void* out_argb32,
    int out_w,
    int out_h,
    int out_stride,
    xc_webcore_log_fn log);

unsigned xc_browser_run_offline_bench(
    XcBrowserState* st,
    void* out_argb32,
    int out_w,
    int out_h,
    int out_stride,
    xc_webcore_log_fn log);

#ifdef __cplusplus
}
#endif
