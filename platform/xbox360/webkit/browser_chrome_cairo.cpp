#include "browser_chrome_cairo.h"
#include <cairo.h>
#include <cairo-ft.h>
#include <cmath>
#include <cstdio>
#include <cstring>

extern "C" int snprintf(char* dest, size_t size, const char* format, ...);
extern "C" cairo_font_face_t* xc_xbox_default_cairo_font_face(void);

namespace {

static int g_hw_cursor = 0;
extern "C" void xc_chrome_set_hw_cursor(int enabled) { g_hw_cursor = enabled ? 1 : 0; }

static const double kPi = 3.14159265358979323846;

struct RGB { double r, g, b; };

struct ThemePalette {
    RGB strip_bg;      // Top tab strip background
    RGB bar_bg;        // Toolbar background
    RGB bot_bg;        // Bottom Xbox hint bar background
    RGB tab_active;
    RGB tab_idle;
    RGB omni_bg;
    RGB btn_bg;
    RGB border;
    RGB text;
    RGB text_muted;
    RGB accent;
    RGB danger, ok, warn;
    RGB popup_bg;
    bool is_light;
};

static RGB accent_rgb(int idx, bool light)
{
    static const RGB kDark[6] = {
        { 0.22, 0.74, 0.97 }, // Cyan #38BDF8
        { 0.39, 0.40, 0.95 }, // Indigo #6366F1
        { 0.06, 0.73, 0.51 }, // Emerald #10B981
        { 0.96, 0.25, 0.37 }, // Rose #F43F5E
        { 0.96, 0.62, 0.04 }, // Amber #F59E0B
        { 0.66, 0.33, 0.97 }, // Violet #A855F7
    };
    static const RGB kLight[6] = {
        { 0.15, 0.39, 0.92 }, // Ocean Blue #2563EB
        { 0.31, 0.27, 0.90 }, // Indigo #4F46E5
        { 0.02, 0.59, 0.41 }, // Emerald #059669
        { 0.88, 0.11, 0.28 }, // Rose #E11D48
        { 0.85, 0.47, 0.02 }, // Amber #D97706
        { 0.58, 0.20, 0.92 }, // Violet #9333EA
    };
    int i = (idx >= 0 && idx < 6) ? idx : 0;
    return light ? kLight[i] : kDark[i];
}

static ThemePalette get_palette(const XcBrowserState* st)
{
    bool light = (st && st->settings.theme_light != 0);
    int acc = st ? st->settings.accent_index : 0;
    ThemePalette p;
    p.is_light = light;
    p.accent = accent_rgb(acc, light);
    if (light) {
        p.strip_bg   = { 0.945, 0.957, 0.976 }; // #F1F4F9
        p.bar_bg     = { 1.000, 1.000, 1.000 }; // #FFFFFF
        p.bot_bg     = { 0.973, 0.980, 0.990 }; // #F8FAFC
        p.tab_active = { 1.000, 1.000, 1.000 };
        p.tab_idle   = { 0.895, 0.918, 0.950 };
        p.omni_bg    = { 0.945, 0.957, 0.976 };
        p.btn_bg     = { 0.950, 0.962, 0.980 };
        p.border     = { 0.835, 0.867, 0.915 };
        p.text       = { 0.080, 0.110, 0.180 };
        p.text_muted = { 0.380, 0.440, 0.540 };
        p.danger     = { 0.880, 0.140, 0.280 };
        p.ok         = { 0.133, 0.720, 0.340 };
        p.warn       = { 0.850, 0.470, 0.020 };
        p.popup_bg   = { 1.000, 1.000, 1.000 };
    } else {
        p.strip_bg   = { 0.055, 0.082, 0.145 }; // #0E1525
        p.bar_bg     = { 0.095, 0.130, 0.205 }; // #182134
        p.bot_bg     = { 0.068, 0.095, 0.162 }; // #111829
        p.tab_active = { 0.115, 0.158, 0.245 };
        p.tab_idle   = { 0.075, 0.106, 0.175 };
        p.omni_bg    = { 0.125, 0.168, 0.245 };
        p.btn_bg     = { 0.125, 0.168, 0.245 };
        p.border     = { 0.200, 0.260, 0.365 };
        p.text       = { 0.945, 0.961, 0.980 };
        p.text_muted = { 0.620, 0.680, 0.765 };
        p.danger     = { 0.957, 0.320, 0.390 };
        p.ok         = { 0.160, 0.790, 0.420 };
        p.warn       = { 0.961, 0.620, 0.043 };
        p.popup_bg   = { 0.095, 0.130, 0.205 };
    }
    return p;
}

static void rounded_rect(cairo_t* cr, double x, double y, double w, double h, double r)
{
    if (r > w * 0.5) r = w * 0.5;
    if (r > h * 0.5) r = h * 0.5;
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - r, y + r, r, -kPi * 0.5, 0.0);
    cairo_arc(cr, x + w - r, y + h - r, r, 0.0, kPi * 0.5);
    cairo_arc(cr, x + r, y + h - r, r, kPi * 0.5, kPi);
    cairo_arc(cr, x + r, y + r, r, kPi, kPi * 1.5);
    cairo_close_path(cr);
}

static void rounded_top_rect(cairo_t* cr, double x, double y, double w, double h, double r)
{
    if (r > w * 0.5) r = w * 0.5;
    if (r > h) r = h;
    cairo_new_sub_path(cr);
    cairo_move_to(cr, x, y + h);
    cairo_line_to(cr, x, y + r);
    cairo_arc(cr, x + r, y + r, r, kPi, kPi * 1.5);
    cairo_line_to(cr, x + w - r, y);
    cairo_arc(cr, x + w - r, y + r, r, -kPi * 0.5, 0.0);
    cairo_line_to(cr, x + w, y + h);
    cairo_close_path(cr);
}

static bool pt_in(float px, float py, double x, double y, double w, double h)
{
    return px >= x && px <= (x + w) && py >= y && py <= (y + h);
}

static void draw_text_clipped(cairo_t* cr, const char* text, double x, double y, double max_w, double size,
                              double r, double g, double b, double a = 1.0)
{
    if (!text || !*text || max_w <= 2.0) return;
    cairo_save(cr);
    cairo_rectangle(cr, x, y - size - 4.0, max_w, size + 12.0);
    cairo_clip(cr);
    cairo_set_font_size(cr, size);
    cairo_set_source_rgba(cr, r, g, b, a);
    cairo_move_to(cr, x, y);
    cairo_show_text(cr, text);
    cairo_restore(cr);
}

struct ChromeLayout {
    double strip_y, strip_h;
    double tab_y, tab_h;
    double bar_y, bar_h;
    double vp_x, vp_y, vp_w, vp_h;
    double legend_y, legend_h;
    double btn_cy, btn_r;
    double btn_back_cx, btn_fwd_cx, btn_rel_cx, btn_home_cx;
    double omni_x, omni_y, omni_w, omni_h;
    double btn_zoom_x, btn_zoom_y, btn_zoom_w, btn_zoom_h;
    double btn_dl_cx, btn_clip_cx, btn_hist_cx, btn_set_cx;
    double prof_x, prof_y, prof_w, prof_h;
    double ram_x, ram_y, ram_w, ram_h;
    double bm_y, bm_h;
    bool bottom;
    double font_scale;
};

static ChromeLayout compute_layout(const XcBrowserState* st)
{
    ChromeLayout L;
    L.bottom = (st && st->settings.bar_position != 0);
    int us = (st && st->settings.ui_scale_pct >= 85 && st->settings.ui_scale_pct <= 135) ? st->settings.ui_scale_pct : 100;
    L.font_scale = (double)us / 100.0;
    if (L.font_scale < 0.88) L.font_scale = 0.88;
    if (L.font_scale > 1.18) L.font_scale = 1.18;

    L.strip_h = 44.0;
    L.tab_h   = 36.0;
    L.bar_h   = 52.0;
    L.bm_h    = (st && st->settings.show_bookmarks_bar && st->bookmark_count > 0) ? 30.0 : 0.0;
    L.legend_h = 38.0;
    L.vp_x = 0.0;
    L.vp_h = 720.0 - L.strip_h - L.bar_h - L.bm_h - L.legend_h; // 586px (or 556px with bookmarks bar)
    // Reserve dedicated 14px right-side lane for modern scrollbar when page is scrollable
    bool need_sb = (st && st->content_height > (int)L.vp_h + 4);
    L.vp_w = need_sb ? 1266.0 : 1280.0;

    if (!L.bottom) {
        L.strip_y = 0.0;
        L.tab_y   = 8.0;
        L.bar_y   = L.strip_h;
        L.bm_y    = L.strip_h + L.bar_h;
        L.vp_y    = L.strip_h + L.bar_h + L.bm_h;
        L.legend_y = 720.0 - L.legend_h;
    } else {
        L.vp_y    = 0.0;
        L.bm_y    = L.vp_h;
        L.bar_y   = L.vp_h + L.bm_h;
        L.strip_y = L.vp_h + L.bm_h + L.bar_h;
        L.tab_y   = L.strip_y + 4.0;
        L.legend_y = 720.0 - L.legend_h;
    }

    L.btn_cy = L.bar_y + L.bar_h * 0.5;
    L.btn_r  = 17.5;
    L.btn_back_cx = 36.0;
    L.btn_fwd_cx  = 80.0;
    L.btn_rel_cx  = 124.0;
    L.btn_home_cx = 168.0;

    // Right toolbar controls: [100% pill] [Downloads] [Clip] [History] [Settings]
    L.btn_set_cx  = 1244.0;
    L.btn_hist_cx = 1200.0;
    L.btn_clip_cx = 1156.0;
    L.btn_dl_cx   = 1112.0;
    L.btn_zoom_w  = 66.0;
    L.btn_zoom_h  = 34.0;
    L.btn_zoom_x  = 1018.0;
    L.btn_zoom_y  = L.btn_cy - L.btn_zoom_h * 0.5;

    L.omni_x = 204.0;
    L.omni_h = 38.0;
    L.omni_y = L.btn_cy - L.omni_h * 0.5;
    L.omni_w = L.btn_zoom_x - L.omni_x - 16.0;

    // Top-right pills in tab strip: [Profile] [Free RAM (XXX MB)]
    L.ram_h  = 30.0;
    L.ram_w  = 210.0;
    L.ram_x  = 1262.0 - L.ram_w;
    L.ram_y  = L.strip_y + (L.strip_h - L.ram_h) * 0.5;

    L.prof_h = 30.0;
    L.prof_w = 104.0;
    L.prof_x = L.ram_x - L.prof_w - 10.0;
    L.prof_y = L.ram_y;
    return L;
}

static void tab_rect(const XcBrowserState* st, const ChromeLayout& L, int i, double* out_x, double* out_w)
{
    int n = st->tab_count > 0 ? st->tab_count : 1;
    double max_total = L.prof_x - 100.0;
    double w = (max_total - (n - 1) * 6.0) / (double)n;
    if (w > 208.0) w = 208.0;
    if (w < 52.0) w = 52.0;
    *out_x = 18.0 + i * (w + 6.0);
    *out_w = w;
}

static void draw_circle_btn(cairo_t* cr, double cx, double cy, double r, const ThemePalette& P, bool active)
{
    cairo_new_path(cr);
    cairo_arc(cr, cx, cy, r, 0.0, 2.0 * kPi);
    if (active) {
        cairo_set_source_rgba(cr, P.accent.r, P.accent.g, P.accent.b, P.is_light ? 0.16 : 0.24);
        cairo_fill_preserve(cr);
        cairo_set_source_rgba(cr, P.accent.r, P.accent.g, P.accent.b, 0.85);
        cairo_set_line_width(cr, 1.3);
        cairo_stroke(cr);
    } else if (P.is_light) {
        cairo_set_source_rgba(cr, P.btn_bg.r, P.btn_bg.g, P.btn_bg.b, 0.0);
        cairo_fill(cr);
    } else {
        cairo_set_source_rgba(cr, P.btn_bg.r, P.btn_bg.g, P.btn_bg.b, 0.90);
        cairo_fill_preserve(cr);
        cairo_set_source_rgba(cr, P.border.r, P.border.g, P.border.b, 0.85);
        cairo_set_line_width(cr, 1.1);
        cairo_stroke(cr);
    }
}

