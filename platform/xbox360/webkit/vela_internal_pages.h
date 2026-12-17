#pragma once

#include "browser_shell_state.h"
#include <cstdio>
#include <cstring>
#include <string>

static std::string vela_html_escape(const char* s)
{
    std::string out;
    if (!s) return out;
    for (; *s; ++s) {
        switch (*s) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        default: out.push_back(*s); break;
        }
    }
    return out;
}

static const char* vela_loc(const XcBrowserState* st, const char* tr, const char* en, const char* es, const char* ar)
{
    if (!st) return tr;
    if (std::strcmp(st->settings.lang_code, "en") == 0) return en;
    if (std::strcmp(st->settings.lang_code, "es") == 0) return es;
    if (std::strcmp(st->settings.lang_code, "ar") == 0) return ar;
    return tr;
}

static const char* vela_accent_hex(int idx, bool light)
{
    static const char* kDark[6]  = { "#38bdf8", "#6366f1", "#10b981", "#f43f5e", "#f59e0b", "#a855f7" };
    static const char* kLight[6] = { "#2563eb", "#4f46e5", "#059669", "#e11d48", "#d97706", "#9333ea" };
    int i = (idx >= 0 && idx < 6) ? idx : 0;
    return light ? kLight[i] : kDark[i];
}

static std::string vela_base_css(const XcBrowserState* st)
{
    bool light = (st && st->settings.theme_light != 0);
    const char* acc = vela_accent_hex(st ? st->settings.accent_index : 0, light);
    const char* bg = light ? "#f3f6fb" : "#0b1020";
    const char* surf = light ? "#ffffff" : "#141c2f";
    const char* surf2 = light ? "#eef2f8" : "#1c2640";
    const char* border = light ? "#e2e8f0" : "#263352";
    const char* txt = light ? "#0f172a" : "#f1f5f9";
    const char* muted = light ? "#64748b" : "#94a3b8";

    char buf[2048];
    ::_snprintf(buf, sizeof(buf) - 1,
        "<style>"
        "*{box-sizing:border-box;margin:0;padding:0;}"
        "body{min-height:100vh;background:%s;color:%s;font-family:sans-serif;font-size:14px;}"
        "a{color:inherit;text-decoration:none;}"
        ".acc{color:%s;}"
        ".card{background:%s;border:1px solid %s;border-radius:16px;padding:20px 24px;margin-bottom:16px;box-shadow:0 2px 10px rgba(15,23,42,0.05);}"
        ".btn{display:inline-block;padding:8px 14px;border-radius:10px;background:%s;border:1px solid %s;color:%s;font-size:13px;font-weight:bold;margin:2px 4px 2px 0;}"
        ".btn-acc{background:%s;border-color:%s;color:#ffffff;}"
        ".btn-red{background:rgba(244,63,94,0.14);border-color:#f43f5e;color:#f43f5e;}"
        ".muted{color:%s;font-size:12px;}"
        ".row{display:flex;align-items:center;justify-content:space-between;padding:13px 0;border-bottom:1px solid %s;}"
        ".row:last-child{border-bottom:none;padding-bottom:2px;}"
        ".swatch{display:inline-block;width:28px;height:28px;border-radius:999px;margin-left:8px;vertical-align:middle;border:3px solid transparent;}"
        ".swatch.sel{box-shadow:0 0 0 2px %s, inset 0 0 0 2px #ffffff;}"
        ".seg{display:inline-flex;background:%s;border:1px solid %s;border-radius:10px;padding:3px;}"
        ".seg a{padding:6px 18px;border-radius:7px;font-size:13px;font-weight:bold;color:%s;}"
        ".seg a.on{background:%s;color:#ffffff;}"
        ".step{display:inline-flex;align-items:center;gap:10px;}"
        ".step a{width:30px;height:30px;border-radius:8px;background:%s;border:1px solid %s;display:inline-flex;align-items:center;justify-content:center;font-size:17px;font-weight:bold;color:%s;}"
        ".step span{font-size:15px;font-weight:bold;min-width:46px;text-align:center;}"
        ".toggle{display:inline-block;width:44px;height:24px;border-radius:999px;background:#cbd5e1;position:relative;vertical-align:middle;}"
        ".toggle.on{background:%s;}"
        ".toggle i{position:absolute;top:3px;left:3px;width:18px;height:18px;border-radius:999px;background:#ffffff;display:block;}"
        ".toggle.on i{left:23px;}"
        "</style>",
        bg, txt, acc, surf, border, surf2, border, txt, acc, acc, muted, border, acc,
        surf2, border, muted, acc, surf2, border, txt, acc);
    buf[sizeof(buf) - 1] = 0;
    return std::string(buf);
}

static std::string vela_load_png_data_uri(const char* preferred_path)
{
    const char* candidates[4] = {
        (preferred_path && preferred_path[0]) ? preferred_path : nullptr,
        "game:\\wallpaper.png",
        "Hdd1:\\wallpaper.png",
        "Usb0:\\wallpaper.png"
    };
    std::FILE* f = nullptr;
    for (int i = 0; i < 4 && !f; ++i) {
        if (candidates[i] && candidates[i][0])
            f = std::fopen(candidates[i], "rb");
    }
    if (!f) return {};
    std::fseek(f, 0, SEEK_END);
    long sz = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (sz < 24 || sz > 4L * 1024L * 1024L) {
        std::fclose(f);
        return {};
    }
    std::string raw(static_cast<size_t>(sz), '\0');
    size_t got = std::fread(&raw[0], 1, static_cast<size_t>(sz), f);
    std::fclose(f);
    if (got != static_cast<size_t>(sz)) return {};
    if ((unsigned char)raw[0] != 0x89 || raw[1] != 'P' || raw[2] != 'N' || raw[3] != 'G')
        return {};
    static const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(24 + ((got + 2) / 3) * 4);
    out += "data:image/png;base64,";
    const unsigned char* p = reinterpret_cast<const unsigned char*>(raw.data());
    for (size_t i = 0; i < got; i += 3) {
        unsigned v = ((unsigned)p[i] << 16);
        if (i + 1 < got) v |= ((unsigned)p[i + 1] << 8);
        if (i + 2 < got) v |= (unsigned)p[i + 2];
        out.push_back(kB64[(v >> 18) & 63]);
        out.push_back(kB64[(v >> 12) & 63]);
        out.push_back((i + 1 < got) ? kB64[(v >> 6) & 63] : '=');
        out.push_back((i + 2 < got) ? kB64[v & 63] : '=');
    }
    return out;
}

