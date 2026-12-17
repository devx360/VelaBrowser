/*
 * Xbox 360 HTTP/HTTPS client powered by libcurl 8.11.1
 * (BoringSSL TLS 1.3/1.2 + nghttp2 HTTP/2 + Brotli + zlib gzip + XNet + 80ms UDP DNS).
 */
#include "xbox_https_client.h"
#include "xbox_cookie_jar.h"
#include "xnet_sync_socket.h"
#include "../runtime/thread_api.h"
#ifdef _WIN32
#undef _WIN32
#define _XC_RESTORE_WIN32 1
#endif
#include <curl/curl.h>
#ifdef _XC_RESTORE_WIN32
#define _WIN32 1
#undef _XC_RESTORE_WIN32
#endif
#include <openssl/ssl.h>
#include <openssl/x509v3.h>
#include <openssl/err.h>
#include <zlib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

extern int snprintf(char* dest, size_t size, const char* format, ...);

static void trace_line(void (*trace)(const char*), const char* s)
{
    if (trace && s)
        trace(s);
}

static int ci_starts_with(const char* s, const char* prefix)
{
    for (; *prefix; ++s, ++prefix) {
        if (!*s) return 0;
        int x = *s; if (x >= 'A' && x <= 'Z') x += 32;
        int y = *prefix; if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y) return 0;
    }
    return 1;
}

static int ci_eq(const char* a, const char* b)
{
    for (; *a && *b; ++a, ++b) {
        int x = *a; if (x >= 'A' && x <= 'Z') x += 32;
        int y = *b; if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y) return 0;
    }
    return *a == *b;
}

static int append_bytes(unsigned char** buf, unsigned* len, unsigned* cap,
                        const unsigned char* src, unsigned n, unsigned max_len)
{
    if (!n) return 1;
    if (n > 0x7FFFFFFFu - *len) return 0; /* 32-bit size guard */
    if (max_len > 0 && *len + n > max_len) return 0;
    if (*len + n + 1 > *cap) {
        unsigned ncap = *cap ? (*cap * 2u) : 16384u;
        while (ncap < *len + n + 1) {
            if (ncap > 0x3FFFFFFFu) { ncap = *len + n + 1; break; }
            ncap *= 2u;
        }
        if (max_len > 0 && ncap > max_len + 1) ncap = max_len + 1;
        unsigned char* nb = (unsigned char*)realloc(*buf, ncap);
        if (!nb) return 0;
        *buf = nb;
        *cap = ncap;
    }
    memcpy(*buf + *len, src, n);
    *len += n;
    (*buf)[*len] = 0;
    return 1;
}

static int gunzip_buffer(const unsigned char* in, unsigned in_len,
                         unsigned char** out, unsigned* out_len, unsigned max_len)
{
    z_stream zs;
    memset(&zs, 0, sizeof(zs));
    if (inflateInit2(&zs, 16 + MAX_WBITS) != Z_OK)
        return 0;
    zs.next_in = (Bytef*)in;
    zs.avail_in = in_len;

    unsigned char chunk[4096];
    unsigned char* dst = NULL;
    unsigned len = 0, cap = 0;
    int rc = Z_OK;
    while (rc != Z_STREAM_END) {
        zs.next_out = chunk;
        zs.avail_out = sizeof(chunk);
        rc = inflate(&zs, Z_NO_FLUSH);
        unsigned have = sizeof(chunk) - zs.avail_out;
        if (have && !append_bytes(&dst, &len, &cap, chunk, have, max_len)) {
            inflateEnd(&zs);
            free(dst);
            return 0;
        }
        if (rc == Z_STREAM_END) break;
        if (rc != Z_OK) {
            inflateEnd(&zs);
            free(dst);
            return 0;
        }
    }
    inflateEnd(&zs);
    *out = dst;
    *out_len = len;
    return 1;
}

typedef struct {
    unsigned char* body;
    unsigned body_len;
    unsigned body_cap;
    unsigned max_body;
    int body_overflow;

    unsigned char* hdrs;
    unsigned hdrs_len;
    unsigned hdrs_cap;

    const char* req_url;
    const volatile int* cancel_flag;
    int cancelled;
    int saw_set_cookie;
} CurlReqCtx;

static size_t curl_write_cb(char* ptr, size_t size, size_t nmemb, void* userdata)
{
    CurlReqCtx* ctx = (CurlReqCtx*)userdata;
    size_t n = size * nmemb;
    if (!ctx) return 0;
    if (ctx->cancel_flag && *ctx->cancel_flag) {
        ctx->cancelled = 1;
        return 0;
    }
    if (n == 0) return 0;
    if (!append_bytes(&ctx->body, &ctx->body_len, &ctx->body_cap,
                      (const unsigned char*)ptr, (unsigned)n, ctx->max_body)) {
        ctx->body_overflow = 1;
        return 0;
    }
    return n;
}

static int xc_https_allow_cookies_for_url(const char* url);

static size_t curl_header_cb(char* buffer, size_t size, size_t nitems, void* userdata)
{
    CurlReqCtx* ctx = (CurlReqCtx*)userdata;
    size_t n = size * nitems;
    if (!ctx || n == 0) return n;
    if (ctx->cancel_flag && *ctx->cancel_flag) {
        ctx->cancelled = 1;
        return 0;
    }

    /* Reset accumulated headers on each new HTTP response status line (after redirects) */
    if (n >= 5 && ci_starts_with(buffer, "HTTP/")) {
        ctx->hdrs_len = 0;
        if (ctx->hdrs) ctx->hdrs[0] = 0;
        return n;
    }

    /* Trim trailing CR/LF for cookie parsing */
    size_t trim = n;
    while (trim > 0 && (buffer[trim - 1] == '\r' || buffer[trim - 1] == '\n'))
        --trim;
    if (trim == 0) return n;

    if (trim > 11 && ci_starts_with(buffer, "Set-Cookie:")) {
        ctx->saw_set_cookie = 1;
        if (xc_https_allow_cookies_for_url(ctx->req_url)) {
            char line[4096];
            const char* v = buffer + 11;
            size_t vlen = trim - 11;
            while (vlen > 0 && (*v == ' ' || *v == '\t')) { ++v; --vlen; }
            if (vlen >= sizeof(line)) vlen = sizeof(line) - 1;
            memcpy(line, v, vlen);
            line[vlen] = 0;
            xc_cookie_jar_set(ctx->req_url, line, 0);
        }
    }

    /* Store raw "Name: Value\r\n" header line (up to 64 KB total) */
    if (ctx->hdrs_len + trim + 2u <= 65536u) {
        append_bytes(&ctx->hdrs, &ctx->hdrs_len, &ctx->hdrs_cap,
                     (const unsigned char*)buffer, (unsigned)trim, 65536u);
        append_bytes(&ctx->hdrs, &ctx->hdrs_len, &ctx->hdrs_cap,
                     (const unsigned char*)"\r\n", 2u, 65536u);
    }
    return n;
}

static int curl_xferinfo_cb(void* clientp, curl_off_t dltotal, curl_off_t dlnow,
                            curl_off_t ultotal, curl_off_t ulnow)
{
    (void)dltotal; (void)dlnow; (void)ultotal; (void)ulnow;
    CurlReqCtx* ctx = (CurlReqCtx*)clientp;
    if (ctx && ctx->cancel_flag && *ctx->cancel_flag) {
        ctx->cancelled = 1;
        return 1; /* non-zero aborts immediately with CURLE_ABORTED_BY_CALLBACK */
    }
    return 0;
}

/* Persistent libcurl handle: keeps multi-host Keep-Alive + HTTP/2 connection pool & TLS sessions alive! */
static int g_curl_inited = 0;
static CURL* g_curl = NULL;
static CURLSH* g_curl_share = NULL;
static void* g_curl_share_mtx[CURL_LOCK_DATA_LAST];
static void* g_curl_init_mtx = NULL;
static int g_mobile_ua = 0;
static volatile int g_dpi_bypass = 0;
static char g_doh_url[128] = "https://1.1.1.1/dns-query";
static char g_proxy_url[160] = "";

extern void xc_xnet_set_tls_sni_split(int enabled);
extern int xc_xnet_get_tls_sni_split(void);

void xc_https_set_dpi_bypass(int enabled, const char* doh_url)
{
    g_dpi_bypass = enabled ? 1 : 0;
    xc_xnet_set_tls_sni_split(g_dpi_bypass);
    if (doh_url && doh_url[0]) {
        _snprintf(g_doh_url, sizeof(g_doh_url) - 1, "%s", doh_url);
        g_doh_url[sizeof(g_doh_url) - 1] = 0;
    }
}

int xc_https_get_dpi_bypass(void)
{
    return g_dpi_bypass ? 1 : 0;
}

void xc_https_set_proxy(const char* proxy_url)
{
    if (!proxy_url || !proxy_url[0]) {
        g_proxy_url[0] = 0;
        return;
    }
    _snprintf(g_proxy_url, sizeof(g_proxy_url) - 1, "%s", proxy_url);
    g_proxy_url[sizeof(g_proxy_url) - 1] = 0;
}

