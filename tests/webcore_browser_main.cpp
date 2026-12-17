#include <xtl.h>
#include <d3dx9.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <malloc.h>
#include <signal.h>
#include <rtcapi.h>
#pragma intrinsic(_ReturnAddress)
#include "webcore_browser_bridge.h"
#include "xbox_cookie_jar.h"
#include "xbox_storage_provider.h"
#include "xbox_web_apis_bridge.h"
#include "xbox_d3d9_webgl.h"
#include "xbox_media_capture.h"
#include "thread_api.h"
#include "process_api.h"

/* Set to 1 to re-enable interactive WebCore mousemove/hover and 60 FPS GPU chrome hover highlights */
#define XC_ENABLE_HOVER 0

static volatile LONG g_ready = 0;
static volatile LONG g_has_frame = 0;
static volatile LONG g_failures = 0;
static CRITICAL_SECTION g_log_lock;
static CRITICAL_SECTION g_frame_lock;
static CRITICAL_SECTION g_state_lock;
static CRITICAL_SECTION g_cmd_lock;
static unsigned char* g_frame_pixels = NULL;
static unsigned char* g_worker_pixels = NULL;
static unsigned char g_cursor_rgba[64 * 64 * 4];
static int g_cursor_hot_x = 4;
static int g_cursor_hot_y = 3;
static int g_worker_cur_sig = -1;
static volatile LONG g_cursor_tex_dirty = 0;
static XcBrowserState g_state;
static XcBrowserState g_ui_state;
static volatile LONG g_need_render = 0;
static volatile LONG g_loading = 1;
static DWORD g_boot_tick = 0;
static float g_cursor_x = 640.0f;
static float g_cursor_y = 360.0f;
static char g_osk_prefill[XC_URL_MAX];

static const int kWidth = 1280;
static const int kHeight = 720;
static const int kStride = kWidth * 4;

extern "C" void* xc_runtime_aligned_alloc(unsigned n, unsigned a) { return _aligned_malloc(n ? n : 1, a); }
extern "C" void xc_runtime_aligned_free(void* p) { _aligned_free(p); }
extern "C" void xc_https_set_mobile_ua(int mobile);
extern "C" void xc_https_clear_cookies(void);
extern "C" long long xc_runtime_clock_ns(int steady)
{
    if (steady) {
        LARGE_INTEGER value, freq;
        QueryPerformanceCounter(&value);
        QueryPerformanceFrequency(&freq);
        return (value.QuadPart / freq.QuadPart) * 1000000000LL
            + (value.QuadPart % freq.QuadPart) * 1000000000LL / freq.QuadPart;
    }
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    unsigned __int64 ticks = ((unsigned __int64)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    return ((long long)ticks - 116444736000000000LL) * 100;
}

static unsigned query_free_ram_mb();

static FILE* g_log_fp = NULL;
static DWORD g_log_last_flush_ms = 0;

static void log_line(const char* text)
{
    if (!text) return;
    EnterCriticalSection(&g_log_lock);
    DWORD now = GetTickCount();
    DWORD elapsed = g_boot_tick ? (now - g_boot_tick) : 0;
    unsigned ram = query_free_ram_mb();
    bool raw_gate = (strncmp(text, "START ", 6) == 0 || strncmp(text, "COMPLETE ", 9) == 0 ||
                     strncmp(text, "test-", 5) == 0 || strncmp(text, "frame-dump ", 11) == 0 ||
                     strncmp(text, "icu-data ", 9) == 0 || strncmp(text, "xbox-font-provider ", 19) == 0 ||
                     strncmp(text, "browser-engine ", 15) == 0);
    char stamped[4200];
    const char* out_ptr = text;
    if (!raw_gate) {
        _snprintf(stamped, sizeof(stamped) - 1, "[+%06lums | RAM=%uMB] %s",
            (unsigned long)elapsed, ram, text);
        stamped[sizeof(stamped) - 1] = 0;
        out_ptr = stamped;
    }
    OutputDebugStringA(out_ptr);
    if (!g_log_fp)
        g_log_fp = fopen("game:\\vela.log", "ab");
    if (g_log_fp) {
        fputs(out_ptr, g_log_fp);
        bool urgent = raw_gate || strstr(text, "EXCEPTION") != NULL || strstr(text, "SIGABRT") != NULL ||
                      strstr(text, "WATCHDOG") != NULL || strstr(text, "FAIL") != NULL;
        if (urgent || (now - g_log_last_flush_ms) >= 500u) {
            fflush(g_log_fp);
            g_log_last_flush_ms = now;
        }
    }
    LeaveCriticalSection(&g_log_lock);
}

extern "C" void xc_runtime_log(const char* name, unsigned pass, unsigned failures)
{
    char line[256];
    _snprintf(line, sizeof(line) - 1, "runtime-%s pass=%u failures=%u\r\n", name ? name : "?", pass, failures);
    line[sizeof(line) - 1] = 0;
    log_line(line);
}

static unsigned char* read_entire_file(const char* path, unsigned* out_size)
{
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 16 * 1024 * 1024) { fclose(f); return NULL; }
    unsigned char* buf = (unsigned char*)malloc((size_t)sz);
    if (!buf) { fclose(f); return NULL; }
    *out_size = (unsigned)fread(buf, 1, (size_t)sz, f);
    fclose(f);
    return buf;
}

static unsigned query_free_ram_mb()
{
    MEMORYSTATUS ms;
    ZeroMemory(&ms, sizeof(ms));
    ms.dwLength = sizeof(ms);
    GlobalMemoryStatus(&ms);
    return (unsigned)(ms.dwAvailPhys / (1024u * 1024u));
}

static void publish_ui_state()
{
    /* Render Cairo cursor texture exclusively on Core 1 so Core 0 NEVER touches Cairo concurrently! */
    int sig = (g_state.settings.cursor_style) | (g_state.settings.cursor_size << 4)
            | (g_state.settings.cursor_color << 7) | (g_state.settings.theme_light << 10)
            | (g_state.settings.accent_index << 11);
    static unsigned char tmp_cur[64 * 64 * 4];
    int hx = g_cursor_hot_x, hy = g_cursor_hot_y;
    bool cur_updated = false;
    if (sig != g_worker_cur_sig) {
        g_worker_cur_sig = sig;
        xc_chrome_render_cursor_rgba(&g_state, tmp_cur, &hx, &hy);
        cur_updated = true;
    }
    EnterCriticalSection(&g_state_lock);
    memcpy(&g_ui_state, &g_state, sizeof(XcBrowserState));
    if (cur_updated) {
        memcpy(g_cursor_rgba, tmp_cur, sizeof(g_cursor_rgba));
        g_cursor_hot_x = hx;
        g_cursor_hot_y = hy;
        InterlockedExchange(&g_cursor_tex_dirty, 1);
    }
    LeaveCriticalSection(&g_state_lock);
}

static void render_and_swap_frame()
{
    if (!g_worker_pixels) return;
    /* Render completely lock-free on Core 1 into private backbuffer, then swap pointer in <1us! */
    xc_browser_engine_render_frame(&g_state, g_worker_pixels, kWidth, kHeight, kStride);
    EnterCriticalSection(&g_frame_lock);
    unsigned char* tmp = g_frame_pixels;
    g_frame_pixels = g_worker_pixels;
    g_worker_pixels = tmp;
    LeaveCriticalSection(&g_frame_lock);
}

static volatile LONG g_worker_hb_ms = 0;
static volatile LONG g_worker_cmd_kind = 0;
static DWORD g_last_watchdog_log_ms = 0;

// Thread-safe FIFO command queue from Core 0 (D3D9/XInput) -> Core 1 (WebCore worker)
// Core 1 is the sole mutator of g_state so tab/page mutations never race with WebCore!
enum BrowserCmdKind {
    CMD_NONE = 0,
    CMD_RENDER = 1,
    CMD_LOAD_ACTIVE = 2,
    CMD_SCROLL = 3,
    CMD_CLICK_VP = 4,
    CMD_APPLY_SETTINGS = 5,
    CMD_SUBMIT_INPUT = 6,
    CMD_CLOSE_ALL_PURGE = 7,
    CMD_INSPECT_CONTEXT = 8,
    CMD_CONTEXT_ACTION = 9,
    CMD_SCROLL_TO = 10,
    CMD_TAB_NEW = 11,
    CMD_TAB_CLOSE = 12,
    CMD_TAB_SWITCH = 13,
    CMD_TAB_STEP = 14,
    CMD_NAVIGATE = 15,
    CMD_GO_BACK = 16,
    CMD_GO_FORWARD = 17,
    CMD_UI_ACTION = 18,
    CMD_MOUSE_MOVE = 19
};

enum UiActionKind {
    UIA_CLOSE_POPUPS = 0,
    UIA_TOGGLE_OMNIBOX = 1,
    UIA_TOGGLE_SHIELDS = 2,
    UIA_TOGGLE_CLIPBOARD = 3,
    UIA_TOGGLE_FULLSCREEN = 4,
    UIA_CLIPBOARD_CLEAR = 5,
    UIA_ZOOM_CYCLE = 6,
    UIA_PERM_DECISION = 7,
    UIA_SHIELD_LEVEL = 8,
    UIA_SET_HOME_URL = 9,
    UIA_CLEAR_NOTICE = 10,
    UIA_B_DISMISS = 11,
    UIA_CLOSE_OMNIBOX = 12,
    UIA_TOGGLE_BOOKMARK = 13,
    UIA_TRANSLATE_PAGE = 14,
    UIA_SET_PROXY_URL = 15
};

struct BrowserCmd {
    LONG kind;
    LONG a1;
    LONG a2;
    char text[XC_URL_MAX];
};

static const int kCmdQueueCap = 16;
static BrowserCmd g_cmd_q[kCmdQueueCap];
static int g_cmd_head = 0;
static int g_cmd_tail = 0;
static int g_cmd_count = 0;
static volatile LONG g_want_osk = 0;