static std::string vela_build_home_html(const XcBrowserState* st)
{
    auto L = [&](const char* tr, const char* en, const char* es, const char* ar) { return vela_loc(st, tr, en, es, ar); };
    bool light = (st && st->settings.theme_light != 0);
    bool incog = (st && xc_tab_is_incognito(st) != 0);
    int wp = st ? st->settings.wallpaper_index : 0;
    const char* acc = incog ? "#c084fc" : vela_accent_hex(st ? st->settings.accent_index : 0, light);

    std::string wp_bg = "linear-gradient(180deg, #060916 0%, #0e1630 55%, #181742 100%)";
    std::string custom_png_uri;
    if (incog) {
        wp_bg = "linear-gradient(180deg, #0f0720 0%, #1c1036 55%, #110c24 100%)";
    } else if (wp == XC_WALLPAPER_CUSTOM) {
        custom_png_uri = vela_load_png_data_uri(st ? st->settings.custom_wallpaper_path : nullptr);
        if (!custom_png_uri.empty())
            wp_bg = "#060916 url(" + custom_png_uri + ") center/cover no-repeat";
        else
            wp_bg = "linear-gradient(180deg, #0c1222 0%, #1e1b4b 55%, #0f172a 100%)";
    } else if (wp == XC_WALLPAPER_MINIMAL) {
        wp_bg = light ? "#f1f5f9" : "#0b1020";
    } else if (wp == XC_WALLPAPER_DAYLIGHT) {
        wp_bg = "linear-gradient(180deg, #e0f2fe 0%, #eef2ff 55%, #f8fafc 100%)";
    } else if (wp == XC_WALLPAPER_MIDNIGHT) {
        wp_bg = "linear-gradient(180deg, #030712 0%, #091820 60%, #0f172a 100%)";
    }

    bool light_text = incog || (wp == XC_WALLPAPER_CUSTOM) || ((wp != XC_WALLPAPER_DAYLIGHT) && !(wp == XC_WALLPAPER_MINIMAL && light));
    const char* txt = light_text ? "#f8fafc" : "#0f172a";
    const char* muted = light_text ? "#cbd5e1" : "#475569";
    const char* card_bg = light_text ? "rgba(24,33,54,0.84)" : "rgba(255,255,255,0.88)";
    const char* card_bd = light_text ? "rgba(148,163,184,0.34)" : "rgba(148,163,184,0.44)";
    const char* search_bg = light_text ? "rgba(26,35,56,0.88)" : "rgba(255,255,255,0.92)";

    std::string html;
    html.reserve(10240 + custom_png_uri.size());
    html += "<!doctype html><html><head><meta charset=\"utf-8\"><style>";
    html += "*{box-sizing:border-box;margin:0;padding:0;}";
    html += "body{min-height:100vh;background:"; html += wp_bg;
    html += ";color:"; html += txt;
    html += ";font-family:sans-serif;display:flex;flex-direction:column;align-items:center;justify-content:center;padding:24px;overflow:hidden;position:relative;}";
    if (!custom_png_uri.empty())
        html += "body::before{content:'';position:fixed;inset:0;background:rgba(6,9,22,0.42);pointer-events:none;z-index:0;}";
    html += "a{color:inherit;text-decoration:none;}";
    html += ".stars{position:fixed;inset:0;width:100%;height:100%;pointer-events:none;z-index:0;}";
    html += ".brand,.search,.tiles,.incog-pill,.sc-foot{position:relative;z-index:1;}";
    html += ".brand{display:flex;align-items:center;gap:14px;margin-bottom:22px;}";
    html += ".btxt{font-size:44px;font-weight:bold;letter-spacing:-0.6px;color:"; html += light_text ? "#e0f2fe" : "#1e293b"; html += ";}";
    html += ".btxt span{color:"; html += acc; html += ";}";
    html += ".incog-pill{padding:6px 14px;border-radius:999px;background:rgba(168,85,247,0.22);border:1px solid rgba(192,132,252,0.65);color:#e9d5ff;font-size:12.5px;margin-bottom:18px;}";
    html += ".search{width:620px;height:50px;padding:0 22px;border-radius:25px;background:"; html += search_bg;
    html += ";border:1.5px solid "; html += incog ? "rgba(192,132,252,0.68)" : (light_text ? "rgba(125,211,252,0.58)" : "rgba(37,99,235,0.45)");
    html += ";color:"; html += muted;
    html += ";font-size:15px;display:flex;align-items:center;gap:12px;margin-bottom:28px;}";
    html += ".search:hover{border-color:"; html += acc; html += ";}";
    html += ".tiles{display:flex;gap:16px;justify-content:center;flex-wrap:wrap;max-width:780px;}";
    html += ".tile-wrap{position:relative;width:112px;height:112px;}";
    html += ".tile{width:112px;height:112px;background:"; html += card_bg; html += ";border:1px solid "; html += card_bd;
    html += ";border-radius:18px;display:flex;flex-direction:column;align-items:center;justify-content:center;gap:9px;padding:8px;}";
    html += ".tile:hover{border-color:"; html += acc; html += ";background:"; html += light_text ? "rgba(34,48,78,0.92)" : "rgba(255,255,255,0.98)"; html += ";}";
    html += ".tile-x{position:absolute;top:5px;right:6px;width:20px;height:20px;border-radius:10px;background:rgba(15,23,42,0.72);color:#cbd5e1;font-size:12px;line-height:20px;text-align:center;z-index:2;}";
    html += ".tile-x:hover{background:#f43f5e;color:#ffffff;}";
    html += ".tbadge{width:40px;height:40px;border-radius:12px;display:flex;align-items:center;justify-content:center;font-size:20px;font-weight:bold;color:#ffffff;}";
    html += ".tname{font-size:13px;font-weight:bold;color:"; html += txt; html += ";max-width:96px;overflow:hidden;text-overflow:ellipsis;white-space:nowrap;text-align:center;}";
    html += ".sc-foot{margin-top:18px;font-size:12px;color:"; html += muted; html += ";opacity:0.85;}";
    html += ".sc-foot a{padding:4px 10px;border-radius:10px;border:1px solid "; html += card_bd; html += ";background:"; html += card_bg; html += ";}";
    html += ".sc-foot a:hover{border-color:"; html += acc; html += ";color:"; html += acc; html += ";}";
    html += "</style></head><body>";

    if (!incog && wp == XC_WALLPAPER_NEBULA) {
        html += "<svg class=\"stars\" viewBox=\"0 0 1280 586\" preserveAspectRatio=\"none\">"
                "<circle cx=\"150\" cy=\"110\" r=\"1.5\" fill=\"#fff\" opacity=\"0.55\"/>"
                "<circle cx=\"420\" cy=\"88\" r=\"1.4\" fill=\"#bae6fd\" opacity=\"0.55\"/>"
                "<circle cx=\"890\" cy=\"96\" r=\"1.6\" fill=\"#fff\" opacity=\"0.60\"/>"
                "<circle cx=\"1110\" cy=\"145\" r=\"1.3\" fill=\"#c4b5fd\" opacity=\"0.50\"/>"
                "<circle cx=\"230\" cy=\"460\" r=\"1.5\" fill=\"#fff\" opacity=\"0.45\"/>"
                "<circle cx=\"1010\" cy=\"440\" r=\"1.7\" fill=\"#bae6fd\" opacity=\"0.50\"/>"
                "<circle cx=\"1180\" cy=\"320\" r=\"1.3\" fill=\"#fff\" opacity=\"0.45\"/>"
                "<circle cx=\"86\" cy=\"290\" r=\"1.3\" fill=\"#7dd3fc\" opacity=\"0.45\"/>"
                "</svg>";
    }

    html += "<div class=\"brand\">"
            "<svg width=\"48\" height=\"48\" viewBox=\"0 0 48 48\">"
            "<path d=\"M22 4 L40 34 L22 29 Z\" fill=\"" + std::string(incog ? "#c084fc" : "#7dd3fc") + "\"/>"
            "<path d=\"M19 10 L19 30 L7 34 Z\" fill=\"" + std::string(incog ? "#a855f7" : "#38bdf8") + "\" opacity=\"0.85\"/>"
            "<path d=\"M6 37 Q24 31 43 37 Q25 43 6 37 Z\" fill=\"" + std::string(incog ? "#9333ea" : "#60a5fa") + "\"/>"
            "</svg>"
            "<div class=\"btxt\">Vela<span>Browser</span></div></div>";

    if (incog) {
        html += std::string("<div class=\"incog-pill\">")
              + L("Gizli Sekme — Tarama geçmişiniz bu sekmede kaydedilmez",
                  "Incognito Tab — Browsing history is not saved in this tab",
                  "Pestaña de Incógnito — El historial no se guarda en esta pestaña",
                  "تبويب التصفح المتخفي — لا يتم حفظ سجل التصفح هنا")
              + "</div>";
    }

    html += "<a class=\"search\" href=\"vela-action://open-omnibox\">"
            "<svg width=\"18\" height=\"18\" viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"currentColor\" stroke-width=\"2.2\">"
            "<circle cx=\"11\" cy=\"11\" r=\"7\"/><line x1=\"16.5\" y1=\"16.5\" x2=\"21\" y2=\"21\"/></svg>"
            "<span>" + vela_html_escape(xc_lang_get("url_placeholder")) + "</span></a>";

    auto render_brand_svg = [](const char* host) -> std::string {
        if (std::strstr(host, "youtube.com"))
            return "<svg width=\"44\" height=\"32\" viewBox=\"0 0 44 32\"><rect rx=\"8\" width=\"44\" height=\"32\" fill=\"#ef4444\"/><polygon points=\"18,10 30,16 18,22\" fill=\"#ffffff\"/></svg>";
        if (std::strstr(host, "github.com"))
            return "<svg width=\"40\" height=\"40\" viewBox=\"0 0 24 24\"><circle cx=\"12\" cy=\"12\" r=\"11\" fill=\"#f8fafc\"/><path d=\"M12 5.5c-3.6 0-6.5 2.9-6.5 6.5 0 2.9 1.9 5.3 4.5 6.2.3.1.4-.1.4-.3v-1.2c-1.8.4-2.2-.9-2.2-.9-.3-.8-.7-1-.7-1-.6-.4 0-.4 0-.4.7 0 1 .7 1 .7.6 1 1.6.7 2 .5.1-.4.2-.7.4-.9-1.5-.2-3-.7-3-3.3 0-.7.3-1.3.7-1.8-.1-.2-.3-.9.1-1.8 0 0 .6-.2 1.8.7.5-.1 1.1-.2 1.7-.2s1.2.1 1.7.2c1.2-.9 1.8-.7 1.8-.7.4.9.1 1.6.1 1.8.4.5.7 1.1.7 1.8 0 2.6-1.5 3.1-3 3.3.2.2.5.6.5 1.2v1.8c0 .2.1.4.5.3 2.6-.9 4.5-3.3 4.5-6.2 0-3.6-2.9-6.5-6.5-6.5z\" fill=\"#0f172a\"/></svg>";
        if (std::strstr(host, "wikipedia.org"))
            return "<svg width=\"40\" height=\"40\" viewBox=\"0 0 40 40\"><rect rx=\"8\" width=\"40\" height=\"40\" fill=\"#f8fafc\"/><text x=\"20\" y=\"28\" text-anchor=\"middle\" font-family=\"serif\" font-size=\"24\" font-weight=\"bold\" fill=\"#0f172a\">W</text></svg>";
        if (std::strstr(host, "reddit.com"))
            return "<svg width=\"42\" height=\"42\" viewBox=\"0 0 20 20\"><circle cx=\"10\" cy=\"10\" r=\"10\" fill=\"#FF4500\"/><path fill=\"#FFFFFF\" d=\"M16.67 10a1.46 1.46 0 00-2.47-1 7.12 7.12 0 00-3.85-1.23L11 4.65l2.14.45a1 1 0 101-1 1 1 0 00-.96.68l-2.38-.5a.27.27 0 00-.32.2l-.73 3.44a7.14 7.14 0 00-3.89 1.23 1.46 1.46 0 10-1.61 2.39 2.87 2.87 0 000 .44c0 2.24 2.61 4.06 5.83 4.06s5.83-1.82 5.83-4.06a2.87 2.87 0 000-.44 1.46 1.46 0 00.86-1.56zm-9.42 1a1 1 0 111 1 1 1 0 01-1-1zm5.58 2.75a3.84 3.84 0 01-2.83.88 3.84 3.84 0 01-2.83-.88.27.27 0 01.38-.38 3.27 3.27 0 002.45.73 3.27 3.27 0 002.45-.73.27.27 0 01.38.38zm-.18-1.75a1 1 0 111-1 1 1 0 01-1 1z\"/></svg>";
        if (std::strstr(host, "google.com"))
            return "<svg width=\"40\" height=\"40\" viewBox=\"0 0 40 40\"><path d=\"M37 20.5c0-1.2-.1-2.3-.3-3.4H20v6.6h9.6c-.4 2.2-1.7 4.1-3.6 5.3v4.4h5.8c3.4-3.1 5.2-7.7 5.2-12.9z\" fill=\"#4285f4\"/><path d=\"M20 38c4.8 0 8.8-1.6 11.8-4.3l-5.8-4.4c-1.6 1.1-3.6 1.7-6 1.7-4.6 0-8.5-3.1-9.9-7.3H4.1v4.6C7 34.1 13 38 20 38z\" fill=\"#34a853\"/><path d=\"M10.1 23.7c-.4-1.1-.6-2.4-.6-3.7s.2-2.6.6-3.7v-4.6H4.1C2.8 14.2 2 17 2 20s.8 5.8 2.1 8.3l6-4.6z\" fill=\"#fbbc05\"/><path d=\"M20 9c2.6 0 5 .9 6.8 2.7l5.1-5.1C28.8 3.7 24.8 2 20 2 13 2 7 5.9 4.1 11.7l6 4.6C11.5 12.1 15.4 9 20 9z\" fill=\"#ea4335\"/></svg>";
        static const char* kCols[6] = { "#06b6d4", "#6366f1", "#10b981", "#f43f5e", "#f59e0b", "#a855f7" };
        unsigned h = 0; for (const char* p = host; *p; ++p) h = h * 31u + (unsigned char)*p;
        const char* clean = (std::strncmp(host, "www.", 4) == 0 && host[4]) ? (host + 4) : host;
        char ch[2] = { (char)(clean[0] ? std::toupper((unsigned char)clean[0]) : 'W'), 0 };
        return std::string("<div class=\"tbadge\" style=\"background:") + kCols[h % 6] + ";\">" + ch + "</div>";
    };

    html += "<div class=\"tiles\">";
    static const struct { const char* host; const char* url; const char* name; } kDefs[5] = {
        { "www.youtube.com",  "https://www.youtube.com/",  "YouTube" },
        { "github.com",       "https://github.com/",       "GitHub" },
        { "en.wikipedia.org", "https://en.wikipedia.org/", "Wikipedia" },
        { "www.reddit.com",   "https://www.reddit.com/",   "Reddit" },
        { "www.google.com",   "https://www.google.com/",   "Google" }
    };
    for (int i = 0; i < 5; ++i) {
        html += "<a class=\"tile\" href=\"" + std::string(kDefs[i].url) + "\">"
                + render_brand_svg(kDefs[i].host) +
                "<div class=\"tname\">" + std::string(kDefs[i].name) + "</div></a>";
    }
    html += "</div></body></html>";
    return html;
}