const char* xc_https_get_proxy(void)
{
    return g_proxy_url;
}

static void apply_network_privacy_opts(CURL* e)
{
    if (!e) return;
    if (g_dpi_bypass && g_doh_url[0])
        curl_easy_setopt(e, CURLOPT_DOH_URL, g_doh_url);
    else
        curl_easy_setopt(e, CURLOPT_DOH_URL, NULL);
    if (g_proxy_url[0])
        curl_easy_setopt(e, CURLOPT_PROXY, g_proxy_url);
    else
        curl_easy_setopt(e, CURLOPT_PROXY, NULL);
}

int xc_https_verify_dpi_and_proxy_config(void)
{
    int prevDpi = g_dpi_bypass;
    char prevProxy[160];
    _snprintf(prevProxy, sizeof(prevProxy) - 1, "%s", g_proxy_url);
    prevProxy[sizeof(prevProxy) - 1] = 0;

    xc_https_set_dpi_bypass(1, "https://1.1.1.1/dns-query");
    xc_https_set_proxy("socks5h://127.0.0.1:1080");
    CURL* e = curl_easy_init();
    int ok = 0;
    if (e) {
        CURLcode r1 = curl_easy_setopt(e, CURLOPT_DOH_URL, g_doh_url);
        CURLcode r2 = curl_easy_setopt(e, CURLOPT_PROXY, g_proxy_url);
        ok = (r1 == CURLE_OK && r2 == CURLE_OK && xc_xnet_get_tls_sni_split() == 1) ? 1 : 0;
        curl_easy_cleanup(e);
    }
    xc_https_set_dpi_bypass(prevDpi, "https://1.1.1.1/dns-query");
    xc_https_set_proxy(prevProxy);
    return ok;
}

static char g_cookie_jar_path[256] = "game:\\cookies.txt";
static int g_cookie_policy = 1; /* 0 = allow all, 1 = block 3rd-party, 2 = block all */
static char g_first_party_host[128] = "";

static void extract_base_domain(const char* url_or_host, char* out, size_t cap)
{
    char host[128];
    const char* p = strstr(url_or_host ? url_or_host : "", "://");
    p = p ? (p + 3) : (url_or_host ? url_or_host : "");
    size_t n = 0;
    while (*p && *p != '/' && *p != ':' && *p != '?' && n + 1 < sizeof(host)) {
        char c = *p++;
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        host[n++] = c;
    }
    host[n] = 0;
    const char* last_dot = strrchr(host, '.');
    if (last_dot && last_dot > host) {
        const char* prev = last_dot - 1;
        while (prev > host && *prev != '.') --prev;
        const char* base = (*prev == '.') ? (prev + 1) : prev;
        snprintf(out, cap, "%s", base);
    } else {
        snprintf(out, cap, "%s", host);
    }
}

static int xc_https_allow_cookies_for_url(const char* url)
{
    if (g_cookie_policy == 2) return 0;
    if (g_cookie_policy == 0 || !g_first_party_host[0] || !url || !*url) return 1;
    char req_dom[128], fp_dom[128];
    extract_base_domain(url, req_dom, sizeof(req_dom));
    extract_base_domain(g_first_party_host, fp_dom, sizeof(fp_dom));
    if (!req_dom[0] || !fp_dom[0]) return 1;
    return strcmp(req_dom, fp_dom) == 0 ? 1 : 0;
}

void xc_https_set_cookie_policy(int policy, const char* first_party_host)
{
    g_cookie_policy = (policy >= 0 && policy <= 2) ? policy : 1;
    if (first_party_host)
        snprintf(g_first_party_host, sizeof(g_first_party_host), "%s", first_party_host);
}

void xc_https_set_cookie_path(const char* path)
{
    if (!path || !*path) return;
    if (strcmp(g_cookie_jar_path, path) == 0) return;
    if (g_curl) {
        curl_easy_setopt(g_curl, CURLOPT_COOKIELIST, "FLUSH");
        curl_easy_setopt(g_curl, CURLOPT_COOKIELIST, "ALL");
    }
    snprintf(g_cookie_jar_path, sizeof(g_cookie_jar_path), "%s", path);
    if (g_curl) {
        curl_easy_setopt(g_curl, CURLOPT_COOKIEFILE, g_cookie_jar_path);
        curl_easy_setopt(g_curl, CURLOPT_COOKIEJAR, g_cookie_jar_path);
        curl_easy_setopt(g_curl, CURLOPT_COOKIELIST, "RELOAD");
    }
}

static void curl_share_lock_cb(CURL* handle, curl_lock_data data, curl_lock_access access, void* userptr)
{
    (void)handle; (void)access; (void)userptr;
    unsigned idx = ((unsigned)data < (unsigned)CURL_LOCK_DATA_LAST) ? (unsigned)data : 0u;
    xc_rt_mutex_lock(&g_curl_share_mtx[idx]);
}

static void curl_share_unlock_cb(CURL* handle, curl_lock_data data, void* userptr)
{
    (void)handle; (void)userptr;
    unsigned idx = ((unsigned)data < (unsigned)CURL_LOCK_DATA_LAST) ? (unsigned)data : 0u;
    xc_rt_mutex_unlock(&g_curl_share_mtx[idx]);
}

static CURLSH* ensure_curl_share(void)
{
    xc_rt_mutex_lock(&g_curl_init_mtx);
    if (!g_curl_inited) {
        curl_global_init(CURL_GLOBAL_DEFAULT);
        g_curl_inited = 1;
    }
    if (!g_curl_share) {
        g_curl_share = curl_share_init();
        if (g_curl_share) {
            curl_share_setopt(g_curl_share, CURLSHOPT_LOCKFUNC, curl_share_lock_cb);
            curl_share_setopt(g_curl_share, CURLSHOPT_UNLOCKFUNC, curl_share_unlock_cb);
            curl_share_setopt(g_curl_share, CURLSHOPT_SHARE, CURL_LOCK_DATA_COOKIE);
        }
    }
    CURLSH* sh = g_curl_share;
    xc_rt_mutex_unlock(&g_curl_init_mtx);
    return sh;
}

static const char* current_user_agent(void)
{
    return g_mobile_ua
        ? "Mozilla/5.0 (Linux; Android 14; Pixel 8) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 Mobile Safari/537.36"
        : "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36";
}

static char g_accept_lang_val[64] = "en-US,en;q=0.9";
static char g_accept_lang_hdr[80] = "Accept-Language: en-US,en;q=0.9";

void xc_https_set_accept_language(const char* lang_code)
{
    const char* v = "en-US,en;q=0.9";
    if (lang_code) {
        if (strncmp(lang_code, "tr", 2) == 0)
            v = "tr-TR,tr;q=0.9,en-US;q=0.8,en;q=0.7";
        else if (strncmp(lang_code, "es", 2) == 0)
            v = "es-ES,es;q=0.9,en-US;q=0.8,en;q=0.7";
        else if (strncmp(lang_code, "ar", 2) == 0)
            v = "ar-SA,ar;q=0.9,en-US;q=0.8,en;q=0.7";
    }
    _snprintf(g_accept_lang_val, sizeof(g_accept_lang_val) - 1, "%s", v);
    g_accept_lang_val[sizeof(g_accept_lang_val) - 1] = 0;
    _snprintf(g_accept_lang_hdr, sizeof(g_accept_lang_hdr) - 1, "Accept-Language: %s", v);
    g_accept_lang_hdr[sizeof(g_accept_lang_hdr) - 1] = 0;
}

const char* xc_https_get_accept_language(void) { return g_accept_lang_val; }
const char* xc_https_get_accept_language_header(void) { return g_accept_lang_hdr; }

void xc_https_set_mobile_ua(int mobile) { g_mobile_ua = mobile ? 1 : 0; }
int xc_https_get_mobile_ua(void) { return g_mobile_ua; }
const char* xc_https_get_user_agent(void) { return current_user_agent(); }

static CURL* ensure_curl_handle(void);

/* Deferred DOM cookie queue: Core 1 enqueues document.cookie assignments without touching g_curl / g_curl_share
 * while Core 2 curl_multi is running; xc_https_request() flushes them safely before curl_easy_perform(). */
#define XC_PENDING_DOM_COOKIES 32
static void* g_dom_cookie_mtx = NULL;
static char g_dom_cookie_q[XC_PENDING_DOM_COOKIES][4608];
static unsigned g_dom_cookie_count = 0;

static void flush_pending_dom_cookies(CURL* curl)
{
    if (!curl) return;
    xc_rt_mutex_lock(&g_dom_cookie_mtx);
    unsigned n = g_dom_cookie_count;
    g_dom_cookie_count = 0;
    for (unsigned i = 0; i < n; ++i) {
        curl_easy_setopt(curl, CURLOPT_COOKIELIST, g_dom_cookie_q[i]);
    }
    xc_rt_mutex_unlock(&g_dom_cookie_mtx);
}