static void post_cmd(LONG kind, LONG a1 = 0, LONG a2 = 0, const char* text = NULL, bool cancel_active = false)
{
    bool is_nav_interrupt = (cancel_active || kind == CMD_LOAD_ACTIVE || kind == CMD_TAB_NEW ||
        kind == CMD_TAB_SWITCH || kind == CMD_TAB_STEP || kind == CMD_NAVIGATE ||
        kind == CMD_GO_BACK || kind == CMD_GO_FORWARD || kind == CMD_CLOSE_ALL_PURGE);
    if (is_nav_interrupt) {
        xc_browser_engine_cancel_load();
        InterlockedExchange(&g_loading, 1);
    }
    EnterCriticalSection(&g_cmd_lock);
    // When cancelling/switching/closing active tab or opening a new tab, drop stale UI/scroll/render
    // commands so the new navigation/tab command runs immediately on Core 1 with zero queue lag.
    if (is_nav_interrupt && g_cmd_count > 0) {
        BrowserCmd kept[kCmdQueueCap];
        int kept_n = 0;
        for (int i = 0; i < g_cmd_count; ++i) {
            const BrowserCmd& c = g_cmd_q[(g_cmd_head + i) % kCmdQueueCap];
            if (c.kind == CMD_SCROLL || c.kind == CMD_SCROLL_TO || c.kind == CMD_MOUSE_MOVE ||
                c.kind == CMD_RENDER || c.kind == CMD_CLICK_VP || c.kind == CMD_LOAD_ACTIVE)
                continue;
            kept[kept_n++] = c;
        }
        g_cmd_head = 0;
        g_cmd_tail = kept_n % kCmdQueueCap;
        g_cmd_count = kept_n;
        for (int i = 0; i < kept_n; ++i)
            g_cmd_q[i] = kept[i];
    }
    // Coalesce consecutive scroll / scroll_to / render commands so rapid stick input stays snappy
    if (g_cmd_count > 0) {
        int last_idx = (g_cmd_tail + kCmdQueueCap - 1) % kCmdQueueCap;
        if (kind == CMD_SCROLL && g_cmd_q[last_idx].kind == CMD_SCROLL) {
            g_cmd_q[last_idx].a1 += a1;
            g_cmd_q[last_idx].a2 += a2;
            LeaveCriticalSection(&g_cmd_lock);
            return;
        }
        if (kind == CMD_SCROLL_TO && g_cmd_q[last_idx].kind == CMD_SCROLL_TO) {
            g_cmd_q[last_idx].a1 = a1;
            LeaveCriticalSection(&g_cmd_lock);
            return;
        }
        if (kind == CMD_RENDER && g_cmd_q[last_idx].kind == CMD_RENDER) {
            LeaveCriticalSection(&g_cmd_lock);
            return;
        }
        if (kind == CMD_MOUSE_MOVE && g_cmd_q[last_idx].kind == CMD_MOUSE_MOVE) {
            g_cmd_q[last_idx].a1 = a1;
            g_cmd_q[last_idx].a2 = a2;
            LeaveCriticalSection(&g_cmd_lock);
            return;
        }
        if (kind == CMD_NAVIGATE && g_cmd_q[last_idx].kind == CMD_NAVIGATE &&
            g_cmd_q[last_idx].a1 == a1 && text && strcmp(g_cmd_q[last_idx].text, text) == 0) {
            LeaveCriticalSection(&g_cmd_lock);
            return;
        }
        if (kind == CMD_LOAD_ACTIVE && g_cmd_q[last_idx].kind == CMD_LOAD_ACTIVE) {
            LeaveCriticalSection(&g_cmd_lock);
            return;
        }
    }
    if (g_cmd_count >= kCmdQueueCap) {
        // Drop oldest scroll/render command if queue is full, otherwise overwrite oldest
        g_cmd_head = (g_cmd_head + 1) % kCmdQueueCap;
        --g_cmd_count;
    }
    BrowserCmd* slot = &g_cmd_q[g_cmd_tail];
    slot->kind = kind;
    slot->a1 = a1;
    slot->a2 = a2;
    if (text) {
        _snprintf(slot->text, sizeof(slot->text) - 1, "%s", text);
        slot->text[sizeof(slot->text) - 1] = 0;
    } else {
        slot->text[0] = 0;
    }
    g_cmd_tail = (g_cmd_tail + 1) % kCmdQueueCap;
    ++g_cmd_count;
    LeaveCriticalSection(&g_cmd_lock);
}

static bool pop_cmd(BrowserCmd* out)
{
    EnterCriticalSection(&g_cmd_lock);
    if (g_cmd_count == 0) {
        LeaveCriticalSection(&g_cmd_lock);
        return false;
    }
    *out = g_cmd_q[g_cmd_head];
    g_cmd_head = (g_cmd_head + 1) % kCmdQueueCap;
    --g_cmd_count;
    LeaveCriticalSection(&g_cmd_lock);
    return true;
}

static void on_early_first_paint(void)
{
    if (!g_worker_pixels) return;
    g_state.cursor_x = g_cursor_x;
    g_state.cursor_y = g_cursor_y;
    g_state.free_ram_mb = query_free_ram_mb();
    publish_ui_state();
    render_and_swap_frame();
    InterlockedExchange(&g_need_render, 1);
    InterlockedExchange(&g_has_frame, 1);
}

static LONG worker_seh_filter(DWORD code, EXCEPTION_POINTERS* ep)
{
    void* addr = (ep && ep->ExceptionRecord) ? ep->ExceptionRecord->ExceptionAddress : NULL;
    unsigned long lr = (ep && ep->ContextRecord) ? (unsigned long)ep->ContextRecord->Lr : 0ul;
    unsigned long iar = (ep && ep->ContextRecord) ? (unsigned long)ep->ContextRecord->Iar : 0ul;
    char msg[256];
    _snprintf(msg, sizeof(msg) - 1, "WORKER_EXCEPTION code=0x%08lX addr=0x%08lX iar=0x%08lX lr=0x%08lX (recovered)\r\n",
        (unsigned long)code, (unsigned long)(ULONG_PTR)addr, iar, lr);
    msg[sizeof(msg) - 1] = 0;
    log_line(msg);
    return EXCEPTION_EXECUTE_HANDLER;
}

static char g_sigabrt_msg[1024];

static void __cdecl on_sigabrt(int sig)
{
    void* ra = _ReturnAddress();
    volatile unsigned long anchor = 0;
    const unsigned long* sp = (const unsigned long*)&anchor;
    int pos = _snprintf(g_sigabrt_msg, sizeof(g_sigabrt_msg) - 1,
        "SIGABRT_CAUGHT sig=%d tid=%lu ra=%08lX bt:",
        sig, (unsigned long)GetCurrentThreadId(), (unsigned long)(ULONG_PTR)ra);
    int found = 0;
    for (int i = 0; i < 640 && found < 24 && pos < (int)sizeof(g_sigabrt_msg) - 16; ++i) {
        unsigned long v = sp[i];
        if (v >= 0x82910000ul && v < 0x87300000ul && (v & 3ul) == 0ul) {
            pos += _snprintf(g_sigabrt_msg + pos, sizeof(g_sigabrt_msg) - 1 - pos, " %08lX", v);
            ++found;
        }
    }
    _snprintf(g_sigabrt_msg + pos, sizeof(g_sigabrt_msg) - 1 - pos, "\r\n");
    g_sigabrt_msg[sizeof(g_sigabrt_msg) - 1] = 0;
    log_line(g_sigabrt_msg);
}