static void draw_icon_arrow(cairo_t* cr, double cx, double cy, int dir, RGB col, double a)
{
    cairo_save(cr);
    cairo_set_source_rgba(cr, col.r, col.g, col.b, a);
    cairo_set_line_width(cr, 2.0);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    double d = dir < 0 ? -1.0 : 1.0;
    cairo_move_to(cr, cx - 5.5 * d, cy);
    cairo_line_to(cr, cx + 5.5 * d, cy);
    cairo_move_to(cr, cx + 1.0 * d, cy - 5.0);
    cairo_line_to(cr, cx + 6.0 * d, cy);
    cairo_line_to(cr, cx + 1.0 * d, cy + 5.0);
    cairo_stroke(cr);
    cairo_restore(cr);
}

static void draw_icon_reload(cairo_t* cr, double cx, double cy, RGB col)
{
    cairo_save(cr);
    cairo_set_source_rgba(cr, col.r, col.g, col.b, 0.90);
    cairo_set_line_width(cr, 1.9);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_new_path(cr);
    cairo_arc(cr, cx, cy, 6.2, 0.35, 1.85 * kPi);
    cairo_stroke(cr);
    cairo_move_to(cr, cx + 3.2, cy - 7.0);
    cairo_line_to(cr, cx + 6.6, cy - 2.6);
    cairo_line_to(cr, cx + 1.6, cy - 1.8);
    cairo_stroke(cr);
    cairo_restore(cr);
}

static void draw_icon_home(cairo_t* cr, double cx, double cy, RGB col)
{
    cairo_save(cr);
    cairo_set_source_rgba(cr, col.r, col.g, col.b, 0.90);
    cairo_set_line_width(cr, 1.8);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    cairo_move_to(cr, cx - 6.8, cy + 0.5);
    cairo_line_to(cr, cx, cy - 6.2);
    cairo_line_to(cr, cx + 6.8, cy + 0.5);
    cairo_move_to(cr, cx - 4.8, cy - 0.5);
    cairo_line_to(cr, cx - 4.8, cy + 6.2);
    cairo_line_to(cr, cx + 4.8, cy + 6.2);
    cairo_line_to(cr, cx + 4.8, cy - 0.5);
    cairo_stroke(cr);
    cairo_restore(cr);
}

static void draw_icon_clipboard(cairo_t* cr, double cx, double cy, RGB col)
{
    cairo_save(cr);
    cairo_set_source_rgba(cr, col.r, col.g, col.b, 0.90);
    cairo_set_line_width(cr, 1.7);
    rounded_rect(cr, cx - 5.5, cy - 5.0, 11.0, 12.2, 2.2);
    cairo_stroke(cr);
    rounded_rect(cr, cx - 3.0, cy - 7.0, 6.0, 3.2, 1.1);
    cairo_fill(cr);
    cairo_restore(cr);
}

static void draw_icon_history(cairo_t* cr, double cx, double cy, RGB col)
{
    cairo_save(cr);
    cairo_set_source_rgba(cr, col.r, col.g, col.b, 0.90);
    cairo_set_line_width(cr, 1.8);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_new_path(cr);
    cairo_arc(cr, cx, cy, 6.5, 0.0, 2.0 * kPi);
    cairo_stroke(cr);
    cairo_move_to(cr, cx, cy - 3.8);
    cairo_line_to(cr, cx, cy);
    cairo_line_to(cr, cx + 3.2, cy + 2.0);
    cairo_stroke(cr);
    cairo_restore(cr);
}

static void draw_icon_download(cairo_t* cr, double cx, double cy, RGB col)
{
    cairo_save(cr);
    cairo_set_source_rgba(cr, col.r, col.g, col.b, 0.92);
    cairo_set_line_width(cr, 1.8);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    cairo_move_to(cr, cx, cy - 6.0); cairo_line_to(cr, cx, cy + 2.5);
    cairo_move_to(cr, cx - 4.0, cy - 1.0); cairo_line_to(cr, cx, cy + 3.0); cairo_line_to(cr, cx + 4.0, cy - 1.0);
    cairo_move_to(cr, cx - 6.0, cy + 6.0); cairo_line_to(cr, cx + 6.0, cy + 6.0);
    cairo_stroke(cr);
    cairo_restore(cr);
}

static void shields_panel_rect(const ChromeLayout& L, double* ox, double* oy, double* ow, double* oh)
{
    *ow = 310.0; *oh = 216.0;
    *ox = L.omni_x;
    *oy = L.bottom ? (L.omni_y - *oh - 6.0) : (L.omni_y + L.omni_h + 6.0);
}

static void perm_prompt_rect(const ChromeLayout& L, double* ox, double* oy, double* ow, double* oh)
{
    *ow = 380.0; *oh = 152.0;
    *ox = L.omni_x + 24.0;
    *oy = L.bottom ? (L.omni_y - *oh - 6.0) : (L.omni_y + L.omni_h + 6.0);
}

static void draw_icon_gear(cairo_t* cr, double cx, double cy, RGB col)
{
    cairo_save(cr);
    cairo_set_source_rgba(cr, col.r, col.g, col.b, 0.92);
    cairo_set_line_width(cr, 1.8);
    cairo_new_path(cr);
    cairo_arc(cr, cx, cy, 3.4, 0.0, 2.0 * kPi);
    cairo_stroke(cr);
    for (int i = 0; i < 8; ++i) {
        double ang = i * (kPi / 4.0);
        cairo_move_to(cr, cx + std::cos(ang) * 4.8, cy + std::sin(ang) * 4.8);
        cairo_line_to(cr, cx + std::cos(ang) * 7.4, cy + std::sin(ang) * 7.4);
    }
    cairo_stroke(cr);
    cairo_restore(cr);
}

static void draw_icon_chip(cairo_t* cr, double cx, double cy, RGB col)
{
    cairo_save(cr);
    cairo_set_source_rgba(cr, col.r, col.g, col.b, 0.95);
    cairo_set_line_width(cr, 1.4);
    rounded_rect(cr, cx - 5.0, cy - 5.0, 10.0, 10.0, 2.0);
    cairo_stroke(cr);
    cairo_rectangle(cr, cx - 2.2, cy - 2.2, 4.4, 4.4);
    cairo_fill(cr);
    for (int i = -1; i <= 1; i += 2) {
        double d = i * 2.5;
        cairo_move_to(cr, cx + d, cy - 5.0); cairo_line_to(cr, cx + d, cy - 7.5);
        cairo_move_to(cr, cx + d, cy + 5.0); cairo_line_to(cr, cx + d, cy + 7.5);
        cairo_move_to(cr, cx - 5.0, cy + d); cairo_line_to(cr, cx - 7.5, cy + d);
        cairo_move_to(cr, cx + 5.0, cy + d); cairo_line_to(cr, cx + 7.5, cy + d);
    }
    cairo_stroke(cr);
    cairo_restore(cr);
}

static void draw_icon_shield(cairo_t* cr, double cx, double cy, int sec, const ThemePalette& P)
{
    cairo_save(cr);
    RGB c = (sec == 2) ? P.danger : P.ok;
    cairo_set_source_rgba(cr, c.r, c.g, c.b, 0.95);
    cairo_move_to(cr, cx, cy - 7.2);
    cairo_line_to(cr, cx + 6.0, cy - 4.2);
    cairo_line_to(cr, cx + 5.4, cy + 2.4);
    cairo_line_to(cr, cx, cy + 7.4);
    cairo_line_to(cr, cx - 5.4, cy + 2.4);
    cairo_line_to(cr, cx - 6.0, cy - 4.2);
    cairo_close_path(cr);
    cairo_fill(cr);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.96);
    cairo_set_line_width(cr, 1.7);
    if (sec == 2) {
        cairo_move_to(cr, cx, cy - 3.6); cairo_line_to(cr, cx, cy + 1.2);
        cairo_stroke(cr);
        cairo_new_path(cr);
        cairo_arc(cr, cx, cy + 3.8, 1.1, 0.0, 2.0 * kPi);
        cairo_fill(cr);
    } else {
        cairo_move_to(cr, cx - 2.8, cy + 0.3);
        cairo_line_to(cr, cx - 0.6, cy + 2.6);
        cairo_line_to(cr, cx + 3.2, cy - 2.2);
        cairo_stroke(cr);
    }
    cairo_restore(cr);
}

static void draw_site_badge(cairo_t* cr, double cx, double cy, const char* url_or_title, const ThemePalette& P)
{
    cairo_save(cr);
    const char* s = url_or_title ? url_or_title : "";
    if (std::strstr(s, "youtube") || std::strstr(s, "YouTube")) {
        rounded_rect(cr, cx - 9.0, cy - 6.5, 18.0, 13.0, 3.5);
        cairo_set_source_rgb(cr, 0.94, 0.14, 0.14);
        cairo_fill(cr);
        cairo_move_to(cr, cx - 2.5, cy - 3.2);
        cairo_line_to(cr, cx + 3.8, cy);
        cairo_line_to(cr, cx - 2.5, cy + 3.2);
        cairo_close_path(cr);
        cairo_set_source_rgb(cr, 1, 1, 1);
        cairo_fill(cr);
    } else if (std::strstr(s, "github") || std::strstr(s, "GitHub")) {
        cairo_new_path(cr);
        cairo_arc(cr, cx, cy, 8.0, 0.0, 2.0 * kPi);
        cairo_set_source_rgb(cr, P.is_light ? 0.12 : 0.94, P.is_light ? 0.15 : 0.96, P.is_light ? 0.22 : 0.98);
        cairo_fill(cr);
        draw_text_clipped(cr, "G", cx - 4.2, cy + 4.0, 10.0, 10.5, P.is_light ? 1 : 0.08, P.is_light ? 1 : 0.11, P.is_light ? 1 : 0.18, 1.0);
    } else if (std::strstr(s, "wiki") || std::strstr(s, "Wiki")) {
        rounded_rect(cr, cx - 8.0, cy - 8.0, 16.0, 16.0, 3.5);
        cairo_set_source_rgb(cr, 0.94, 0.96, 0.98);
        cairo_fill(cr);
        draw_text_clipped(cr, "W", cx - 5.5, cy + 4.2, 12.0, 11.0, 0.08, 0.11, 0.18, 1.0);
    } else if (std::strstr(s, "reddit") || std::strstr(s, "Reddit")) {
        cairo_new_path(cr);
        cairo_arc(cr, cx, cy, 8.0, 0.0, 2.0 * kPi);
        cairo_set_source_rgb(cr, 1.0, 0.27, 0.0);
        cairo_fill(cr);
        cairo_new_path(cr);
        cairo_arc(cr, cx, cy + 1.0, 4.4, 0.0, 2.0 * kPi);
        cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
        cairo_fill(cr);
        cairo_new_path(cr);
        cairo_arc(cr, cx - 1.6, cy + 0.5, 1.0, 0.0, 2.0 * kPi);
        cairo_arc(cr, cx + 1.6, cy + 0.5, 1.0, 0.0, 2.0 * kPi);
        cairo_set_source_rgb(cr, 1.0, 0.27, 0.0);
        cairo_fill(cr);
    } else if (std::strstr(s, "google") || std::strstr(s, "Google")) {
        cairo_new_path(cr);
        cairo_arc(cr, cx, cy, 8.0, 0.0, 2.0 * kPi);
        cairo_set_source_rgb(cr, 0.26, 0.52, 0.96);
        cairo_fill(cr);
        draw_text_clipped(cr, "G", cx - 4.5, cy + 4.0, 12.0, 11.0, 1.0, 1.0, 1.0, 1.0);
    } else {
        // Mini Vela sail icon
        cairo_move_to(cr, cx - 1.0, cy - 7.5);
        cairo_line_to(cr, cx + 7.0, cy + 5.5);
        cairo_line_to(cr, cx - 1.0, cy + 3.5);
        cairo_close_path(cr);
        cairo_set_source_rgb(cr, P.accent.r, P.accent.g, P.accent.b);
        cairo_fill(cr);
        cairo_move_to(cr, cx - 2.5, cy - 4.5);
        cairo_line_to(cr, cx - 2.5, cy + 3.8);
        cairo_line_to(cr, cx - 7.5, cy + 5.0);
        cairo_close_path(cr);
        cairo_set_source_rgba(cr, P.accent.r, P.accent.g, P.accent.b, 0.65);
        cairo_fill(cr);
    }
    cairo_restore(cr);
}