/* Sync a document.cookie assignment (e.g. Google SG_SS / Reddit challenge) into libcurl's shared cookie engine */
void xc_https_inject_dom_cookie(const char* url, const char* cookie_line)
{
    if (!url || !*url || !cookie_line || !*cookie_line) return;

    /* Extract host & scheme from url */
    int is_https = ci_starts_with(url, "https://");
    const char* p = strstr(url, "://");
    if (!p) return;
    p += 3;
    char host[128];
    size_t hlen = 0;
    while (*p && *p != '/' && *p != ':' && *p != '?' && hlen + 1 < sizeof(host)) {
        char c = *p++;
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        host[hlen++] = c;
    }
    host[hlen] = 0;
    if (!host[0]) return;

    /* Parse "name=val; Domain=...; Path=...; Secure; Max-Age=..." into Netscape tab-separated format for CURLOPT_COOKIELIST */
    char tmp[4096];
    snprintf(tmp, sizeof(tmp) - 1, "%s", cookie_line);
    tmp[sizeof(tmp) - 1] = 0;
    char* semi = strchr(tmp, ';');
    char* attrs = NULL;
    if (semi) { *semi = 0; attrs = semi + 1; }
    char* eq = strchr(tmp, '=');
    if (!eq) return;
    *eq = 0;
    char* name = tmp;
    char* val = eq + 1;
    while (*name == ' ' || *name == '\t') ++name;
    size_t nlen = strlen(name);
    while (nlen > 0 && (name[nlen - 1] == ' ' || name[nlen - 1] == '\t')) name[--nlen] = 0;
    while (*val == ' ' || *val == '\t') ++val;
    size_t vlen = strlen(val);
    while (vlen > 0 && (val[vlen - 1] == ' ' || val[vlen - 1] == '\t')) val[--vlen] = 0;
    if (!name[0]) return;

    char dom[128];
    snprintf(dom, sizeof(dom) - 1, "%s", host);
    dom[sizeof(dom) - 1] = 0;
    int subdom = 0;
    char path[128] = "/";
    int secure = 0;
    long long expires = 0; /* 0 = session cookie */
    while (attrs && *attrs) {
        char* nx = strchr(attrs, ';');
        if (nx) *nx = 0;
        while (*attrs == ' ' || *attrs == '\t') ++attrs;
        size_t al = strlen(attrs);
        while (al > 0 && (attrs[al - 1] == ' ' || attrs[al - 1] == '\t')) attrs[--al] = 0;
        if (ci_starts_with(attrs, "domain=")) {
            const char* d = attrs + 7;
            while (*d == ' ' || *d == '.') ++d;
            if (*d) {
                snprintf(dom, sizeof(dom) - 1, ".%s", d);
                dom[sizeof(dom) - 1] = 0;
                subdom = 1;
            }
        } else if (ci_starts_with(attrs, "path=")) {
            const char* pa = attrs + 5;
            if (*pa == '/') {
                snprintf(path, sizeof(path) - 1, "%s", pa);
                path[sizeof(path) - 1] = 0;
            }
        } else if (ci_eq(attrs, "secure")) {
            secure = 1;
        } else if (ci_starts_with(attrs, "max-age=")) {
            long ma = strtol(attrs + 8, NULL, 10);
            if (ma <= 0) expires = 1; /* expire immediately */
            else expires = (long long)time(NULL) + (long long)ma;
        }
        attrs = nx ? (nx + 1) : NULL;
    }

    unsigned long exp_u = (expires > 0) ? (unsigned long)expires : 0UL;
    char netscape[4608];
    /* Note: Xbox 360 XDK LIBCMT _vsnprintf does not support C99 %lld (treats it as 32-bit %ld,
     * which shifts varargs on Big-Endian PPC32 and corrupts name/val). Always use %lu here! */
    snprintf(netscape, sizeof(netscape) - 1, "%s\t%s\t%s\t%s\t%lu\t%s\t%s",
        dom, subdom ? "TRUE" : "FALSE", path, (secure || is_https) ? "TRUE" : "FALSE",
        exp_u, name, val);
    netscape[sizeof(netscape) - 1] = 0;
    xc_rt_mutex_lock(&g_dom_cookie_mtx);
    if (g_dom_cookie_count < XC_PENDING_DOM_COOKIES) {
        memcpy(g_dom_cookie_q[g_dom_cookie_count], netscape, sizeof(netscape));
        g_dom_cookie_count++;
    } else {
        /* Overwrite oldest slot if full */
        memmove(g_dom_cookie_q[0], g_dom_cookie_q[1], (XC_PENDING_DOM_COOKIES - 1) * sizeof(g_dom_cookie_q[0]));
        memcpy(g_dom_cookie_q[XC_PENDING_DOM_COOKIES - 1], netscape, sizeof(netscape));
    }
    xc_rt_mutex_unlock(&g_dom_cookie_mtx);
}

static CURL* ensure_curl_handle(void)
{
    if (!g_curl_inited) {
        curl_global_init(CURL_GLOBAL_DEFAULT);
        g_curl_inited = 1;
    }
    ensure_curl_share();
    if (!g_curl) {
        g_curl = curl_easy_init();
        if (g_curl) {
            if (g_curl_share) curl_easy_setopt(g_curl, CURLOPT_SHARE, g_curl_share);
            curl_easy_setopt(g_curl, CURLOPT_COOKIEFILE, g_cookie_jar_path);
            curl_easy_setopt(g_curl, CURLOPT_COOKIEJAR, g_cookie_jar_path);
        }
    }
    return g_curl;
}

void xc_https_flush_cookies(void)
{
    if (g_curl)
        curl_easy_setopt(g_curl, CURLOPT_COOKIELIST, "FLUSH");
}

void xc_https_clear_cookies(void)
{
    if (g_curl)
        curl_easy_setopt(g_curl, CURLOPT_COOKIELIST, "ALL");
    remove(g_cookie_jar_path);
}

const char* xc_curl_version_string(void)
{
    return curl_version();
}

typedef struct {
    CURL* easy;
    CurlReqCtx ctx;
    struct curl_slist* hdrs;
    const char* url;
    int active;
} PrefetchSlot;