static std::string vela_build_settings_html(const XcBrowserState* st)
{
    bool light = (st && st->settings.theme_light != 0);
    const char* acc = vela_accent_hex(st ? st->settings.accent_index : 0, light);
    int sec = st ? st->settings_section : 0;
    const char* surf = light ? "#ffffff" : "#141c2f";
    const char* border = light ? "#e2e8f0" : "#263352";
    const char* nav_on_bg = light ? "rgba(37,99,235,0.10)" : "rgba(56,189,248,0.16)";

    std::string h;
    h.reserve(20480);
    h += "<!doctype html><html><head><meta charset=\"utf-8\">";
    h += vela_base_css(st);
    h += "<style>"
         ".wrap{display:flex;min-height:100vh;width:100%;}"
         ".side{width:270px;background:"; h += surf; h += ";border-right:1px solid "; h += border; h += ";padding:24px 16px;flex-shrink:0;}"
         ".stitle{font-size:24px;font-weight:bold;margin:0 0 18px 12px;}"
         ".nav{display:flex;align-items:center;gap:12px;padding:12px 14px;border-radius:11px;margin-bottom:4px;font-size:14px;font-weight:bold;}"
         ".nav.on{background:"; h += nav_on_bg; h += ";color:"; h += acc; h += ";}"
         ".nav small{display:block;font-size:11px;font-weight:normal;opacity:0.75;margin-top:2px;}"
         ".main{flex:1;padding:24px 36px;}"
         ".h2{font-size:24px;font-weight:bold;margin-bottom:18px;}"
         ".h3{font-size:15px;font-weight:bold;margin-bottom:12px;}"
         ".tcards{display:grid;grid-template-columns:1fr 1fr;gap:14px;margin-bottom:6px;}"
         ".tcard{display:flex;align-items:center;justify-content:space-between;padding:14px 16px;border-radius:13px;border:1.5px solid "; h += border; h += ";}"
         ".tcard.on{border-color:"; h += acc; h += ";background:"; h += nav_on_bg; h += ";}"
         ".tcard-l{display:flex;align-items:center;gap:12px;}"
         ".tbox{width:38px;height:38px;border-radius:10px;display:flex;align-items:center;justify-content:center;}"
         ".chk{width:22px;height:22px;border-radius:999px;background:"; h += acc; h += ";color:#fff;display:flex;align-items:center;justify-content:center;font-size:13px;font-weight:bold;}"
         ".wplist{display:flex;gap:14px;margin-top:10px;}"
         ".wpcard{width:116px;height:66px;border-radius:12px;border:2px solid "; h += border; h += ";display:flex;align-items:flex-end;justify-content:center;padding-bottom:7px;font-size:12px;font-weight:bold;}"
         ".wpcard.on{border-color:"; h += acc; h += ";box-shadow:0 0 0 2px "; h += acc; h += ";}"
         "</style></head><body><div class=\"wrap\">";

    // Left Sidebar (Exact Match to Light/Dark Mockup with SVG Icons!)
    h += "<div class=\"side\"><div class=\"stitle\">" + vela_html_escape(xc_lang_get("settings_title")) + "</div>";
    static const char* kNavIcons[6] = {
        "<svg width=\"18\" height=\"18\" viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"currentColor\" stroke-width=\"2\"><circle cx=\"12\" cy=\"12\" r=\"9\"/><circle cx=\"9\" cy=\"10\" r=\"1.2\" fill=\"currentColor\"/><circle cx=\"15\" cy=\"10\" r=\"1.2\" fill=\"currentColor\"/><circle cx=\"12\" cy=\"15\" r=\"1.2\" fill=\"currentColor\"/></svg>",
        "<svg width=\"18\" height=\"18\" viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"currentColor\" stroke-width=\"2\"><circle cx=\"12\" cy=\"8\" r=\"4\"/><path d=\"M4 20c1.5-4 14.5-4 16 0\"/></svg>",
        "<svg width=\"18\" height=\"18\" viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"currentColor\" stroke-width=\"2\"><circle cx=\"12\" cy=\"12\" r=\"9\"/><path d=\"M12 7v5l3 2\"/></svg>",
        "<svg width=\"18\" height=\"18\" viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"currentColor\" stroke-width=\"2\"><circle cx=\"8\" cy=\"15\" r=\"4\"/><path d=\"M11 12l9-9m-3 0h3v3\"/></svg>",
        "<svg width=\"18\" height=\"18\" viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"currentColor\" stroke-width=\"2\"><path d=\"M12 3l8 4v5c0 5-3.5 8-8 9-4.5-1-8-4-8-9V7l8-4z\"/></svg>",
        "<svg width=\"18\" height=\"18\" viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"currentColor\" stroke-width=\"2\"><circle cx=\"12\" cy=\"12\" r=\"9\"/><path d=\"M3 12h18M12 3c3 3.5 3 14.5 0 18M12 3c-3 3.5-3 14.5 0 18\"/></svg>"
    };
    bool is_en = (st && std::strcmp(st->settings.lang_code, "en") == 0);
    bool is_es = (st && std::strcmp(st->settings.lang_code, "es") == 0);
    bool is_ar = (st && std::strcmp(st->settings.lang_code, "ar") == 0);
    auto L = [&](const char* tr, const char* en, const char* es, const char* ar) -> const char* {
        if (is_en) return en;
        if (is_es) return es;
        if (is_ar) return ar;
        return tr;
    };
    const char* kNavLabels[6] = {
        L("Görünüm & Tema", "Appearance & Theme", "Apariencia y Tema", "المظهر والسمة"),
        L("Profiller & Çerezler", "Profiles & Cookies", "Perfiles y Cookies", "الملفات وملفات الارتباط"),
        L("Geçmiş & Pano", "History & Clipboard", "Historial y Portapapeles", "السجل والحافظة"),
        L("Otomatik Doldurma<small>(Şifre / Kart / Adres)</small>", "Autofill<small>(Pass / Card / Addr)</small>", "Autocompletar<small>(Clave / Tarjeta)</small>", "الملء التلقائي"),
        L("Gizlilik & Site İzinleri", "Privacy & Permissions", "Privacidad y Permisos", "الخصوصية والأذونات"),
        L("Dil & İndirmeler", "Language & Downloads", "Idioma y Descargas", "اللغة والتنزيلات")
    };
    for (int i = 0; i < 6; ++i) {
        char item[512];
        ::_snprintf(item, sizeof(item) - 1, "<a class=\"nav %s\" href=\"vela-action://sec?i=%d\">%s<span>%s</span></a>",
            sec == i ? "on" : "", i, kNavIcons[i], kNavLabels[i]);
        item[sizeof(item) - 1] = 0;
        h += item;
    }
    h += "</div><div class=\"main\">";

    char tmp[1536];
    if (sec == 0) {
        h += std::string("<div class=\"h2\">") + L("Görünüm & Tema", "Appearance & Theme", "Apariencia y Tema", "المظهر والسمة") + "</div>";
        h += std::string("<div class=\"card\"><div class=\"h3\">") + xc_lang_get("set_theme") + "</div><div class=\"tcards\">";
        // Dark Theme Card
        ::_snprintf(tmp, sizeof(tmp) - 1,
            "<a class=\"tcard %s\" href=\"vela-action://theme?v=0\">"
            "<div class=\"tcard-l\"><div class=\"tbox\" style=\"background:#1e293b;color:#f8fafc;\">&#9790;</div>"
            "<div><b>%s</b>%s</div></div>%s</a>",
            !light ? "on" : "", xc_lang_get("val_theme_dark"),
            !light ? "<div class=\"muted\">✓</div>" : "",
            !light ? "<div class=\"chk\">&#10003;</div>" : "");
        h += tmp;
        // Light Theme Card
        ::_snprintf(tmp, sizeof(tmp) - 1,
            "<a class=\"tcard %s\" href=\"vela-action://theme?v=1\">"
            "<div class=\"tcard-l\"><div class=\"tbox\" style=\"background:#2563eb;color:#ffffff;\">&#9728;</div>"
            "<div><b>%s</b>%s</div></div>%s</a>",
            light ? "on" : "", xc_lang_get("val_theme_light"),
            light ? "<div class=\"muted\">✓</div>" : "",
            light ? "<div class=\"chk\">&#10003;</div>" : "");
        h += tmp;
        h += "</div>";

        // Accent Swatches
        h += std::string("<div class=\"row\"><div><b>") + xc_lang_get("set_accent") + "</b></div><div>";
        static const char* kSwatches[6] = { "#06b6d4", "#4f46e5", "#10b981", "#f43f5e", "#f59e0b", "#a855f7" };
        for (int i = 0; i < 6; ++i) {
            ::_snprintf(tmp, sizeof(tmp) - 1,
                "<a class=\"swatch %s\" style=\"background:%s;\" href=\"vela-action://accent?v=%d\"></a>",
                (st && st->settings.accent_index == i) ? "sel" : "", kSwatches[i], i);
            h += tmp;
        }
        h += "</div></div>";

        // Segmented Address Bar Position
        h += std::string("<div class=\"row\"><div><b>") + xc_lang_get("set_bar_pos") + "</b></div><div class=\"seg\">";
        ::_snprintf(tmp, sizeof(tmp) - 1,
            "<a class=\"%s\" href=\"vela-action://barpos?v=0\">%s</a>"
            "<a class=\"%s\" href=\"vela-action://barpos?v=1\">%s</a>",
            (st && st->settings.bar_position == 0) ? "on" : "", xc_lang_get("val_bar_top"),
            (st && st->settings.bar_position == 1) ? "on" : "", xc_lang_get("val_bar_bottom"));
        h += tmp;
        h += "</div></div>";

        // Page & UI Scale Stepper
        h += std::string("<div class=\"row\"><div><b>") + xc_lang_get("set_zoom") + "</b></div><div class=\"step\">";
        ::_snprintf(tmp, sizeof(tmp) - 1,
            "<a href=\"vela-action://zoom?d=-15\">-</a><span>%d%%</span><a href=\"vela-action://zoom?d=15\">+</a>",
            st ? st->settings.zoom_pct : 100);
        h += tmp;
        h += "</div></div>";

        // 5 Visual Home Wallpaper Thumbnails (including Custom PNG!)
        h += std::string("<div style=\"padding-top:13px;\"><b>") + xc_lang_get("set_wallpaper") + "</b><div class=\"wplist\">";
        const struct { const char* name; const char* bg; const char* fg; } kWps[5] = {
            { L("Nebula", "Nebula", "Nebulosa", "سديم"),         "radial-gradient(circle at 30% 30%, #38bdf8, #312e81 60%, #090d1e)", "#ffffff" },
            { L("Minimal", "Minimal", "Minimal", "بسيط"),        "linear-gradient(135deg, #f8fafc, #e2e8f0)", "#334155" },
            { L("Aydınlık", "Daylight", "Luz del Día", "نهاري"), "linear-gradient(180deg, #bae6fd 0%, #e0f2fe 55%, #cbd5e1 100%)", "#0f172a" },
            { L("Gece", "Midnight", "Medianoche", "منتصف الليل"),"linear-gradient(145deg, #020617, #064e3b)", "#e2e8f0" },
            { L("Özel PNG", "Custom PNG", "PNG Propio", "صورة PNG"), "linear-gradient(135deg, #7c3aed, #ec4899)", "#ffffff" }
        };
        for (int i = 0; i < 5; ++i) {
            ::_snprintf(tmp, sizeof(tmp) - 1,
                "<a class=\"wpcard %s\" style=\"background:%s;color:%s;\" href=\"vela-action://wp?v=%d\">%s</a>",
                (st && st->settings.wallpaper_index == i) ? "on" : "", kWps[i].bg, kWps[i].fg, i, kWps[i].name);
            h += tmp;
        }
        h += "</div>";
        if (st && st->settings.wallpaper_index == XC_WALLPAPER_CUSTOM) {
            h += "<div class=\"muted\" style=\"margin-top:8px;\">"
               + std::string(L("PNG Dosyası (wallpaper.png dosyasını klasöre koyun):", "PNG File (place wallpaper.png in folder):", "Archivo PNG (coloca wallpaper.png en la carpeta):", "ملف PNG (ضع wallpaper.png في المجلد):"))
               + "</div><div style=\"margin-top:6px;\">"
                 "<a class=\"btn\" href=\"vela-action://wppath?p=game\">game:\\wallpaper.png</a>"
                 "<a class=\"btn\" href=\"vela-action://wppath?p=hdd\">Hdd1:\\wallpaper.png</a>"
                 "<a class=\"btn\" href=\"vela-action://wppath?p=usb\">Usb0:\\wallpaper.png</a>"
                 "</div>";
        }
        h += "</div>";

        // Bookmarks Bar & Dynamic Home Shortcuts Toggles
        h += std::string("<div class=\"row\"><div><b>")
           + L("Yer İşaretleri Çubuğu", "Bookmarks Bar", "Barra de Marcadores", "شريط الإشارات المرجعية")
           + "</b><div class=\"muted\">"
           + L("Adres çubuğunun altında yer işaretlerini göster", "Show bookmarked sites below the address bar", "Mostrar marcadores bajo la barra de direcciones", "إظهار الإشارات أسفل شريط العناوين")
           + "</div></div><a class=\"btn " + std::string((!st || st->settings.show_bookmarks_bar) ? "btn-acc" : "")
           + "\" href=\"vela-action://toggle-bmbar\">"
           + ((!st || st->settings.show_bookmarks_bar) ? xc_lang_get("val_on") : xc_lang_get("val_off")) + "</a></div>";

        // Stage 8: DPI Bypass (DoH + TLS ClientHello SNI Split) & VPN/Proxy
        h += std::string("<div class=\"row\"><div><b>")
           + L("DPI Bypass (DoH + TLS SNI Parçalama)", "DPI Bypass (DoH + TLS SNI Split)", "DPI Bypass (DoH + TLS SNI)", "تجاوز DPI (DoH + TLS SNI)")
           + "</b><div class=\"muted\">"
           + L("VPN olmadan engelli sitelere şifreli DNS ve TLS parçalamayla eriş", "Bypass ISP DPI blocks via DoH + TLS ClientHello split without VPN", "Evita bloqueos DPI con DoH y fragmentación TLS", "تجاوز حجب DPI عبر DoH وتجزئة TLS")
           + "</div></div><a class=\"btn " + std::string((st && st->settings.dpi_bypass) ? "btn-acc" : "")
           + "\" href=\"vela-action://toggle-dpi\">"
           + ((st && st->settings.dpi_bypass) ? xc_lang_get("val_on") : xc_lang_get("val_off")) + "</a></div>";

        h += std::string("<div class=\"row\"><div><b>")
           + L("VPN / Proxy (SOCKS5h / HTTPS)", "VPN / Proxy (SOCKS5h / HTTPS)", "VPN / Proxy (SOCKS5h / HTTPS)", "VPN / Proxy (SOCKS5h / HTTPS)")
           + "</b><div class=\"muted\">"
           + ((st && st->settings.proxy_url[0]) ? vela_html_escape(st->settings.proxy_url)
              : std::string(L("Kapalı — klavyeden socks5h://IP:PORT veya http://IP:PORT girebilirsin", "Off — enter socks5h://IP:PORT or http://IP:PORT via keyboard", "Desactivado — ingresa socks5h://IP:PORT", "متوقف — أدخل socks5h://IP:PORT")))
           + "</div></div><div style=\"display:flex;gap:8px;\"><a class=\"btn btn-acc\" href=\"vela-action://edit-proxy\">"
           + L("Adres Gir (Klavye)", "Enter Address", "Ingresar", "إدخال العنوان")
           + "</a><a class=\"btn\" href=\"vela-action://set-proxy?u=\">"
           + L("Sıfırla", "Clear", "Limpiar", "مسح") + "</a></div></div>";

        // WireGuard / Cloudflare WARP Card
        h += std::string("<div class=\"row\"><div><b>")
           + L("WireGuard / Cloudflare WARP", "WireGuard / Cloudflare WARP", "WireGuard / Cloudflare WARP", "WireGuard / Cloudflare WARP")
           + "</b><div class=\"muted\">"
           + L("game:\\wireguard.conf (veya Hdd1:/Usb0:) dosyasından X25519 + ChaCha20-Poly1305 tüneli", "X25519 + ChaCha20-Poly1305 tunnel from game:\\wireguard.conf (or Hdd1:/Usb0:)", "Túnel X25519 + ChaCha20 desde wireguard.conf", "نفق X25519 + ChaCha20 من ملف wireguard.conf")
           + "</div></div><a class=\"btn " + std::string((st && st->settings.wireguard_enabled) ? "btn-acc" : "")
           + "\" href=\"vela-action://toggle-wg\">"
           + ((st && st->settings.wireguard_enabled) ? xc_lang_get("val_on") : xc_lang_get("val_off")) + "</a></div>";

        // Userscripts (game:\userscripts\*.js) Card
        h += std::string("<div class=\"row\"><div><b>")
           + L("Kullanıcı Betikleri (Userscripts)", "Userscripts (game:\\userscripts\\*.js)", "Scripts de Usuario", "سكربتات المستخدم")
           + "</b><div class=\"muted\">"
           + L("game:\\userscripts\\ klasöründeki .js eklentilerini (@match destekli) sayfalarda çalıştır", "Run .js scripts from game:\\userscripts\\ with // @match filtering", "Ejecutar scripts .js desde game:\\userscripts\\", "تشغيل سكربتات .js من game:\\userscripts\\")
           + "</div></div><a class=\"btn " + std::string((!st || st->settings.userscripts_enabled) ? "btn-acc" : "")
           + "\" href=\"vela-action://toggle-userscripts\">"
           + ((!st || st->settings.userscripts_enabled) ? xc_lang_get("val_on") : xc_lang_get("val_off")) + "</a></div>";

        // Xenos GPU Video Acceleration (D3D9 SM3.0 YUV420->RGB) Card
        h += std::string("<div class=\"row\"><div><b>")
           + L("GPU Video Hızlandırma (Xenos YUV→RGB)", "GPU Video Acceleration (Xenos YUV→RGB)", "Aceleración GPU de Video", "تسريع الفيديو بالمعالج الرسومي")
           + "</b><div class=\"muted\">"
           + L("Video renk dönüşümünü CPU yerine Xenos D3D9 SM3.0 pixel shader ile hızlandır", "Accelerate YUV420→RGB video color conversion on Xenos D3D9 SM3.0 GPU", "Acelera conversión YUV420→RGB en GPU Xenos", "تسريع تحويل ألوان الفيديو عبر معالج Xenos")
           + "</div></div><a class=\"btn " + std::string((!st || st->settings.gpu_video_accel) ? "btn-acc" : "")
           + "\" href=\"vela-action://toggle-gpu-video\">"
           + ((!st || st->settings.gpu_video_accel) ? xc_lang_get("val_on") : xc_lang_get("val_off")) + "</a></div></div>";

        // Second Card: Security & Privacy
        h += std::string("<div class=\"card\"><div class=\"h3\">") + L("Güvenlik & Gizlilik", "Security & Privacy", "Seguridad y Privacidad", "الأمان والخصوصية") + "</div>";
        bool wh = (st && st->settings.warn_insecure_http != 0);
        bool b3 = (st && st->settings.third_party_cookies != 0);
        ::_snprintf(tmp, sizeof(tmp) - 1,
            "<div class=\"row\"><div>%s</div>"
            "<a class=\"toggle %s\" href=\"vela-action://warnhttp?v=%d\"><i></i></a></div>"
            "<div class=\"row\"><div>%s</div>"
            "<a class=\"toggle %s\" href=\"vela-action://3p?v=%d\"><i></i></a></div>",
            xc_lang_get("set_warn_http"),
            wh ? "on" : "", wh ? 0 : 1,
            L("Üçüncü taraf çerezleri engelle", "Block third-party cookies", "Bloquear cookies de terceros", "حظر ملفات ارتباط الطرف الثالث"),
            b3 ? "on" : "", b3 ? 0 : 1);
        h += tmp;
        h += "</div>";

        // Third Card: Cursor Template, Size & Color
        h += std::string("<div class=\"card\"><div class=\"h3\">") + L("İmleç (Mouse) Şablonu, Boyut & Renk", "Cursor Style, Size & Color", "Estilo, Tamaño y Color del Cursor", "شكل وحجم ولون المؤشر") + "</div><div style=\"margin-bottom:8px;\">";
        const char* kCurs[6] = {
            L("Vela Modern", "Vela Modern", "Vela Moderno", "فيلا حديث"),
            L("Xbox Halka", "Xbox Ring", "Anillo Xbox", "حلقة Xbox"),
            L("Cam Üçgen", "Glass Triangle", "Triángulo Cristal", "مثلث زجاجي"),
            L("Hassas Artı", "Precision Cross", "Mira Precisa", "تقاطع دقيق"),
            L("Klasik Ok", "Classic Arrow", "Flecha Clásica", "سهم كلاسيكي"),
            L("Kuyruklu Yıldız", "Comet", "Cometa", "مذنب")
        };
        for (int i = 0; i < 6; ++i) {
            ::_snprintf(tmp, sizeof(tmp) - 1, "<a class=\"btn %s\" href=\"vela-action://cursor?v=%d\">%s</a>",
                (st && st->settings.cursor_style == i) ? "btn-acc" : "", i, kCurs[i]);
            h += tmp;
        }
        h += std::string("</div><div class=\"row\"><div><b>") + L("İmleç Boyutu & Rengi", "Cursor Size & Color", "Tamaño y Color del Cursor", "حجم ولون المؤشر") + "</b></div><div>";
        static const char* kCsizes[3] = { "75%", "100%", "135%" };
        for (int i = 0; i < 3; ++i) {
            ::_snprintf(tmp, sizeof(tmp) - 1, "<a class=\"btn %s\" href=\"vela-action://csize?v=%d\">%s</a>",
                (st && st->settings.cursor_size == i) ? "btn-acc" : "", i, kCsizes[i]);
            h += tmp;
        }
        const char* kCcols[4] = {
            L("Oto", "Auto", "Auto", "تلقائي"),
            L("Vurgu", "Accent", "Acento", "تمييز"),
            L("Beyaz", "White", "Blanco", "أبيض"),
            L("Siyah", "Black", "Negro", "أسود")
        };
        for (int i = 0; i < 4; ++i) {
            ::_snprintf(tmp, sizeof(tmp) - 1, "<a class=\"btn %s\" href=\"vela-action://ccolor?v=%d\">%s</a>",
                (st && st->settings.cursor_color == i) ? "btn-acc" : "", i, kCcols[i]);
            h += tmp;
        }
        h += "</div></div></div>";
    } else if (sec == 1) {
        h += std::string("<div class=\"h2\">") + L("Profiller & Profile Özel Çerez Yönetimi", "Profiles & Per-Profile Cookies", "Perfiles y Gestión de Cookies", "الملفات الشخصية وملفات الارتباط") + "</div>";
        h += std::string("<div class=\"card\"><div class=\"h3\">") + L("Kayıtlı Profiller", "Saved Profiles", "Perfiles Guardados", "الملفات المحفوظة") + "</div>";
        if (st) {
            for (int i = 0; i < st->profile_count; ++i) {
                bool act = (i == st->active_profile_index);
                const char* pname = (std::strcmp(st->profiles[i].id, "default") == 0 &&
                    (std::strcmp(st->profiles[i].name, "Varsayilan") == 0 || std::strcmp(st->profiles[i].name, "Default") == 0))
                    ? xc_lang_get("profile_default_name") : st->profiles[i].name;
                std::string act_badge = std::string("<span class=\"btn btn-acc\">") + L("Aktif", "Active", "Activo", "نشط") + "</span>";
                std::string sw_btn = std::string("<a class=\"btn\" href=\"vela-action://prof-switch?id=") + st->profiles[i].id + "\">" + L("Geçiş Yap", "Switch", "Cambiar", "تبديل") + "</a>";
                std::string del_btn = (std::strcmp(st->profiles[i].id, "default") != 0)
                    ? (std::string("<a class=\"btn btn-red\" href=\"vela-action://prof-del?id=") + st->profiles[i].id + "\">" + L("Sil", "Delete", "Eliminar", "حذف") + "</a>")
                    : "";
                ::_snprintf(tmp, sizeof(tmp) - 1,
                    "<div class=\"row\"><div><b>%s</b> <span class=\"muted\">(%s) %s</span></div><div>%s %s</div></div>",
                    vela_html_escape(pname).c_str(), st->profiles[i].id,
                    act ? L("[AKTİF]", "[ACTIVE]", "[ACTIVO]", "[نشط]") : "",
                    act ? act_badge.c_str() : sw_btn.c_str(),
                    del_btn.c_str());
                h += tmp;
            }
        }
        h += std::string("</div><div class=\"card\"><div class=\"h3\">") + L("Yeni Profil Oluştur", "Create New Profile", "Crear Nuevo Perfil", "إنشاء ملف جديد") + "</div>"
             "<a class=\"btn btn-acc\" href=\"vela-action://prof-new?name=Player1&c=0\">+ Player 1</a>"
             "<a class=\"btn btn-acc\" href=\"vela-action://prof-new?name=Guest&c=2\">+ " + L("Misafir", "Guest", "Invitado", "ضيف") + "</a>"
             "<a class=\"btn btn-acc\" href=\"vela-action://prof-new?name=Game&c=3\">+ " + L("Oyun", "Gaming", "Juegos", "ألعاب") + "</a>"
             "</div><div class=\"card\"><div class=\"h3\">" + L("Aktif Profil Çerez & Depolaması", "Active Profile Cookies & Storage", "Cookies y Datos del Perfil Activo", "بيانات وملفات ارتباط الملف النشط") + "</div>"
             "<a class=\"btn btn-red\" href=\"vela-action://clear-data\">" + L("Bu Profilin Çerezlerini ve Depolamasını Temizle", "Clear Cookies & Storage for This Profile", "Borrar Cookies y Datos de Este Perfil", "مسح ملفات الارتباط والبيانات لهذا الملف") + "</a></div>";
    } else if (sec == 2) {
        h += std::string("<div class=\"h2\">") + L("Geçmiş & Pano", "History & Clipboard", "Historial y Portapapeles", "السجل والحافظة") + "</div>";
        ::_snprintf(tmp, sizeof(tmp) - 1,
            "<div class=\"card\"><div class=\"row\"><div><b>%s</b><div class=\"muted\">%s: %d</div></div><div>"
            "<a class=\"btn btn-acc\" href=\"vela://history\">%s</a>"
            "<a class=\"btn btn-red\" href=\"vela-action://hist-clear\">%s</a></div></div></div>",
            L("Tarama Geçmişi", "Browsing History", "Historial de Navegación", "سجل التصفح"),
            L("Toplam kayıt", "Total entries", "Total de registros", "إجمالي السجلات"),
            st ? st->global_history_count : 0,
            L("Geçmişi Aç", "Open History", "Abrir Historial", "فتح السجل"),
            L("Tümünü Sil", "Clear All", "Borrar Todo", "مسح الكل"));
        h += tmp;
        h += std::string("<div class=\"card\"><div class=\"row\"><div class=\"h3\">") + L("Pano Geçmişi", "Clipboard History", "Historial del Portapapeles", "سجل الحافظة") + "</div>"
             "<a class=\"btn btn-red\" href=\"vela-action://clip-clear\">" + L("Panoyu Temizle", "Clear Clipboard", "Borrar Portapapeles", "مسح الحافظة") + "</a></div>";
        if (!st || st->clipboard_count == 0)
            h += std::string("<div class=\"muted\">") + xc_lang_get("clip_empty") + "</div>";
        else for (int i = 0; i < st->clipboard_count; ++i)
            h += "<div class=\"row\"><div>" + vela_html_escape(st->clipboard_items[i]) + "</div></div>";
        h += "</div>";
    } else if (sec == 3) {
        h += std::string("<div class=\"h2\">") + L("Otomatik Doldurma (Şifre / Kart / Adres)", "Autofill (Passwords / Cards / Addresses)", "Autocompletar (Claves / Tarjetas / Direcciones)", "الملء التلقائي (كلمات المرور / البطاقات / العناوين)") + "</div>";
        h += std::string("<div class=\"card\"><div class=\"h3\">") + L("Hızlı Kayıt Ekle", "Quick Add Entry", "Añadir Entrada Rápida", "إضافة سريعة") + "</div>"
             "<a class=\"btn btn-acc\" href=\"vela-action://af-add?k=0\">+ " + L("Şifre (github.com)", "Password (github.com)", "Contraseña (github.com)", "كلمة مرور (github.com)") + "</a>"
             "<a class=\"btn btn-acc\" href=\"vela-action://af-add?k=1\">+ " + L("Kart", "Card", "Tarjeta", "بطاقة") + "</a>"
             "<a class=\"btn btn-acc\" href=\"vela-action://af-add?k=2\">+ " + L("Adres", "Address", "Dirección", "عنوان") + "</a>"
             "<a class=\"btn btn-red\" href=\"vela-action://af-clear\">" + L("Kasayı Temizle", "Clear Vault", "Vaciar Bóveda", "مسح الخزنة") + "</a></div>";
        h += std::string("<div class=\"card\"><div class=\"h3\">") + L("Kayıtlı Öğeler (Diskte Şifreli)", "Saved Entries (Encrypted on Disk)", "Elementos Guardados (Cifrados)", "العناصر المحفوظة (مشفرة)") + "</div>";
        if (!st || st->autofill_count == 0)
            h += std::string("<div class=\"muted\">") + L("Henüz kayıt yok.", "No saved entries yet.", "Aún no hay registros.", "لا توجد عناصر محفوظة بعد.") + "</div>";
        else {
            const char* kKinds[3] = {
                L("Şifre", "Password", "Clave", "كلمة مرور"),
                L("Kart", "Card", "Tarjeta", "بطاقة"),
                L("Adres", "Address", "Dirección", "عنوان")
            };
            const char* del_lbl = L("Sil", "Delete", "Eliminar", "حذف");
            for (int i = 0; i < st->autofill_count; ++i) {
                const XcAutofillEntry& a = st->autofill[i];
                ::_snprintf(tmp, sizeof(tmp) - 1,
                    "<div class=\"row\"><div><b>[%s] %s</b> <span class=\"muted\">(%s)</span><div class=\"muted\">%s • %s</div></div>"
                    "<a class=\"btn btn-red\" href=\"vela-action://af-del?i=%d\">%s</a></div>",
                    (a.kind >= 0 && a.kind <= 2) ? kKinds[a.kind] : L("Kayıt", "Entry", "Entrada", "عنصر"),
                    vela_html_escape(a.label).c_str(), vela_html_escape(a.domain).c_str(),
                    vela_html_escape(a.field1).c_str(), a.kind == 0 ? "••••••••" : vela_html_escape(a.field3).c_str(), i, del_lbl);
                h += tmp;
            }
        }
        h += "</div>";
    } else if (sec == 4) {
        h += std::string("<div class=\"h2\">") + L("Vela Kalkanı (Shields), Gizlilik & Site İzinleri", "Vela Shields, Privacy & Site Permissions", "Escudos Vela, Privacidad y Permisos", "دروع فيلا والخصوصية وأذونات المواقع") + "</div>";
        h += std::string("<div class=\"card\"><div class=\"h3\">") + L("Vela Kalkanı — Reklam & İzleyici Engelleyici (Brave Uyumlu)", "Vela Shields — Ad & Tracker Blocker (Brave Compatible)", "Escudos Vela — Bloqueador de Anuncios y Rastreadores", "دروع فيلا — مانع الإعلانات والمتتبعات") + "</div>";
        int sl = st ? st->settings.shields_level : 1;
        ::_snprintf(tmp, sizeof(tmp) - 1,
            "<div class=\"row\"><div><b>%s</b><div class=\"muted\">%s</div></div><div class=\"seg\">"
            "<a class=\"%s\" href=\"vela-action://sh-lvl?v=0\">%s</a>"
            "<a class=\"%s\" href=\"vela-action://sh-lvl?v=1\">%s</a>"
            "<a class=\"%s\" href=\"vela-action://sh-lvl?v=2\">%s</a></div></div>",
            L("Engelleme Seviyesi", "Blocking Level", "Nivel de Bloqueo", "مستوى الحظر"),
            L("Standart siteleri bozmaz; Agresif 1. taraf dahil tümünü engeller", "Standard preserves sites; Aggressive blocks all trackers including 1st-party", "Estándar no rompe sitios; Agresivo bloquea todo", "القياسي يحافظ على المواقع؛ الصارم يحظر الكل"),
            sl == 0 ? "on" : "", xc_lang_get("val_shields_off"),
            sl == 1 ? "on" : "", xc_lang_get("val_shields_std"),
            sl == 2 ? "on" : "", xc_lang_get("val_shields_agg"));
        h += tmp;
        bool scos = st && st->settings.shields_cosmetic;
        bool sscr = st && st->settings.shields_scriptlets;
        bool sann = st && st->settings.shields_annoyances;
        bool sutm = st && st->settings.shields_strip_utm;
        int shup = st ? st->settings.shields_https_upgrade : 1;
        int sfpr = st ? st->settings.shields_fingerprint : 1;
        const char* lbl_off = xc_lang_get("val_shields_off");
        const char* lbl_std = xc_lang_get("val_shields_std");
        const char* lbl_str = L("Katı", "Strict", "Estricto", "صارم");
        ::_snprintf(tmp, sizeof(tmp) - 1,
            "<div class=\"row\"><div>%s</div><a class=\"toggle %s\" href=\"vela-action://sh-cos?v=%d\"><i></i></a></div>"
            "<div class=\"row\"><div>%s</div><a class=\"toggle %s\" href=\"vela-action://sh-scr?v=%d\"><i></i></a></div>"
            "<div class=\"row\"><div>%s</div><a class=\"toggle %s\" href=\"vela-action://sh-ann?v=%d\"><i></i></a></div>"
            "<div class=\"row\"><div>%s</div><a class=\"toggle %s\" href=\"vela-action://sh-utm?v=%d\"><i></i></a></div>",
            L("Kozmetik Filtreleme (Boş reklam kutularını gizle)", "Cosmetic Filtering (Hide empty ad boxes)", "Filtrado Cosmético (Ocultar cajas de anuncios)", "التصفية التجميلية (إخفاء مربعات الإعلانات)"),
            scos ? "on" : "", scos ? 0 : 1,
            L("Scriptlet & Anti-Adblock Koruması", "Scriptlets & Anti-Adblock Protection", "Scriptlets y Protección Anti-Adblock", "حماية النصوص ومكافحة مانع الإعلانات"),
            sscr ? "on" : "", sscr ? 0 : 1,
            L("Çerez & Sosyal Medya Uyarılarını Gizle", "Hide Cookie Banners & Social Annoyances", "Ocultar Avisos de Cookies y Redes Sociales", "إخفاء إشعارات ملفات الارتباط"),
            sann ? "on" : "", sann ? 0 : 1,
            L("URL İzleme Parametrelerini Temizle (utm, fbclid, gclid)", "Strip URL Tracking Parameters (utm, fbclid, gclid)", "Limpiar Parámetros de Rastreo URL (utm, fbclid, gclid)", "إزالة معلمات التتبع من الروابط (utm, fbclid, gclid)"),
            sutm ? "on" : "", sutm ? 0 : 1);
        h += tmp;
        ::_snprintf(tmp, sizeof(tmp) - 1,
            "<div class=\"row\"><div>%s</div><div class=\"seg\">"
            "<a class=\"%s\" href=\"vela-action://sh-https?v=0\">%s</a>"
            "<a class=\"%s\" href=\"vela-action://sh-https?v=1\">%s</a>"
            "<a class=\"%s\" href=\"vela-action://sh-https?v=2\">%s</a></div></div>"
            "<div class=\"row\"><div>%s</div><div class=\"seg\">"
            "<a class=\"%s\" href=\"vela-action://sh-fp?v=0\">%s</a>"
            "<a class=\"%s\" href=\"vela-action://sh-fp?v=1\">%s</a>"
            "<a class=\"%s\" href=\"vela-action://sh-fp?v=2\">%s</a></div></div>",
            L("HTTPS'e Otomatik Yükselt", "Auto-Upgrade to HTTPS", "Actualizar a HTTPS Automáticamente", "الترقية التلقائية إلى HTTPS"),
            shup == 0 ? "on" : "", lbl_off, shup == 1 ? "on" : "", lbl_std, shup == 2 ? "on" : "", lbl_str,
            L("Parmak İzi Koruması (Canvas / WebGL / Donanım)", "Fingerprint Protection (Canvas / WebGL / Hardware)", "Protección contra Huella Digital (Canvas / WebGL)", "الحماية من البصمة الرقمية (Canvas / WebGL)"),
            sfpr == 0 ? "on" : "", lbl_off, sfpr == 1 ? "on" : "", lbl_std, sfpr == 2 ? "on" : "", lbl_str);
        h += tmp;
        h += "</div>";

        h += std::string("<div class=\"card\"><div class=\"h3\">") + L("Çerezler, Script & Site İzinleri (Kamera / Mikrofon / Konum)", "Cookies, Scripts & Site Permissions (Camera / Mic / Location)", "Cookies, Scripts y Permisos (Cámara / Mic / Ubicación)", "ملفات الارتباط والأذونات (الكاميرا / الميكروفون / الموقع)") + "</div>";
        int tp = st ? st->settings.third_party_cookies : 1;
        ::_snprintf(tmp, sizeof(tmp) - 1,
            "<div class=\"row\"><div><b>%s</b></div><div>"
            "<a class=\"btn %s\" href=\"vela-action://3p?v=0\">%s</a>"
            "<a class=\"btn %s\" href=\"vela-action://3p?v=1\">%s</a>"
            "<a class=\"btn %s\" href=\"vela-action://3p?v=2\">%s</a></div></div>",
            xc_lang_get("set_3p_cookies"),
            tp == 0 ? "btn-acc" : "", xc_lang_get("val_3p_allow"),
            tp == 1 ? "btn-acc" : "", xc_lang_get("val_3p_block"),
            tp == 2 ? "btn-acc" : "", xc_lang_get("val_3p_block_all"));
        h += tmp;
        bool js_on = (st && st->settings.javascript_enabled != 0);
        ::_snprintf(tmp, sizeof(tmp) - 1, "<div class=\"row\"><div><b>%s</b></div><a class=\"toggle %s\" href=\"vela-action://js?v=%d\"><i></i></a></div>",
            L("JavaScript (Genel)", "JavaScript (Global)", "JavaScript (Global)", "جافا سكريبت (عام)"),
            js_on ? "on" : "", js_on ? 0 : 1);
        h += tmp;
        h += std::string("<div class=\"row\"><div><b>") + xc_lang_get("set_user_agent") + "</b></div><div class=\"seg\">";
        ::_snprintf(tmp, sizeof(tmp) - 1,
            "<a class=\"%s\" href=\"vela-action://ua?v=0\">%s</a><a class=\"%s\" href=\"vela-action://ua?v=1\">%s</a>",
            (st && !st->settings.mobile_ua) ? "on" : "", xc_lang_get("val_ua_desktop"),
            (st && st->settings.mobile_ua) ? "on" : "", xc_lang_get("val_ua_mobile"));
        h += tmp;
        h += "</div></div>";
        if (!st || st->site_perm_count == 0) {
            h += std::string("<div class=\"muted\" style=\"padding-top:10px;\">")
               + L("Özel site izni yok (Kamera/Mikrofon/Konum istenince onay sorulur).", "No custom site permissions (you will be asked when Camera/Mic/Location is requested).", "Sin permisos personalizados (se pedirá confirmación al solicitar Cámara/Mic/Ubicación).", "لا توجد أذونات مخصصة (سيتم سؤالك عند طلب الكاميرا أو الميكروفون أو الموقع).")
               + "</div>";
        } else {
            const char* p_allow = L("İzinli", "Allowed", "Permitido", "مسموح");
            const char* p_deny  = L("Engelli", "Blocked", "Bloqueado", "محظور");
            const char* p_ask   = L("Sor", "Ask", "Preguntar", "سؤال");
            const char* p_rem   = L("Kaldır", "Remove", "Quitar", "إزالة");
            for (int i = 0; i < st->site_perm_count; ++i) {
                const XcSitePerm& p = st->site_perms[i];
                ::_snprintf(tmp, sizeof(tmp) - 1,
                    "<div class=\"row\"><div><b>%s</b><div class=\"muted\">%s:%s • %s:%s • %s:%s • %s:%s</div></div>"
                    "<a class=\"btn btn-red\" href=\"vela-action://perm-del?i=%d\">%s</a></div>",
                    vela_html_escape(p.host).c_str(),
                    L("Kamera", "Camera", "Cámara", "الكاميرا"), p.camera_allow == 1 ? p_allow : (p.camera_allow == 0 ? p_deny : p_ask),
                    L("Mikrofon", "Mic", "Mic", "ميكروفون"), p.mic_allow == 1 ? p_allow : (p.mic_allow == 0 ? p_deny : p_ask),
                    L("Konum", "Location", "Ubicación", "الموقع"), p.geo_allow == 1 ? p_allow : (p.geo_allow == 0 ? p_deny : p_ask),
                    L("Kalkan", "Shields", "Escudos", "الدروع"), p.shields_override == 0 ? lbl_off : (p.shields_override == 2 ? xc_lang_get("val_shields_agg") : lbl_std),
                    i, p_rem);
                h += tmp;
            }
        }
        h += "</div>";
    } else {
        h += std::string("<div class=\"h2\">") + L("Dil (TR / EN / ES / AR), İndirmeler & Sistem", "Language (TR / EN / ES / AR), Downloads & System", "Idioma (TR / EN / ES / AR), Descargas y Sistema", "اللغة (TR / EN / ES / AR) والتنزيلات والنظام") + "</div>";
        h += std::string("<div class=\"card\"><div class=\"row\"><div><b>") + L("Arayüz Dili", "Interface Language", "Idioma de la Interfaz", "لغة الواجهة") + "</b></div><div>";
        static const struct { const char* c; const char* n; } kLangs[4] = {
            { "tr", "Türkçe" }, { "en", "English" }, { "es", "Español" }, { "ar", "العربية" }
        };
        for (int i = 0; i < 4; ++i) {
            bool on = (st && std::strcmp(st->settings.lang_code, kLangs[i].c) == 0);
            ::_snprintf(tmp, sizeof(tmp) - 1, "<a class=\"btn %s\" href=\"vela-action://lang?c=%s\">%s</a>",
                on ? "btn-acc" : "", kLangs[i].c, kLangs[i].n);
            h += tmp;
        }
        h += std::string("</div></div><div class=\"row\"><div><b>")
           + L("İndirme Konumu", "Download Location", "Carpeta de Descargas", "موقع التنزيل")
           + "</b><div class=\"muted\">"
           + L("İndirilen dosyaların kaydedileceği sürücü", "Drive where downloaded files are saved", "Unidad donde se guardan las descargas", "القرص الذي تُحفظ فيه الملفات المنزلة")
           + "</div></div><div>";
        int dm = st ? st->settings.download_dir_mode : 0;
        ::_snprintf(tmp, sizeof(tmp) - 1,
            "<a class=\"btn %s\" href=\"vela-action://dldir?v=0\">game:\\Downloads</a>"
            "<a class=\"btn %s\" href=\"vela-action://dldir?v=1\">Hdd1:\\Downloads</a>"
            "<a class=\"btn %s\" href=\"vela-action://dldir?v=2\">Usb0:\\Downloads</a>"
            "<a class=\"btn\" href=\"vela://downloads\">%s</a>",
            dm == 0 ? "btn-acc" : "", dm == 1 ? "btn-acc" : "", dm == 2 ? "btn-acc" : "",
            L("İndirmeleri Aç", "Open Downloads", "Abrir Descargas", "فتح التنزيلات"));
        h += tmp;
        h += std::string("</div></div><div class=\"row\"><div><b>") + xc_lang_get("set_search_engine") + "</b></div><div>";
        static const char* kSe[4] = { "Google", "DuckDuckGo", "Wikipedia", "Brave" };
        for (int i = 0; i < 4; ++i) {
            ::_snprintf(tmp, sizeof(tmp) - 1, "<a class=\"btn %s\" href=\"vela-action://se?v=%d\">%s</a>",
                (st && st->settings.search_engine == i) ? "btn-acc" : "", i, kSe[i]);
            h += tmp;
        }
        h += std::string("</div></div><div class=\"row\"><div><b>")
           + L("Kontrollü Bellek Temizliği", "Controlled Memory Cleanup", "Limpieza de Memoria", "تنظيف الذاكرة المتحكم به")
           + "</b><div class=\"muted\">"
           + L("Tüm sekmeleri kapatır & RAM'i boşaltır", "Closes all tabs & frees RAM", "Cierra todas las pestañas y libera RAM", "يغلق جميع التبويبات ويفرغ الذاكرة")
           + "</div></div>"
             "<a class=\"btn btn-red\" href=\"vela-action://purge-ram\">"
           + L("Tüm Sekmeleri Kapat & RAM Boşalt", "Close All Tabs & Free RAM", "Cerrar Pestañas y Liberar RAM", "إغلاق كل التبويبات وتفريغ RAM")
           + "</a></div></div>";
    }

    h += "</div></div></body></html>";
    return h;
}

