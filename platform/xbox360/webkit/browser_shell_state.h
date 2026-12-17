#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define XC_MAX_TABS 12
#define XC_MAX_HISTORY 16
#define XC_URL_MAX 512
#define XC_TITLE_MAX 96
#define XC_MAX_LANGS 12
#define XC_MAX_PROFILES 6
#define XC_MAX_GLOBAL_HISTORY 128
#define XC_MAX_SUGGESTIONS 6
#define XC_MAX_CLIPBOARD 15
#define XC_MAX_SITE_PERMS 32
#define XC_MAX_AUTOFILL 48
#define XC_MAX_DOWNLOADS 32
#define XC_MAX_BOOKMARKS 20
#define XC_MAX_DISMISSED_SHORTCUTS 16

typedef enum {
    XC_SEARCH_GOOGLE = 0,
    XC_SEARCH_DUCKDUCKGO = 1,
    XC_SEARCH_WIKIPEDIA = 2,
    XC_SEARCH_BRAVE = 3,
    XC_SEARCH_COUNT = 4
} XcSearchEngine;

typedef enum {
    XC_ACCENT_CYAN = 0,
    XC_ACCENT_INDIGO = 1,
    XC_ACCENT_EMERALD = 2,
    XC_ACCENT_ROSE = 3,
    XC_ACCENT_AMBER = 4,
    XC_ACCENT_VIOLET = 5,
    XC_ACCENT_COUNT = 6
} XcAccentColor;

typedef enum {
    XC_WALLPAPER_NEBULA = 0,
    XC_WALLPAPER_MINIMAL = 1,
    XC_WALLPAPER_DAYLIGHT = 2,
    XC_WALLPAPER_MIDNIGHT = 3,
    XC_WALLPAPER_CUSTOM = 4,
    XC_WALLPAPER_COUNT = 5
} XcWallpaperKind;

typedef enum {
    XC_CURSOR_VELA_MODERN = 0,
    XC_CURSOR_XBOX_ORB = 1,
    XC_CURSOR_GLASS_TRI = 2,
    XC_CURSOR_CROSSHAIR = 3,
    XC_CURSOR_CLASSIC = 4,
    XC_CURSOR_COMET = 5,
    XC_CURSOR_COUNT = 6
} XcCursorStyle;

typedef enum {
    XC_3P_COOKIES_ALLOW = 0,
    XC_3P_COOKIES_BLOCK = 1,
    XC_3P_COOKIES_BLOCK_ALL = 2
} XcThirdPartyCookiePolicy;

typedef enum {
    XC_AUTOFILL_PASSWORD = 0,
    XC_AUTOFILL_CARD = 1,
    XC_AUTOFILL_ADDRESS = 2
} XcAutofillKind;

typedef enum {
    XC_CTX_COPY = 0,
    XC_CTX_PASTE = 1,
    XC_CTX_SELECT_ALL = 2,
    XC_CTX_OPEN_NEW_TAB = 3,
    XC_CTX_COPY_LINK = 4,
    XC_CTX_RELOAD = 5,
    XC_CTX_COUNT = 6
} XcContextAction;

typedef struct {
    char url[XC_URL_MAX];
    char title[XC_TITLE_MAX];
    char history[XC_MAX_HISTORY][XC_URL_MAX];
    int history_count;
    int history_index;
    int scroll_y;
    int suspended; /* 0 = active in WebCore RAM, 1 = hibernated (metadata only) */
    int incognito; /* 1 = Private/Incognito tab (no history saved, purple UI) */
} XcTabEntry;