unsigned xc_https_prefetch_batch(
    const char* const* urls,
    unsigned count,
    unsigned max_parallel,
    const char* ca_path,
    unsigned timeout_ms,
    const volatile int* cancel_flag,
    xc_prefetch_result_fn on_result)
{
    if (!urls || count == 0 || !on_result) return 0;
    if (cancel_flag && *cancel_flag) return 0;
    if (max_parallel == 0) max_parallel = 4;
    if (max_parallel > 8) max_parallel = 8;
    if (timeout_ms == 0) timeout_ms = 12000u;

    xc_xnet_sync_startup(NULL);
    ensure_curl_handle();

    CURLM* multi = curl_multi_init();
    if (!multi) return 0;
    curl_multi_setopt(multi, CURLMOPT_PIPELINING, (long)CURLPIPE_MULTIPLEX);
    curl_multi_setopt(multi, CURLMOPT_MAX_TOTAL_CONNECTIONS, (long)max_parallel);

    PrefetchSlot slots[8];
    memset(slots, 0, sizeof(slots));
    unsigned next_idx = 0;
    unsigned active_cnt = 0;
    unsigned ok_cnt = 0;

    while ((next_idx < count || active_cnt > 0) && !(cancel_flag && *cancel_flag)) {
        /* Fill free slots up to max_parallel */
        while (active_cnt < max_parallel && next_idx < count) {
            int s = -1;
            for (unsigned i = 0; i < max_parallel; ++i) {
                if (!slots[i].active) { s = (int)i; break; }
            }
            if (s < 0) break;
            const char* u = urls[next_idx++];
            if (!u || !*u) continue;
            CURL* e = curl_easy_init();
            if (!e) break;
            PrefetchSlot* sl = &slots[s];
            memset(sl, 0, sizeof(*sl));
            sl->easy = e;
            sl->url = u;
            sl->active = 1;
            sl->ctx.max_body = 2u * 1024u * 1024u; /* Prefetch up to 2 MB per asset into cache */
            sl->ctx.req_url = u;
            sl->ctx.cancel_flag = cancel_flag;

            curl_easy_setopt(e, CURLOPT_URL, u);
            curl_easy_setopt(e, CURLOPT_PRIVATE, sl);
            if (xc_https_allow_cookies_for_url(u) && g_curl_share) {
                curl_easy_setopt(e, CURLOPT_SHARE, g_curl_share);
                curl_easy_setopt(e, CURLOPT_COOKIEFILE, "");
            }
            curl_easy_setopt(e, CURLOPT_NOSIGNAL, 1L);
            curl_easy_setopt(e, CURLOPT_TCP_NODELAY, 1L);
            apply_network_privacy_opts(e);
            curl_easy_setopt(e, CURLOPT_BUFFERSIZE, 131072L);
            curl_easy_setopt(e, CURLOPT_USERAGENT, current_user_agent());
            curl_easy_setopt(e, CURLOPT_ACCEPT_ENCODING, "br, gzip, deflate");
            curl_easy_setopt(e, CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_2TLS);
            curl_easy_setopt(e, CURLOPT_PIPEWAIT, 1L);
            curl_easy_setopt(e, CURLOPT_SSL_VERIFYPEER, 1L);
            curl_easy_setopt(e, CURLOPT_SSL_VERIFYHOST, 2L);
            curl_easy_setopt(e, CURLOPT_SSLVERSION, CURL_SSLVERSION_TLSv1_2);
            if (ca_path && *ca_path)
                curl_easy_setopt(e, CURLOPT_CAINFO, ca_path);
            curl_easy_setopt(e, CURLOPT_FOLLOWLOCATION, 1L);
            curl_easy_setopt(e, CURLOPT_MAXREDIRS, 4L);
            curl_easy_setopt(e, CURLOPT_CONNECTTIMEOUT_MS, 4000L);
            curl_easy_setopt(e, CURLOPT_TIMEOUT_MS, (long)timeout_ms);
            curl_easy_setopt(e, CURLOPT_WRITEFUNCTION, curl_write_cb);
            curl_easy_setopt(e, CURLOPT_WRITEDATA, &sl->ctx);
            curl_easy_setopt(e, CURLOPT_HEADERFUNCTION, curl_header_cb);
            curl_easy_setopt(e, CURLOPT_HEADERDATA, &sl->ctx);
            curl_easy_setopt(e, CURLOPT_NOPROGRESS, 0L);
            curl_easy_setopt(e, CURLOPT_XFERINFOFUNCTION, curl_xferinfo_cb);
            curl_easy_setopt(e, CURLOPT_XFERINFODATA, &sl->ctx);

            sl->hdrs = curl_slist_append(sl->hdrs, g_accept_lang_hdr);
            if (strstr(u, "wikimedia.org") || strstr(u, "wikipedia.org"))
                sl->hdrs = curl_slist_append(sl->hdrs, "Referer: https://en.wikipedia.org/");
            if (sl->hdrs)
                curl_easy_setopt(e, CURLOPT_HTTPHEADER, sl->hdrs);

            curl_multi_add_handle(multi, e);
            ++active_cnt;
        }

        int still_running = 0;
        curl_multi_perform(multi, &still_running);

        int msgs_left = 0;
        CURLMsg* msg;
        while ((msg = curl_multi_info_read(multi, &msgs_left)) != NULL) {
            if (msg->msg != CURLMSG_DONE) continue;
            CURL* e = msg->easy_handle;
            PrefetchSlot* sl = NULL;
            curl_easy_getinfo(e, CURLINFO_PRIVATE, &sl);
            long http_code = 0;
            char* ctype = NULL;
            curl_easy_getinfo(e, CURLINFO_RESPONSE_CODE, &http_code);
            curl_easy_getinfo(e, CURLINFO_CONTENT_TYPE, &ctype);
            if (sl && msg->data.result == CURLE_OK && http_code == 200 && sl->ctx.body && sl->ctx.body_len > 0) {
                on_result(sl->url, (int)http_code, ctype ? ctype : "",
                          sl->ctx.hdrs ? (const char*)sl->ctx.hdrs : "",
                          sl->ctx.body, sl->ctx.body_len);
                ++ok_cnt;
            }
            curl_multi_remove_handle(multi, e);
            curl_easy_cleanup(e);
            if (sl) {
                if (sl->hdrs) curl_slist_free_all(sl->hdrs);
                free(sl->ctx.body);
                free(sl->ctx.hdrs);
                memset(sl, 0, sizeof(*sl));
            }
            if (active_cnt > 0) --active_cnt;
        }

        if (still_running > 0 && !(cancel_flag && *cancel_flag)) {
            int numfds = 0;
            curl_multi_wait(multi, NULL, 0, 25, &numfds);
        }
    }

    /* Cleanup any remaining slots if cancelled */
    for (unsigned i = 0; i < max_parallel; ++i) {
        if (slots[i].active) {
            curl_multi_remove_handle(multi, slots[i].easy);
            curl_easy_cleanup(slots[i].easy);
            if (slots[i].hdrs) curl_slist_free_all(slots[i].hdrs);
            free(slots[i].ctx.body);
            free(slots[i].ctx.hdrs);
            memset(&slots[i], 0, sizeof(slots[i]));
        }
    }
    curl_multi_cleanup(multi);
    return ok_cnt;
}

/* ============================================================================
 * Always-on Core 2 (HW 4) Parallel curl_multi Async Engine (6-way HTTP/2)
 * ============================================================================ */
typedef struct AsyncJob {
    struct AsyncJob* next;
    unsigned generation;
    char* url;
    char method[16];
    char* extra_headers;
    unsigned char* req_body;
    unsigned req_body_len;
    char ca_path[256];
    unsigned timeout_ms;
    void* user_data;
    unsigned start_ms;
    /* Completed fields */
    int ok;
    XcHttpsResponse resp;
    unsigned elapsed_ms;
} AsyncJob;

typedef struct {
    CURL* easy;
    struct curl_slist* hdrs;
    CurlReqCtx ctx;
    AsyncJob* job;
    int active;
    int retried_tls;
} AsyncSlot;

#define XC_ASYNC_MAX_PARALLEL 6

static void* g_async_mtx = NULL;
static AsyncJob* g_async_pend_head = NULL;
static AsyncJob* g_async_pend_tail = NULL;
static AsyncJob* g_async_done_head = NULL;
static AsyncJob* g_async_done_tail = NULL;
static volatile unsigned g_async_gen = 1;
static volatile int g_async_inflight = 0;
static volatile int g_async_pending = 0;
static volatile int g_async_started = 0;
static volatile int g_async_cancel_flag = 0;

static char* dup_cstr(const char* s)
{
    if (!s) return NULL;
    size_t n = strlen(s);
    char* p = (char*)malloc(n + 1);
    if (p) memcpy(p, s, n + 1);
    return p;
}

static void free_async_job(AsyncJob* j)
{
    if (!j) return;
    free(j->url);
    free(j->extra_headers);
    free(j->req_body);
    xc_https_response_free(&j->resp);
    free(j);
}