static void execute_worker_cmd_body(const BrowserCmd* cmd)
{
    LONG c = cmd->kind;
    g_state.cursor_x = g_cursor_x;
    g_state.cursor_y = g_cursor_y;
    g_state.free_ram_mb = query_free_ram_mb();

    if (c == CMD_LOAD_ACTIVE) {
        InterlockedExchange(&g_loading, 1);
        xc_browser_engine_load_active(&g_state, log_line);
    } else if (c == CMD_SCROLL) {
        xc_browser_engine_scroll(&g_state, (int)cmd->a1, (int)cmd->a2);
    } else if (c == CMD_SCROLL_TO) {
        xc_browser_engine_scroll_to(&g_state, (int)cmd->a1);
    } else if (c == CMD_MOUSE_MOVE) {
        xc_browser_engine_mouse_move(&g_state, (int)cmd->a1, (int)cmd->a2, 0);
    } else if (c == CMD_CLICK_VP) {
        int osk = 0;
        g_state.context_open = 0;
        g_state.omnibox_open = 0;
        g_state.shields_open = 0;
        g_state.clipboard_open = 0;
        InterlockedExchange(&g_loading, 1);
        xc_browser_engine_click_viewport(&g_state, (int)cmd->a1, (int)cmd->a2, &osk, log_line);
        if (osk == 2) {
            g_osk_prefill[0] = 0;
            xc_browser_engine_get_focused_input_value(g_osk_prefill, sizeof(g_osk_prefill));
            InterlockedExchange(&g_want_osk, 2);
        } else if (osk == 1) {
            InterlockedExchange(&g_want_osk, 1);
        } else if (osk == 3) {
            InterlockedExchange(&g_want_osk, 3);
        }
    } else if (c == CMD_APPLY_SETTINGS) {
        xc_browser_engine_apply_settings(&g_state);
    } else if (c == CMD_SUBMIT_INPUT) {
        g_state.clipboard_open = 0;
        g_state.omnibox_open = 0;
        xc_browser_engine_submit_input_text(cmd->text);
    } else if (c == CMD_CLOSE_ALL_PURGE) {
        InterlockedExchange(&g_loading, 1);
        xc_browser_engine_close_all_and_purge(&g_state, log_line);
        g_state.free_ram_mb = query_free_ram_mb();
        g_state.status_notice_until_ms = GetTickCount() + 3500u;
    } else if (c == CMD_INSPECT_CONTEXT) {
        g_state.clipboard_open = 0;
        g_state.omnibox_open = 0;
        g_state.shields_open = 0;
        g_state.context_x = g_cursor_x;
        g_state.context_y = g_cursor_y;
        g_state.context_focus = 0;
        xc_browser_engine_inspect_at(&g_state, (int)cmd->a1, (int)cmd->a2);
        g_state.context_open = 1;
    } else if (c == CMD_CONTEXT_ACTION) {
        xc_browser_engine_context_action(&g_state, (int)cmd->a1, log_line);
        if (g_state.status_notice[0])
            g_state.status_notice_until_ms = GetTickCount() + 2600u;
    } else if (c == CMD_TAB_NEW) {
        g_state.context_open = 0;
        g_state.omnibox_open = 0;
        g_state.shields_open = 0;
        g_state.clipboard_open = 0;
        InterlockedExchange(&g_loading, 1);
        if (cmd->a1 == 1)
            xc_tab_new_incognito(&g_state, "about:home", "Private Tab");
        else
            xc_tab_new(&g_state, g_state.settings.home_url, xc_lang_get("tab_home"));
        xc_browser_engine_load_active(&g_state, log_line);
    } else if (c == CMD_TAB_CLOSE) {
        int idx = (int)cmd->a1;
        int prev_active = g_state.active_tab;
        bool was_only = (g_state.tab_count <= 1);
        xc_tab_close(&g_state, idx);
        if (idx == prev_active || was_only) {
            InterlockedExchange(&g_loading, 1);
            xc_browser_engine_load_active(&g_state, log_line);
        }
    } else if (c == CMD_TAB_SWITCH) {
        g_state.context_open = 0;
        g_state.omnibox_open = 0;
        g_state.shields_open = 0;
        g_state.clipboard_open = 0;
        if (xc_tab_switch(&g_state, (int)cmd->a1)) {
            InterlockedExchange(&g_loading, 1);
            xc_browser_engine_load_active(&g_state, log_line);
        }
    } else if (c == CMD_TAB_STEP) {
        if (g_state.tab_count > 1) {
            int next = (g_state.active_tab + (int)cmd->a1 + g_state.tab_count) % g_state.tab_count;
            xc_tab_switch(&g_state, next);
            InterlockedExchange(&g_loading, 1);
            xc_browser_engine_load_active(&g_state, log_line);
        }
    } else if (c == CMD_NAVIGATE) {
        g_state.context_open = 0;
        g_state.omnibox_open = 0;
        g_state.shields_open = 0;
        g_state.clipboard_open = 0;
        if (cmd->a1 >= 0 && cmd->a1 <= 5)
            g_state.settings_section = (int)cmd->a1;
        InterlockedExchange(&g_loading, 1);
        xc_tab_navigate(&g_state, cmd->text);
        xc_browser_engine_load_active(&g_state, log_line);
    } else if (c == CMD_GO_BACK) {
        if (xc_tab_go_back(&g_state)) {
            InterlockedExchange(&g_loading, 1);
            xc_browser_engine_load_active(&g_state, log_line);
        }
    } else if (c == CMD_GO_FORWARD) {
        if (xc_tab_go_forward(&g_state)) {
            InterlockedExchange(&g_loading, 1);
            xc_browser_engine_load_active(&g_state, log_line);
        }
    } else if (c == CMD_UI_ACTION) {
        LONG act = cmd->a1;
        if (act == UIA_CLOSE_POPUPS) {
            g_state.context_open = 0;
            g_state.omnibox_open = 0;
            g_state.shields_open = 0;
            g_state.clipboard_open = 0;
        } else if (act == UIA_CLOSE_OMNIBOX) {
            g_state.omnibox_open = 0;
        } else if (act == UIA_TOGGLE_OMNIBOX) {
            g_state.context_open = 0;
            g_state.clipboard_open = 0;
            g_state.shields_open = 0;
            if (!g_state.omnibox_open) {
                xc_omnibox_update_suggestions(&g_state, "");
                g_state.omnibox_open = 1;
            } else {
                g_state.omnibox_open = 0;
            }
        } else if (act == UIA_TOGGLE_SHIELDS) {
            g_state.context_open = 0;
            g_state.omnibox_open = 0;
            g_state.clipboard_open = 0;
            g_state.shields_open = g_state.shields_open ? 0 : 1;
        } else if (act == UIA_TOGGLE_CLIPBOARD) {
            g_state.context_open = 0;
            g_state.omnibox_open = 0;
            g_state.shields_open = 0;
            g_state.clipboard_open = g_state.clipboard_open ? 0 : 1;
        } else if (act == UIA_TOGGLE_FULLSCREEN) {
            g_state.settings.fullscreen = g_state.settings.fullscreen ? 0 : 1;
            if (g_state.settings.fullscreen) {
                g_state.context_open = 0;
                g_state.clipboard_open = 0;
                g_state.omnibox_open = 0;
                g_state.shields_open = 0;
            }
        } else if (act == UIA_CLIPBOARD_CLEAR) {
            xc_clipboard_clear(&g_state);
        } else if (act == UIA_ZOOM_CYCLE) {
            g_state.settings.zoom_pct += 15;
            if (g_state.settings.zoom_pct > 160) g_state.settings.zoom_pct = 85;
            xc_profile_save_all(&g_state);
            xc_browser_engine_apply_settings(&g_state);
        } else if (act == UIA_PERM_DECISION) {
            int allow = (cmd->a2 != 0) ? 1 : 0;
            int k = g_state.perm_prompt_kind;
            xc_perm_set_hw(&g_state, g_state.perm_prompt_host,
                (k == 0 || k == 2) ? allow : -2,
                (k == 1 || k == 2) ? allow : -2,
                (k == 3) ? allow : -2, -2);
            g_state.perm_prompt_open = 0;
            InterlockedExchange(&g_loading, 1);
            xc_browser_engine_load_active(&g_state, log_line);
        } else if (act == UIA_SHIELD_LEVEL) {
            char host[128] = {0};
            if (g_state.tab_count > 0) xc_extract_host(g_state.tabs[g_state.active_tab].url, host, sizeof(host));
            if (host[0]) xc_perm_set_hw(&g_state, host, -2, -2, -2, (int)cmd->a2);
            else g_state.settings.shields_level = (int)cmd->a2;
            xc_profile_save_all(&g_state);
            g_state.shields_open = 0;
            InterlockedExchange(&g_loading, 1);
            xc_browser_engine_load_active(&g_state, log_line);
        } else if (act == UIA_SET_HOME_URL) {
            _snprintf(g_state.settings.home_url, sizeof(g_state.settings.home_url) - 1, "%s",
                cmd->text[0] ? cmd->text : "about:home");
            xc_profile_save_all(&g_state);
        } else if (act == UIA_CLEAR_NOTICE) {
            g_state.status_notice[0] = 0;
            g_state.status_notice_until_ms = 0;
        } else if (act == UIA_TOGGLE_BOOKMARK) {
            if (g_state.tab_count > 0) {
                const XcTabEntry* t = &g_state.tabs[g_state.active_tab];
                int added = xc_bookmark_toggle(&g_state, t->url, t->title);
                _snprintf(g_state.status_notice, sizeof(g_state.status_notice) - 1, "%s",
                    added ? "Added to bookmarks" : "Removed from bookmarks");
                g_state.status_notice_until_ms = GetTickCount() + 2400u;
                xc_browser_engine_apply_settings(&g_state);
            }
        } else if (act == UIA_TRANSLATE_PAGE) {
            xc_browser_engine_translate_page(&g_state);
            _snprintf(g_state.status_notice, sizeof(g_state.status_notice) - 1, "%s", "Translating page...");
            g_state.status_notice_until_ms = GetTickCount() + 2400u;
        } else if (act == UIA_SET_PROXY_URL) {
            _snprintf(g_state.settings.proxy_url, sizeof(g_state.settings.proxy_url) - 1, "%s", cmd->text);
            g_state.settings.proxy_url[sizeof(g_state.settings.proxy_url) - 1] = 0;
            xc_profile_save_all(&g_state);
            xc_browser_engine_apply_settings(&g_state);
            InterlockedExchange(&g_loading, 1);
            xc_browser_engine_load_active(&g_state, log_line);
        } else if (act == UIA_B_DISMISS) {
            if (g_state.perm_prompt_open) g_state.perm_prompt_open = 0;
            else if (g_state.shields_open) g_state.shields_open = 0;
            else if (g_state.context_open) g_state.context_open = 0;
            else if (g_state.clipboard_open) g_state.clipboard_open = 0;
            else if (g_state.omnibox_open) g_state.omnibox_open = 0;
            else if (g_state.settings.fullscreen) g_state.settings.fullscreen = 0;
            else if (xc_tab_go_back(&g_state)) {
                InterlockedExchange(&g_loading, 1);
                xc_browser_engine_load_active(&g_state, log_line);
            }
        }
    }

    if (c == CMD_MOUSE_MOVE) {
        if (!xc_browser_engine_is_dirty())
            return;
        render_and_swap_frame();
        InterlockedExchange(&g_need_render, 1);
        return;
    }
    if (c == CMD_SCROLL || c == CMD_SCROLL_TO) {
        /* Fast scroll path: skip redundant 260 KB publish_ui_state() memcpy and full engine tick */
        if (xc_browser_engine_is_dirty())
            render_and_swap_frame();
        return;
    }

    xc_browser_engine_tick();
    g_state.free_ram_mb = query_free_ram_mb();
    publish_ui_state();
    render_and_swap_frame();
}

static int run_worker_cmd_guarded(const BrowserCmd* cmd)
{
    __try {
        execute_worker_cmd_body(cmd);
        return 1;
    } __except (worker_seh_filter(GetExceptionCode(), GetExceptionInformation())) {
        xc_browser_engine_cancel_load();
        xc_browser_engine_low_memory_trim();
        InterlockedExchange(&g_loading, 0);
        return 0;
    }
}

static int run_worker_tick_guarded(int* out_changed)
{
    __try {
        int ch = xc_browser_engine_tick();
        if (out_changed) *out_changed = ch;
        return 1;
    } __except (worker_seh_filter(GetExceptionCode(), GetExceptionInformation())) {
        xc_browser_engine_cancel_load();
        xc_browser_engine_low_memory_trim();
        if (out_changed) *out_changed = 0;
        return 0;
    }
}

static int run_worker_repaint_guarded()
{
    __try {
        g_state.cursor_x = g_cursor_x;
        g_state.cursor_y = g_cursor_y;
        g_state.free_ram_mb = query_free_ram_mb();
        publish_ui_state();
        render_and_swap_frame();
        return 1;
    } __except (worker_seh_filter(GetExceptionCode(), GetExceptionInformation())) {
        return 0;
    }
}