typedef struct {
    char lang_code[16];          /* "tr", "en", "es" */
    int search_engine;           /* XcSearchEngine */
    int javascript_enabled;      /* 1 = on, 0 = off */
    int fullscreen;              /* 1 = fullscreen 1280x720, 0 = chrome visible */
    int mobile_ua;               /* 0 = Desktop Chrome UA, 1 = Mobile Chrome UA */
    char home_url[XC_URL_MAX];   /* default "about:home" */

    /* Phase 7A–7F modern customization & privacy settings */
    int theme_light;             /* 0 = Dark (Deep Space), 1 = Light (Daylight) */
    int accent_index;            /* 0..5 (XcAccentColor) */
    int bar_position;            /* 0 = Top, 1 = Bottom */
    int zoom_pct;                /* 75..200 (default 100) */
    int ui_scale_pct;            /* 85..135 (default 100) */
    int wallpaper_index;         /* 0..4 (XcWallpaperKind) */
    int cursor_style;            /* 0..5 (XcCursorStyle) */
    int cursor_size;             /* 0 = Small (75%), 1 = Normal (100%), 2 = Large (135%) */
    int cursor_color;            /* 0 = Auto, 1 = Accent, 2 = White, 3 = Black */
    int third_party_cookies;     /* XcThirdPartyCookiePolicy (default 1 = Block 3rd-Party) */
    int warn_insecure_http;      /* 1 = Warn on HTTP / invalid TLS, 0 = Off */
    int show_toolbar_ram;        /* 1 = Show Close All & RAM button */
    char active_profile_id[32];  /* default "default" */

    /* Phase 8 (Downloads & Vela Shields) */
    int download_dir_mode;       /* 0 = game:\Downloads, 1 = Hdd1:\Downloads, 2 = Usb0:\Downloads */
    int shields_level;           /* 0 = Off, 1 = Standard (default), 2 = Aggressive */
    int shields_cosmetic;        /* 1 = Hide ad boxes with CSS */
    int shields_scriptlets;      /* 1 = Anti-adblock scriptlets */
    int shields_annoyances;      /* 1 = Hide cookie/social banners */
    int shields_strip_utm;       /* 1 = Strip utm, fbclid, gclid from URLs */
    int shields_https_upgrade;   /* 0 = Off, 1 = Standard, 2 = Strict */
    int shields_fingerprint;     /* 0 = Off, 1 = Standard, 2 = Strict */

    /* Phase 9 (Bookmarks bar, Dynamic home shortcuts, Custom PNG wallpaper) */
    int show_bookmarks_bar;      /* 1 = Show bookmarks bar below toolbar when bookmarks exist */
    int show_home_shortcuts;     /* 1 = Show shortcut tiles on about:home, 0 = Hidden */
    char custom_wallpaper_path[256]; /* Optional PNG path, e.g. game:\wallpaper.png */

    /* Stage 8 (User-space DPI Bypass [DoH + TLS SNI Split] & VPN/Proxy) */
    int dpi_bypass;              /* 0 = Off, 1 = On (DoH + TLS ClientHello SNI fragmentation) */
    char doh_url[128];           /* default "https://1.1.1.1/dns-query" */
    char proxy_url[160];         /* Optional SOCKS5h/HTTP/HTTPS proxy URL */

    /* Stage 11 (Userscripts, WireGuard/WARP, Xenos GPU YUV Video) */
    int userscripts_enabled;     /* 1 = Run game:\userscripts\*.js on matching pages */
    int wireguard_enabled;       /* 1 = Enable WireGuard / Cloudflare WARP tunnel from wireguard.conf */
    int gpu_video_accel;         /* 1 = Use Xenos D3D9 SM3.0 YUV420->RGB GPU pixel shader */
} XcBrowserSettings;

typedef struct {
    char code[16];
    char display_name[48];
} XcLangInfo;

typedef struct {
    char id[32];
    char name[48];
    int color_index;
} XcProfileInfo;

typedef struct {
    char url[XC_URL_MAX];
    char title[XC_TITLE_MAX];
    unsigned visit_count;
    unsigned last_visit_sec;
} XcHistoryEntry;

typedef struct {
    char url[XC_URL_MAX];
    char title[XC_TITLE_MAX];
    int is_search;
} XcOmniboxSuggestion;

typedef struct {
    char host[128];
    int js_allow;          /* -1 = default, 0 = block, 1 = allow */
    int cookies_allow;     /* -1 = default, 0 = block, 1 = allow */
    int third_party_allow; /* -1 = default, 0 = block, 1 = allow */
    int clipboard_allow;   /* -1 = default, 0 = block, 1 = allow */
    int popups_allow;      /* -1 = default, 0 = block, 1 = allow */
    int media_allow;       /* -1 = default, 0 = block, 1 = allow (legacy) */
    int camera_allow;      /* -1 = ask, 0 = block, 1 = allow */
    int mic_allow;         /* -1 = ask, 0 = block, 1 = allow */
    int geo_allow;         /* -1 = ask, 0 = block, 1 = allow */
    int shields_override;  /* -1 = default, 0 = Off, 1 = Standard, 2 = Aggressive */
} XcSitePerm;