static void draw_ctx_icon(cairo_t* cr, double cx, double cy, int action, RGB col)
{
    cairo_save(cr);
    cairo_set_source_rgba(cr, col.r, col.g, col.b, 0.88);
    cairo_set_line_width(cr, 1.5);
    if (action == XC_CTX_COPY) {
        rounded_rect(cr, cx - 5.5, cy - 6.0, 7.5, 9.0, 1.5); cairo_stroke(cr);
        rounded_rect(cr, cx - 2.0, cy - 3.0, 7.5, 9.0, 1.5); cairo_stroke(cr);
    } else if (action == XC_CTX_PASTE) {
        rounded_rect(cr, cx - 5.0, cy - 4.5, 10.0, 11.0, 1.8); cairo_stroke(cr);
        rounded_rect(cr, cx - 2.6, cy - 6.5, 5.2, 2.8, 1.0); cairo_fill(cr);
    } else if (action == XC_CTX_SELECT_ALL) {
        double dashes[2] = { 2.4, 2.0 };
        cairo_set_dash(cr, dashes, 2, 0.0);
        rounded_rect(cr, cx - 6.0, cy - 6.0, 12.0, 12.0, 2.0); cairo_stroke(cr);
        cairo_set_dash(cr, nullptr, 0, 0.0);
        cairo_rectangle(cr, cx - 2.5, cy - 2.5, 5.0, 5.0); cairo_fill(cr);
    } else if (action == XC_CTX_OPEN_NEW_TAB) {
        rounded_rect(cr, cx - 6.0, cy - 4.0, 9.5, 9.5, 1.8); cairo_stroke(cr);
        cairo_move_to(cr, cx, cy); cairo_line_to(cr, cx + 6.0, cy - 6.0);
        cairo_move_to(cr, cx + 2.0, cy - 6.0); cairo_line_to(cr, cx + 6.0, cy - 6.0); cairo_line_to(cr, cx + 6.0, cy - 2.0);
        cairo_stroke(cr);
    } else if (action == XC_CTX_COPY_LINK) {
        cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
        cairo_move_to(cr, cx - 4.5, cy + 4.5); cairo_line_to(cr, cx + 4.5, cy - 4.5);
        cairo_stroke(cr);
        cairo_new_path(cr); cairo_arc(cr, cx - 3.5, cy + 3.5, 3.5, 0.0, 2.0 * kPi); cairo_stroke(cr);
        cairo_new_path(cr); cairo_arc(cr, cx + 3.5, cy - 3.5, 3.5, 0.0, 2.0 * kPi); cairo_stroke(cr);
    } else {
        draw_icon_reload(cr, cx, cy, col);
    }
    cairo_restore(cr);
}

static void draw_xbox_button_bar(cairo_t* cr, const ChromeLayout& L, const ThemePalette& P, const XcBrowserState* st)
{
    cairo_set_source_rgb(cr, P.bot_bg.r, P.bot_bg.g, P.bot_bg.b);
    cairo_rectangle(cr, 0.0, L.legend_y, 1280.0, L.legend_h);
    cairo_fill(cr);
    cairo_set_source_rgba(cr, P.border.r, P.border.g, P.border.b, 0.70);
    cairo_set_line_width(cr, 1.0);
    cairo_move_to(cr, 0.0, L.legend_y + 0.5);
    cairo_line_to(cr, 1280.0, L.legend_y + 0.5);
    cairo_stroke(cr);

    double cy = L.legend_y + L.legend_h * 0.5;
    // Always keep colored Xbox buttons visible; status_notice renders as a floating toast above!

    auto draw_face_btn = [&](double x, RGB bg, const char* letter, const char* label) -> double {
        cairo_new_path(cr);
        cairo_arc(cr, x + 10.0, cy, 10.0, 0.0, 2.0 * kPi);
        cairo_set_source_rgb(cr, bg.r, bg.g, bg.b);
        cairo_fill(cr);
        draw_text_clipped(cr, letter, x + 6.2, cy + 4.3, 14.0, 11.5, 1.0, 1.0, 1.0, 1.0);
        char txt[64];
        snprintf(txt, sizeof(txt), ": %s", label);
        draw_text_clipped(cr, txt, x + 24.0, cy + 4.5, 100.0, 12.5, P.text.r, P.text.g, P.text.b, 0.90);
        return x + 28.0 + std::strlen(txt) * 7.2 + 18.0;
    };

    double x = 310.0;
    x = draw_face_btn(x, { 0.18, 0.74, 0.34 }, "A", xc_lang_get("hint_select"));
    x = draw_face_btn(x, { 0.90, 0.24, 0.24 }, "B", xc_lang_get("hint_back"));
    x = draw_face_btn(x, { 0.92, 0.72, 0.10 }, "Y", xc_lang_get("hint_search"));
    x = draw_face_btn(x, { 0.22, 0.54, 0.96 }, "X", xc_lang_get("hint_menu"));

    // LB / RB pills
    RGB pill_bg = P.is_light ? RGB{ 0.32, 0.37, 0.46 } : RGB{ 0.86, 0.90, 0.96 };
    RGB pill_tx = P.is_light ? RGB{ 1.0, 1.0, 1.0 } : RGB{ 0.08, 0.11, 0.18 };
    rounded_rect(cr, x, cy - 8.5, 24.0, 17.0, 6.0);
    cairo_set_source_rgb(cr, pill_bg.r, pill_bg.g, pill_bg.b);
    cairo_fill(cr);
    draw_text_clipped(cr, "LB", x + 5.0, cy + 4.0, 20.0, 10.0, pill_tx.r, pill_tx.g, pill_tx.b, 1.0);
    draw_text_clipped(cr, "/", x + 27.0, cy + 4.2, 10.0, 11.5, P.text_muted.r, P.text_muted.g, P.text_muted.b, 0.9);
    rounded_rect(cr, x + 35.0, cy - 8.5, 24.0, 17.0, 6.0);
    cairo_set_source_rgb(cr, pill_bg.r, pill_bg.g, pill_bg.b);
    cairo_fill(cr);
    draw_text_clipped(cr, "RB", x + 40.0, cy + 4.0, 20.0, 10.0, pill_tx.r, pill_tx.g, pill_tx.b, 1.0);
    char tab_lbl[64];
    snprintf(tab_lbl, sizeof(tab_lbl), ": %s", xc_lang_get("hint_tabs"));
    draw_text_clipped(cr, tab_lbl, x + 64.0, cy + 4.5, 90.0, 12.5, P.text.r, P.text.g, P.text.b, 0.90);
    x += 68.0 + std::strlen(tab_lbl) * 7.2 + 18.0;

    // Start hamburger circle + Start: Settings
    cairo_new_path(cr);
    cairo_arc(cr, x + 10.0, cy, 10.0, 0.0, 2.0 * kPi);
    cairo_set_source_rgb(cr, pill_bg.r, pill_bg.g, pill_bg.b);
    cairo_fill(cr);
    cairo_set_source_rgb(cr, pill_tx.r, pill_tx.g, pill_tx.b);
    cairo_set_line_width(cr, 1.5);
    for (int k = -1; k <= 1; ++k) {
        cairo_move_to(cr, x + 5.5, cy + k * 3.2);
        cairo_line_to(cr, x + 14.5, cy + k * 3.2);
    }
    cairo_stroke(cr);
    char set_lbl[64];
    snprintf(set_lbl, sizeof(set_lbl), "Start: %s", xc_lang_get("hint_settings"));
    draw_text_clipped(cr, set_lbl, x + 25.0, cy + 4.5, 130.0, 12.5, P.text.r, P.text.g, P.text.b, 0.90);
}

static void draw_cursor_vector(cairo_t* cr, const XcBrowserState* st, double x, double y)
{
    ThemePalette P = get_palette(st);
    int style = st ? st->settings.cursor_style : XC_CURSOR_VELA_MODERN;
    int sz_id = st ? st->settings.cursor_size : 1;
    int col_id = st ? st->settings.cursor_color : 0;
    double sc = (sz_id == 0) ? 0.78 : (sz_id == 2 ? 1.32 : 1.0);

    RGB fill_c = { 1.0, 1.0, 1.0 };
    RGB out_c  = { 0.06, 0.09, 0.16 };
    if (col_id == 1) { fill_c = P.accent; out_c = P.is_light ? RGB{1,1,1} : RGB{0.05,0.08,0.14}; }
    else if (col_id == 2) { fill_c = { 1.0, 1.0, 1.0 }; out_c = { 0.06, 0.09, 0.16 }; }
    else if (col_id == 3) { fill_c = { 0.06, 0.09, 0.16 }; out_c = { 1.0, 1.0, 1.0 }; }
    else if (P.is_light) { fill_c = { 0.06, 0.09, 0.16 }; out_c = { 1.0, 1.0, 1.0 }; }

    cairo_save(cr);
    cairo_translate(cr, x, y);
    cairo_scale(cr, sc, sc);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);

    if (style == XC_CURSOR_XBOX_ORB) {
        cairo_new_path(cr);
        cairo_arc(cr, 0, 0, 12.0, 0.0, 2.0 * kPi);
        cairo_set_source_rgba(cr, P.accent.r, P.accent.g, P.accent.b, 0.24);
        cairo_fill_preserve(cr);
        cairo_set_source_rgba(cr, P.accent.r, P.accent.g, P.accent.b, 0.95);
        cairo_set_line_width(cr, 2.4);
        cairo_stroke(cr);
        cairo_new_path(cr);
        cairo_arc(cr, 0, 0, 3.0, 0.0, 2.0 * kPi);
        cairo_set_source_rgba(cr, fill_c.r, fill_c.g, fill_c.b, 0.98);
        cairo_fill(cr);
    } else if (style == XC_CURSOR_CROSSHAIR) {
        cairo_new_path(cr);
        auto stroke_arms = [&](RGB c, double w) {
            cairo_set_source_rgba(cr, c.r, c.g, c.b, 0.96);
            cairo_set_line_width(cr, w);
            cairo_move_to(cr, -13, 0); cairo_line_to(cr, -5, 0);
            cairo_move_to(cr, 5, 0);   cairo_line_to(cr, 13, 0);
            cairo_move_to(cr, 0, -13); cairo_line_to(cr, 0, -5);
            cairo_move_to(cr, 0, 5);   cairo_line_to(cr, 0, 13);
            cairo_stroke(cr);
        };
        stroke_arms(out_c, 4.4);
        stroke_arms(fill_c, 2.0);
        cairo_new_path(cr);
        cairo_arc(cr, 0, 0, 2.4, 0.0, 2.0 * kPi);
        cairo_set_source_rgba(cr, P.accent.r, P.accent.g, P.accent.b, 1.0);
        cairo_fill(cr);
    } else {
        auto build_path = [&]() {
            cairo_new_path(cr);
            if (style == XC_CURSOR_GLASS_TRI) {
                cairo_move_to(cr, 0, 0);
                cairo_line_to(cr, 5.5, 22.0);
                cairo_line_to(cr, 11.0, 14.5);
                cairo_line_to(cr, 20.0, 11.0);
            } else if (style == XC_CURSOR_CLASSIC) {
                cairo_move_to(cr, 0, 0);
                cairo_line_to(cr, 0, 21.0);
                cairo_line_to(cr, 4.5, 16.5);
                cairo_line_to(cr, 8.2, 23.5);
                cairo_line_to(cr, 10.6, 22.4);
                cairo_line_to(cr, 7.0, 15.2);
                cairo_line_to(cr, 14.2, 15.2);
            } else if (style == XC_CURSOR_COMET) {
                cairo_move_to(cr, 0, 0);
                cairo_line_to(cr, 6.0, 22.5);
                cairo_line_to(cr, 10.0, 15.0);
                cairo_line_to(cr, 16.5, 19.5);
                cairo_line_to(cr, 18.2, 17.2);
                cairo_line_to(cr, 11.8, 12.6);
                cairo_line_to(cr, 19.8, 8.6);
            } else {
                cairo_move_to(cr, 0, 0);
                cairo_line_to(cr, 0, 22.0);
                cairo_line_to(cr, 5.5, 17.0);
                cairo_line_to(cr, 9.5, 25.0);
                cairo_line_to(cr, 12.8, 23.4);
                cairo_line_to(cr, 8.8, 15.5);
                cairo_line_to(cr, 16.2, 15.2);
            }
            cairo_close_path(cr);
        };
        cairo_save(cr);
        cairo_translate(cr, 2.0, 2.8);
        build_path();
        cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.32);
        cairo_fill(cr);
        cairo_restore(cr);

        build_path();
        if (style == XC_CURSOR_GLASS_TRI)
            cairo_set_source_rgba(cr, P.accent.r, P.accent.g, P.accent.b, 0.78);
        else if (style == XC_CURSOR_COMET)
            cairo_set_source_rgba(cr, P.accent.r, P.accent.g, P.accent.b, 0.96);
        else
            cairo_set_source_rgba(cr, fill_c.r, fill_c.g, fill_c.b, 0.98);
        cairo_fill_preserve(cr);
        cairo_set_source_rgba(cr, out_c.r, out_c.g, out_c.b, 0.98);
        cairo_set_line_width(cr, 1.7);
        cairo_stroke(cr);

        if (style == XC_CURSOR_VELA_MODERN) {
            cairo_new_path(cr);
            cairo_arc(cr, 0.8, 0.8, 2.2, 0.0, 2.0 * kPi);
            cairo_set_source_rgba(cr, P.accent.r, P.accent.g, P.accent.b, 0.95);
            cairo_fill(cr);
        }
    }
    cairo_restore(cr);
}

