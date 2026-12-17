#pragma once

#include "browser_shell_state.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int x, y, w, h;
} XcRect;

typedef enum {
    XC_HIT_NONE = 0,
    XC_HIT_VIEWPORT = 1,
    XC_HIT_TAB = 2,
    XC_HIT_TAB_CLOSE = 3,
    XC_HIT_TAB_NEW = 4,
    XC_HIT_BACK = 5,
    XC_HIT_FORWARD = 6,
    XC_HIT_RELOAD = 7,
    XC_HIT_HOME = 8,
    XC_HIT_OMNIBOX = 9,
    XC_HIT_FULLSCREEN = 10,
    XC_HIT_SETTINGS = 11,
    XC_HIT_SETTING_ROW = 12,
    XC_HIT_PROFILE = 13,
    XC_HIT_RAM_PURGE = 14,
    XC_HIT_ZOOM = 15,
    XC_HIT_CLIPBOARD = 16,
    XC_HIT_HISTORY = 17,
    XC_HIT_SUGGESTION = 18,
    XC_HIT_CLIPBOARD_ITEM = 19,
    XC_HIT_CLIPBOARD_CLEAR = 20,
    XC_HIT_CONTEXT_ITEM = 21,
    XC_HIT_SHIELD = 22,
    XC_HIT_SHIELD_LEVEL = 23,
    XC_HIT_SHIELD_SETTINGS = 24,
    XC_HIT_DOWNLOADS = 25,
    XC_HIT_PERM_ALLOW = 26,
    XC_HIT_PERM_DENY = 27,
    XC_HIT_SB_UP = 28,
    XC_HIT_SB_DOWN = 29,
    XC_HIT_SB_TRACK = 30,
    XC_HIT_BOOKMARK_STAR = 31,
    XC_HIT_BOOKMARK_ITEM = 32,
    XC_HIT_TAB_NEW_PRIVATE = 33,
    XC_HIT_TRANSLATE = 34
} XcHitKind;

typedef struct {
    XcHitKind kind;
    int index;
} XcHitResult;

/* Returns current WebCore viewport rectangle (adapts to fullscreen and Top/Bottom bar position) */
XcRect xc_chrome_viewport_rect(const XcBrowserState* st);

/* Hit-test cursor position against chrome, popups (context menu, clipboard, omnibox), or viewport */
XcHitResult xc_chrome_hit_test(const XcBrowserState* st, float x, float y);
XcHitResult xc_chrome_hit_test_rect(const XcBrowserState* st, float x, float y, XcRect* out_rect);

/* Render active vector cursor template (64x64 ARGB32) for 60 FPS D3D9 hardware cursor texture */
void xc_chrome_render_cursor_rgba(const XcBrowserState* st, void* out_64x64_argb32, int* out_hot_x, int* out_hot_y);

/*
 * Composite full 1280x720 ARGB32 frame:
 * - Modern Deep Space Dark / Daylight Light theme + 6 accent colors
 * - Top or Bottom tab strip + toolbar + Profile pill + RAM Purge button + HTTPS shield
 * - Omnibox autocomplete dropdown, Clipboard tray, Floating Context Menu
 * - Crisp vector cursor (unless hardware GPU cursor is enabled)
 */
void xc_chrome_composite(
    const XcBrowserState* st,
    const void* viewport_argb32,
    int vp_w,
    int vp_h,
    int vp_stride,
    void* out_argb32,
    int out_w,
    int out_h,
    int out_stride);

#ifdef __cplusplus
}
#endif