static DWORD WINAPI browser_worker(void*)
{
    xc_browser_engine_set_early_paint_cb(on_early_first_paint);
    char wmsg[96];
    _snprintf(wmsg, sizeof(wmsg) - 1, "BOOT_WORKER_START tid=%lu\r\n", (unsigned long)GetCurrentThreadId());
    wmsg[sizeof(wmsg) - 1] = 0;
    log_line(wmsg);
    DWORD t0 = GetTickCount();
    unsigned ttf_size = 0;
    unsigned char* ttf_bytes = read_entire_file("game:\\DejaVuSans.ttf", &ttf_size);
    if (!ttf_bytes) {
        log_line("font-load pass=0\r\n");
        InterlockedIncrement(&g_failures);
        InterlockedExchange(&g_ready, 2);
        return 0;
    }
    {
        char m[128];
        _snprintf(m, sizeof(m) - 1, "BOOT_FONT_LOADED bytes=%u ms=%lu\r\n", ttf_size, (unsigned long)(GetTickCount() - t0));
        m[sizeof(m) - 1] = 0;
        log_line(m);
    }

    xc_hw_mount_storage_drives();
    xc_browser_state_init(&g_state, "game:\\lang", "game:\\vela-settings.ini");
    xc_browser_engine_sync_profile_paths(&g_state);
    xc_https_set_mobile_ua(g_state.settings.mobile_ua);
    g_state.free_ram_mb = query_free_ram_mb();
    publish_ui_state();

    DWORD t_eng = GetTickCount();
    if (!xc_browser_engine_init(ttf_bytes, ttf_size, log_line)) {
        free(ttf_bytes);
        log_line("engine-init pass=0\r\n");
        InterlockedIncrement(&g_failures);
        InterlockedExchange(&g_ready, 2);
        return 0;
    }
    free(ttf_bytes);
    {
        char m[128];
        _snprintf(m, sizeof(m) - 1, "BOOT_ENGINE_INIT_DONE ms=%lu\r\n", (unsigned long)(GetTickCount() - t_eng));
        m[sizeof(m) - 1] = 0;
        log_line(m);
    }

    // Keep sleek GPU boot animation visible until about:home is fully painted
    unsigned fail = 0;
    FILE* st_flag = fopen("game:\\run-selftest.flag", "rb");
    FILE* bn_flag = fopen("game:\\run-bench.flag", "rb");
    FILE* sc_flag = fopen("game:\\run-showcase.flag", "rb");
    if (sc_flag) {
        fclose(sc_flag);
        if (st_flag) fclose(st_flag);
        if (bn_flag) fclose(bn_flag);
        xc_chrome_set_hw_cursor(0);
        EnterCriticalSection(&g_frame_lock);
        fail = xc_browser_run_ui_showcase(&g_state, g_frame_pixels, kWidth, kHeight, kStride, log_line);
        LeaveCriticalSection(&g_frame_lock);
    } else if (bn_flag) {
        fclose(bn_flag);
        if (st_flag) fclose(st_flag);
        xc_chrome_set_hw_cursor(0);
        EnterCriticalSection(&g_frame_lock);
        __try {
            fail = xc_browser_run_offline_bench(&g_state, g_frame_pixels, kWidth, kHeight, kStride, log_line);
        } __except (worker_seh_filter(GetExceptionCode(), GetExceptionInformation())) {
            fail = 1;
        }
        LeaveCriticalSection(&g_frame_lock);
    } else if (st_flag) {
        fclose(st_flag);
        xc_chrome_set_hw_cursor(0);
        EnterCriticalSection(&g_frame_lock);
        fail = xc_browser_run_stage7_selftest(&g_state, g_frame_pixels, kWidth, kHeight, kStride, log_line);
        LeaveCriticalSection(&g_frame_lock);
    } else {
        // Fast interactive boot with 60 FPS D3D9 hardware cursor
        xc_chrome_set_hw_cursor(1);
        xc_browser_engine_load_active(&g_state, log_line);
        g_state.free_ram_mb = query_free_ram_mb();
        publish_ui_state();
        render_and_swap_frame();
    }

    g_state.status_notice[0] = 0;
    g_state.free_ram_mb = query_free_ram_mb();
    publish_ui_state();
    InterlockedExchange(&g_loading, 0);
    InterlockedExchangeAdd(&g_failures, (LONG)fail);
    InterlockedExchange(&g_need_render, 1);
    InterlockedExchange(&g_has_frame, 1);
    InterlockedExchange(&g_ready, fail ? 2 : 1);

    // Interactive WebCore worker loop (Core 1) with SEH crash resilience & automatic low-RAM trim
    DWORD last_tick_paint = 0;
    DWORD last_ram_trim = 0;
    bool pending_tick_paint = false;
    BrowserCmd cmd;
    for (;;) {
        if (pop_cmd(&cmd)) {
            DWORD t_cmd = GetTickCount();
            if (cmd.kind != CMD_SCROLL && cmd.kind != CMD_SCROLL_TO && cmd.kind != CMD_MOUSE_MOVE && cmd.kind != CMD_RENDER) {
                char m[220];
                _snprintf(m, sizeof(m) - 1, "CMD_START kind=%ld a1=%ld a2=%ld tab=%d url=%s\r\n",
                    cmd.kind, cmd.a1, cmd.a2, g_state.active_tab,
                    cmd.text[0] ? cmd.text : (g_state.tab_count > 0 ? g_state.tabs[g_state.active_tab].url : ""));
                m[sizeof(m) - 1] = 0;
                log_line(m);
            }
            pending_tick_paint = false;
            InterlockedExchange(&g_worker_hb_ms, (LONG)GetTickCount());
            InterlockedExchange(&g_worker_cmd_kind, (LONG)cmd.kind);
            run_worker_cmd_guarded(&cmd);
            InterlockedExchange(&g_worker_cmd_kind, 0);
            InterlockedExchange(&g_worker_hb_ms, (LONG)GetTickCount());
            last_tick_paint = GetTickCount();
            if (cmd.kind != CMD_MOUSE_MOVE)
                InterlockedExchange(&g_need_render, 1);
            if (cmd.kind == CMD_LOAD_ACTIVE || cmd.kind == CMD_CLICK_VP || cmd.kind == CMD_CLOSE_ALL_PURGE ||
                cmd.kind == CMD_TAB_NEW || cmd.kind == CMD_TAB_CLOSE || cmd.kind == CMD_TAB_SWITCH ||
                cmd.kind == CMD_TAB_STEP || cmd.kind == CMD_NAVIGATE || cmd.kind == CMD_GO_BACK ||
                cmd.kind == CMD_GO_FORWARD || cmd.kind == CMD_UI_ACTION) {
                InterlockedExchange(&g_loading, 0);
            }
            if (cmd.kind != CMD_SCROLL && cmd.kind != CMD_SCROLL_TO && cmd.kind != CMD_MOUSE_MOVE && cmd.kind != CMD_RENDER) {
                char m[128];
                _snprintf(m, sizeof(m) - 1, "CMD_DONE kind=%ld total_ms=%lu\r\n", cmd.kind, (unsigned long)(GetTickCount() - t_cmd));
                m[sizeof(m) - 1] = 0;
                log_line(m);
            }
        } else {
            int changed = 0;
            InterlockedExchange(&g_worker_hb_ms, (LONG)GetTickCount());
            InterlockedExchange(&g_worker_cmd_kind, -1);
            run_worker_tick_guarded(&changed);
            InterlockedExchange(&g_worker_cmd_kind, 0);
            InterlockedExchange(&g_worker_hb_ms, (LONG)GetTickCount());
            if (changed)
                pending_tick_paint = true;

            DWORD now = GetTickCount();
            if (pending_tick_paint && (now - last_tick_paint >= 180u)) {
                DWORD t_tp = GetTickCount();
                pending_tick_paint = false;
                run_worker_repaint_guarded();
                last_tick_paint = GetTickCount();
                InterlockedExchange(&g_need_render, 1);
                char m[128];
                _snprintf(m, sizeof(m) - 1, "TICK_REPAINT ms=%lu\r\n", (unsigned long)(GetTickCount() - t_tp));
                m[sizeof(m) - 1] = 0;
                log_line(m);
            }
        }
        /* Monitor free RAM only when genuinely low (<64 MB) and back off for 60s if trim freed <2 MB
         * so Core 1 NEVER enters a 3.8s GC freeze loop when RAM sits comfortably at 100-120 MB free! */
        {
            static DWORD s_trim_cooldown = 15000u;
            DWORD now_ram = GetTickCount();
            unsigned free_mb = query_free_ram_mb();
            if (free_mb < 64u && (now_ram - last_ram_trim >= s_trim_cooldown)) {
                last_ram_trim = now_ram;
                xc_browser_engine_low_memory_trim();
                unsigned after_mb = query_free_ram_mb();
                s_trim_cooldown = (after_mb <= free_mb + 1u) ? 60000u : 15000u;
                char m[128];
                _snprintf(m, sizeof(m) - 1, "LOW_RAM_TRIM free_before=%uMB free_after=%uMB next_cd=%lums\r\n",
                    free_mb, after_mb, (unsigned long)s_trim_cooldown);
                m[sizeof(m) - 1] = 0;
                log_line(m);
            }
        }
        Sleep(4);
    }
}

static bool compile_shader(const char* src, const char* profile, ID3DXBuffer** out)
{
    ID3DXBuffer* errors = NULL;
    HRESULT hr = D3DXCompileShader(src, (UINT)strlen(src), NULL, NULL, "main", profile, 0, out, &errors, NULL);
    if (errors) {
        log_line((const char*)errors->GetBufferPointer());
        errors->Release();
    }
    return SUCCEEDED(hr);
}

struct QuadVertex { float x, y, z, u, v; };
struct ColorVertex { float x, y, z; DWORD color; };

static float px_to_ndc_x(float px) { return (px / (float)kWidth) * 2.0f - 1.0f; }
static float px_to_ndc_y(float py) { return 1.0f - (py / (float)kHeight) * 2.0f; }

static DWORD argb_alpha(DWORD rgb, float a)
{
    if (a < 0.0f) a = 0.0f;
    if (a > 1.0f) a = 1.0f;
    DWORD ia = (DWORD)(a * 255.0f) & 0xFFu;
    return (ia << 24) | (rgb & 0x00FFFFFFu);
}

static void draw_gpu_rect(IDirect3DDevice9* dev, float x, float y, float w, float h, DWORD col)
{
    float x0 = px_to_ndc_x(x), x1 = px_to_ndc_x(x + w);
    float y0 = px_to_ndc_y(y), y1 = px_to_ndc_y(y + h);
    ColorVertex v[6] = {
        { x0, y0, 0, col }, { x1, y0, 0, col }, { x0, y1, 0, col },
        { x0, y1, 0, col }, { x1, y0, 0, col }, { x1, y1, 0, col }
    };
    dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, v, sizeof(ColorVertex));
}

static void draw_gpu_ring(IDirect3DDevice9* dev, float cx, float cy, float r_in, float r_out, DWORD col_in, DWORD col_out)
{
    static const int kSegs = 28;
    ColorVertex verts[kSegs * 6];
    int vi = 0;
    const float kTwoPi = 6.2831853f;
    for (int i = 0; i < kSegs; ++i) {
        float a0 = kTwoPi * (float)i / (float)kSegs;
        float a1 = kTwoPi * (float)(i + 1) / (float)kSegs;
        float c0 = cosf(a0), s0 = sinf(a0);
        float c1 = cosf(a1), s1 = sinf(a1);
        ColorVertex p0 = { px_to_ndc_x(cx + c0 * r_in),  px_to_ndc_y(cy + s0 * r_in),  0, col_in };
        ColorVertex p1 = { px_to_ndc_x(cx + c0 * r_out), px_to_ndc_y(cy + s0 * r_out), 0, col_out };
        ColorVertex p2 = { px_to_ndc_x(cx + c1 * r_in),  px_to_ndc_y(cy + s1 * r_in),  0, col_in };
        ColorVertex p3 = { px_to_ndc_x(cx + c1 * r_out), px_to_ndc_y(cy + s1 * r_out), 0, col_out };
        verts[vi++] = p0; verts[vi++] = p1; verts[vi++] = p2;
        verts[vi++] = p2; verts[vi++] = p1; verts[vi++] = p3;
    }
    dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, kSegs * 2, verts, sizeof(ColorVertex));
}

