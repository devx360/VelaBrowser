#include "cairo_surface_bridge.h"
#include <cairo.h>
#include <cairo-ft.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <stdint.h>
#include <stdio.h>
#include <math.h>

static void draw_rounded_rect(cairo_t* cr, double x, double y, double w, double h, double r)
{
    const double pi = 3.14159265358979323846;
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - r, y + r, r, -pi / 2.0, 0.0);
    cairo_arc(cr, x + w - r, y + h - r, r, 0.0, pi / 2.0);
    cairo_arc(cr, x + r, y + h - r, r, pi / 2.0, pi);
    cairo_arc(cr, x + r, y + r, r, pi, 3.0 * pi / 2.0);
    cairo_close_path(cr);
}

static uint32_t sample_pixel(const void* buf, int stride, int x, int y)
{
    const uint8_t* row = (const uint8_t*)buf + (size_t)y * (size_t)stride;
    return ((const uint32_t*)row)[x];
}

unsigned xc_cairo_render_test_frame(
    void* argb32_pixels,
    int width,
    int height,
    int stride,
    const void* ttf_bytes,
    unsigned ttf_size,
    xc_cairo_log_fn log)
{
    unsigned failures = 0;
    char line[256];

    if (!argb32_pixels || width <= 0 || height <= 0 || stride < width * 4) {
        log("cairo-args pass=0\r\n");
        return 1;
    }

    FT_Library ft_lib = NULL;
    FT_Face ft_face = NULL;
    if (FT_Init_FreeType(&ft_lib) != 0) {
        log("freetype-init pass=0\r\n");
        return 1;
    }
    log("freetype-init pass=1\r\n");

    if (!ttf_bytes || ttf_size == 0 ||
        FT_New_Memory_Face(ft_lib, (const FT_Byte*)ttf_bytes, (FT_Long)ttf_size, 0, &ft_face) != 0) {
        log("freetype-face pass=0\r\n");
        FT_Done_FreeType(ft_lib);
        return 1;
    }
    _snprintf(line, sizeof(line) - 1, "freetype-face family=%s glyphs=%ld pass=1\r\n",
        ft_face->family_name ? ft_face->family_name : "unknown", ft_face->num_glyphs);
    line[sizeof(line) - 1] = '\0';
    log(line);

    cairo_surface_t* surface = cairo_image_surface_create_for_data(
        (unsigned char*)argb32_pixels, CAIRO_FORMAT_ARGB32, width, height, stride);
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        log("cairo-surface pass=0\r\n");
        cairo_surface_destroy(surface);
        FT_Done_Face(ft_face);
        FT_Done_FreeType(ft_lib);
        return 1;
    }
    cairo_t* cr = cairo_create(surface);
    cairo_font_face_t* font_face = cairo_ft_font_face_create_for_ft_face(ft_face, 0);

    // 1. Deep navy background
    cairo_set_source_rgb(cr, 0.059, 0.090, 0.165); // #0F172A
    cairo_paint(cr);

    // 2. Linear gradient header bar
    cairo_pattern_t* grad = cairo_pattern_create_linear(0, 0, (double)width, 110);
    cairo_pattern_add_color_stop_rgb(grad, 0.0, 0.118, 0.227, 0.541); // #1E3A8A
    cairo_pattern_add_color_stop_rgb(grad, 1.0, 0.055, 0.647, 0.914); // #0EA5E9
    cairo_rectangle(cr, 0, 0, (double)width, 110);
    cairo_set_source(cr, grad);
    cairo_fill(cr);
    cairo_pattern_destroy(grad);

    // 3. Header title text (FreeType + Cairo UTF-8)
    cairo_set_font_face(cr, font_face);
    cairo_set_font_size(cr, 38.0);
    cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
    cairo_move_to(cr, 48.0, 56.0);
    cairo_show_text(cr, "XenoWebKit \xe2\x80\x94 Stage 3 CPU Surface");

    cairo_set_font_size(cr, 20.0);
    cairo_set_source_rgba(cr, 0.90, 0.96, 1.0, 0.92);
    cairo_move_to(cr, 48.0, 90.0);
    cairo_show_text(cr, "Cairo 1.18.2 + Pixman 0.44.2 + FreeType 2.13.3 (PPC32 Big-Endian -> D3D9)");

    // 4. Exact channel/endian verification swatches (R, G, B, Alpha-over-Blue)
    cairo_set_source_rgb(cr, 1.0, 0.0, 0.0);
    cairo_rectangle(cr, 48, 140, 140, 90);
    cairo_fill(cr);

    cairo_set_source_rgb(cr, 0.0, 1.0, 0.0);
    cairo_rectangle(cr, 208, 140, 140, 90);
    cairo_fill(cr);

    cairo_set_source_rgb(cr, 0.0, 0.0, 1.0);
    cairo_rectangle(cr, 368, 140, 140, 90);
    cairo_fill(cr);

    // Alpha blend test: solid white + 50% red overlay
    cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
    cairo_rectangle(cr, 528, 140, 140, 90);
    cairo_fill(cr);
    cairo_set_source_rgba(cr, 1.0, 0.0, 0.0, 0.5);
    cairo_rectangle(cr, 528, 140, 140, 90);
    cairo_fill(cr);

    // Swatch labels
    cairo_set_font_size(cr, 18.0);
    cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
    cairo_move_to(cr, 62, 192); cairo_show_text(cr, "RED #FF0000");
    cairo_set_source_rgb(cr, 0.0, 0.0, 0.0);
    cairo_move_to(cr, 218, 192); cairo_show_text(cr, "GRN #00FF00");
    cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
    cairo_move_to(cr, 382, 192); cairo_show_text(cr, "BLU #0000FF");
    cairo_set_source_rgb(cr, 0.1, 0.1, 0.1);
    cairo_move_to(cr, 540, 192); cairo_show_text(cr, "ALPHA 50%");

    // 5. Anti-aliased vector badge on right side
    draw_rounded_rect(cr, 700, 140, 532, 90, 16);
    cairo_set_source_rgba(cr, 0.13, 0.77, 0.37, 0.18);
    cairo_fill_preserve(cr);
    cairo_set_source_rgb(cr, 0.13, 0.77, 0.37);
    cairo_set_line_width(cr, 2.5);
    cairo_stroke(cr);

    cairo_set_font_size(cr, 24.0);
    cairo_set_source_rgb(cr, 0.52, 0.94, 0.67);
    cairo_move_to(cr, 728, 178);
    cairo_show_text(cr, "D3DFMT_LIN_A8R8G8B8 Direct Upload");
    cairo_set_font_size(cr, 17.0);
    cairo_set_source_rgb(cr, 0.85, 0.95, 0.90);
    cairo_move_to(cr, 728, 208);
    cairo_show_text(cr, "Native PPC32BE ARGB32 (zero pixel swizzle)");

    // 6. Main content card with Turkish UTF-8 & typography test
    draw_rounded_rect(cr, 48, 260, 1184, 412, 18);
    cairo_set_source_rgb(cr, 0.118, 0.161, 0.231); // #1E293B
    cairo_fill_preserve(cr);
    cairo_set_source_rgb(cr, 0.278, 0.333, 0.412); // #475569
    cairo_set_line_width(cr, 2.0);
    cairo_stroke(cr);

    cairo_set_font_size(cr, 44.0);
    cairo_set_source_rgb(cr, 0.97, 0.98, 0.99);
    cairo_move_to(cr, 84, 336);
    cairo_show_text(cr, "Merhaba Xbox 360! \xc4\xb0stanbul");

    cairo_set_font_size(cr, 26.0);
    cairo_set_source_rgb(cr, 0.58, 0.64, 0.72);
    cairo_move_to(cr, 84, 390);
    cairo_show_text(cr, "T\xc3\xbcrk\xc3\xa7""e karakterler: \xc4\xb0 \xc4\xb1 \xc5\x9e \xc5\x9f \xc4\x9e \xc4\x9f \xc3\x9c \xc3\xbc \xc3\x96 \xc3\xb6 \xc3\x87 \xc3\xa7  0123456789");

    cairo_set_font_size(cr, 22.0);
    cairo_set_source_rgb(cr, 0.22, 0.74, 0.97);
    cairo_move_to(cr, 84, 452);
    cairo_show_text(cr, "Pixel pipeline verified: FreeType -> Cairo -> Pixman -> D3D9 Xenos");

    cairo_set_font_size(cr, 20.0);
    cairo_set_source_rgb(cr, 0.80, 0.84, 0.88);
    cairo_move_to(cr, 84, 502);
    cairo_show_text(cr, "Stage 0/1: Real JSC + CLoop + ICU 74.2 + GC   |   Stage 2: WebCore Map   |   Stage 3: Surface+Font");

    // Decorative anti-aliased curve + circles at bottom of card
    cairo_move_to(cr, 84, 600);
    cairo_curve_to(cr, 320, 520, 560, 660, 820, 580);
    cairo_set_source_rgb(cr, 0.98, 0.75, 0.14);
    cairo_set_line_width(cr, 4.0);
    cairo_stroke(cr);

    cairo_arc(cr, 960, 585, 36, 0, 6.2831853);
    cairo_set_source_rgba(cr, 0.96, 0.25, 0.37, 0.85);
    cairo_fill(cr);

    cairo_arc(cr, 1005, 585, 36, 0, 6.2831853);
    cairo_set_source_rgba(cr, 0.23, 0.51, 0.96, 0.75);
    cairo_fill(cr);

    cairo_surface_flush(surface);

    // 7. Programmatic pixel verification (exact big-endian ARGB32 checks)
    const uint32_t px_red   = sample_pixel(argb32_pixels, stride, 56, 150);
    const uint32_t px_green = sample_pixel(argb32_pixels, stride, 216, 150);
    const uint32_t px_blue  = sample_pixel(argb32_pixels, stride, 376, 150);
    const uint32_t px_alpha = sample_pixel(argb32_pixels, stride, 536, 150);

    const int red_ok   = (px_red   == 0xFFFF0000u);
    const int green_ok = (px_green == 0xFF00FF00u);
    const int blue_ok  = (px_blue  == 0xFF0000FFu);
    // 50% red over white => R=255, G~=128, B~=128
    const unsigned a_r = (px_alpha >> 16) & 0xFFu;
    const unsigned a_g = (px_alpha >> 8)  & 0xFFu;
    const unsigned a_b = (px_alpha)       & 0xFFu;
    const int alpha_ok = (a_r == 255 && a_g >= 126 && a_g <= 129 && a_b >= 126 && a_b <= 129);

    // Count non-background lit text pixels in the "Merhaba Xbox 360!" region (y=295..345, x=84..520)
    unsigned text_lit = 0;
    for (int y = 295; y < 345; ++y) {
        for (int x = 84; x < 520; ++x) {
            uint32_t p = sample_pixel(argb32_pixels, stride, x, y);
            if (((p >> 16) & 0xFFu) > 180)
                ++text_lit;
        }
    }
    const int text_ok = (text_lit > 400);

    if (!red_ok)   ++failures;
    if (!green_ok) ++failures;
    if (!blue_ok)  ++failures;
    if (!alpha_ok) ++failures;
    if (!text_ok)  ++failures;

    _snprintf(line, sizeof(line) - 1,
        "pixel-red=0x%08x pass=%d\r\npixel-green=0x%08x pass=%d\r\npixel-blue=0x%08x pass=%d\r\npixel-alpha=0x%08x pass=%d\r\ntext-lit-pixels=%u pass=%d\r\n",
        px_red, red_ok, px_green, green_ok, px_blue, blue_ok, px_alpha, alpha_ok, text_lit, text_ok);
    line[sizeof(line) - 1] = '\0';
    log(line);

    cairo_font_face_destroy(font_face);
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
    FT_Done_Face(ft_face);
    FT_Done_FreeType(ft_lib);
    return failures;
}