static void context_menu_rect(const XcBrowserState* st, double* ox, double* oy, double* ow, double* oh)
{
    double w = 228.0;
    double h = 24.0 + XC_CTX_COUNT * 34.0 + 12.0; // extra 12px for divider after item 2
    double x = st->context_x + 6.0;
    double y = st->context_y + 6.0;
    if (x + w > 1268.0) x = 1268.0 - w;
    if (y + h > 674.0) y = 674.0 - h;
    if (x < 12.0) x = 12.0;
    if (y < 12.0) y = 12.0;
    *ox = x; *oy = y; *ow = w; *oh = h;
}

static void clipboard_tray_rect(const ChromeLayout& L, double* ox, double* oy, double* ow, double* oh)
{
    *ow = 340.0;
    *oh = 320.0;
    *ox = 1262.0 - *ow;
    *oy = L.bottom ? (L.bar_y - *oh - 8.0) : (L.bar_y + L.bar_h + 8.0);
}

static void omnibox_drop_rect(const XcBrowserState* st, const ChromeLayout& L, double* ox, double* oy, double* ow, double* oh)
{
    int cnt = st->suggestion_count > 0 ? st->suggestion_count : 1;
    *ow = L.omni_w;
    *oh = 14.0 + cnt * 42.0;
    *ox = L.omni_x;
    *oy = L.bottom ? (L.omni_y - *oh - 6.0) : (L.omni_y + L.omni_h + 6.0);
}

} // namespace

extern "C" void xc_chrome_render_cursor_rgba(const XcBrowserState* st, void* out_64x64_argb32, int* out_hot_x, int* out_hot_y)
{
    if (!out_64x64_argb32) return;
    std::memset(out_64x64_argb32, 0, 64 * 64 * 4);
    int style = st ? st->settings.cursor_style : XC_CURSOR_VELA_MODERN;
    int hx = (style == XC_CURSOR_XBOX_ORB || style == XC_CURSOR_CROSSHAIR) ? 32 : 8;
    int hy = (style == XC_CURSOR_XBOX_ORB || style == XC_CURSOR_CROSSHAIR) ? 32 : 8;
    if (out_hot_x) *out_hot_x = hx;
    if (out_hot_y) *out_hot_y = hy;

    cairo_surface_t* surf = cairo_image_surface_create_for_data(
        static_cast<unsigned char*>(out_64x64_argb32), CAIRO_FORMAT_ARGB32, 64, 64, 64 * 4);
    cairo_t* cr = cairo_create(surf);
    draw_cursor_vector(cr, st, (double)hx, (double)hy);
    cairo_destroy(cr);
    cairo_surface_destroy(surf);
}

extern "C" XcRect xc_chrome_viewport_rect(const XcBrowserState* st)
{
    if (st && st->settings.fullscreen)
        return XcRect { 0, 0, 1280, 720 };
    ChromeLayout L = compute_layout(st);
    return XcRect { (int)L.vp_x, (int)L.vp_y, (int)L.vp_w, (int)L.vp_h };
}

extern "C" XcHitResult xc_chrome_hit_test_rect(const XcBrowserState* st, float x, float y, XcRect* out_rect)
{
    XcHitResult res { XC_HIT_NONE, -1 };
    if (out_rect) { out_rect->x = 0; out_rect->y = 0; out_rect->w = 0; out_rect->h = 0; }
    if (!st) return res;
    auto set_rect = [&](double rx, double ry, double rw, double rh) {
        if (out_rect) {
            out_rect->x = (int)rx; out_rect->y = (int)ry;
            out_rect->w = (int)rw; out_rect->h = (int)rh;
        }
    };
    ChromeLayout L = compute_layout(st);

    if (st->perm_prompt_open) {
        double px, py, pw, ph;
        perm_prompt_rect(L, &px, &py, &pw, &ph);
        if (pt_in(x, y, px, py, pw, ph)) {
            if (pt_in(x, y, px + 18.0, py + ph - 46.0, 160.0, 32.0)) { res.kind = XC_HIT_PERM_ALLOW; set_rect(px + 18.0, py + ph - 46.0, 160.0, 32.0); return res; }
            if (pt_in(x, y, px + pw - 178.0, py + ph - 46.0, 160.0, 32.0)) { res.kind = XC_HIT_PERM_DENY; set_rect(px + pw - 178.0, py + ph - 46.0, 160.0, 32.0); return res; }
            return res;
        }
    }

    if (st->shields_open) {
        double sx, sy, sw, sh;
        shields_panel_rect(L, &sx, &sy, &sw, &sh);
        if (pt_in(x, y, sx, sy, sw, sh)) {
            for (int i = 0; i < 3; ++i) {
                if (pt_in(x, y, sx + 14.0 + i * 95.0, sy + 114.0, 88.0, 32.0)) {
                    res.kind = XC_HIT_SHIELD_LEVEL; res.index = i; set_rect(sx + 14.0 + i * 95.0, sy + 114.0, 88.0, 32.0); return res;
                }
            }
            if (pt_in(x, y, sx + 14.0, sy + sh - 44.0, sw - 28.0, 30.0)) {
                res.kind = XC_HIT_SHIELD_SETTINGS; set_rect(sx + 14.0, sy + sh - 44.0, sw - 28.0, 30.0); return res;
            }
            return res;
        }
    }

    if (st->context_open) {
        double cx, cy, cw, ch;
        context_menu_rect(st, &cx, &cy, &cw, &ch);
        if (pt_in(x, y, cx, cy, cw, ch)) {
            double ry = cy + 10.0;
            for (int i = 0; i < XC_CTX_COUNT; ++i) {
                if (i == 3) ry += 12.0;
                if (y >= ry && y < ry + 34.0) {
                    res.kind = XC_HIT_CONTEXT_ITEM;
                    res.index = i;
                    set_rect(cx + 6.0, ry, cw - 12.0, 34.0);
                    return res;
                }
                ry += 34.0;
            }
            return res;
        }
    }

    if (st->omnibox_open && st->suggestion_count > 0) {
        double ox, oy, ow, oh;
        omnibox_drop_rect(st, L, &ox, &oy, &ow, &oh);
        if (pt_in(x, y, ox, oy, ow, oh)) {
            int row = (int)((y - (oy + 7.0)) / 42.0);
            if (row >= 0 && row < st->suggestion_count) {
                res.kind = XC_HIT_SUGGESTION;
                res.index = row;
                set_rect(ox + 6.0, oy + 7.0 + row * 42.0, ow - 12.0, 40.0);
            }
            return res;
        }
    }

    if (st->clipboard_open) {
        double bx, by, bw, bh;
        clipboard_tray_rect(L, &bx, &by, &bw, &bh);
        if (pt_in(x, y, bx, by, bw, bh)) {
            if (pt_in(x, y, bx + bw - 92.0, by + 10.0, 80.0, 24.0)) {
                res.kind = XC_HIT_CLIPBOARD_CLEAR;
                set_rect(bx + bw - 92.0, by + 10.0, 80.0, 24.0);
                return res;
            }
            int row = (int)((y - (by + 44.0)) / 32.0);
            if (row >= 0 && row < st->clipboard_count && row < 8) {
                res.kind = XC_HIT_CLIPBOARD_ITEM;
                res.index = row;
                set_rect(bx + 8.0, by + 44.0 + row * 32.0, bw - 16.0, 30.0);
            }
            return res;
        }
    }

    if (st->settings.fullscreen) {
        if (pt_in(x, y, 1170.0, 8.0, 102.0, 26.0)) { res.kind = XC_HIT_FULLSCREEN; set_rect(1170.0, 8.0, 102.0, 26.0); return res; }
        res.kind = XC_HIT_VIEWPORT;
        return res;
    }

    // Tab strip
    double last_right = 18.0;
    for (int i = 0; i < st->tab_count; ++i) {
        double tx = 0, tw = 0;
        tab_rect(st, L, i, &tx, &tw);
        last_right = tx + tw;
        if (pt_in(x, y, tx, L.tab_y, tw, L.tab_h)) {
            if (x >= tx + tw - 26.0) {
                res.kind = XC_HIT_TAB_CLOSE;
                set_rect(tx + tw - 26.0, L.tab_y + 4.0, 22.0, L.tab_h - 8.0);
            } else {
                res.kind = XC_HIT_TAB;
                set_rect(tx, L.tab_y, tw, L.tab_h);
            }
            res.index = i;
            return res;
        }
    }
    if (st->tab_count < XC_MAX_TABS && pt_in(x, y, last_right + 10.0, L.tab_y + 3.0, 30.0, 30.0)) {
        res.kind = XC_HIT_TAB_NEW; set_rect(last_right + 10.0, L.tab_y + 3.0, 30.0, 30.0); return res;
    }
    if (st->tab_count < XC_MAX_TABS && pt_in(x, y, last_right + 44.0, L.tab_y + 3.0, 30.0, 30.0)) {
        res.kind = XC_HIT_TAB_NEW_PRIVATE; set_rect(last_right + 44.0, L.tab_y + 3.0, 30.0, 30.0); return res;
    }
    if (pt_in(x, y, L.prof_x, L.prof_y, L.prof_w, L.prof_h)) { res.kind = XC_HIT_PROFILE; set_rect(L.prof_x, L.prof_y, L.prof_w, L.prof_h); return res; }
    if (st->settings.show_toolbar_ram && pt_in(x, y, L.ram_x, L.ram_y, L.ram_w, L.ram_h)) { res.kind = XC_HIT_RAM_PURGE; set_rect(L.ram_x, L.ram_y, L.ram_w, L.ram_h); return res; }

    auto in_circle = [&](double cx, double cy) {
        double dx = x - cx, dy = y - cy;
        return (dx * dx + dy * dy) <= (L.btn_r + 3.0) * (L.btn_r + 3.0);
    };
    double d = L.btn_r * 2.0 + 2.0;
    if (in_circle(L.btn_back_cx, L.btn_cy)) { res.kind = XC_HIT_BACK; set_rect(L.btn_back_cx - L.btn_r - 1.0, L.btn_cy - L.btn_r - 1.0, d, d); return res; }
    if (in_circle(L.btn_fwd_cx,  L.btn_cy)) { res.kind = XC_HIT_FORWARD; set_rect(L.btn_fwd_cx - L.btn_r - 1.0, L.btn_cy - L.btn_r - 1.0, d, d); return res; }
    if (in_circle(L.btn_rel_cx,  L.btn_cy)) { res.kind = XC_HIT_RELOAD; set_rect(L.btn_rel_cx - L.btn_r - 1.0, L.btn_cy - L.btn_r - 1.0, d, d); return res; }
    if (in_circle(L.btn_home_cx, L.btn_cy)) { res.kind = XC_HIT_HOME; set_rect(L.btn_home_cx - L.btn_r - 1.0, L.btn_cy - L.btn_r - 1.0, d, d); return res; }
    if (pt_in(x, y, L.omni_x, L.omni_y, 36.0, L.omni_h)) { res.kind = XC_HIT_SHIELD; set_rect(L.omni_x, L.omni_y, 36.0, L.omni_h); return res; }
    if (pt_in(x, y, L.omni_x + L.omni_w - 36.0, L.omni_y, 36.0, L.omni_h)) { res.kind = XC_HIT_BOOKMARK_STAR; set_rect(L.omni_x + L.omni_w - 36.0, L.omni_y, 36.0, L.omni_h); return res; }
    if (pt_in(x, y, L.omni_x + L.omni_w - 72.0, L.omni_y, 36.0, L.omni_h)) { res.kind = XC_HIT_TRANSLATE; set_rect(L.omni_x + L.omni_w - 72.0, L.omni_y, 36.0, L.omni_h); return res; }
    if (pt_in(x, y, L.omni_x + 36.0, L.omni_y, L.omni_w - 72.0, L.omni_h)) { res.kind = XC_HIT_OMNIBOX; set_rect(L.omni_x + 36.0, L.omni_y, L.omni_w - 108.0, L.omni_h); return res; }
    if (L.bm_h > 0.0 && pt_in(x, y, 0.0, L.bm_y, 1280.0, L.bm_h)) {
        double bx = 18.0;
        int max_vis = st->bookmark_count < 10 ? st->bookmark_count : 10;
        for (int i = 0; i < max_vis; ++i) {
            double bw = 118.0;
            if (bx + bw > 1264.0) break;
            if (pt_in(x, y, bx, L.bm_y + 3.0, bw, L.bm_h - 6.0)) {
                res.kind = XC_HIT_BOOKMARK_ITEM;
                res.index = i;
                set_rect(bx, L.bm_y + 3.0, bw, L.bm_h - 6.0);
                return res;
            }
            bx += bw + 8.0;
        }
        return res;
    }
    if (pt_in(x, y, L.btn_zoom_x, L.btn_zoom_y, L.btn_zoom_w, L.btn_zoom_h)) { res.kind = XC_HIT_ZOOM; set_rect(L.btn_zoom_x, L.btn_zoom_y, L.btn_zoom_w, L.btn_zoom_h); return res; }
    if (in_circle(L.btn_dl_cx,   L.btn_cy)) { res.kind = XC_HIT_DOWNLOADS; set_rect(L.btn_dl_cx - L.btn_r - 1.0, L.btn_cy - L.btn_r - 1.0, d, d); return res; }
    if (in_circle(L.btn_clip_cx, L.btn_cy)) { res.kind = XC_HIT_CLIPBOARD; set_rect(L.btn_clip_cx - L.btn_r - 1.0, L.btn_cy - L.btn_r - 1.0, d, d); return res; }
    if (in_circle(L.btn_hist_cx, L.btn_cy)) { res.kind = XC_HIT_HISTORY; set_rect(L.btn_hist_cx - L.btn_r - 1.0, L.btn_cy - L.btn_r - 1.0, d, d); return res; }
    if (in_circle(L.btn_set_cx,  L.btn_cy)) { res.kind = XC_HIT_SETTINGS; set_rect(L.btn_set_cx - L.btn_r - 1.0, L.btn_cy - L.btn_r - 1.0, d, d); return res; }

    // Dedicated right-side modern scrollbar hit-test (Up arrow, Down arrow, Track jump/drag)
    if (st->content_height > (int)L.vp_h + 4 && pt_in(x, y, L.vp_w, L.vp_y, 1280.0 - L.vp_w, L.vp_h)) {
        double rel_y = y - L.vp_y;
        if (rel_y <= 18.0) { res.kind = XC_HIT_SB_UP; set_rect(L.vp_w, L.vp_y, 1280.0 - L.vp_w, 18.0); return res; }
        if (rel_y >= L.vp_h - 18.0) { res.kind = XC_HIT_SB_DOWN; set_rect(L.vp_w, L.vp_y + L.vp_h - 18.0, 1280.0 - L.vp_w, 18.0); return res; }
        double track_h = L.vp_h - 36.0;
        double frac = (rel_y - 18.0) / (track_h > 1.0 ? track_h : 1.0);
        if (frac < 0.0) frac = 0.0;
        if (frac > 1.0) frac = 1.0;
        int max_scroll = st->content_height - (int)L.vp_h;
        res.kind = XC_HIT_SB_TRACK;
        res.index = (int)(frac * (double)max_scroll);
        return res;
    }

    if (pt_in(x, y, L.vp_x, L.vp_y, L.vp_w, L.vp_h)) {
        res.kind = XC_HIT_VIEWPORT;
        return res;
    }
    return res;
}