static void draw_gpu_boot_animation(IDirect3DDevice9* dev, unsigned frame_ctr)
{
    float t = (float)frame_ctr * (1.0f / 60.0f);
    float fade_in = t * 1.8f;
    if (fade_in > 1.0f) fade_in = 1.0f;

    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);

    // 1. Deep-Space diagonal gradient backdrop
    ColorVertex bg[6] = {
        { -1.0f,  1.0f, 0, 0xFF050814 }, {  1.0f,  1.0f, 0, 0xFF0A142C }, { -1.0f, -1.0f, 0, 0xFF0E1836 },
        { -1.0f, -1.0f, 0, 0xFF0E1836 }, {  1.0f,  1.0f, 0, 0xFF0A142C }, {  1.0f, -1.0f, 0, 0xFF171842 }
    };
    dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, bg, sizeof(ColorVertex));

    // 2. Soft twinkling starfield particles
    static const float kStars[16][3] = {
        { 140, 120, 0.0f }, { 280, 210, 1.1f }, { 430,  95, 2.3f }, { 860, 110, 0.7f },
        { 1040, 175, 1.9f }, { 1160, 290, 3.1f }, { 190, 480, 2.7f }, { 340, 560, 0.4f },
        { 930, 520, 1.5f }, { 1110, 470, 2.9f }, { 520, 610, 3.8f }, { 770, 620, 1.3f },
        { 110, 330, 4.2f }, { 990, 320, 0.9f }, { 640,  80, 2.1f }, { 710, 170, 3.5f }
    };
    for (int i = 0; i < 16; ++i) {
        float sx = kStars[i][0];
        float sy = kStars[i][1] + sinf(t * 0.9f + kStars[i][2]) * 4.0f;
        float tw = 0.25f + 0.55f * (0.5f + 0.5f * sinf(t * 2.6f + kStars[i][2]));
        float sz = 1.6f + (i % 3) * 0.7f;
        DWORD col = argb_alpha((i % 2) ? 0xBAE6FD : 0xC4B5FD, tw * fade_in);
        ColorVertex d[6] = {
            { px_to_ndc_x(sx),      px_to_ndc_y(sy - sz), 0, col },
            { px_to_ndc_x(sx + sz), px_to_ndc_y(sy),      0, col },
            { px_to_ndc_x(sx),      px_to_ndc_y(sy + sz), 0, col },
            { px_to_ndc_x(sx),      px_to_ndc_y(sy - sz), 0, col },
            { px_to_ndc_x(sx),      px_to_ndc_y(sy + sz), 0, col },
            { px_to_ndc_x(sx - sz), px_to_ndc_y(sy),      0, col }
        };
        dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, d, sizeof(ColorVertex));
    }

    // 3. Breathing luminous cyan & indigo rings behind Vela emblem
    float cx = 640.0f;
    float cy = 310.0f + sinf(t * 2.2f) * 4.5f;
    float pulse1 = fmodf(t * 0.55f, 1.0f);
    float pulse2 = fmodf(t * 0.55f + 0.5f, 1.0f);
    draw_gpu_ring(dev, cx, cy, 46.0f + pulse1 * 76.0f, 52.0f + pulse1 * 86.0f,
        argb_alpha(0x38BDF8, (1.0f - pulse1) * 0.38f * fade_in), argb_alpha(0x38BDF8, 0.0f));
    draw_gpu_ring(dev, cx, cy, 46.0f + pulse2 * 76.0f, 52.0f + pulse2 * 86.0f,
        argb_alpha(0x6366F1, (1.0f - pulse2) * 0.34f * fade_in), argb_alpha(0x6366F1, 0.0f));
    // Soft ambient radial glow halo
    draw_gpu_ring(dev, cx, cy, 0.0f, 92.0f,
        argb_alpha(0x38BDF8, 0.16f * fade_in), argb_alpha(0x0B1020, 0.0f));

    // 4. Geometric VelaBrowser Sail Emblem (scales & rises smoothly)
    float sc = 2.05f * (0.82f + 0.18f * fade_in);
#define VELA_SX(lx) px_to_ndc_x(cx + ((lx) - 24.0f) * sc)
#define VELA_SY(ly) px_to_ndc_y(cy + ((ly) - 24.0f) * sc)

    // Main tall cyan sail (22,4 -> 40,34 -> 22,29)
    ColorVertex sail_main[3] = {
        { VELA_SX(22.0f), VELA_SY(4.0f),  0, argb_alpha(0xE0F2FE, fade_in) },
        { VELA_SX(40.0f), VELA_SY(34.0f), 0, argb_alpha(0x38BDF8, fade_in) },
        { VELA_SX(22.0f), VELA_SY(29.0f), 0, argb_alpha(0x7DD3FC, fade_in) }
    };
    dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, sail_main, sizeof(ColorVertex));

    // Secondary jib sail (19,10 -> 19,30 -> 7,34)
    ColorVertex sail_jib[3] = {
        { VELA_SX(19.0f), VELA_SY(10.0f), 0, argb_alpha(0x7DD3FC, 0.90f * fade_in) },
        { VELA_SX(19.0f), VELA_SY(30.0f), 0, argb_alpha(0x38BDF8, 0.88f * fade_in) },
        { VELA_SX(7.0f),  VELA_SY(34.0f), 0, argb_alpha(0x6366F1, 0.82f * fade_in) }
    };
    dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, sail_jib, sizeof(ColorVertex));

    // Curved wave hull ribbon (6..43 around y=37)
    ColorVertex wave[6] = {
        { VELA_SX(6.0f),  VELA_SY(37.0f), 0, argb_alpha(0x38BDF8, 0.78f * fade_in) },
        { VELA_SX(24.0f), VELA_SY(33.5f), 0, argb_alpha(0x7DD3FC, 0.96f * fade_in) },
        { VELA_SX(24.0f), VELA_SY(38.5f), 0, argb_alpha(0x6366F1, 0.90f * fade_in) },
        { VELA_SX(24.0f), VELA_SY(33.5f), 0, argb_alpha(0x7DD3FC, 0.96f * fade_in) },
        { VELA_SX(43.0f), VELA_SY(37.0f), 0, argb_alpha(0x38BDF8, 0.78f * fade_in) },
        { VELA_SX(24.0f), VELA_SY(38.5f), 0, argb_alpha(0x6366F1, 0.90f * fade_in) }
    };
#undef VELA_SX
#undef VELA_SY
    dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, wave, sizeof(ColorVertex));

    // 5. Smooth sine-eased luminous comet progress bar below emblem
    float track_w = 320.0f, track_h = 4.0f;
    float track_x = 640.0f - track_w * 0.5f;
    float track_y = 432.0f;
    draw_gpu_rect(dev, track_x, track_y, track_w, track_h, argb_alpha(0x1E293B, 0.85f * fade_in));

    float u = 0.5f - 0.5f * cosf(t * 2.5f);
    float seg_w = 104.0f;
    float seg_x = track_x + u * (track_w - seg_w);
    // Soft glow behind comet
    draw_gpu_rect(dev, seg_x - 8.0f, track_y - 3.0f, seg_w + 16.0f, track_h + 6.0f, argb_alpha(0x38BDF8, 0.20f * fade_in));
    // Gradient comet core
    ColorVertex comet[6] = {
        { px_to_ndc_x(seg_x),         px_to_ndc_y(track_y),           0, argb_alpha(0x6366F1, 0.85f * fade_in) },
        { px_to_ndc_x(seg_x + seg_w), px_to_ndc_y(track_y),           0, argb_alpha(0x7DD3FC, 1.00f * fade_in) },
        { px_to_ndc_x(seg_x),         px_to_ndc_y(track_y + track_h), 0, argb_alpha(0x6366F1, 0.85f * fade_in) },
        { px_to_ndc_x(seg_x),         px_to_ndc_y(track_y + track_h), 0, argb_alpha(0x6366F1, 0.85f * fade_in) },
        { px_to_ndc_x(seg_x + seg_w), px_to_ndc_y(track_y),           0, argb_alpha(0x7DD3FC, 1.00f * fade_in) },
        { px_to_ndc_x(seg_x + seg_w), px_to_ndc_y(track_y + track_h), 0, argb_alpha(0x7DD3FC, 1.00f * fade_in) }
    };
    dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, comet, sizeof(ColorVertex));
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
}

static void draw_gpu_cursor(IDirect3DDevice9* dev, float cx, float cy)
{
    ColorVertex outline[6] = {
        { px_to_ndc_x(cx - 1), px_to_ndc_y(cy - 1), 0, 0xFF0B1120 },
        { px_to_ndc_x(cx + 16), px_to_ndc_y(cy + 14), 0, 0xFF0B1120 },
        { px_to_ndc_x(cx - 1), px_to_ndc_y(cy + 22), 0, 0xFF0B1120 },
        { px_to_ndc_x(cx + 4), px_to_ndc_y(cy + 15), 0, 0xFF0B1120 },
        { px_to_ndc_x(cx + 11), px_to_ndc_y(cy + 24), 0, 0xFF0B1120 },
        { px_to_ndc_x(cx + 7), px_to_ndc_y(cy + 26), 0, 0xFF0B1120 }
    };
    ColorVertex fill[3] = {
        { px_to_ndc_x(cx + 1), px_to_ndc_y(cy + 2), 0, 0xFFF8FAFC },
        { px_to_ndc_x(cx + 13), px_to_ndc_y(cy + 13), 0, 0xFF38BDF8 },
        { px_to_ndc_x(cx + 1), px_to_ndc_y(cy + 19), 0, 0xFFF8FAFC }
    };
    dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, outline, sizeof(ColorVertex));
    dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, fill, sizeof(ColorVertex));
}

static XOVERLAPPED g_osk;
static WCHAR g_osk_def[XC_URL_MAX];
static WCHAR g_osk_res[XC_URL_MAX];
static bool g_osk_pending = false;
static int g_osk_mode = 0; // 0 = omnibox, 1 = home_url, 2 = page form input
static DWORD g_pad_owner = 0;

static void start_osk(int mode, const char* initial_utf8, const char* title_utf8, const char* prompt_utf8)
{
    if (g_osk_pending) return;
    if (mode == 0) xc_browser_engine_cancel_load();
    g_osk_mode = mode;
    ZeroMemory(&g_osk, sizeof(g_osk));
    ZeroMemory(g_osk_def, sizeof(g_osk_def));
    ZeroMemory(g_osk_res, sizeof(g_osk_res));
    WCHAR wtitle[128] = { 0 }, wprompt[256] = { 0 };
    MultiByteToWideChar(CP_UTF8, 0, initial_utf8 ? initial_utf8 : "", -1, g_osk_def, XC_URL_MAX);
    MultiByteToWideChar(CP_UTF8, 0, title_utf8 ? title_utf8 : "URL", -1, wtitle, 128);
    MultiByteToWideChar(CP_UTF8, 0, prompt_utf8 ? prompt_utf8 : "", -1, wprompt, 256);
    DWORD rc = XShowKeyboardUI(g_pad_owner, 0, g_osk_def, wtitle, wprompt, g_osk_res, XC_URL_MAX, &g_osk);
    if (rc == ERROR_IO_PENDING) g_osk_pending = true;
}