static std::string vela_build_history_html(const XcBrowserState* st)
{
    auto L = [&](const char* tr, const char* en, const char* es, const char* ar) { return vela_loc(st, tr, en, es, ar); };
    std::string h;
    h.reserve(8192);
    h += "<!doctype html><html><head><meta charset=\"utf-8\">";
    h += vela_base_css(st);
    h += "</head><body style=\"padding:24px 36px;\">";
    h += "<div style=\"display:flex;align-items:center;justify-content:space-between;margin-bottom:14px;\">"
         "<div><h1 style=\"font-size:24px;\">Vela <span class=\"acc\">" + vela_html_escape(xc_lang_get("btn_history")) + "</span></h1>"
         "<div class=\"muted\">" + std::string(L("Aktif profilin ziyaret ve arama geçmişi", "Visit and search history for the active profile", "Historial de visitas y búsquedas del perfil activo", "سجل الزيارات والبحث للملف النشط")) + "</div></div>"
         "<div><a class=\"btn\" href=\"vela://settings\">" + vela_html_escape(xc_lang_get("btn_settings")) + "</a></div></div>";
    h += "<div class=\"card\" style=\"margin-bottom:14px;\"><div style=\"font-weight:bold;margin-bottom:8px;\">"
       + std::string(L("Tarama verilerini zaman aralığına göre temizle:", "Clear browsing history by time range:", "Borrar historial por rango de tiempo:", "مسح سجل التصفح حسب النطاق الزمني:"))
       + "</div><div style=\"display:flex;flex-wrap:wrap;gap:6px;\">"
         "<a class=\"btn btn-red\" href=\"vela-action://hist-clear?r=3600\">" + std::string(L("Son 1 Saat", "Last Hour", "Última Hora", "آخر ساعة")) + "</a>"
         "<a class=\"btn btn-red\" href=\"vela-action://hist-clear?r=86400\">" + std::string(L("Son 24 Saat", "Last 24 Hours", "Últimas 24h", "آخر 24 ساعة")) + "</a>"
         "<a class=\"btn btn-red\" href=\"vela-action://hist-clear?r=604800\">" + std::string(L("Son 7 Gün", "Last 7 Days", "Últimos 7 Días", "آخر 7 أيام")) + "</a>"
         "<a class=\"btn btn-red\" href=\"vela-action://hist-clear?r=2419200\">" + std::string(L("Son 4 Hafta", "Last 4 Weeks", "Últimas 4 Semanas", "آخر 4 أسابيع")) + "</a>"
         "<a class=\"btn btn-red\" href=\"vela-action://hist-clear?r=31536000\">" + std::string(L("Son 1 Yıl", "Last Year", "Último Año", "آخر سنة")) + "</a>"
         "<a class=\"btn btn-red\" href=\"vela-action://hist-clear?r=0\">" + std::string(L("Tüm Zamanlar", "All Time", "Todo el Tiempo", "كل الأوقات")) + "</a>"
         "</div></div>";
    h += "<div class=\"card\">";
    if (!st || st->global_history_count == 0) {
        h += std::string("<div class=\"muted\" style=\"padding:18px 0;\">") + L("Henüz tarama geçmişi kaydı yok.", "No browsing history yet.", "Aún no hay historial de navegación.", "لا يوجد سجل تصفح بعد.") + "</div>";
    } else {
        const char* vis_lbl = L("ziyaret", "visits", "visitas", "زيارات");
        const char* del_lbl = L("Sil", "Delete", "Eliminar", "حذف");
        for (int i = st->global_history_count - 1; i >= 0; --i) {
            const XcHistoryEntry& e = st->global_history[i];
            char row[1024];
            ::_snprintf(row, sizeof(row) - 1,
                "<div class=\"row\"><div><a href=\"%s\"><b>%s</b></a>"
                "<div class=\"muted\">%s • %u %s</div></div>"
                "<a class=\"btn btn-red\" href=\"vela-action://hist-del?i=%d\">%s</a></div>",
                vela_html_escape(e.url).c_str(), vela_html_escape(e.title).c_str(),
                vela_html_escape(e.url).c_str(), e.visit_count, vis_lbl, i, del_lbl);
            row[sizeof(row) - 1] = 0;
            h += row;
        }
    }
    h += "</div></body></html>";
    return h;
}