static void setup_async_slot_easy(AsyncSlot* sl, AsyncJob* j, int fresh_tls)
{
    CURL* e = sl->easy;
    memset(&sl->ctx, 0, sizeof(sl->ctx));
    sl->ctx.max_body = 0u;
    sl->ctx.req_url = j->url;
    sl->ctx.cancel_flag = &g_async_cancel_flag;

    curl_easy_setopt(e, CURLOPT_URL, j->url);
    curl_easy_setopt(e, CURLOPT_PRIVATE, sl);
    if (xc_https_allow_cookies_for_url(j->url)) {
        if (g_curl_share) curl_easy_setopt(e, CURLOPT_SHARE, g_curl_share);
        curl_easy_setopt(e, CURLOPT_COOKIEFILE, "");
    } else {
        curl_easy_setopt(e, CURLOPT_SHARE, NULL);
        curl_easy_setopt(e, CURLOPT_COOKIEFILE, NULL);
        curl_easy_setopt(e, CURLOPT_COOKIEJAR, NULL);
    }
    curl_easy_setopt(e, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(e, CURLOPT_TCP_NODELAY, 1L);
    apply_network_privacy_opts(e);
    curl_easy_setopt(e, CURLOPT_BUFFERSIZE, 131072L);
    curl_easy_setopt(e, CURLOPT_USERAGENT, current_user_agent());
    curl_easy_setopt(e, CURLOPT_ACCEPT_ENCODING, "br, gzip, deflate");
    curl_easy_setopt(e, CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_2TLS);
    curl_easy_setopt(e, CURLOPT_PIPEWAIT, 1L);
    curl_easy_setopt(e, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(e, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(e, CURLOPT_SSLVERSION, CURL_SSLVERSION_TLSv1_2);
    if (fresh_tls) {
        curl_easy_setopt(e, CURLOPT_FRESH_CONNECT, 1L);
        curl_easy_setopt(e, CURLOPT_FORBID_REUSE, 1L);
        curl_easy_setopt(e, CURLOPT_SSL_SESSIONID_CACHE, 0L);
    }
    if (j->ca_path[0])
        curl_easy_setopt(e, CURLOPT_CAINFO, j->ca_path);
    curl_easy_setopt(e, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(e, CURLOPT_MAXREDIRS, 4L);
    curl_easy_setopt(e, CURLOPT_AUTOREFERER, 1L);
    curl_easy_setopt(e, CURLOPT_CONNECTTIMEOUT_MS, 6000L);
    curl_easy_setopt(e, CURLOPT_TIMEOUT_MS, (long)(j->timeout_ms ? j->timeout_ms : 35000u));
    curl_easy_setopt(e, CURLOPT_WRITEFUNCTION, curl_write_cb);
    curl_easy_setopt(e, CURLOPT_WRITEDATA, &sl->ctx);
    curl_easy_setopt(e, CURLOPT_HEADERFUNCTION, curl_header_cb);
    curl_easy_setopt(e, CURLOPT_HEADERDATA, &sl->ctx);
    curl_easy_setopt(e, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(e, CURLOPT_XFERINFOFUNCTION, curl_xferinfo_cb);
    curl_easy_setopt(e, CURLOPT_XFERINFODATA, &sl->ctx);

    if (ci_eq(j->method, "HEAD")) {
        curl_easy_setopt(e, CURLOPT_NOBODY, 1L);
    } else if (ci_eq(j->method, "POST")) {
        curl_easy_setopt(e, CURLOPT_POST, 1L);
        curl_easy_setopt(e, CURLOPT_POSTFIELDS, j->req_body ? (const char*)j->req_body : "");
        curl_easy_setopt(e, CURLOPT_POSTFIELDSIZE, (long)j->req_body_len);
    } else if (!ci_eq(j->method, "GET")) {
        curl_easy_setopt(e, CURLOPT_CUSTOMREQUEST, j->method);
        if (j->req_body && j->req_body_len > 0) {
            curl_easy_setopt(e, CURLOPT_POSTFIELDS, (const char*)j->req_body);
            curl_easy_setopt(e, CURLOPT_POSTFIELDSIZE, (long)j->req_body_len);
        }
    }

    struct curl_slist* hdrs = NULL;
    hdrs = curl_slist_append(hdrs, "Expect:");
    int has_referer = 0;
    int has_accept_lang = 0;
    if (j->extra_headers && j->extra_headers[0]) {
        const char* p = j->extra_headers;
        while (*p) {
            const char* eol = p;
            while (*eol && *eol != '\r' && *eol != '\n') ++eol;
            size_t llen = (size_t)(eol - p);
            if (llen > 0 && llen < 2040) {
                char hbuf[2048];
                memcpy(hbuf, p, llen);
                hbuf[llen] = 0;
                /* Never let WebCore overwrite libcurl's Chrome UA or duplicate Cookie headers! */
                if (ci_starts_with(hbuf, "User-Agent:") || ci_starts_with(hbuf, "Cookie:")) {
                    p = eol;
                    while (*p == '\r' || *p == '\n') ++p;
                    continue;
                }
                if (ci_starts_with(hbuf, "Referer:")) has_referer = 1;
                if (ci_starts_with(hbuf, "Accept-Language:")) has_accept_lang = 1;
                hdrs = curl_slist_append(hdrs, hbuf);
            }
            p = eol;
            while (*p == '\r' || *p == '\n') ++p;
        }
    }
    if (!has_accept_lang)
        hdrs = curl_slist_append(hdrs, g_accept_lang_hdr);
    if (!has_referer) {
        if (strstr(j->url, "wikimedia.org") || strstr(j->url, "wikipedia.org")) {
            hdrs = curl_slist_append(hdrs, "Referer: https://en.wikipedia.org/");
        } else if (g_first_party_host[0]) {
            char ref_buf[160];
            snprintf(ref_buf, sizeof(ref_buf) - 1, "https://%s/", g_first_party_host);
            ref_buf[sizeof(ref_buf) - 1] = 0;
            curl_easy_setopt(e, CURLOPT_REFERER, ref_buf);
        }
    }
    sl->hdrs = hdrs;
    if (hdrs)
        curl_easy_setopt(e, CURLOPT_HTTPHEADER, hdrs);
}

static void* async_net_thread_main(void* arg)
{
    (void)arg;
    xc_xnet_sync_startup(NULL);
    ensure_curl_share();

    CURLM* multi = curl_multi_init();
    if (!multi) return NULL;
    curl_multi_setopt(multi, CURLMOPT_PIPELINING, (long)CURLPIPE_MULTIPLEX);
    curl_multi_setopt(multi, CURLMOPT_MAX_TOTAL_CONNECTIONS, (long)XC_ASYNC_MAX_PARALLEL);

    AsyncSlot slots[XC_ASYNC_MAX_PARALLEL];
    memset(slots, 0, sizeof(slots));
    int active_cnt = 0;
    unsigned local_gen = g_async_gen;

    for (;;) {
        unsigned cur_gen = g_async_gen;
        if (cur_gen != local_gen) {
            /* Cancel all in-flight transfers from old generation immediately */
            for (int i = 0; i < XC_ASYNC_MAX_PARALLEL; ++i) {
                if (slots[i].active) {
                    curl_multi_remove_handle(multi, slots[i].easy);
                    curl_easy_cleanup(slots[i].easy);
                    if (slots[i].hdrs) curl_slist_free_all(slots[i].hdrs);
                    free(slots[i].ctx.body);
                    free(slots[i].ctx.hdrs);
                    AsyncJob* j = slots[i].job;
                    if (j) {
                        j->ok = 0;
                        j->resp.error_code = XC_FETCH_ERR_CANCELLED;
                        j->elapsed_ms = xc_xnet_now_ms() - j->start_ms;
                        xc_rt_mutex_lock(&g_async_mtx);
                        j->next = NULL;
                        if (g_async_done_tail) g_async_done_tail->next = j;
                        else g_async_done_head = j;
                        g_async_done_tail = j;
                        xc_rt_mutex_unlock(&g_async_mtx);
                    }
                    memset(&slots[i], 0, sizeof(slots[i]));
                }
            }
            active_cnt = 0;
            g_async_inflight = 0;
            g_async_cancel_flag = 0;
            local_gen = cur_gen;
        }

        /* Fill free parallel slots from pending queue */
        while (active_cnt < XC_ASYNC_MAX_PARALLEL) {
            AsyncJob* j = NULL;
            xc_rt_mutex_lock(&g_async_mtx);
            if (g_async_pend_head) {
                j = g_async_pend_head;
                g_async_pend_head = j->next;
                if (!g_async_pend_head) g_async_pend_tail = NULL;
                j->next = NULL;
                if (g_async_pending > 0) --g_async_pending;
            }
            xc_rt_mutex_unlock(&g_async_mtx);
            if (!j) break;

            if (j->generation != g_async_gen) {
                j->ok = 0;
                j->resp.error_code = XC_FETCH_ERR_CANCELLED;
                xc_rt_mutex_lock(&g_async_mtx);
                j->next = NULL;
                if (g_async_done_tail) g_async_done_tail->next = j;
                else g_async_done_head = j;
                g_async_done_tail = j;
                xc_rt_mutex_unlock(&g_async_mtx);
                continue;
            }

            int s = -1;
            for (int i = 0; i < XC_ASYNC_MAX_PARALLEL; ++i) {
                if (!slots[i].active) { s = i; break; }
            }
            if (s < 0) break;

            CURL* e = curl_easy_init();
            if (!e) {
                j->ok = 0;
                j->resp.error_code = XC_FETCH_ERR_MEMORY;
                xc_rt_mutex_lock(&g_async_mtx);
                j->next = NULL;
                if (g_async_done_tail) g_async_done_tail->next = j;
                else g_async_done_head = j;
                g_async_done_tail = j;
                xc_rt_mutex_unlock(&g_async_mtx);
                continue;
            }

            AsyncSlot* sl = &slots[s];
            memset(sl, 0, sizeof(*sl));
            sl->easy = e;
            sl->job = j;
            sl->active = 1;
            j->start_ms = xc_xnet_now_ms();
            setup_async_slot_easy(sl, j, 0);
            curl_multi_add_handle(multi, e);
            ++active_cnt;
            g_async_inflight = active_cnt;
        }

        if (active_cnt == 0) {
            xc_rt_sleep_ns(6000000LL); /* 6ms idle wait */
            continue;
        }

        int still_running = 0;
        curl_multi_perform(multi, &still_running);

        int msgs_left = 0;
        CURLMsg* msg;
        while ((msg = curl_multi_info_read(multi, &msgs_left)) != NULL) {
            if (msg->msg != CURLMSG_DONE) continue;
            CURL* e = msg->easy_handle;
            AsyncSlot* sl = NULL;
            curl_easy_getinfo(e, CURLINFO_PRIVATE, &sl);
            CURLcode rc = msg->data.result;

            /* Automatic clean TLS retry once on stale connection / rc=35 */
            if (sl && !sl->retried_tls && sl->job && sl->job->generation == g_async_gen &&
                (rc == CURLE_SSL_CONNECT_ERROR || rc == CURLE_RECV_ERROR ||
                 rc == CURLE_SEND_ERROR || rc == CURLE_GOT_NOTHING)) {
                curl_multi_remove_handle(multi, e);
                curl_easy_cleanup(e);
                if (sl->hdrs) { curl_slist_free_all(sl->hdrs); sl->hdrs = NULL; }
                free(sl->ctx.body); sl->ctx.body = NULL;
                free(sl->ctx.hdrs); sl->ctx.hdrs = NULL;
                CURL* e2 = curl_easy_init();
                if (e2) {
                    sl->easy = e2;
                    sl->retried_tls = 1;
                    setup_async_slot_easy(sl, sl->job, 1);
                    curl_multi_add_handle(multi, e2);
                    continue;
                }
                /* OOM during TLS retry: e was already cleaned up — fail job cleanly without UAF/double-free */
                if (sl->job) {
                    AsyncJob* j = sl->job;
                    j->elapsed_ms = xc_xnet_now_ms() - j->start_ms;
                    j->ok = 0;
                    j->resp.error_code = XC_FETCH_ERR_MEMORY;
                    xc_rt_mutex_lock(&g_async_mtx);
                    j->next = NULL;
                    if (g_async_done_tail) g_async_done_tail->next = j;
                    else g_async_done_head = j;
                    g_async_done_tail = j;
                    xc_rt_mutex_unlock(&g_async_mtx);
                }
                sl->easy = NULL;
                sl->job = NULL;
                sl->active = 0;
                --active_cnt;
                g_async_inflight = active_cnt;
                continue;
            }

            long http_code = 0;
            long redirs = 0;
            char* eff_url = NULL;
            char* ctype = NULL;
            curl_easy_getinfo(e, CURLINFO_RESPONSE_CODE, &http_code);
            curl_easy_getinfo(e, CURLINFO_REDIRECT_COUNT, &redirs);
            curl_easy_getinfo(e, CURLINFO_EFFECTIVE_URL, &eff_url);
            curl_easy_getinfo(e, CURLINFO_CONTENT_TYPE, &ctype);

            curl_multi_remove_handle(multi, e);
            curl_easy_cleanup(e);

            if (sl && sl->job) {
                AsyncJob* j = sl->job;
                j->elapsed_ms = xc_xnet_now_ms() - j->start_ms;
                j->resp.http_status = (unsigned)(http_code > 0 ? http_code : 0);
                j->resp.redirects = (unsigned)(redirs > 0 ? redirs : 0);
                if (eff_url && eff_url[0]) {
                    strncpy(j->resp.final_url, eff_url, sizeof(j->resp.final_url) - 1);
                    j->resp.final_url[sizeof(j->resp.final_url) - 1] = 0;
                }
                if (ctype && ctype[0]) {
                    strncpy(j->resp.content_type, ctype, sizeof(j->resp.content_type) - 1);
                    j->resp.content_type[sizeof(j->resp.content_type) - 1] = 0;
                }
                if (sl->ctx.hdrs && sl->ctx.hdrs_len > 0) {
                    j->resp.response_headers = (char*)sl->ctx.hdrs;
                    j->resp.response_headers_len = sl->ctx.hdrs_len;
                    sl->ctx.hdrs = NULL;
                }
                if (rc == CURLE_OK && j->generation == g_async_gen) {
                    j->resp.body = sl->ctx.body;
                    j->resp.length = sl->ctx.body_len;
                    sl->ctx.body = NULL;
                    if (j->resp.http_status >= 200 && j->resp.http_status < 300) {
                        j->resp.error_code = XC_FETCH_OK;
                        j->ok = 1;
                    } else {
                        j->resp.error_code = XC_FETCH_ERR_HTTP_STATUS;
                        j->resp.native_error = (int)j->resp.http_status;
                        j->ok = 0;
                    }
                } else {
                    j->ok = 0;
                    j->resp.native_error = (int)rc;
                    j->resp.error_code = (j->generation != g_async_gen || rc == CURLE_ABORTED_BY_CALLBACK)
                        ? XC_FETCH_ERR_CANCELLED : XC_FETCH_ERR_CONNECT;
                }

                if (sl->hdrs) curl_slist_free_all(sl->hdrs);
                free(sl->ctx.body);
                free(sl->ctx.hdrs);
                memset(sl, 0, sizeof(*sl));

                xc_rt_mutex_lock(&g_async_mtx);
                j->next = NULL;
                if (g_async_done_tail) g_async_done_tail->next = j;
                else g_async_done_head = j;
                g_async_done_tail = j;
                xc_rt_mutex_unlock(&g_async_mtx);
            } else if (sl) {
                if (sl->hdrs) curl_slist_free_all(sl->hdrs);
                free(sl->ctx.body);
                free(sl->ctx.hdrs);
                memset(sl, 0, sizeof(*sl));
            }
            if (active_cnt > 0) --active_cnt;
            g_async_inflight = active_cnt;
        }

        if (still_running > 0 && g_async_gen == local_gen) {
            int numfds = 0;
            curl_multi_wait(multi, NULL, 0, 15, &numfds);
        }
    }
    return NULL;
}

static void ensure_async_net_thread(void)
{
    if (g_async_started) return;
    xc_rt_mutex_lock(&g_async_mtx);
    if (!g_async_started) {
        g_async_started = 1;
        xc_rt_thread th;
        if (xc_rt_thread_create_with_stack(&th, async_net_thread_main, NULL, 256u * 1024u) == 0)
            xc_rt_thread_detach(&th);
        else
            g_async_started = 0;
    }
    xc_rt_mutex_unlock(&g_async_mtx);
}

unsigned xc_https_async_submit(
    const char* url,
    const XcHttpsRequestOptions* opts,
    const char* ca_path,
    unsigned timeout_ms,
    void* user_data)
{
    if (!url || !*url) return 0;
    ensure_async_net_thread();
    AsyncJob* j = (AsyncJob*)calloc(1, sizeof(AsyncJob));
    if (!j) return 0;
    j->url = dup_cstr(url);
    if (!j->url) {
        free(j);
        return 0;
    }
    const char* meth = (opts && opts->method && opts->method[0]) ? opts->method : "GET";
    strncpy(j->method, meth, sizeof(j->method) - 1);
    if (opts && opts->extra_headers && opts->extra_headers[0])
        j->extra_headers = dup_cstr(opts->extra_headers);
    if (opts && opts->body && opts->body_len > 0) {
        j->req_body = (unsigned char*)malloc(opts->body_len);
        if (j->req_body) {
            memcpy(j->req_body, opts->body, opts->body_len);
            j->req_body_len = opts->body_len;
        }
    }
    if (ca_path && *ca_path)
        strncpy(j->ca_path, ca_path, sizeof(j->ca_path) - 1);
    j->timeout_ms = timeout_ms ? timeout_ms : 20000u;
    j->user_data = user_data;

    xc_rt_mutex_lock(&g_async_mtx);
    j->generation = g_async_gen;
    g_async_cancel_flag = 0;
    j->next = NULL;
    if (g_async_pend_tail) g_async_pend_tail->next = j;
    else g_async_pend_head = j;
    g_async_pend_tail = j;
    ++g_async_pending;
    xc_rt_mutex_unlock(&g_async_mtx);
    return 1;
}

int xc_https_async_poll_done(
    void** out_user_data,
    int* out_ok,
    XcHttpsResponse* out_resp,
    unsigned* out_ms)
{
    AsyncJob* j = NULL;
    xc_rt_mutex_lock(&g_async_mtx);
    if (g_async_done_head) {
        j = g_async_done_head;
        g_async_done_head = j->next;
        if (!g_async_done_head) g_async_done_tail = NULL;
        j->next = NULL;
    }
    xc_rt_mutex_unlock(&g_async_mtx);
    if (!j) return 0;
    if (out_user_data) *out_user_data = j->user_data;
    if (out_ok) *out_ok = j->ok;
    if (out_resp) {
        *out_resp = j->resp;
        memset(&j->resp, 0, sizeof(j->resp));
    }
    if (out_ms) *out_ms = j->elapsed_ms;
    free_async_job(j);
    return 1;
}

void xc_https_async_cancel_all(void)
{
    xc_rt_mutex_lock(&g_async_mtx);
    ++g_async_gen;
    g_async_cancel_flag = 1;
    xc_rt_mutex_unlock(&g_async_mtx);
}

int xc_https_async_active_count(void)
{
    return g_async_pending + g_async_inflight;
}

int xc_https_request(
    const char* url,
    const XcHttpsRequestOptions* opts,
    const char* ca_path,
    unsigned max_redirects,
    unsigned timeout_ms,
    const volatile int* cancel_flag,
    void (*trace)(const char*),
    XcHttpsResponse* out)
{
    if (!out) return 0;
    memset(out, 0, sizeof(*out));
    if (!url || !*url || (!ci_starts_with(url, "https://") && !ci_starts_with(url, "http://"))) {
        out->error_code = XC_FETCH_ERR_URL;
        return 0;
    }
    if (cancel_flag && *cancel_flag) {
        out->error_code = XC_FETCH_ERR_CANCELLED;
        return 0;
    }
    if (timeout_ms == 0) timeout_ms = 15000u;

    /* Make sure XNet is initialized before libcurl opens sockets */
    xc_xnet_sync_startup(trace);

    CURL* curl = ensure_curl_handle();
    if (!curl) {
        out->error_code = XC_FETCH_ERR_MEMORY;
        return 0;
    }

    /* Reset per-request options while preserving live Keep-Alive/HTTP2 connections & DNS/TLS cache */
    curl_easy_reset(curl);

    CurlReqCtx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.max_body = 0u; /* Unlimited: bounded only by real Xbox 360 available RAM (realloc) */
    ctx.req_url = url;
    ctx.cancel_flag = cancel_flag;

    const char* method = (opts && opts->method && opts->method[0]) ? opts->method : "GET";

    char errbuf[CURL_ERROR_SIZE];
    errbuf[0] = 0;
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, errbuf);
    curl_easy_setopt(curl, CURLOPT_URL, url);
    if (xc_https_allow_cookies_for_url(url)) {
        if (g_curl_share) curl_easy_setopt(curl, CURLOPT_SHARE, g_curl_share);
        curl_easy_setopt(curl, CURLOPT_COOKIEFILE, g_cookie_jar_path);
        curl_easy_setopt(curl, CURLOPT_COOKIEJAR, g_cookie_jar_path);
        flush_pending_dom_cookies(curl);
    } else {
        curl_easy_setopt(curl, CURLOPT_SHARE, NULL);
        curl_easy_setopt(curl, CURLOPT_COOKIEFILE, NULL);
        curl_easy_setopt(curl, CURLOPT_COOKIEJAR, NULL);
    }
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_TCP_NODELAY, 1L);
    apply_network_privacy_opts(curl);
    curl_easy_setopt(curl, CURLOPT_BUFFERSIZE, 131072L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, current_user_agent());
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "br, gzip, deflate");
    curl_easy_setopt(curl, CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_2TLS);
    curl_easy_setopt(curl, CURLOPT_PIPEWAIT, 1L);

    /* TLS verification with Mozilla CA bundle */
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(curl, CURLOPT_SSLVERSION, CURL_SSLVERSION_TLSv1_2);
    if (ca_path && *ca_path)
        curl_easy_setopt(curl, CURLOPT_CAINFO, ca_path);

    /* Redirects & timeouts */
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, max_redirects > 0 ? 1L : 0L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, (long)max_redirects);
    curl_easy_setopt(curl, CURLOPT_AUTOREFERER, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, 6000L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, (long)timeout_ms);

    /* Callbacks for body, headers, and instant cancel */
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &ctx);
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, curl_header_cb);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, &ctx);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, curl_xferinfo_cb);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &ctx);

    /* HTTP method & optional request body */
    if (ci_eq(method, "HEAD")) {
        curl_easy_setopt(curl, CURLOPT_NOBODY, 1L);
    } else if (ci_eq(method, "POST")) {
        curl_easy_setopt(curl, CURLOPT_POST, 1L);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, (opts && opts->body) ? (const char*)opts->body : "");
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, (long)(opts ? opts->body_len : 0u));
    } else if (!ci_eq(method, "GET")) {
        curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, method);
        if (opts && opts->body && opts->body_len > 0) {
            curl_easy_setopt(curl, CURLOPT_POSTFIELDS, (const char*)opts->body);
            curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, (long)opts->body_len);
        }
    }

    /* Request headers (let libcurl's shared cookie engine + Chrome UA remain authoritative) */
    struct curl_slist* req_hdrs = NULL;
    req_hdrs = curl_slist_append(req_hdrs, "Expect:");
    int has_accept = 0;
    int has_accept_lang = 0;
    int has_sec_fetch = 0;
    int has_sec_ch_ua = 0;
    int has_upgrade_ir = 0;
    int has_referer = 0;
    if (opts && opts->extra_headers && opts->extra_headers[0]) {
        const char* p = opts->extra_headers;
        while (*p) {
            const char* eol = p;
            while (*eol && *eol != '\r' && *eol != '\n') ++eol;
            size_t llen = (size_t)(eol - p);
            if (llen > 0 && llen < 2040) {
                char hbuf[2048];
                memcpy(hbuf, p, llen);
                hbuf[llen] = 0;
                if (ci_starts_with(hbuf, "User-Agent:") || ci_starts_with(hbuf, "Cookie:")) {
                    p = eol;
                    while (*p == '\r' || *p == '\n') ++p;
                    continue;
                }
                if (ci_starts_with(hbuf, "Accept:")) has_accept = 1;
                if (ci_starts_with(hbuf, "Accept-Language:")) has_accept_lang = 1;
                if (ci_starts_with(hbuf, "Sec-Fetch-")) has_sec_fetch = 1;
                if (ci_starts_with(hbuf, "Sec-CH-UA")) has_sec_ch_ua = 1;
                if (ci_starts_with(hbuf, "Upgrade-Insecure-Requests:")) has_upgrade_ir = 1;
                if (ci_starts_with(hbuf, "Referer:")) has_referer = 1;
                req_hdrs = curl_slist_append(req_hdrs, hbuf);
            }
            p = eol;
            while (*p == '\r' || *p == '\n') ++p;
        }
    }
    if (!has_accept)
        req_hdrs = curl_slist_append(req_hdrs, "Accept: text/html,application/xhtml+xml,application/xml;q=0.9,image/avif,image/webp,image/apng,*/*;q=0.8");
    if (!has_accept_lang)
        req_hdrs = curl_slist_append(req_hdrs, g_accept_lang_hdr);
    if (!has_sec_ch_ua) {
        req_hdrs = curl_slist_append(req_hdrs, "Sec-CH-UA: \"Google Chrome\";v=\"131\", \"Chromium\";v=\"131\", \"Not_A Brand\";v=\"24\"");
        req_hdrs = curl_slist_append(req_hdrs, g_mobile_ua ? "Sec-CH-UA-Mobile: ?1" : "Sec-CH-UA-Mobile: ?0");
        req_hdrs = curl_slist_append(req_hdrs, g_mobile_ua ? "Sec-CH-UA-Platform: \"Android\"" : "Sec-CH-UA-Platform: \"Windows\"");
    }
    if (!has_upgrade_ir)
        req_hdrs = curl_slist_append(req_hdrs, "Upgrade-Insecure-Requests: 1");
    if (!has_sec_fetch) {
        req_hdrs = curl_slist_append(req_hdrs, "Sec-Fetch-Dest: document");
        req_hdrs = curl_slist_append(req_hdrs, "Sec-Fetch-Mode: navigate");
        req_hdrs = curl_slist_append(req_hdrs, has_referer ? "Sec-Fetch-Site: same-origin" : "Sec-Fetch-Site: none");
        req_hdrs = curl_slist_append(req_hdrs, "Sec-Fetch-User: ?1");
    }
    if (req_hdrs)
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, req_hdrs);

    CURLcode rc = curl_easy_perform(curl);
    /* Auto-retry once on fresh connection without stale TLS session if Keep-Alive/TLS resumption failed (e.g. GitHub rc=35) */
    if ((rc == CURLE_SSL_CONNECT_ERROR || rc == CURLE_RECV_ERROR || rc == CURLE_SEND_ERROR || rc == CURLE_GOT_NOTHING)
        && !(cancel_flag && *cancel_flag) && !ctx.cancelled) {
        ctx.body_len = 0;
        if (ctx.body) ctx.body[0] = 0;
        ctx.hdrs_len = 0;
        if (ctx.hdrs) ctx.hdrs[0] = 0;
        curl_easy_setopt(curl, CURLOPT_FRESH_CONNECT, 1L);
        curl_easy_setopt(curl, CURLOPT_SSL_SESSIONID_CACHE, 0L);
        rc = curl_easy_perform(curl);
    }

    if (req_hdrs)
        curl_slist_free_all(req_hdrs);

    long http_code = 0;
    long redir_cnt = 0;
    char* eff_url = NULL;
    char* ctype = NULL;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    curl_easy_getinfo(curl, CURLINFO_REDIRECT_COUNT, &redir_cnt);
    curl_easy_getinfo(curl, CURLINFO_EFFECTIVE_URL, &eff_url);
    curl_easy_getinfo(curl, CURLINFO_CONTENT_TYPE, &ctype);

    out->http_status = (unsigned)(http_code > 0 ? http_code : 0);
    out->redirects = (unsigned)(redir_cnt > 0 ? redir_cnt : 0);
    snprintf(out->final_url, sizeof(out->final_url) - 1, "%s", (eff_url && *eff_url) ? eff_url : url);
    out->final_url[sizeof(out->final_url) - 1] = 0;
    if (ctype && *ctype) {
        snprintf(out->content_type, sizeof(out->content_type) - 1, "%s", ctype);
        out->content_type[sizeof(out->content_type) - 1] = 0;
    }
    snprintf(out->tls_version, sizeof(out->tls_version) - 1, "libcurl-BoringSSL");
    out->response_headers = (char*)ctx.hdrs;
    out->response_headers_len = ctx.hdrs_len;

    if (trace) {
        char tbuf[512];
        snprintf(tbuf, sizeof(tbuf) - 1, "libcurl status=%u bytes=%u redirs=%u rc=%d (%s) detail=%s\r\n",
                 out->http_status, ctx.body_len, out->redirects, (int)rc, curl_easy_strerror(rc),
                 errbuf[0] ? errbuf : "-");
        tbuf[sizeof(tbuf) - 1] = 0;
        trace_line(trace, tbuf);
    }

    if (rc != CURLE_OK) {
        free(ctx.body);
        out->native_error = (int)rc;
        if (ctx.cancelled || rc == CURLE_ABORTED_BY_CALLBACK || rc == CURLE_OPERATION_TIMEDOUT)
            out->error_code = XC_FETCH_ERR_CANCELLED;
        else if (ctx.body_overflow)
            out->error_code = XC_FETCH_ERR_MEMORY;
        else if (rc == CURLE_TOO_MANY_REDIRECTS)
            out->error_code = XC_FETCH_ERR_REDIRECT_LOOP;
        else if (rc == CURLE_SSL_CONNECT_ERROR || rc == CURLE_PEER_FAILED_VERIFICATION ||
                 rc == CURLE_SSL_CACERT_BADFILE || rc == CURLE_SSL_CERTPROBLEM)
            out->error_code = XC_FETCH_ERR_TLS;
        else if (rc == CURLE_BAD_CONTENT_ENCODING)
            out->error_code = XC_FETCH_ERR_GZIP;
        else if (rc == CURLE_URL_MALFORMAT)
            out->error_code = XC_FETCH_ERR_URL;
        else
            out->error_code = XC_FETCH_ERR_CONNECT;
        return 0;
    }

    out->body = ctx.body;
    out->length = ctx.body_len;
    if (out->http_status < 200 || out->http_status >= 300) {
        out->error_code = XC_FETCH_ERR_HTTP_STATUS;
        out->native_error = (int)out->http_status;
        return 0;
    }
    out->error_code = XC_FETCH_OK;
    if (ctx.saw_set_cookie)
        xc_https_flush_cookies();
    return 1;
}