typedef struct {
    char url[XC_URL_MAX];
    char filename[64];
    char dest_path[256];
    unsigned done_bytes;
    unsigned total_bytes;
    int status;            /* 0 = active, 1 = done, 2 = failed, 3 = cancelled */
} XcDownloadEntry;

typedef struct {
    char url[XC_URL_MAX];
    char title[XC_TITLE_MAX];
} XcBookmarkEntry;

typedef struct {
    int kind;              /* XcAutofillKind */
    char domain[128];
    char label[64];
    char field1[128];      /* username / cardholder / full name */
    char field2[128];      /* password / card number / street address */
    char field3[64];       /* note / expiry / city+zip */
} XcAutofillEntry;

typedef struct {
    XcTabEntry tabs[XC_MAX_TABS];
    int tab_count;
    int active_tab;

    XcBrowserSettings settings;
    int settings_open;           /* Legacy quick drawer (0 when using vela://settings) */
    int settings_focus;
    int toolbar_focus;

    float cursor_x;
    float cursor_y;
    unsigned free_ram_mb;
    char status_notice[128];
    unsigned status_notice_until_ms;
    int content_height;
    int scrollbar_dragging;

    XcLangInfo available_langs[XC_MAX_LANGS];
    int available_lang_count;

    /* Profiles */
    XcProfileInfo profiles[XC_MAX_PROFILES];
    int profile_count;
    int active_profile_index;

    /* Global browsing & search history (per profile) */
    XcHistoryEntry global_history[XC_MAX_GLOBAL_HISTORY];
    int global_history_count;

    /* Omnibox suggestions dropdown */
    int omnibox_open;
    int omnibox_focus;
    char omnibox_query[256];
    XcOmniboxSuggestion suggestions[XC_MAX_SUGGESTIONS];
    int suggestion_count;

    /* Clipboard history tray */
    int clipboard_open;
    char clipboard_items[XC_MAX_CLIPBOARD][256];
    int clipboard_count;

    /* Floating context menu */
    int context_open;
    float context_x;
    float context_y;
    int context_focus;
    char context_link_url[XC_URL_MAX];
    char context_selected_text[256];

    /* Per-site permissions */
    XcSitePerm site_perms[XC_MAX_SITE_PERMS];
    int site_perm_count;

    /* Autofill vault */
    XcAutofillEntry autofill[XC_MAX_AUTOFILL];
    int autofill_count;

    /* Security state of current active page: 0=internal, 1=https secure, 2=http/insecure */
    int page_security;
    char unsafe_bypass_host[128];
    char pending_unsafe_url[XC_URL_MAX];
    char pending_unsafe_reason[128];
    int settings_section;        /* 0..6 active tab inside vela://settings */

    /* Vela Shields live panel & counter */
    int shields_open;
    unsigned shields_blocked_count;

    /* Interactive Permission Prompt (Camera / Mic / Location) */
    int perm_prompt_open;
    int perm_prompt_kind;        /* 0=Camera, 1=Mic, 2=Camera+Mic, 3=Location */
    char perm_prompt_host[128];
    int hw_cam_active;
    int hw_mic_active;

    /* File Download Manager */
    XcDownloadEntry downloads[XC_MAX_DOWNLOADS];
    int download_count;
    int active_download_pct;     /* -1 if none, 0..100 if active */

    /* Bookmarks bar & dismissed home shortcuts (per profile) */
    XcBookmarkEntry bookmarks[XC_MAX_BOOKMARKS];
    int bookmark_count;
    char dismissed_shortcuts[XC_MAX_DISMISSED_SHORTCUTS][128];
    int dismissed_shortcut_count;
} XcBrowserState;

/* Initialize default state (loads profiles, active profile settings/history/perms/autofill & lang pack) */
void xc_browser_state_init(XcBrowserState* st, const char* lang_dir, const char* settings_path);

/* Language pack API (key=value UTF-8 files in game:\lang\<code>.lang) */
int xc_lang_load(const char* lang_dir, const char* code);
const char* xc_lang_get(const char* key);
void xc_lang_cycle(XcBrowserState* st, const char* lang_dir);