extern "C" XcHitResult xc_chrome_hit_test(const XcBrowserState* st, float x, float y)
{
    return xc_chrome_hit_test_rect(st, x, y, nullptr);
}

extern "C" void xc_chrome_composite(
    const XcBrowserState* st,
    const void* viewport_argb32,
    int vp_w,
    int vp_h,
    int vp_stride,
    void* out_argb32,
    int out_w,
    int out_h,
    int out_stride)
{
    if (!st || !out_argb32 || out_w <= 0 || out_h <= 0)
        return;

    ThemePalette P = get_palette(st);
    ChromeLayout L = compute_layout(st);
    /* When 60 FPS GPU hardware cursor is active, Core 0 draws instant 0ms GPU hover highlights
     * so Cairo never bakes stale hover states while Core 1 is busy with WebKit/JS! */
    XcHitResult hov = g_hw_cursor ? XcHitResult{ XC_HIT_NONE, -1 } : xc_chrome_hit_test(st, st->cursor_x, st->cursor_y);

    cairo_surface_t* surf = cairo_image_surface_create_for_data(
        static_cast<unsigned char*>(out_argb32), CAIRO_FORMAT_ARGB32, out_w, out_h, out_stride);
    cairo_t* cr = cairo_create(surf);
    cairo_font_face_t* face = xc_xbox_default_cairo_font_face();
    if (face) cairo_set_font_face(cr, face);

    if (st->settings.fullscreen) {
        if (viewport_argb32 && vp_w > 0 && vp_h > 0) {
            cairo_surface_t* vp = cairo_image_surface_create_for_data(
                const_cast<unsigned char*>(static_cast<const unsigned char*>(viewport_argb32)),
                CAIRO_FORMAT_ARGB32, vp_w, vp_h, vp_stride);
            cairo_set_source_surface(cr, vp, 0.0, 0.0);
            cairo_paint(cr);
            cairo_surface_destroy(vp);
        }
        rounded_rect(cr, 1170.0, 8.0, 102.0, 26.0, 13.0);
        cairo_set_source_rgba(cr, P.bar_bg.r, P.bar_bg.g, P.bar_bg.b, 0.88);
        cairo_fill_preserve(cr);
        cairo_set_source_rgba(cr, P.accent.r, P.accent.g, P.accent.b, 0.70);
        cairo_set_line_width(cr, 1.2);
        cairo_stroke(cr);
        draw_text_clipped(cr, xc_lang_get("btn_fullscreen"), 1184.0, 25.0, 82.0, 11.5, P.text.r, P.text.g, P.text.b, 0.95);
    } else {
        // 1. Edge-to-edge Viewport (clipped to viewport rect with direct SOURCE copy, zero alpha overdraw)
        if (viewport_argb32 && vp_w > 0 && vp_h > 0) {
            cairo_surface_t* vp = cairo_image_surface_create_for_data(
                const_cast<unsigned char*>(static_cast<const unsigned char*>(viewport_argb32)),
                CAIRO_FORMAT_ARGB32, vp_w, vp_h, vp_stride);
            cairo_save(cr);
            cairo_rectangle(cr, L.vp_x, L.vp_y, L.vp_w, L.vp_h);
            cairo_clip(cr);
            cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
            cairo_set_source_surface(cr, vp, L.vp_x, L.vp_y);
            cairo_paint(cr);
            cairo_restore(cr);
            cairo_surface_destroy(vp);
        } else {
            cairo_set_source_rgb(cr, P.strip_bg.r, P.strip_bg.g, P.strip_bg.b);
            cairo_rectangle(cr, L.vp_x, L.vp_y, L.vp_w, L.vp_h);
            cairo_fill(cr);
        }

        // 1b. Dedicated Modern Gray Scrollbar (never drawn over page content!)
        if (st->content_height > (int)L.vp_h + 4) {
            double sx = L.vp_w, sw = 1280.0 - L.vp_w, sy = L.vp_y, sh = L.vp_h;
            cairo_set_source_rgb(cr, P.is_light ? 0.93 : 0.09, P.is_light ? 0.94 : 0.12, P.is_light ? 0.96 : 0.18);
            cairo_rectangle(cr, sx, sy, sw, sh);
            cairo_fill(cr);
            cairo_set_source_rgba(cr, P.border.r, P.border.g, P.border.b, 0.70);
            cairo_set_line_width(cr, 1.0);
            cairo_move_to(cr, sx + 0.5, sy); cairo_line_to(cr, sx + 0.5, sy + sh);
            cairo_stroke(cr);

            // Up & Down arrow triangles
            RGB ac = P.is_light ? RGB{0.42, 0.47, 0.55} : RGB{0.62, 0.68, 0.76};
            cairo_set_source_rgb(cr, ac.r, ac.g, ac.b);
            cairo_move_to(cr, sx + sw * 0.5, sy + 6.0);
            cairo_line_to(cr, sx + sw - 3.5, sy + 12.0);
            cairo_line_to(cr, sx + 3.5, sy + 12.0);
            cairo_close_path(cr); cairo_fill(cr);

            cairo_move_to(cr, sx + sw * 0.5, sy + sh - 6.0);
            cairo_line_to(cr, sx + sw - 3.5, sy + sh - 12.0);
            cairo_line_to(cr, sx + 3.5, sy + sh - 12.0);
            cairo_close_path(cr); cairo_fill(cr);

            // Proportional rounded gray thumb
            double track_y = sy + 18.0, track_h = sh - 36.0;
            int max_s = st->content_height - (int)L.vp_h;
            int cur_s = (st->tab_count > 0) ? st->tabs[st->active_tab].scroll_y : 0;
            if (cur_s < 0) cur_s = 0; if (cur_s > max_s) cur_s = max_s;
            double thumb_h = track_h * (L.vp_h / (double)st->content_height);
            if (thumb_h < 28.0) thumb_h = 28.0;
            double thumb_y = track_y + (track_h - thumb_h) * (max_s > 0 ? ((double)cur_s / (double)max_s) : 0.0);
            rounded_rect(cr, sx + 3.0, thumb_y, sw - 6.0, thumb_h, 4.0);
            cairo_set_source_rgb(cr, P.is_light ? 0.64 : 0.42, P.is_light ? 0.69 : 0.48, P.is_light ? 0.76 : 0.58);
            cairo_fill(cr);
        }

        // 2. Top Tab Strip Background (edge-to-edge)
        cairo_set_source_rgb(cr, P.strip_bg.r, P.strip_bg.g, P.strip_bg.b);
        cairo_rectangle(cr, 0.0, L.strip_y, 1280.0, L.strip_h);
        cairo_fill(cr);

        // Tabs (rounded-top tabs merging seamlessly into toolbar below)
        double last_right = 18.0;
        for (int i = 0; i < st->tab_count; ++i) {
            double tx = 0, tw = 0;
            tab_rect(st, L, i, &tx, &tw);
            last_right = tx + tw;
            bool active = (i == st->active_tab);
            bool tab_hov = (!active && (hov.kind == XC_HIT_TAB || hov.kind == XC_HIT_TAB_CLOSE) && hov.index == i);
            bool close_hov = (hov.kind == XC_HIT_TAB_CLOSE && hov.index == i);
            rounded_top_rect(cr, tx, L.tab_y, tw, L.tab_h, 11.0);
            if (active)
                cairo_set_source_rgb(cr, P.tab_active.r, P.tab_active.g, P.tab_active.b);
            else if (tab_hov)
                cairo_set_source_rgb(cr, P.btn_bg.r, P.btn_bg.g, P.btn_bg.b);
            else
                cairo_set_source_rgb(cr, P.tab_idle.r, P.tab_idle.g, P.tab_idle.b);
            cairo_fill_preserve(cr);
            cairo_set_source_rgba(cr, tab_hov ? P.accent.r : P.border.r, tab_hov ? P.accent.g : P.border.g, tab_hov ? P.accent.b : P.border.b, active ? 0.85 : (tab_hov ? 0.72 : 0.45));
            cairo_set_line_width(cr, 1.0);
            cairo_stroke(cr);

            if (active) {
                // Signature glowing cyan/accent underline on active tab (purple for Incognito!)
                if (st->tabs[i].incognito)
                    cairo_set_source_rgb(cr, 0.75, 0.52, 0.99);
                else
                    cairo_set_source_rgb(cr, P.accent.r, P.accent.g, P.accent.b);
                cairo_rectangle(cr, tx + 2.0, L.tab_y + L.tab_h - 2.5, tw - 4.0, 2.5);
                cairo_fill(cr);
            }

            draw_site_badge(cr, tx + 20.0, L.tab_y + L.tab_h * 0.5, st->tabs[i].url, P);
            draw_text_clipped(cr, st->tabs[i].title, tx + 36.0, L.tab_y + 22.5, tw - 62.0, 12.8 * L.font_scale,
                active ? P.text.r : P.text_muted.r,
                active ? P.text.g : P.text_muted.g,
                active ? P.text.b : P.text_muted.b, active ? 1.0 : 0.88);

            // Close 'x'
            double cx = tx + tw - 15.0, cy = L.tab_y + L.tab_h * 0.5;
            if (close_hov) {
                cairo_new_path(cr);
                cairo_arc(cr, cx, cy, 8.5, 0.0, 2.0 * kPi);
                cairo_set_source_rgba(cr, P.danger.r, P.danger.g, P.danger.b, 0.25);
                cairo_fill(cr);
            }
            cairo_set_source_rgba(cr, close_hov ? P.danger.r : P.text_muted.r, close_hov ? P.danger.g : P.text_muted.g, close_hov ? P.danger.b : P.text_muted.b, close_hov ? 1.0 : 0.78);
            cairo_set_line_width(cr, close_hov ? 1.7 : 1.4);
            cairo_move_to(cr, cx - 3.5, cy - 3.5); cairo_line_to(cr, cx + 3.5, cy + 3.5);
            cairo_move_to(cr, cx + 3.5, cy - 3.5); cairo_line_to(cr, cx - 3.5, cy + 3.5);
            cairo_stroke(cr);
        }

        // Circular '+' New Tab button
        if (st->tab_count < XC_MAX_TABS) {
            double ncx = last_right + 25.0, ncy = L.tab_y + L.tab_h * 0.5;
            bool plus_hov = (hov.kind == XC_HIT_TAB_NEW);
            cairo_new_path(cr);
            cairo_arc(cr, ncx, ncy, 14.5, 0.0, 2.0 * kPi);
            if (plus_hov)
                cairo_set_source_rgba(cr, P.accent.r, P.accent.g, P.accent.b, 0.22);
            else
                cairo_set_source_rgba(cr, P.btn_bg.r, P.btn_bg.g, P.btn_bg.b, 0.90);
            cairo_fill_preserve(cr);
            cairo_set_source_rgba(cr, plus_hov ? P.accent.r : P.border.r, plus_hov ? P.accent.g : P.border.g, plus_hov ? P.accent.b : P.border.b, plus_hov ? 0.95 : 0.70);
            cairo_set_line_width(cr, plus_hov ? 1.4 : 1.0);
            cairo_stroke(cr);
            cairo_set_source_rgba(cr, plus_hov ? P.accent.r : P.text.r, plus_hov ? P.accent.g : P.text.g, plus_hov ? P.accent.b : P.text.b, 0.95);
            cairo_set_line_width(cr, 1.8);
            cairo_move_to(cr, ncx - 5.0, ncy); cairo_line_to(cr, ncx + 5.0, ncy);
            cairo_move_to(cr, ncx, ncy - 5.0); cairo_line_to(cr, ncx, ncy + 5.0);
            cairo_stroke(cr);

            // Circular Purple Incognito Tab button right next to '+'
            double icx = ncx + 34.0, icy = ncy;
            bool priv_hov = (hov.kind == XC_HIT_TAB_NEW_PRIVATE);
            cairo_new_path(cr);
            cairo_arc(cr, icx, icy, 14.5, 0.0, 2.0 * kPi);
            cairo_set_source_rgba(cr, 0.58, 0.25, 0.92, priv_hov ? 0.36 : 0.18);
            cairo_fill_preserve(cr);
            cairo_set_source_rgba(cr, 0.75, 0.52, 0.99, priv_hov ? 0.98 : 0.65);
            cairo_set_line_width(cr, priv_hov ? 1.4 : 1.0);
            cairo_stroke(cr);
            // Minimalist incognito hat + glasses glyph
            cairo_set_source_rgba(cr, 0.88, 0.76, 1.0, 0.95);
            cairo_set_line_width(cr, 1.4);
            cairo_move_to(cr, icx - 6.5, icy - 1.5); cairo_line_to(cr, icx + 6.5, icy - 1.5);
            cairo_move_to(cr, icx - 4.0, icy - 1.5); cairo_line_to(cr, icx - 2.5, icy - 5.5);
            cairo_line_to(cr, icx + 2.5, icy - 5.5); cairo_line_to(cr, icx + 4.0, icy - 1.5);
            cairo_stroke(cr);
            cairo_new_path(cr);
            cairo_arc(cr, icx - 3.0, icy + 3.0, 2.3, 0.0, 2.0 * kPi);
            cairo_arc(cr, icx + 3.0, icy + 3.0, 2.3, 0.0, 2.0 * kPi);
            cairo_stroke(cr);
        }

        // Profile Pill ("Default" / user name + avatar circle)
        {
            const XcProfileInfo* pr = (st->active_profile_index >= 0 && st->active_profile_index < st->profile_count)
                ? &st->profiles[st->active_profile_index] : nullptr;
            const char* pname = pr ? pr->name : "Vela";
            if (pr && std::strcmp(pr->id, "default") == 0 &&
                (std::strcmp(pr->name, "Varsayilan") == 0 || std::strcmp(pr->name, "Default") == 0)) {
                pname = xc_lang_get("profile_default_name");
            }
            RGB pcol = accent_rgb(pr ? pr->color_index : st->settings.accent_index, P.is_light);
            rounded_rect(cr, L.prof_x, L.prof_y, L.prof_w, L.prof_h, 15.0);
            cairo_set_source_rgba(cr, P.btn_bg.r, P.btn_bg.g, P.btn_bg.b, 0.96);
            cairo_fill_preserve(cr);
            cairo_set_source_rgba(cr, P.border.r, P.border.g, P.border.b, 0.85);
            cairo_set_line_width(cr, 1.0);
            cairo_stroke(cr);
            cairo_new_path(cr);
            cairo_arc(cr, L.prof_x + 15.0, L.prof_y + 15.0, 9.5, 0.0, 2.0 * kPi);
            cairo_set_source_rgb(cr, pcol.r, pcol.g, pcol.b);
            cairo_fill(cr);
            char init_ch[2] = { pname[0] ? pname[0] : 'V', 0 };
            draw_text_clipped(cr, init_ch, L.prof_x + 11.2, L.prof_y + 19.2, 12.0, 11.5, 1.0, 1.0, 1.0, 1.0);
            draw_text_clipped(cr, pname, L.prof_x + 31.0, L.prof_y + 19.5, L.prof_w - 38.0, 12.2 * L.font_scale,
                P.text.r, P.text.g, P.text.b, 0.96);
        }

        // RAM Usage Pill (shows USED MB / 512 MB, color-coded by memory pressure; click purges RAM)
        if (st->settings.show_toolbar_ram) {
            unsigned free_mb = st->free_ram_mb;
            unsigned used_mb = (free_mb <= 512u) ? (512u - free_mb) : 0u;
            RGB rcol = (free_mb < 120u) ? P.danger : ((free_mb < 180u) ? P.warn : P.accent);
            rounded_rect(cr, L.ram_x, L.ram_y, L.ram_w, L.ram_h, 15.0);
            cairo_set_source_rgba(cr, rcol.r, rcol.g, rcol.b, P.is_light ? 0.12 : 0.16);
            cairo_fill_preserve(cr);
            cairo_set_source_rgba(cr, rcol.r, rcol.g, rcol.b, P.is_light ? 0.45 : 0.72);
            cairo_set_line_width(cr, 1.2);
            cairo_stroke(cr);
            draw_icon_chip(cr, L.ram_x + 17.0, L.ram_y + L.ram_h * 0.5, rcol);
            char ram_lbl[64];
            snprintf(ram_lbl, sizeof(ram_lbl), xc_lang_get("ram_used_fmt"), used_mb);
            draw_text_clipped(cr, ram_lbl, L.ram_x + 32.0, L.ram_y + 19.5, L.ram_w - 40.0, 12.2 * L.font_scale,
                rcol.r, rcol.g, rcol.b, 0.98);
        }

        // 3. Full-width Main Toolbar
        cairo_set_source_rgb(cr, P.bar_bg.r, P.bar_bg.g, P.bar_bg.b);
        cairo_rectangle(cr, 0.0, L.bar_y, 1280.0, L.bar_h);
        cairo_fill(cr);
        cairo_set_source_rgba(cr, P.border.r, P.border.g, P.border.b, 0.65);
        cairo_set_line_width(cr, 1.0);
        cairo_move_to(cr, 0.0, L.bar_y + L.bar_h - 0.5);
        cairo_line_to(cr, 1280.0, L.bar_y + L.bar_h - 0.5);
        cairo_stroke(cr);

        draw_circle_btn(cr, L.btn_back_cx, L.btn_cy, L.btn_r, P, hov.kind == XC_HIT_BACK && xc_tab_can_back(st));
        draw_icon_arrow(cr, L.btn_back_cx, L.btn_cy, -1, (hov.kind == XC_HIT_BACK && xc_tab_can_back(st)) ? P.accent : P.text, xc_tab_can_back(st) ? 0.92 : 0.30);
        draw_circle_btn(cr, L.btn_fwd_cx, L.btn_cy, L.btn_r, P, hov.kind == XC_HIT_FORWARD && xc_tab_can_forward(st));
        draw_icon_arrow(cr, L.btn_fwd_cx, L.btn_cy, 1, (hov.kind == XC_HIT_FORWARD && xc_tab_can_forward(st)) ? P.accent : P.text, xc_tab_can_forward(st) ? 0.92 : 0.30);
        draw_circle_btn(cr, L.btn_rel_cx, L.btn_cy, L.btn_r, P, hov.kind == XC_HIT_RELOAD);
        draw_icon_reload(cr, L.btn_rel_cx, L.btn_cy, hov.kind == XC_HIT_RELOAD ? P.accent : P.text);
        draw_circle_btn(cr, L.btn_home_cx, L.btn_cy, L.btn_r, P, hov.kind == XC_HIT_HOME);
        draw_icon_home(cr, L.btn_home_cx, L.btn_cy, hov.kind == XC_HIT_HOME ? P.accent : P.text);

        // Glowing Pill Omnibox
        if (!P.is_light) {
            rounded_rect(cr, L.omni_x - 2.0, L.omni_y - 2.0, L.omni_w + 4.0, L.omni_h + 4.0, 21.0);
            cairo_set_source_rgba(cr, P.accent.r, P.accent.g, P.accent.b, 0.22);
            cairo_set_line_width(cr, 3.0);
            cairo_stroke(cr);
        }
        rounded_rect(cr, L.omni_x, L.omni_y, L.omni_w, L.omni_h, 19.0);
        cairo_set_source_rgb(cr, P.omni_bg.r, P.omni_bg.g, P.omni_bg.b);
        cairo_fill_preserve(cr);
        cairo_set_source_rgba(cr, P.is_light ? P.border.r : P.accent.r,
                                  P.is_light ? P.border.g : P.accent.g,
                                  P.is_light ? P.border.b : P.accent.b, P.is_light ? 0.95 : 0.90);
        cairo_set_line_width(cr, P.is_light ? 1.2 : 1.6);
        cairo_stroke(cr);

        draw_icon_shield(cr, L.omni_x + 21.0, L.btn_cy, st->page_security, P);
        if (st->hw_cam_active || st->hw_mic_active) {
            cairo_new_path(cr);
            cairo_arc(cr, L.omni_x + 31.0, L.btn_cy - 6.0, 4.0, 0.0, 2.0 * kPi);
            cairo_set_source_rgb(cr, 0.95, 0.22, 0.28);
            cairo_fill(cr);
        }

        const char* active_url = (st->tab_count > 0) ? st->tabs[st->active_tab].url : "about:home";
        const char* disp_url = (std::strcmp(active_url, "about:home") == 0) ? "velabrowser://home" : active_url;
        const char* show_text = (st->omnibox_open && st->omnibox_query[0]) ? st->omnibox_query : disp_url;
        draw_text_clipped(cr, show_text, L.omni_x + 38.0, L.btn_cy + 5.0, L.omni_w - 114.0, 14.2 * L.font_scale,
            P.text.r, P.text.g, P.text.b, 0.96);

        // Page Translate ('A/文' / 'TR') button inside right edge of Omnibox (left of Star)
        {
            double tcx = L.omni_x + L.omni_w - 54.0, tcy = L.btn_cy;
            bool tr_hov = (hov.kind == XC_HIT_TRANSLATE);
            if (tr_hov) {
                cairo_new_path(cr);
                cairo_arc(cr, tcx, tcy, 13.0, 0.0, 2.0 * kPi);
                cairo_set_source_rgba(cr, P.accent.r, P.accent.g, P.accent.b, 0.22);
                cairo_fill(cr);
            }
            rounded_rect(cr, tcx - 11.5, tcy - 9.0, 23.0, 18.0, 5.0);
            cairo_set_source_rgba(cr, P.accent.r, P.accent.g, P.accent.b, tr_hov ? 0.35 : 0.16);
            cairo_fill_preserve(cr);
            cairo_set_source_rgba(cr, P.accent.r, P.accent.g, P.accent.b, tr_hov ? 0.95 : 0.55);
            cairo_set_line_width(cr, 1.1);
            cairo_stroke(cr);
            draw_text_clipped(cr, "TR", tcx - 7.5, tcy + 4.0, 20.0, 10.5 * L.font_scale,
                tr_hov ? 1.0 : P.text.r, tr_hov ? 1.0 : P.text.g, tr_hov ? 1.0 : P.text.b, 0.95);
        }

        // Bookmark Star ('★') button inside right edge of Omnibox
        {
            double scx = L.omni_x + L.omni_w - 19.0, scy = L.btn_cy;
            bool is_bm = (xc_bookmark_find(st, active_url) >= 0);
            bool star_hov = (hov.kind == XC_HIT_BOOKMARK_STAR);
            if (star_hov) {
                cairo_new_path(cr);
                cairo_arc(cr, scx, scy, 13.0, 0.0, 2.0 * kPi);
                cairo_set_source_rgba(cr, 0.98, 0.80, 0.08, 0.18);
                cairo_fill(cr);
            }
            cairo_new_path(cr);
            for (int k = 0; k < 10; ++k) {
                double ang = -kPi * 0.5 + k * (kPi / 5.0);
                double rad = (k % 2 == 0) ? 7.8 : 3.4;
                double px = scx + std::cos(ang) * rad;
                double py = scy + std::sin(ang) * rad;
                if (k == 0) cairo_move_to(cr, px, py);
                else cairo_line_to(cr, px, py);
            }
            cairo_close_path(cr);
            if (is_bm) {
                cairo_set_source_rgb(cr, 0.98, 0.80, 0.08);
                cairo_fill_preserve(cr);
            }
            cairo_set_source_rgba(cr, (is_bm || star_hov) ? 0.98 : P.text_muted.r,
                                      (is_bm || star_hov) ? 0.80 : P.text_muted.g,
                                      (is_bm || star_hov) ? 0.08 : P.text_muted.b, (is_bm || star_hov) ? 1.0 : 0.78);
            cairo_set_line_width(cr, 1.2);
            cairo_stroke(cr);
        }

        // Zoom % Pill ("100%")
        bool zoom_hov = (hov.kind == XC_HIT_ZOOM);
        rounded_rect(cr, L.btn_zoom_x, L.btn_zoom_y, L.btn_zoom_w, L.btn_zoom_h, 17.0);
        if (zoom_hov)
            cairo_set_source_rgba(cr, P.accent.r, P.accent.g, P.accent.b, 0.20);
        else
            cairo_set_source_rgb(cr, P.btn_bg.r, P.btn_bg.g, P.btn_bg.b);
        cairo_fill_preserve(cr);
        cairo_set_source_rgba(cr, zoom_hov ? P.accent.r : P.border.r, zoom_hov ? P.accent.g : P.border.g, zoom_hov ? P.accent.b : P.border.b, zoom_hov ? 0.95 : 0.85);
        cairo_set_line_width(cr, zoom_hov ? 1.4 : 1.1);
        cairo_stroke(cr);
        char ztxt[16];
        snprintf(ztxt, sizeof(ztxt), "%d%%", st->settings.zoom_pct > 0 ? st->settings.zoom_pct : 100);
        draw_text_clipped(cr, ztxt, L.btn_zoom_x + 15.0, L.btn_cy + 5.0, L.btn_zoom_w - 16.0, 13.5,
            (zoom_hov || st->settings.zoom_pct != 100) ? P.accent.r : P.text.r,
            (zoom_hov || st->settings.zoom_pct != 100) ? P.accent.g : P.text.g,
            (zoom_hov || st->settings.zoom_pct != 100) ? P.accent.b : P.text.b, 0.95);

        // Right circular buttons: Downloads, Clipboard, History, Settings
        bool on_dl = (std::strcmp(active_url, "vela://downloads") == 0) || (hov.kind == XC_HIT_DOWNLOADS);
        draw_circle_btn(cr, L.btn_dl_cx, L.btn_cy, L.btn_r, P, on_dl || st->active_download_pct >= 0);
        draw_icon_download(cr, L.btn_dl_cx, L.btn_cy, (on_dl || st->active_download_pct >= 0) ? P.accent : P.text);
        if (st->active_download_pct >= 0) {
            char pct[8]; snprintf(pct, sizeof(pct), "%d%%", st->active_download_pct);
            rounded_rect(cr, L.btn_dl_cx + 2.0, L.btn_cy - 18.0, 26.0, 13.0, 6.0);
            cairo_set_source_rgb(cr, P.accent.r, P.accent.g, P.accent.b);
            cairo_fill(cr);
            draw_text_clipped(cr, pct, L.btn_dl_cx + 4.5, L.btn_cy - 8.5, 22.0, 8.5, 1.0, 1.0, 1.0, 1.0);
        }

        bool on_clip = (st->clipboard_open != 0) || (hov.kind == XC_HIT_CLIPBOARD);
        draw_circle_btn(cr, L.btn_clip_cx, L.btn_cy, L.btn_r, P, on_clip);
        draw_icon_clipboard(cr, L.btn_clip_cx, L.btn_cy, on_clip ? P.accent : P.text);

        bool on_hist = (std::strcmp(active_url, "vela://history") == 0) || (hov.kind == XC_HIT_HISTORY);
        draw_circle_btn(cr, L.btn_hist_cx, L.btn_cy, L.btn_r, P, on_hist);
        draw_icon_history(cr, L.btn_hist_cx, L.btn_cy, on_hist ? P.accent : P.text);

        bool on_set = (std::strcmp(active_url, "vela://settings") == 0) || (hov.kind == XC_HIT_SETTINGS);
        draw_circle_btn(cr, L.btn_set_cx, L.btn_cy, L.btn_r, P, on_set);
        draw_icon_gear(cr, L.btn_set_cx, L.btn_cy, on_set ? P.accent : P.text);

        // 3b. Bookmarks Bar (right below toolbar when enabled & non-empty)
        if (L.bm_h > 0.0) {
            cairo_set_source_rgb(cr, P.bar_bg.r, P.bar_bg.g, P.bar_bg.b);
            cairo_rectangle(cr, 0.0, L.bm_y, 1280.0, L.bm_h);
            cairo_fill(cr);
            cairo_set_source_rgba(cr, P.border.r, P.border.g, P.border.b, 0.55);
            cairo_set_line_width(cr, 1.0);
            cairo_move_to(cr, 0.0, L.bm_y + L.bm_h - 0.5);
            cairo_line_to(cr, 1280.0, L.bm_y + L.bm_h - 0.5);
            cairo_stroke(cr);
            double bx = 18.0;
            int max_vis = st->bookmark_count < 10 ? st->bookmark_count : 10;
            for (int i = 0; i < max_vis; ++i) {
                double bw = 118.0;
                if (bx + bw > 1264.0) break;
                bool bm_hov = (hov.kind == XC_HIT_BOOKMARK_ITEM && hov.index == i);
                rounded_rect(cr, bx, L.bm_y + 3.0, bw, L.bm_h - 6.0, 11.0);
                if (bm_hov)
                    cairo_set_source_rgba(cr, P.accent.r, P.accent.g, P.accent.b, 0.22);
                else
                    cairo_set_source_rgba(cr, P.btn_bg.r, P.btn_bg.g, P.btn_bg.b, 0.78);
                cairo_fill_preserve(cr);
                cairo_set_source_rgba(cr, bm_hov ? P.accent.r : P.border.r, bm_hov ? P.accent.g : P.border.g, bm_hov ? P.accent.b : P.border.b, bm_hov ? 0.90 : 0.45);
                cairo_set_line_width(cr, 1.0);
                cairo_stroke(cr);
                draw_site_badge(cr, bx + 13.0, L.bm_y + L.bm_h * 0.5, st->bookmarks[i].url, P);
                draw_text_clipped(cr, st->bookmarks[i].title, bx + 25.0, L.bm_y + 19.5, bw - 31.0, 11.5 * L.font_scale,
                    bm_hov ? P.accent.r : P.text.r, bm_hov ? P.accent.g : P.text.g, bm_hov ? P.accent.b : P.text.b, 0.95);
                bx += bw + 8.0;
            }
        }

        // 4. Bottom Xbox 360 Colored Button Bar (exact mockup match!)
        draw_xbox_button_bar(cr, L, P, st);

        // 4b. Floating Status Toast Pill (auto-dismisses; never hides Xbox buttons!)
        if (st->status_notice[0]) {
            double tw = 380.0, th = 32.0;
            double tx = (1280.0 - tw) * 0.5, ty = L.legend_y - th - 10.0;
            rounded_rect(cr, tx, ty, tw, th, 16.0);
            cairo_set_source_rgba(cr, P.popup_bg.r, P.popup_bg.g, P.popup_bg.b, 0.96);
            cairo_fill_preserve(cr);
            cairo_set_source_rgba(cr, P.accent.r, P.accent.g, P.accent.b, 0.85);
            cairo_set_line_width(cr, 1.3);
            cairo_stroke(cr);
            draw_text_clipped(cr, st->status_notice, tx + 18.0, ty + 20.5, tw - 36.0, 12.5, P.accent.r, P.accent.g, P.accent.b, 0.98);
        }
    }

    // 5. Omnibox Autocomplete Dropdown (exact mockup match with site icons!)
    if (st->omnibox_open && st->suggestion_count > 0) {
        double ox, oy, ow, oh;
        omnibox_drop_rect(st, L, &ox, &oy, &ow, &oh);
        rounded_rect(cr, ox + 3.0, oy + 6.0, ow, oh, 14.0);
        cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.35);
        cairo_fill(cr);

        rounded_rect(cr, ox, oy, ow, oh, 14.0);
        cairo_set_source_rgba(cr, P.popup_bg.r, P.popup_bg.g, P.popup_bg.b, 0.97);
        cairo_fill_preserve(cr);
        cairo_set_source_rgba(cr, P.border.r, P.border.g, P.border.b, 0.90);
        cairo_set_line_width(cr, 1.2);
        cairo_stroke(cr);

        for (int i = 0; i < st->suggestion_count; ++i) {
            double ry = oy + 7.0 + i * 42.0;
            bool foc = (i == st->omnibox_focus);
            if (foc) {
                rounded_rect(cr, ox + 8.0, ry, ow - 16.0, 38.0, 9.0);
                cairo_set_source_rgba(cr, P.is_light ? 0.0 : 1.0, P.is_light ? 0.0 : 1.0, P.is_light ? 0.0 : 1.0, 0.09);
                cairo_fill(cr);
            }
            draw_site_badge(cr, ox + 28.0, ry + 19.0, st->suggestions[i].url, P);
            const char* show_s = (st->suggestions[i].is_search == 2) ? st->suggestions[i].title : st->suggestions[i].url;
            if (std::strncmp(show_s, "https://www.", 12) == 0) show_s += 12;
            else if (std::strncmp(show_s, "https://", 8) == 0) show_s += 8;
            draw_text_clipped(cr, show_s, ox + 48.0, ry + 24.0, ow - 64.0, 14.0,
                st->suggestions[i].is_search == 2 ? P.accent.r : P.text.r,
                st->suggestions[i].is_search == 2 ? P.accent.g : P.text.g,
                st->suggestions[i].is_search == 2 ? P.accent.b : P.text.b, 0.96);
        }
    }

    // 6. Clipboard History Tray
    if (st->clipboard_open) {
        double bx, by, bw, bh;
        clipboard_tray_rect(L, &bx, &by, &bw, &bh);
        rounded_rect(cr, bx + 3.0, by + 6.0, bw, bh, 16.0);
        cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.32);
        cairo_fill(cr);

        rounded_rect(cr, bx, by, bw, bh, 16.0);
        cairo_set_source_rgba(cr, P.popup_bg.r, P.popup_bg.g, P.popup_bg.b, 0.98);
        cairo_fill_preserve(cr);
        cairo_set_source_rgba(cr, P.border.r, P.border.g, P.border.b, 0.90);
        cairo_set_line_width(cr, 1.3);
        cairo_stroke(cr);

        draw_text_clipped(cr, xc_lang_get("btn_clipboard"), bx + 16.0, by + 27.0, 180.0, 15.0, P.text.r, P.text.g, P.text.b, 0.98);
        rounded_rect(cr, bx + bw - 92.0, by + 10.0, 80.0, 24.0, 8.0);
        cairo_set_source_rgba(cr, P.danger.r, P.danger.g, P.danger.b, 0.18);
        cairo_fill(cr);
        draw_text_clipped(cr, xc_lang_get("clip_clear"), bx + bw - 78.0, by + 26.0, 68.0, 11.5, P.danger.r, P.danger.g, P.danger.b, 0.95);

        if (st->clipboard_count == 0) {
            draw_text_clipped(cr, xc_lang_get("clip_empty"), bx + 16.0, by + 76.0, bw - 32.0, 12.0, P.text_muted.r, P.text_muted.g, P.text_muted.b, 0.85);
        } else {
            int max_show = st->clipboard_count < 8 ? st->clipboard_count : 8;
            for (int i = 0; i < max_show; ++i) {
                double ry = by + 44.0 + i * 32.0;
                rounded_rect(cr, bx + 12.0, ry, bw - 24.0, 28.0, 8.0);
                cairo_set_source_rgba(cr, P.btn_bg.r, P.btn_bg.g, P.btn_bg.b, 0.90);
                cairo_fill(cr);
                draw_text_clipped(cr, st->clipboard_items[i], bx + 20.0, ry + 18.5, bw - 40.0, 12.0, P.text.r, P.text.g, P.text.b, 0.95);
            }
        }
    }

    // 7. Floating Context Menu (exact mockup match: icons on left + divider after Select All!)
    if (st->context_open) {
        double cx, cy, cw, ch;
        context_menu_rect(st, &cx, &cy, &cw, &ch);
        rounded_rect(cr, cx + 4.0, cy + 7.0, cw, ch, 14.0);
        cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.42);
        cairo_fill(cr);

        rounded_rect(cr, cx, cy, cw, ch, 14.0);
        cairo_set_source_rgba(cr, P.popup_bg.r, P.popup_bg.g, P.popup_bg.b, 0.97);
        cairo_fill_preserve(cr);
        cairo_set_source_rgba(cr, P.border.r, P.border.g, P.border.b, 0.90);
        cairo_set_line_width(cr, 1.2);
        cairo_stroke(cr);

        static const char* kCtxKeys[XC_CTX_COUNT] = {
            "ctx_copy", "ctx_paste", "ctx_select_all", "ctx_open_new_tab", "ctx_copy_link", "ctx_reload"
        };
        double ry = cy + 10.0;
        for (int i = 0; i < XC_CTX_COUNT; ++i) {
            if (i == 3) {
                cairo_set_source_rgba(cr, P.border.r, P.border.g, P.border.b, 0.65);
                cairo_set_line_width(cr, 1.0);
                cairo_move_to(cr, cx + 14.0, ry + 5.0);
                cairo_line_to(cr, cx + cw - 14.0, ry + 5.0);
                cairo_stroke(cr);
                ry += 12.0;
            }
            bool hov = pt_in(st->cursor_x, st->cursor_y, cx + 8.0, ry, cw - 16.0, 30.0) || (i == st->context_focus);
            if (hov) {
                rounded_rect(cr, cx + 8.0, ry, cw - 16.0, 30.0, 8.0);
                cairo_set_source_rgba(cr, P.accent.r, P.accent.g, P.accent.b, 0.20);
                cairo_fill(cr);
            }
            draw_ctx_icon(cr, cx + 26.0, ry + 15.0, i, hov ? P.accent : P.text_muted);
            draw_text_clipped(cr, xc_lang_get(kCtxKeys[i]), cx + 44.0, ry + 19.5, cw - 54.0, 13.2,
                hov ? P.text.r : P.text.r, hov ? P.text.g : P.text.g, hov ? P.text.b : P.text.b, hov ? 1.0 : 0.92);
            ry += 34.0;
        }
    }

    // 8. Vela Shields Dropdown Panel (Brave-style per-site adblocker & privacy control)
    if (st->shields_open) {
        double sx, sy, sw, sh;
        shields_panel_rect(L, &sx, &sy, &sw, &sh);
        rounded_rect(cr, sx + 4.0, sy + 7.0, sw, sh, 16.0);
        cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.42);
        cairo_fill(cr);
        rounded_rect(cr, sx, sy, sw, sh, 16.0);
        cairo_set_source_rgba(cr, P.popup_bg.r, P.popup_bg.g, P.popup_bg.b, 0.98);
        cairo_fill_preserve(cr);
        cairo_set_source_rgba(cr, P.accent.r, P.accent.g, P.accent.b, 0.72);
        cairo_set_line_width(cr, 1.3);
        cairo_stroke(cr);

        draw_icon_shield(cr, sx + 26.0, sy + 26.0, 1, P);
        draw_text_clipped(cr, xc_lang_get("shields_title"), sx + 44.0, sy + 31.0, 240.0, 15.0, P.text.r, P.text.g, P.text.b, 0.98);

        char blk[128];
        snprintf(blk, sizeof(blk), xc_lang_get("shields_blocked_fmt"), st->shields_blocked_count);
        draw_text_clipped(cr, blk, sx + 16.0, sy + 64.0, sw - 32.0, 12.2, P.accent.r, P.accent.g, P.accent.b, 0.96);

        char host[128] = {0};
        if (st->tab_count > 0) xc_extract_host(st->tabs[st->active_tab].url, host, sizeof(host));
        const XcSitePerm* sp = xc_perm_find(st, host);
        int cur_lvl = (sp && sp->shields_override >= 0) ? sp->shields_override : st->settings.shields_level;
        draw_text_clipped(cr, xc_lang_get("shields_site_level"), sx + 16.0, sy + 98.0, sw - 32.0, 11.8, P.text_muted.r, P.text_muted.g, P.text_muted.b, 0.92);

        const char* kLvls[3] = {
            xc_lang_get("val_shields_off"),
            xc_lang_get("val_shields_std"),
            xc_lang_get("val_shields_agg")
        };
        for (int i = 0; i < 3; ++i) {
            double bx = sx + 14.0 + i * 95.0, by = sy + 114.0;
            bool on = (cur_lvl == i);
            rounded_rect(cr, bx, by, 88.0, 32.0, 9.0);
            if (on) cairo_set_source_rgb(cr, P.accent.r, P.accent.g, P.accent.b);
            else cairo_set_source_rgb(cr, P.btn_bg.r, P.btn_bg.g, P.btn_bg.b);
            cairo_fill(cr);
            draw_text_clipped(cr, kLvls[i], bx + 14.0, by + 20.5, 70.0, 12.2,
                on ? 1.0 : P.text.r, on ? 1.0 : P.text.g, on ? 1.0 : P.text.b, 0.98);
        }

        rounded_rect(cr, sx + 14.0, sy + sh - 44.0, sw - 28.0, 30.0, 9.0);
        cairo_set_source_rgb(cr, P.btn_bg.r, P.btn_bg.g, P.btn_bg.b);
        cairo_fill_preserve(cr);
        cairo_set_source_rgba(cr, P.border.r, P.border.g, P.border.b, 0.85);
        cairo_set_line_width(cr, 1.0);
        cairo_stroke(cr);
        draw_text_clipped(cr, xc_lang_get("shields_all_settings"), sx + 32.0, sy + sh - 24.5, sw - 48.0, 12.0, P.text.r, P.text.g, P.text.b, 0.94);
    }

    // 9. Interactive Permission Prompt (Camera / Microphone / Location)
    if (st->perm_prompt_open) {
        double px, py, pw, ph;
        perm_prompt_rect(L, &px, &py, &pw, &ph);
        rounded_rect(cr, px + 4.0, py + 7.0, pw, ph, 16.0);
        cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.45);
        cairo_fill(cr);
        rounded_rect(cr, px, py, pw, ph, 16.0);
        cairo_set_source_rgba(cr, P.popup_bg.r, P.popup_bg.g, P.popup_bg.b, 0.99);
        cairo_fill_preserve(cr);
        cairo_set_source_rgba(cr, P.accent.r, P.accent.g, P.accent.b, 0.85);
        cairo_set_line_width(cr, 1.5);
        cairo_stroke(cr);

        const char* kKinds[4] = {
            xc_lang_get("perm_cam"), xc_lang_get("perm_mic"),
            xc_lang_get("perm_cammic"), xc_lang_get("perm_geo")
        };
        const char* kstr = (st->perm_prompt_kind >= 0 && st->perm_prompt_kind <= 3) ? kKinds[st->perm_prompt_kind] : "Permission";
        draw_text_clipped(cr, st->perm_prompt_host[0] ? st->perm_prompt_host : xc_lang_get("perm_this_site"), px + 18.0, py + 32.0, pw - 36.0, 15.0, P.text.r, P.text.g, P.text.b, 0.98);
        char msg[192];
        snprintf(msg, sizeof(msg), xc_lang_get("perm_wants_fmt"), kstr);
        draw_text_clipped(cr, msg, px + 18.0, py + 58.0, pw - 36.0, 13.0, P.text_muted.r, P.text_muted.g, P.text_muted.b, 0.95);
        draw_text_clipped(cr, xc_lang_get("perm_saved_hint"), px + 18.0, py + 80.0, pw - 36.0, 11.5, P.text_muted.r, P.text_muted.g, P.text_muted.b, 0.78);

        rounded_rect(cr, px + 18.0, py + ph - 46.0, 160.0, 32.0, 9.0);
        cairo_set_source_rgb(cr, P.accent.r, P.accent.g, P.accent.b);
        cairo_fill(cr);
        draw_text_clipped(cr, xc_lang_get("perm_allow"), px + 56.0, py + ph - 25.0, 100.0, 13.0, 1.0, 1.0, 1.0, 1.0);

        rounded_rect(cr, px + pw - 178.0, py + ph - 46.0, 160.0, 32.0, 9.0);
        cairo_set_source_rgba(cr, P.danger.r, P.danger.g, P.danger.b, 0.18);
        cairo_fill_preserve(cr);
        cairo_set_source_rgba(cr, P.danger.r, P.danger.g, P.danger.b, 0.85);
        cairo_set_line_width(cr, 1.1);
        cairo_stroke(cr);
        draw_text_clipped(cr, xc_lang_get("perm_deny"), px + pw - 134.0, py + ph - 25.0, 100.0, 13.0, P.danger.r, P.danger.g, P.danger.b, 0.98);
    }

    if (!g_hw_cursor)
        draw_cursor_vector(cr, st, (double)st->cursor_x, (double)st->cursor_y);

    cairo_destroy(cr);
    cairo_surface_destroy(surf);
}