static std::string vela_build_unsafe_html(const XcBrowserState* st)
{
    auto L = [&](const char* tr, const char* en, const char* es, const char* ar) { return vela_loc(st, tr, en, es, ar); };
    std::string h;
    h.reserve(4096);
    h += "<!doctype html><html><head><meta charset=\"utf-8\">";
    h += vela_base_css(st);
    h += "</head><body style=\"display:flex;align-items:center;justify-content:center;padding:40px;\">"
         "<div class=\"card\" style=\"max-width:680px;border-color:#f43f5e;padding:32px;\">"
         "<div style=\"font-size:34px;color:#f43f5e;font-weight:bold;margin-bottom:10px;\">! "
      + std::string(L("Bu bağlantı güvenli değil", "This connection is not secure", "Esta conexión no es segura", "هذا الاتصال غير آمن"))
      + "</div><p style=\"font-size:15px;margin-bottom:14px;\">"
      + std::string(L("VelaBrowser, şifrelenmemiş veya sertifikası doğrulanamayan bir siteye girmeye çalıştığınızı tespit etti:",
                      "VelaBrowser detected an attempt to open an unencrypted site or one with an unverified certificate:",
                      "VelaBrowser detectó un intento de abrir un sitio sin cifrar o con certificado no verificado:",
                      "اكتشف VelaBrowser محاولة فتح موقع غير مشفر أو بشهادة غير موثقة:"))
      + "</p><div style=\"padding:12px 16px;border-radius:10px;background:rgba(244,63,94,0.12);border:1px solid #f43f5e;margin-bottom:14px;word-break:break-all;\"><b>";
    h += vela_html_escape(st ? st->pending_unsafe_url : "");
    h += std::string("</b></div><div class=\"muted\" style=\"margin-bottom:22px;\">") + L("Sebep", "Reason", "Motivo", "السبب") + ": ";
    h += vela_html_escape(st && st->pending_unsafe_reason[0] ? st->pending_unsafe_reason : xc_lang_get("unsafe_reason_http"));
    h += "</div><div>"
         "<a class=\"btn btn-acc\" href=\"vela-action://unsafe-back\">"
      + std::string(L("Güvenli Alana Dön (Geri)", "Go Back to Safety", "Volver a un Sitio Seguro", "العودة إلى الأمان"))
      + "</a><a class=\"btn btn-red\" href=\"vela-action://unsafe-proceed\">"
      + std::string(L("Riski Kabul Edip Devam Et", "Accept Risk and Continue", "Aceptar el Riesgo y Continuar", "قبول المخاطرة والمتابعة"))
      + "</a></div></div></body></html>";
    return h;
}