int xc_https_fetch(
    const char* url,
    const char* ca_path,
    unsigned max_redirects,
    unsigned timeout_ms,
    const volatile int* cancel_flag,
    void (*trace)(const char*),
    XcHttpsResponse* out)
{
    return xc_https_request(url, NULL, ca_path, max_redirects, timeout_ms, cancel_flag, trace, out);
}

void xc_https_response_free(XcHttpsResponse* resp)
{
    if (!resp) return;
    if (resp->body) {
        free(resp->body);
        resp->body = NULL;
        resp->length = 0;
    }
    if (resp->response_headers) {
        free(resp->response_headers);
        resp->response_headers = NULL;
        resp->response_headers_len = 0;
    }
}

unsigned xc_https_verify_local_tls_stack(const char* ca_path, void (*trace)(const char*))
{
    unsigned failures = 0;
    char msg[256];

    // 1. Console clock sanity
    time_t now = time(NULL);
    int clock_ok = (now >= (time_t)1704067200) ? 1 : 0;
    if (!clock_ok) ++failures;
    snprintf(msg, sizeof(msg), "gate-clock unix_time=%lu pass=%d\r\n", (unsigned long)now, clock_ok);
    trace_line(trace, msg);

    // 2. BoringSSL SSL_CTX + Mozilla cacert.pem load
    SSL_CTX* ctx = SSL_CTX_new(TLS_client_method());
    int ca_ok = 0;
    if (ctx) {
        SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, NULL);
        SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION);
        ca_ok = (ca_path && SSL_CTX_load_verify_locations(ctx, ca_path, NULL) == 1) ? 1 : 0;
        SSL_CTX_free(ctx);
    }
    if (!ca_ok) ++failures;
    snprintf(msg, sizeof(msg), "gate-ca-bundle-load path=%s pass=%d\r\n", ca_path ? ca_path : "", ca_ok);
    trace_line(trace, msg);

    // 3. Missing CA bundle must fail closed
    SSL_CTX* ctx2 = SSL_CTX_new(TLS_client_method());
    int bad_ca_rejected = 0;
    if (ctx2) {
        bad_ca_rejected = (SSL_CTX_load_verify_locations(ctx2, "game:\\does-not-exist-ca.pem", NULL) == 0) ? 1 : 0;
        SSL_CTX_free(ctx2);
    }
    if (!bad_ca_rejected) ++failures;
    snprintf(msg, sizeof(msg), "gate-ca-missing-reject pass=%d\r\n", bad_ca_rejected);
    trace_line(trace, msg);

    // 4. zlib gzip round-trip (verifies Content-Encoding: gzip path on PPC32BE)
    const char* sample = "<!doctype html><html><body><h1>Gzip Roundtrip OK</h1><p>Xbox 360 BoringSSL + zlib + WebCore</p></body></html>";
    unsigned sample_len = (unsigned)strlen(sample);
    unsigned char gz[512];
    z_stream zs;
    memset(&zs, 0, sizeof(zs));
    int gzip_ok = 0;
    if (deflateInit2(&zs, Z_DEFAULT_COMPRESSION, Z_DEFLATED, 16 + MAX_WBITS, 8, Z_DEFAULT_STRATEGY) == Z_OK) {
        zs.next_in = (Bytef*)sample;
        zs.avail_in = sample_len;
        zs.next_out = gz;
        zs.avail_out = sizeof(gz);
        if (deflate(&zs, Z_FINISH) == Z_STREAM_END) {
            unsigned gz_len = sizeof(gz) - zs.avail_out;
            unsigned char* out_buf = NULL;
            unsigned out_len = 0;
            if (gunzip_buffer(gz, gz_len, &out_buf, &out_len, 65536) &&
                out_len == sample_len && memcmp(out_buf, sample, sample_len) == 0) {
                gzip_ok = 1;
            }
            free(out_buf);
        }
        deflateEnd(&zs);
    }
    if (!gzip_ok) ++failures;
    snprintf(msg, sizeof(msg), "gate-gzip-roundtrip bytes=%u pass=%d\r\n", sample_len, gzip_ok);
    trace_line(trace, msg);

    return failures;
}