/* Smart omnibox: URL vs Google/DuckDuckGo/Wikipedia search + vela:// internal pages */
void xc_omnibox_resolve(const char* input, int search_engine, char* out_url, size_t out_cap);
void xc_omnibox_update_suggestions(XcBrowserState* st, const char* query);

/* Tab management (strictly 1 active tab in RAM; all others suspended=1) */
int xc_tab_new(XcBrowserState* st, const char* url, const char* title);
int xc_tab_new_incognito(XcBrowserState* st, const char* url, const char* title);
int xc_tab_is_incognito(const XcBrowserState* st);
int xc_tab_switch(XcBrowserState* st, int index);
int xc_tab_close(XcBrowserState* st, int index);
void xc_tab_close_all_to_home(XcBrowserState* st);
void xc_tab_navigate(XcBrowserState* st, const char* raw_input_or_url);
int xc_tab_can_back(const XcBrowserState* st);
int xc_tab_can_forward(const XcBrowserState* st);
int xc_tab_go_back(XcBrowserState* st);
int xc_tab_go_forward(XcBrowserState* st);
void xc_tab_set_title(XcBrowserState* st, const char* title);

/* Settings & legacy storage persistence */
int xc_settings_save(const XcBrowserSettings* s, const char* path);
int xc_settings_load(XcBrowserSettings* s, const char* path);
int xc_storage_set(const char* path, const char* origin, const char* key, const char* value);
int xc_storage_get(const char* path, const char* origin, const char* key, char* out_val, size_t out_cap);
int xc_storage_clear_all(const char* path);

/* Profile management */
void xc_profile_file_path(const XcBrowserState* st, const char* filename, char* out_path, size_t out_cap);
int xc_profile_create(XcBrowserState* st, const char* name, int color_index);
int xc_profile_switch(XcBrowserState* st, const char* profile_id, const char* lang_dir);
int xc_profile_delete(XcBrowserState* st, const char* profile_id, const char* lang_dir);
void xc_profile_save_all(const XcBrowserState* st);

/* Global history */
void xc_history_add(XcBrowserState* st, const char* url, const char* title);
void xc_history_delete(XcBrowserState* st, int index);
void xc_history_clear(XcBrowserState* st);
void xc_history_clear_since(XcBrowserState* st, unsigned max_age_sec);

/* Bookmarks & Home shortcuts */
int xc_bookmark_find(const XcBrowserState* st, const char* url);
int xc_bookmark_toggle(XcBrowserState* st, const char* url, const char* title);
void xc_bookmark_delete(XcBrowserState* st, int index);
int xc_shortcut_is_dismissed(const XcBrowserState* st, const char* host);
void xc_shortcut_dismiss(XcBrowserState* st, const char* host);
void xc_shortcut_reset_dismissed(XcBrowserState* st);

/* Clipboard manager */
void xc_clipboard_push(XcBrowserState* st, const char* text);
const char* xc_clipboard_latest(const XcBrowserState* st);
void xc_clipboard_clear(XcBrowserState* st);

/* Per-site permissions */
const XcSitePerm* xc_perm_find(const XcBrowserState* st, const char* host);
void xc_perm_set(XcBrowserState* st, const char* host, int js, int cookies, int third_party, int clip, int popups, int media);
void xc_perm_set_hw(XcBrowserState* st, const char* host, int camera, int mic, int geo, int shields_ov);
void xc_perm_delete(XcBrowserState* st, int index);
void xc_extract_host(const char* url, char* out_host, size_t out_cap);

/* Download manager helpers */
void xc_sanitize_fatx_filename(const char* raw_name, char* out_name, size_t out_cap);
void xc_download_dir_path(const XcBrowserState* st, char* out_dir, size_t out_cap);
int xc_download_add(XcBrowserState* st, const char* url, const char* filename, const char* dest_path);
void xc_download_update(XcBrowserState* st, int idx, unsigned done_bytes, unsigned total_bytes, int status);
void xc_download_delete(XcBrowserState* st, int idx);
void xc_download_clear(XcBrowserState* st);

/* Autofill vault (passwords, cards, addresses) */
int xc_autofill_add(XcBrowserState* st, int kind, const char* domain, const char* label,
                    const char* f1, const char* f2, const char* f3);
void xc_autofill_delete(XcBrowserState* st, int index);
void xc_autofill_clear(XcBrowserState* st);

#ifdef __cplusplus
}
#endif