static std::string vela_build_downloads_html(const XcBrowserState* st)
{
    auto L = [&](const char* tr, const char* en, const char* es, const char* ar) { return vela_loc(st, tr, en, es, ar); };
    char cur_dir[128] = "game:\\Downloads";
    if (st) xc_download_dir_path(st, cur_dir, sizeof(cur_dir));
    int dm = st ? st->settings.download_dir_mode : 0;

    std::string h;
    h.reserve(8192);
    h += "<!doctype html><html><head><meta charset=\"utf-8\">";
    h += vela_base_css(st);
    h += "</head><body style=\"padding:24px 36px;\">";
    h += "<div style=\"display:flex;align-items:center;justify-content:space-between;margin-bottom:18px;\">"
         "<div><h1 style=\"font-size:24px;\">Vela <span class=\"acc\">" + vela_html_escape(xc_lang_get("btn_downloads")) + "</span></h1>"
         "<div class=\"muted\">" + std::string(L("Aktif indirme klasörü", "Active download folder", "Carpeta de descargas activa", "مجلد التنزيلات النشط")) + ": <b>" + vela_html_escape(cur_dir) + "</b></div></div>"
         "<div><a class=\"btn\" href=\"vela://settings\">" + vela_html_escape(xc_lang_get("btn_settings")) + "</a>"
         "<a class=\"btn btn-red\" href=\"vela-action://dl-clear\">" + std::string(L("Listeyi Temizle", "Clear List", "Limpiar Lista", "مسح القائمة")) + "</a></div></div>";

    char loc[640];
    ::_snprintf(loc, sizeof(loc) - 1,
        "<div class=\"card\"><div class=\"row\"><div><b>%s</b><div class=\"muted\">%s</div></div><div>"
        "<a class=\"btn %s\" href=\"vela-action://dldir?v=0\">game:\\Downloads</a>"
        "<a class=\"btn %s\" href=\"vela-action://dldir?v=1\">Hdd1:\\Downloads</a>"
        "<a class=\"btn %s\" href=\"vela-action://dldir?v=2\">Usb0:\\Downloads</a>"
        "</div></div></div>",
        L("İndirme Konumu", "Download Location", "Carpeta de Descargas", "موقع التنزيل"),
        L("FATX 42 karakter dosya adı koruması aktif", "FATX 42-char filename protection active", "Protección de nombres FATX de 42 caracteres activa", "حماية أسماء ملفات FATX (42 حرفاً) مفعّلة"),
        dm == 0 ? "btn-acc" : "", dm == 1 ? "btn-acc" : "", dm == 2 ? "btn-acc" : "");
    h += loc;

    h += "<div class=\"card\">";
    if (!st || st->download_count == 0) {
        h += std::string("<div class=\"muted\" style=\"padding:18px 0;\">")
           + L("Henüz indirilen dosya yok. Bir .zip, .pdf, .mp3, .mp4 veya dosya linkine tıkladığınızda otomatik buraya kaydedilir.",
               "No downloaded files yet. Clicking a .zip, .pdf, .mp3, .mp4 or file link will save it here automatically.",
               "Aún no hay descargas. Al hacer clic en un enlace .zip, .pdf, .mp3 o .mp4 se guardará aquí automáticamente.",
               "لا توجد تنزيلات بعد. عند النقر على رابط ملف (.zip أو .pdf أو .mp3 أو .mp4) سيُحفظ هنا تلقائياً.")
           + "</div>";
    } else {
        const char* st_done = L("Tamamlandı", "Completed", "Completado", "مكتمل");
        const char* st_dl   = L("İndiriliyor...", "Downloading...", "Descargando...", "جارٍ التنزيل...");
        const char* st_can  = L("İptal", "Cancelled", "Cancelado", "ملغى");
        const char* st_fail = L("Başarısız", "Failed", "Fallido", "فشل");
        const char* del_lbl = L("Sil", "Delete", "Eliminar", "حذف");
        for (int i = st->download_count - 1; i >= 0; --i) {
            const XcDownloadEntry& d = st->downloads[i];
            const char* st_txt = (d.status == 1) ? st_done : (d.status == 0 ? st_dl : (d.status == 3 ? st_can : st_fail));
            char row[1024];
            ::_snprintf(row, sizeof(row) - 1,
                "<div class=\"row\"><div><b>%s</b> <span class=\"acc\">[%s]</span>"
                "<div class=\"muted\">%s • %.1f KB</div></div>"
                "<a class=\"btn btn-red\" href=\"vela-action://dl-del?i=%d\">%s</a></div>",
                vela_html_escape(d.filename).c_str(), st_txt,
                vela_html_escape(d.dest_path).c_str(), (double)d.done_bytes / 1024.0, i, del_lbl);
            row[sizeof(row) - 1] = 0;
            h += row;
        }
    }
    h += "</div></body></html>";
    return h;
}