typedef struct {
    FILE* fp;
    unsigned done_bytes;
    const volatile int* cancel_flag;
    xc_download_progress_fn on_progress;
    void* userdata;
} DlStreamCtx;

static size_t dl_write_cb(char* ptr, size_t size, size_t nmemb, void* ud)
{
    DlStreamCtx* ctx = (DlStreamCtx*)ud;
    if (!ctx || !ctx->fp) return 0;
    if (ctx->cancel_flag && *ctx->cancel_flag) return 0;
    size_t n = fwrite(ptr, size, nmemb, ctx->fp);
    ctx->done_bytes += (unsigned)(n * size);
    return n * size;
}

static int dl_xfer_cb(void* ud, curl_off_t dltotal, curl_off_t dlnow, curl_off_t ultotal, curl_off_t ulnow)
{
    (void)ultotal; (void)ulnow;
    DlStreamCtx* ctx = (DlStreamCtx*)ud;
    if (!ctx) return 0;
    if (ctx->cancel_flag && *ctx->cancel_flag) return 1;
    if (ctx->on_progress)
        ctx->on_progress((unsigned)dlnow, (unsigned)(dltotal > 0 ? dltotal : 0), ctx->userdata);
    return 0;
}

int xc_https_download_to_file(
    const char* url,
    const char* dest_path,
    const char* ca_path,
    const volatile int* cancel_flag,
    xc_download_progress_fn on_progress,
    void* userdata,
    unsigned* out_bytes)
{
    if (out_bytes) *out_bytes = 0;
    if (!url || !*url || !dest_path || !*dest_path) return 0;
    FILE* fp = fopen(dest_path, "wb");
    if (!fp) return 0;

    xc_xnet_sync_startup(NULL);
    ensure_curl_handle();
    CURL* curl = curl_easy_init();
    if (!curl) { fclose(fp); remove(dest_path); return 0; }

    DlStreamCtx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.fp = fp;
    ctx.cancel_flag = cancel_flag;
    ctx.on_progress = on_progress;
    ctx.userdata = userdata;

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, current_user_agent());
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 6L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_TCP_NODELAY, 1L);
    apply_network_privacy_opts(curl);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    if (ca_path && *ca_path) curl_easy_setopt(curl, CURLOPT_CAINFO, ca_path);
    if (g_curl_share) curl_easy_setopt(curl, CURLOPT_SHARE, g_curl_share);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, dl_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &ctx);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, dl_xfer_cb);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &ctx);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, 15000L);

    CURLcode rc = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    curl_easy_cleanup(curl);
    fclose(fp);

    if (out_bytes) *out_bytes = ctx.done_bytes;
    if (rc != CURLE_OK || status < 200 || status >= 300) {
        remove(dest_path);
        return 0;
    }
    if (on_progress) on_progress(ctx.done_bytes, ctx.done_bytes, userdata);
    return 1;
}