void __cdecl main()
{
    g_boot_tick = GetTickCount();
    signal(SIGABRT, on_sigabrt);
    InitializeCriticalSection(&g_log_lock);
    InitializeCriticalSection(&g_frame_lock);
    InitializeCriticalSection(&g_state_lock);
    InitializeCriticalSection(&g_cmd_lock);
    // Rotate previous vela.log so old crash/test logs are never lost!
    {
        FILE* prev = fopen("game:\\vela.log", "rb");
        if (prev) {
            fseek(prev, 0, SEEK_END);
            long psz = ftell(prev);
            fclose(prev);
            if (psz > 0) {
                for (int idx = 1; idx <= 20; ++idx) {
                    char dst[64];
                    _snprintf(dst, sizeof(dst) - 1, "game:\\vela-prev-%02d.log", idx);
                    dst[sizeof(dst) - 1] = 0;
                    FILE* probe = fopen(dst, "rb");
                    if (!probe) { MoveFileA("game:\\vela.log", dst); break; }
                    fclose(probe);
                }
            }
        }
    }
    FILE* clear_f = fopen("game:\\vela.log", "wb");
    if (clear_f) fclose(clear_f);
    xc_set_diag_logger(log_line);
    log_line("START VelaBrowser (WPE WebKit 2.54.0)\r\n");
    log_line("BOOT_MAIN_START\r\n");

    g_frame_pixels = (unsigned char*)_aligned_malloc((size_t)kStride * (size_t)kHeight, 16);
    g_worker_pixels = (unsigned char*)_aligned_malloc((size_t)kStride * (size_t)kHeight, 16);

    IDirect3D9* api = Direct3DCreate9(D3D_SDK_VERSION);
    IDirect3DDevice9* device = NULL;
    D3DPRESENT_PARAMETERS pp;
    ZeroMemory(&pp, sizeof(pp));
    pp.BackBufferWidth = kWidth;
    pp.BackBufferHeight = kHeight;
    pp.BackBufferCount = 1;
    pp.BackBufferFormat = D3DFMT_A8R8G8B8;
    pp.FrontBufferFormat = D3DFMT_LE_X8R8G8B8;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.PresentationInterval = D3DPRESENT_INTERVAL_ONE;
    if (api)
        api->CreateDevice(0, D3DDEVTYPE_HAL, NULL, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &device);

    const char* vs_src =
        "struct V { float4 pos : POSITION; float2 uv : TEXCOORD0; };"
        "V main(float3 pos : POSITION, float2 uv : TEXCOORD0) { V o; o.pos = float4(pos, 1.0); o.uv = uv; return o; }";
    const char* ps_src =
        "sampler2D s0 : register(s0); float4 main(float2 uv : TEXCOORD0) : COLOR0 { return tex2D(s0, uv); }";
    const char* vs_col_src =
        "struct V { float4 pos : POSITION; float4 col : COLOR0; };"
        "V main(float3 pos : POSITION, float4 col : COLOR0) { V o; o.pos = float4(pos, 1.0); o.col = col; return o; }";
    const char* ps_col_src =
        "float4 main(float4 col : COLOR0) : COLOR0 { return col; }";
    ID3DXBuffer* code = NULL;
    IDirect3DVertexShader9* vs = NULL;
    IDirect3DPixelShader9* ps = NULL;
    IDirect3DVertexDeclaration9* decl = NULL;
    IDirect3DVertexShader9* vs_col = NULL;
    IDirect3DPixelShader9* ps_col = NULL;
    IDirect3DVertexDeclaration9* decl_col = NULL;
    IDirect3DTexture9* tex = NULL;
    IDirect3DTexture9* cur_tex = NULL;
    int cur_hot_x = 8, cur_hot_y = 8;
    int cur_sig = -1;
    if (device) {
        if (compile_shader(vs_src, "vs_2_0", &code)) { device->CreateVertexShader((DWORD*)code->GetBufferPointer(), &vs); code->Release(); code = NULL; }
        if (compile_shader(ps_src, "ps_2_0", &code)) { device->CreatePixelShader((DWORD*)code->GetBufferPointer(), &ps); code->Release(); code = NULL; }
        if (compile_shader(vs_col_src, "vs_2_0", &code)) { device->CreateVertexShader((DWORD*)code->GetBufferPointer(), &vs_col); code->Release(); code = NULL; }
        if (compile_shader(ps_col_src, "ps_2_0", &code)) { device->CreatePixelShader((DWORD*)code->GetBufferPointer(), &ps_col); code->Release(); code = NULL; }
        D3DVERTEXELEMENT9 layout[] = {
            { 0, 0,  D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
            { 0, 12, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0 },
            D3DDECL_END()
        };
        D3DVERTEXELEMENT9 layout_col[] = {
            { 0, 0,  D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
            { 0, 12, D3DDECLTYPE_D3DCOLOR, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_COLOR, 0 },
            D3DDECL_END()
        };
        device->CreateVertexDeclaration(layout, &decl);
        device->CreateVertexDeclaration(layout_col, &decl_col);
        device->CreateTexture(kWidth, kHeight, 1, 0, D3DFMT_LIN_A8R8G8B8, D3DPOOL_DEFAULT, &tex, NULL);
        device->CreateTexture(64, 64, 1, 0, D3DFMT_LIN_A8R8G8B8, D3DPOOL_DEFAULT, &cur_tex, NULL);
        xc_gpu_webgl_init(device);
    }

    // Pin WebCore/Network worker to Core 1 (hw thread 2) with 4 MB stack so JSC/WebCore never overflows Xbox 360 stack
    HANDLE worker = CreateThread(NULL, 4u * 1024u * 1024u, browser_worker, NULL, CREATE_SUSPENDED, NULL);
    if (worker) {
        XSetThreadProcessor(worker, 2);
        ResumeThread(worker);
        CloseHandle(worker);
    }

    // Exact D3D9 half-pixel texel alignment (-1/W, +1/H in NDC) eliminates 1px shear/stepping on borders & text
    const float hx = 1.0f / (float)kWidth;
    const float hy = 1.0f / (float)kHeight;
    const QuadVertex quad[6] = {
        { -1.0f - hx,  1.0f + hy, 0.0f, 0.0f, 0.0f }, {  1.0f - hx,  1.0f + hy, 0.0f, 1.0f, 0.0f }, { -1.0f - hx, -1.0f + hy, 0.0f, 0.0f, 1.0f },
        { -1.0f - hx, -1.0f + hy, 0.0f, 0.0f, 1.0f }, {  1.0f - hx,  1.0f + hy, 0.0f, 1.0f, 0.0f }, {  1.0f - hx, -1.0f + hy, 0.0f, 1.0f, 1.0f },
    };

    bool logged = false;
    bool sb_dragging = false;
    WORD prev_btns = 0;
    unsigned frame_ctr = 0;
    for (;;) {
        ++frame_ctr;
        LONG ready = InterlockedCompareExchange(&g_ready, 0, 0);
        if (ready && !logged) {
            logged = true;
            char line[128];
            _snprintf(line, sizeof(line) - 1, "COMPLETE pass=%u failures=%ld\r\n", ready == 1 ? 1u : 0u, g_failures);
            line[sizeof(line) - 1] = 0;
            log_line(line);
        }

        if (ready) {
            LONG want_osk = InterlockedExchange(&g_want_osk, 0);
            if (want_osk == 2) {
                start_osk(2, g_osk_prefill, xc_lang_get("osk_input_title"), xc_lang_get("osk_input_prompt"));
            } else if (want_osk == 1) {
                char cur_url[XC_URL_MAX] = { 0 };
                EnterCriticalSection(&g_state_lock);
                if (g_ui_state.tab_count > 0 && strcmp(g_ui_state.tabs[g_ui_state.active_tab].url, "about:home") != 0)
                    _snprintf(cur_url, sizeof(cur_url) - 1, "%s", g_ui_state.tabs[g_ui_state.active_tab].url);
                LeaveCriticalSection(&g_state_lock);
                start_osk(0, cur_url, xc_lang_get("osk_url_title"), xc_lang_get("osk_url_prompt"));
            } else if (want_osk == 3) {
                char cur_proxy[160] = { 0 };
                EnterCriticalSection(&g_state_lock);
                _snprintf(cur_proxy, sizeof(cur_proxy) - 1, "%s",
                    g_ui_state.settings.proxy_url[0] ? g_ui_state.settings.proxy_url : "socks5h://");
                LeaveCriticalSection(&g_state_lock);
                start_osk(3, cur_proxy, "VPN / Proxy (SOCKS5h / HTTPS)", "socks5h://IP:PORT veya http://IP:PORT");
            }

            {
                bool notice_expired = false;
                EnterCriticalSection(&g_state_lock);
                if (g_ui_state.status_notice[0] && g_ui_state.status_notice_until_ms && GetTickCount() >= g_ui_state.status_notice_until_ms)
                    notice_expired = true;
                LeaveCriticalSection(&g_state_lock);
                if (notice_expired)
                    post_cmd(CMD_UI_ACTION, UIA_CLEAR_NOTICE);
            }

            if (g_osk_pending && XHasOverlappedIoCompleted(&g_osk)) {
                DWORD count = 0;
                DWORD rc = XGetOverlappedResult(&g_osk, &count, FALSE);
                g_osk_pending = false;
                if (rc == ERROR_SUCCESS) {
                    char utf8[XC_URL_MAX] = { 0 };
                    g_osk_res[XC_URL_MAX - 1] = 0;
                    WideCharToMultiByte(CP_UTF8, 0, g_osk_res, -1, utf8, sizeof(utf8), NULL, NULL);
                    {
                        char m[320];
                        _snprintf(m, sizeof(m) - 1, "OSK_SUBMIT mode=%d text=%s\r\n", g_osk_mode, utf8);
                        m[sizeof(m) - 1] = 0;
                        log_line(m);
                    }
                    if (g_osk_mode == 1) {
                        post_cmd(CMD_UI_ACTION, UIA_SET_HOME_URL, 0, utf8);
                    } else if (g_osk_mode == 2) {
                        post_cmd(CMD_SUBMIT_INPUT, 0, 0, utf8);
                    } else if (g_osk_mode == 3) {
                        post_cmd(CMD_UI_ACTION, UIA_SET_PROXY_URL, 0, utf8);
                    } else {
                        post_cmd(CMD_NAVIGATE, -1, 0, utf8);
                    }
                } else {
                    char m[96];
                    _snprintf(m, sizeof(m) - 1, "OSK_CANCELLED rc=%lu\r\n", (unsigned long)rc);
                    m[sizeof(m) - 1] = 0;
                    log_line(m);
                    post_cmd(CMD_UI_ACTION, UIA_CLOSE_OMNIBOX);
                }
            }

            // Poll Xbox 360 Gamepad (Hybrid: LS free cursor + RS scroll + D-Pad scroll)
            XINPUT_STATE xis;
            ZeroMemory(&xis, sizeof(xis));
            bool pad_ok = (XInputGetState(g_pad_owner, &xis) == ERROR_SUCCESS);
            if (!pad_ok) {
                for (DWORD i = 0; i < 4; ++i) {
                    if (XInputGetState(i, &xis) == ERROR_SUCCESS) { g_pad_owner = i; pad_ok = true; break; }
                }
            }
            if (pad_ok && !g_osk_pending) {
                xc_gamepad_update(1, xis.Gamepad.wButtons,
                    (float)xis.Gamepad.sThumbLX / 32768.0f, (float)xis.Gamepad.sThumbLY / 32768.0f,
                    (float)xis.Gamepad.sThumbRX / 32768.0f, (float)xis.Gamepad.sThumbRY / 32768.0f);
                WORD btns = xis.Gamepad.wButtons;
                WORD pressed = btns & ~prev_btns;
                prev_btns = btns;

                int lx = xis.Gamepad.sThumbLX, ly = xis.Gamepad.sThumbLY;
                if (abs(lx) > 5500 || abs(ly) > 5500) {
                    // 60 FPS GPU hardware cursor + throttled WebCore mousemove & Cairo chrome hover!
                    g_cursor_x += (float)lx / 32768.0f * 11.0f;
                    g_cursor_y -= (float)ly / 32768.0f * 11.0f;
                    if (g_cursor_x < 0.0f) g_cursor_x = 0.0f;
                    if (g_cursor_x > (float)(kWidth - 1)) g_cursor_x = (float)(kWidth - 1);
                    if (g_cursor_y < 0.0f) g_cursor_y = 0.0f;
                    if (g_cursor_y > (float)(kHeight - 1)) g_cursor_y = (float)(kHeight - 1);

#if XC_ENABLE_HOVER
                    static int s_last_vp_x = -999;
                    static int s_last_vp_y = -999;
                    static DWORD s_last_vp_ms = 0;
                    static bool s_in_vp = false;

                    EnterCriticalSection(&g_state_lock);
                    XcHitResult cur_h = xc_chrome_hit_test(&g_ui_state, g_cursor_x, g_cursor_y);
                    XcRect cur_vp = xc_chrome_viewport_rect(&g_ui_state);
                    LeaveCriticalSection(&g_state_lock);

                    /* Chrome hover is rendered lock-free at 60 FPS on Core 0 GPU (0ms lag, zero Cairo spam!) */
                    if (cur_h.kind == XC_HIT_VIEWPORT) {
                        int vx = (int)(g_cursor_x - (float)cur_vp.x);
                        int vy = (int)(g_cursor_y - (float)cur_vp.y);
                        DWORD now_m = GetTickCount();
                        int dxm = vx - s_last_vp_x; if (dxm < 0) dxm = -dxm;
                        int dym = vy - s_last_vp_y; if (dym < 0) dym = -dym;
                        if (!s_in_vp || ((dxm >= 3 || dym >= 3) && (now_m - s_last_vp_ms >= 45u))) {
                            s_in_vp = true;
                            s_last_vp_x = vx;
                            s_last_vp_y = vy;
                            s_last_vp_ms = now_m;
                            post_cmd(CMD_MOUSE_MOVE, (LONG)vx, (LONG)vy);
                        }
                    } else if (s_in_vp) {
                        s_in_vp = false;
                        s_last_vp_x = -999;
                        s_last_vp_y = -999;
                        post_cmd(CMD_MOUSE_MOVE, -1, -1);
                    }
#endif
                }
                int ry = xis.Gamepad.sThumbRY;
                if (abs(ry) > 6500) {
                    float norm = (float)ry / 32768.0f;
                    float curved = norm * fabsf(norm);
                    int step = -(int)(curved * 110.0f);
                    if (step == 0) step = (ry > 0) ? -14 : 14;
                    post_cmd(CMD_SCROLL, 0, step);
                }
                if (sb_dragging) {
                    if (!(btns & XINPUT_GAMEPAD_A)) {
                        sb_dragging = false;
                    } else {
                        EnterCriticalSection(&g_state_lock);
                        XcRect vp = xc_chrome_viewport_rect(&g_ui_state);
                        int content_h = g_ui_state.content_height;
                        LeaveCriticalSection(&g_state_lock);
                        double rel = (double)g_cursor_y - (double)vp.y - 18.0;
                        double th = (double)vp.h - 36.0;
                        double frac = rel / (th > 1.0 ? th : 1.0);
                        if (frac < 0.0) frac = 0.0; if (frac > 1.0) frac = 1.0;
                        int max_s = content_h - vp.h;
                        if (max_s > 0) post_cmd(CMD_SCROLL_TO, (LONG)(frac * (double)max_s), 0);
                    }
                }
                if (btns & XINPUT_GAMEPAD_DPAD_UP) {
                    post_cmd(CMD_SCROLL, 0, -64);
                } else if (btns & XINPUT_GAMEPAD_DPAD_DOWN) {
                    post_cmd(CMD_SCROLL, 0, 64);
                }

                if (pressed & XINPUT_GAMEPAD_START) {
                    post_cmd(CMD_NAVIGATE, 0, 0, "vela://settings");
                } else if (pressed & XINPUT_GAMEPAD_BACK) {
                    post_cmd(CMD_UI_ACTION, UIA_TOGGLE_FULLSCREEN);
                } else if (pressed & XINPUT_GAMEPAD_X) {
                    EnterCriticalSection(&g_state_lock);
                    bool ctx_open = (g_ui_state.context_open != 0);
                    XcRect vp = xc_chrome_viewport_rect(&g_ui_state);
                    LeaveCriticalSection(&g_state_lock);
                    if (ctx_open) post_cmd(CMD_UI_ACTION, UIA_CLOSE_POPUPS);
                    else post_cmd(CMD_INSPECT_CONTEXT, (LONG)(g_cursor_x - vp.x), (LONG)(g_cursor_y - vp.y));
                } else if (pressed & XINPUT_GAMEPAD_Y) {
                    EnterCriticalSection(&g_state_lock);
                    bool omni_open = (g_ui_state.omnibox_open != 0);
                    char cur_url[XC_URL_MAX] = { 0 };
                    if (g_ui_state.tab_count > 0 && strcmp(g_ui_state.tabs[g_ui_state.active_tab].url, "about:home") != 0)
                        _snprintf(cur_url, sizeof(cur_url) - 1, "%s", g_ui_state.tabs[g_ui_state.active_tab].url);
                    LeaveCriticalSection(&g_state_lock);
                    if (omni_open) {
                        post_cmd(CMD_UI_ACTION, UIA_CLOSE_OMNIBOX);
                        start_osk(0, cur_url, xc_lang_get("osk_url_title"), xc_lang_get("osk_url_prompt"));
                    } else {
                        post_cmd(CMD_UI_ACTION, UIA_TOGGLE_OMNIBOX);
                    }
                } else if (pressed & XINPUT_GAMEPAD_LEFT_SHOULDER) {
                    post_cmd(CMD_TAB_STEP, -1, 0);
                } else if (pressed & XINPUT_GAMEPAD_RIGHT_SHOULDER) {
                    post_cmd(CMD_TAB_STEP, 1, 0);
                } else if (pressed & XINPUT_GAMEPAD_B) {
                    post_cmd(CMD_UI_ACTION, UIA_B_DISMISS);
                } else if (pressed & XINPUT_GAMEPAD_A) {
                    EnterCriticalSection(&g_state_lock);
                    XcHitResult h = xc_chrome_hit_test(&g_ui_state, g_cursor_x, g_cursor_y);
                    XcRect vp = xc_chrome_viewport_rect(&g_ui_state);
                    int active_tab = g_ui_state.active_tab;
                    int tab_count = g_ui_state.tab_count;
                    bool omni_open = (g_ui_state.omnibox_open != 0);
                    char cur_url[XC_URL_MAX] = { 0 };
                    if (tab_count > 0 && strcmp(g_ui_state.tabs[active_tab].url, "about:home") != 0)
                        _snprintf(cur_url, sizeof(cur_url) - 1, "%s", g_ui_state.tabs[active_tab].url);
                    char sugg_url[XC_URL_MAX] = { 0 };
                    int sugg_is_search = 0;
                    if (h.kind == XC_HIT_SUGGESTION && h.index >= 0 && h.index < g_ui_state.suggestion_count) {
                        _snprintf(sugg_url, sizeof(sugg_url) - 1, "%s", g_ui_state.suggestions[h.index].url);
                        sugg_is_search = g_ui_state.suggestions[h.index].is_search;
                    }
                    char clip_txt[256] = { 0 };
                    if (h.kind == XC_HIT_CLIPBOARD_ITEM && h.index >= 0 && h.index < g_ui_state.clipboard_count)
                        _snprintf(clip_txt, sizeof(clip_txt) - 1, "%s", g_ui_state.clipboard_items[h.index]);
                    char bm_url[XC_URL_MAX] = { 0 };
                    if (h.kind == XC_HIT_BOOKMARK_ITEM && h.index >= 0 && h.index < g_ui_state.bookmark_count)
                        _snprintf(bm_url, sizeof(bm_url) - 1, "%s", g_ui_state.bookmarks[h.index].url);
                    char home_url[XC_URL_MAX] = { 0 };
                    _snprintf(home_url, sizeof(home_url) - 1, "%s", g_ui_state.settings.home_url);
                    LeaveCriticalSection(&g_state_lock);

                    if (h.kind == XC_HIT_PERM_ALLOW || h.kind == XC_HIT_PERM_DENY) {
                        post_cmd(CMD_UI_ACTION, UIA_PERM_DECISION, (h.kind == XC_HIT_PERM_ALLOW) ? 1 : 0);
                    } else if (h.kind == XC_HIT_SHIELD_LEVEL) {
                        post_cmd(CMD_UI_ACTION, UIA_SHIELD_LEVEL, h.index);
                    } else if (h.kind == XC_HIT_SHIELD_SETTINGS) {
                        post_cmd(CMD_NAVIGATE, 4, 0, "vela://settings");
                    } else if (h.kind == XC_HIT_CONTEXT_ITEM) {
                        post_cmd(CMD_CONTEXT_ACTION, h.index, 0);
                    } else if (h.kind == XC_HIT_SUGGESTION && sugg_url[0]) {
                        if (sugg_is_search == 2) {
                            post_cmd(CMD_UI_ACTION, UIA_CLOSE_OMNIBOX);
                            start_osk(0, cur_url, xc_lang_get("osk_url_title"), xc_lang_get("osk_url_prompt"));
                        } else {
                            post_cmd(CMD_NAVIGATE, -1, 0, sugg_url);
                        }
                    } else if (h.kind == XC_HIT_CLIPBOARD_CLEAR) {
                        post_cmd(CMD_UI_ACTION, UIA_CLIPBOARD_CLEAR);
                    } else if (h.kind == XC_HIT_CLIPBOARD_ITEM && clip_txt[0]) {
                        post_cmd(CMD_SUBMIT_INPUT, 0, 0, clip_txt);
                    } else if (h.kind == XC_HIT_TAB) {
                        post_cmd(CMD_TAB_SWITCH, h.index, 0);
                    } else if (h.kind == XC_HIT_SHIELD) {
                        post_cmd(CMD_UI_ACTION, UIA_TOGGLE_SHIELDS);
                    } else if (h.kind == XC_HIT_DOWNLOADS) {
                        post_cmd(CMD_NAVIGATE, -1, 0, "vela://downloads");
                    } else if (h.kind == XC_HIT_TAB_CLOSE) {
                        bool is_active_close = (h.index == active_tab || tab_count <= 1);
                        post_cmd(CMD_TAB_CLOSE, h.index, 0, NULL, is_active_close);
                    } else if (h.kind == XC_HIT_TAB_NEW) {
                        post_cmd(CMD_TAB_NEW, 0, 0);
                    } else if (h.kind == XC_HIT_TAB_NEW_PRIVATE) {
                        post_cmd(CMD_TAB_NEW, 1, 0);
                    } else if (h.kind == XC_HIT_BOOKMARK_STAR) {
                        post_cmd(CMD_UI_ACTION, UIA_TOGGLE_BOOKMARK);
                    } else if (h.kind == XC_HIT_TRANSLATE) {
                        post_cmd(CMD_UI_ACTION, UIA_TRANSLATE_PAGE);
                    } else if (h.kind == XC_HIT_BOOKMARK_ITEM && bm_url[0]) {
                        post_cmd(CMD_NAVIGATE, -1, 0, bm_url);
                    } else if (h.kind == XC_HIT_SB_UP) {
                        post_cmd(CMD_SCROLL, 0, -120);
                    } else if (h.kind == XC_HIT_SB_DOWN) {
                        post_cmd(CMD_SCROLL, 0, 120);
                    } else if (h.kind == XC_HIT_SB_TRACK) {
                        sb_dragging = true;
                        post_cmd(CMD_SCROLL_TO, h.index, 0);
                    } else if (h.kind == XC_HIT_PROFILE) {
                        post_cmd(CMD_NAVIGATE, 1, 0, "vela://settings");
                    } else if (h.kind == XC_HIT_RAM_PURGE) {
                        post_cmd(CMD_CLOSE_ALL_PURGE);
                    } else if (h.kind == XC_HIT_BACK) {
                        post_cmd(CMD_GO_BACK);
                    } else if (h.kind == XC_HIT_FORWARD) {
                        post_cmd(CMD_GO_FORWARD);
                    } else if (h.kind == XC_HIT_RELOAD) {
                        post_cmd(CMD_LOAD_ACTIVE);
                    } else if (h.kind == XC_HIT_HOME) {
                        post_cmd(CMD_NAVIGATE, -1, 0, home_url[0] ? home_url : "about:home");
                    } else if (h.kind == XC_HIT_OMNIBOX) {
                        if (omni_open) {
                            post_cmd(CMD_UI_ACTION, UIA_CLOSE_OMNIBOX);
                            start_osk(0, cur_url, xc_lang_get("osk_url_title"), xc_lang_get("osk_url_prompt"));
                        } else {
                            post_cmd(CMD_UI_ACTION, UIA_TOGGLE_OMNIBOX);
                        }
                    } else if (h.kind == XC_HIT_ZOOM) {
                        post_cmd(CMD_UI_ACTION, UIA_ZOOM_CYCLE);
                    } else if (h.kind == XC_HIT_CLIPBOARD) {
                        post_cmd(CMD_UI_ACTION, UIA_TOGGLE_CLIPBOARD);
                    } else if (h.kind == XC_HIT_HISTORY) {
                        post_cmd(CMD_NAVIGATE, -1, 0, "vela://history");
                    } else if (h.kind == XC_HIT_FULLSCREEN) {
                        post_cmd(CMD_UI_ACTION, UIA_TOGGLE_FULLSCREEN);
                    } else if (h.kind == XC_HIT_SETTINGS) {
                        post_cmd(CMD_NAVIGATE, 0, 0, "vela://settings");
                    } else if (h.kind == XC_HIT_VIEWPORT) {
                        post_cmd(CMD_CLICK_VP, (LONG)(g_cursor_x - vp.x), (LONG)(g_cursor_y - vp.y));
                    } else {
                        post_cmd(CMD_UI_ACTION, UIA_CLOSE_POPUPS);
                    }
                }
            }
        }

        if (InterlockedExchange(&g_need_render, 0) && tex && g_frame_pixels) {
            if (device) device->SetTexture(0, NULL);
            D3DLOCKED_RECT locked;
            if (SUCCEEDED(tex->LockRect(0, &locked, NULL, 0))) {
                EnterCriticalSection(&g_frame_lock);
                if (locked.Pitch == kStride) {
                    memcpy(locked.pBits, g_frame_pixels, (size_t)kStride * (size_t)kHeight);
                } else {
                    for (int y = 0; y < kHeight; ++y) {
                        memcpy((unsigned char*)locked.pBits + (size_t)y * (size_t)locked.Pitch,
                               g_frame_pixels + (size_t)y * (size_t)kStride, (size_t)kStride);
                    }
                }
                LeaveCriticalSection(&g_frame_lock);
                tex->UnlockRect(0);
            }
        }

        /* Core 0 Watchdog: if Core 1 stalls for >=5s inside a command or tick, flush exact diagnostics immediately */
        if (ready) {
            LONG wk = InterlockedCompareExchange(&g_worker_cmd_kind, 0, 0);
            if (wk != 0) {
                DWORD now_wd = GetTickCount();
                DWORD hb = (DWORD)InterlockedCompareExchange(&g_worker_hb_ms, 0, 0);
                if (hb != 0 && (now_wd - hb) >= 5000u && (now_wd - g_last_watchdog_log_ms) >= 5000u) {
                    g_last_watchdog_log_ms = now_wd;
                    char wurl[128];
                    wurl[0] = 0;
                    EnterCriticalSection(&g_state_lock);
                    if (g_ui_state.tab_count > 0) {
                        _snprintf(wurl, sizeof(wurl) - 1, "%s", g_ui_state.tabs[g_ui_state.active_tab].url);
                        wurl[sizeof(wurl) - 1] = 0;
                    }
                    LeaveCriticalSection(&g_state_lock);
                    char wm[280];
                    _snprintf(wm, sizeof(wm) - 1, "WATCHDOG_STALL stall_ms=%lu cmd=%ld loading=%ld subres_active=%d ram=%uMB url=%.120s\r\n",
                        (unsigned long)(now_wd - hb), (long)wk, (long)InterlockedCompareExchange(&g_loading, 0, 0),
                        xc_subresource_active_count(), query_free_ram_mb(), wurl);
                    wm[sizeof(wm) - 1] = 0;
                    log_line(wm);
                }
            }
        }

        if (device) {
            bool has_f = (ready || InterlockedCompareExchange(&g_has_frame, 0, 0));
            if (has_f && vs && ps && decl && tex) {
                device->Clear(0, NULL, D3DCLEAR_TARGET, 0xFF0B1120, 1.0f, 0);
                device->SetVertexDeclaration(decl);
                device->SetVertexShader(vs);
                device->SetPixelShader(ps);
                device->SetTexture(0, tex);
                device->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
                device->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
                device->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
                device->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
                device->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
                device->SetRenderState(D3DRS_ZENABLE, FALSE);
                device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
                device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
                device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, quad, sizeof(QuadVertex));
            } else {
                device->Clear(0, NULL, D3DCLEAR_TARGET, 0xFF050814, 1.0f, 0);
            }

            // Draw 60 FPS GPU animated boot splash / slim loading bar + hardware cursor directly on Xenos GPU
            if (vs_col && ps_col && decl_col) {
                device->SetVertexDeclaration(decl_col);
                device->SetVertexShader(vs_col);
                device->SetPixelShader(ps_col);
                device->SetTexture(0, NULL);
                device->SetRenderState(D3DRS_ZENABLE, FALSE);
                device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
                device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);

                if (!has_f) {
                    draw_gpu_boot_animation(device, frame_ctr);
                } else {
#if XC_ENABLE_HOVER
                    /* Instant 60 FPS GPU hover highlight over browser chrome (0ms latency even while Core 1 loads/parses!) */
                    if (ready) {
                        XcRect hov_r = { 0, 0, 0, 0 };
                        EnterCriticalSection(&g_state_lock);
                        XcHitResult hov_h = xc_chrome_hit_test_rect(&g_ui_state, g_cursor_x, g_cursor_y, &hov_r);
                        int light_th = g_ui_state.settings.theme_light;
                        LeaveCriticalSection(&g_state_lock);
                        if (hov_h.kind != XC_HIT_NONE && hov_h.kind != XC_HIT_VIEWPORT && hov_r.w > 0 && hov_r.h > 0) {
                            device->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
                            device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
                            device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
                            DWORD fill_col = (hov_h.kind == XC_HIT_TAB_CLOSE)
                                ? argb_alpha(0xEF4444, 0.28f)
                                : argb_alpha(light_th ? 0x0284C7 : 0x38BDF8, 0.22f);
                            DWORD edge_col = (hov_h.kind == XC_HIT_TAB_CLOSE)
                                ? argb_alpha(0xF87171, 0.85f)
                                : argb_alpha(light_th ? 0x0284C7 : 0x7DD3FC, 0.72f);
                            float rx = (float)hov_r.x, ry = (float)hov_r.y, rw = (float)hov_r.w, rh = (float)hov_r.h;
                            draw_gpu_rect(device, rx, ry, rw, rh, fill_col);
                            draw_gpu_rect(device, rx, ry, rw, 1.5f, edge_col);
                            draw_gpu_rect(device, rx, ry + rh - 1.5f, rw, 1.5f, edge_col);
                            draw_gpu_rect(device, rx, ry, 1.5f, rh, edge_col);
                            draw_gpu_rect(device, rx + rw - 1.5f, ry, 1.5f, rh, edge_col);
                            device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
                        }
                    }
#endif
                    if (InterlockedCompareExchange(&g_loading, 0, 0) || xc_subresource_active_count() > 0) {
                        // Slim glowing loading bar along the viewport top edge
                        EnterCriticalSection(&g_state_lock);
                        XcRect vp = xc_chrome_viewport_rect(&g_ui_state);
                        LeaveCriticalSection(&g_state_lock);
                        float ly = (float)vp.y;
                        draw_gpu_rect(device, 0.0f, ly, 1280.0f, 3.0f, 0xFF141C2F);
                        float pos = (float)((frame_ctr * 18) % 980);
                        draw_gpu_rect(device, pos, ly, 300.0f, 3.0f, 0xFF38BDF8);
                    }
                }
                if (ready && cur_tex && vs && ps && decl) {
                    if (InterlockedExchange(&g_cursor_tex_dirty, 0)) {
                        device->SetTexture(0, NULL);
                        D3DLOCKED_RECT cl;
                        if (SUCCEEDED(cur_tex->LockRect(0, &cl, NULL, 0))) {
                            EnterCriticalSection(&g_state_lock);
                            cur_hot_x = g_cursor_hot_x;
                            cur_hot_y = g_cursor_hot_y;
                            for (int y = 0; y < 64; ++y)
                                memcpy((unsigned char*)cl.pBits + (size_t)y * (size_t)cl.Pitch, g_cursor_rgba + (size_t)y * 256u, 256u);
                            LeaveCriticalSection(&g_state_lock);
                            cur_tex->UnlockRect(0);
                        }
                    }
                    float cx0 = g_cursor_x - (float)cur_hot_x;
                    float cy0 = g_cursor_y - (float)cur_hot_y;
                    float x0 = px_to_ndc_x(cx0), x1 = px_to_ndc_x(cx0 + 64.0f);
                    float y0 = px_to_ndc_y(cy0), y1 = px_to_ndc_y(cy0 + 64.0f);
                    QuadVertex cq[6] = {
                        { x0, y0, 0, 0, 0 }, { x1, y0, 0, 1, 0 }, { x0, y1, 0, 0, 1 },
                        { x0, y1, 0, 0, 1 }, { x1, y0, 0, 1, 0 }, { x1, y1, 0, 1, 1 }
                    };
                    device->SetVertexDeclaration(decl);
                    device->SetVertexShader(vs);
                    device->SetPixelShader(ps);
                    device->SetTexture(0, cur_tex);
                    device->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
                    device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE);
                    device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
                    device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, cq, sizeof(QuadVertex));
                    device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
                } else if (ready) {
                    draw_gpu_cursor(device, g_cursor_x, g_cursor_y);
                }
            }
            device->Present(NULL, NULL, NULL, NULL);
        } else {
            Sleep(16);
        }
    }
}
