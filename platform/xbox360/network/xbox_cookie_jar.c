#include "xbox_cookie_jar.h"
#include "../runtime/thread_api.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef snprintf
#define snprintf _snprintf
#endif

#define XC_MAX_COOKIES 256
#define XC_COOKIE_HOST_MAX 128
#define XC_COOKIE_PATH_MAX 128
#define XC_COOKIE_NAME_MAX 128
#define XC_COOKIE_VAL_MAX 2048

static void* g_cookie_mtx = NULL;

typedef struct {
    int used;
    char domain[XC_COOKIE_HOST_MAX];
    char path[XC_COOKIE_PATH_MAX];
    char name[XC_COOKIE_NAME_MAX];
    char value[XC_COOKIE_VAL_MAX];
    int host_only;
    int secure;
    int http_only;
} XcCookieEntry;

static XcCookieEntry g_cookies[XC_MAX_COOKIES];

static void str_to_lower(char* s)
{
    for (; *s; ++s) {
        if (*s >= 'A' && *s <= 'Z')
            *s = (char)(*s - 'A' + 'a');
    }
}

static int ci_starts_with(const char* s, const char* prefix)
{
    while (*prefix) {
        char a = *s++;
        char b = *prefix++;
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) return 0;
    }
    return 1;
}

static int ci_equals(const char* a, const char* b)
{
    while (*a && *b) {
        char ca = *a++, cb = *b++;
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
        if (ca != cb) return 0;
    }
    return *a == 0 && *b == 0;
}

static void trim_ws(char* s)
{
    char* p = s;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
    if (p != s) memmove(s, p, strlen(p) + 1);
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n'))
        s[--n] = 0;
}

static int parse_url_parts(const char* url, int* out_https, char* out_host, unsigned host_cap, char* out_path, unsigned path_cap)
{
    *out_https = 0;
    out_host[0] = 0;
    snprintf(out_path, path_cap, "/");
    if (!url || !url[0]) return 0;

    const char* p = url;
    if (ci_starts_with(p, "https://")) {
        *out_https = 1;
        p += 8;
    } else if (ci_starts_with(p, "http://")) {
        *out_https = 0;
        p += 7;
    } else if (ci_starts_with(p, "about:")) {
        /* Support about:tests / about:home local cookie testing */
        snprintf(out_host, host_cap, "about.local");
        snprintf(out_path, path_cap, "/");
        return 1;
    } else {
        return 0;
    }

    const char* slash = strchr(p, '/');
    const char* q = strchr(p, '?');
    const char* hash = strchr(p, '#');
    const char* end = p + strlen(p);
    if (slash && slash < end) end = slash;
    if (q && q < end) end = q;
    if (hash && hash < end) end = hash;
    const char* colon = strchr(p, ':');
    const char* host_end = (colon && colon < end) ? colon : end;

    unsigned hlen = (unsigned)(host_end - p);
    if (hlen == 0 || hlen >= host_cap) return 0;
    memcpy(out_host, p, hlen);
    out_host[hlen] = 0;
    str_to_lower(out_host);

    if (slash && (!q || slash < q) && (!hash || slash < hash)) {
        const char* pend = slash + strlen(slash);
        if (q && q < pend) pend = q;
        if (hash && hash < pend) pend = hash;
        unsigned plen = (unsigned)(pend - slash);
        if (plen >= path_cap) plen = path_cap - 1;
        memcpy(out_path, slash, plen);
        out_path[plen] = 0;
    }
    return 1;
}

static int domain_matches(const char* req_host, const char* cookie_domain, int host_only)
{
    if (ci_equals(req_host, cookie_domain))
        return 1;
    if (host_only)
        return 0;
    size_t rlen = strlen(req_host);
    size_t clen = strlen(cookie_domain);
    if (rlen <= clen)
        return 0;
    if (req_host[rlen - clen - 1] != '.')
        return 0;
    return ci_equals(req_host + (rlen - clen), cookie_domain);
}

static int path_matches(const char* req_path, const char* cookie_path)
{
    size_t clen = strlen(cookie_path);
    if (clen == 0 || (clen == 1 && cookie_path[0] == '/'))
        return 1;
    if (strncmp(req_path, cookie_path, clen) != 0)
        return 0;
    return req_path[clen] == 0 || req_path[clen] == '/' || cookie_path[clen - 1] == '/';
}

int xc_cookie_jar_set(const char* url, const char* cookie_line, int is_dom)
{
    int is_https = 0;
    char host[XC_COOKIE_HOST_MAX];
    char path[XC_COOKIE_PATH_MAX];
    if (!cookie_line || !cookie_line[0])
        return 0;
    if (!parse_url_parts(url, &is_https, host, sizeof(host), path, sizeof(path)))
        return 0;

    /* Copy line so we can split on ';' (always NUL-terminated on MSVC/XDK _snprintf) */
    char buf[4096];
    snprintf(buf, sizeof(buf) - 1, "%s", cookie_line);
    buf[sizeof(buf) - 1] = 0;

    char* semi = strchr(buf, ';');
    char* attrs = NULL;
    if (semi) {
        *semi = 0;
        attrs = semi + 1;
    }

    char* eq = strchr(buf, '=');
    if (!eq) return 0;
    *eq = 0;
    char name[XC_COOKIE_NAME_MAX];
    char val[XC_COOKIE_VAL_MAX];
    snprintf(name, sizeof(name) - 1, "%s", buf);
    name[sizeof(name) - 1] = 0;
    snprintf(val, sizeof(val) - 1, "%s", eq + 1);
    val[sizeof(val) - 1] = 0;
    trim_ws(name);
    trim_ws(val);
    if (!name[0]) return 0;

    XcCookieEntry entry;
    memset(&entry, 0, sizeof(entry));
    entry.used = 1;
    snprintf(entry.domain, sizeof(entry.domain) - 1, "%s", host);
    entry.domain[sizeof(entry.domain) - 1] = 0;
    snprintf(entry.path, sizeof(entry.path) - 1, "/");
    entry.path[sizeof(entry.path) - 1] = 0;
    snprintf(entry.name, sizeof(entry.name) - 1, "%s", name);
    entry.name[sizeof(entry.name) - 1] = 0;
    snprintf(entry.value, sizeof(entry.value) - 1, "%s", val);
    entry.value[sizeof(entry.value) - 1] = 0;
    entry.host_only = 1;
    entry.secure = 0;
    entry.http_only = 0;

    int expired = 0;
    while (attrs && *attrs) {
        char* next = strchr(attrs, ';');
        if (next) *next = 0;
        char part[256];
        snprintf(part, sizeof(part) - 1, "%s", attrs);
        part[sizeof(part) - 1] = 0;
        trim_ws(part);
        if (ci_starts_with(part, "domain=")) {
            const char* d = part + 7;
            while (*d == '.') ++d;
            if (*d) {
                char dom[XC_COOKIE_HOST_MAX];
                snprintf(dom, sizeof(dom) - 1, "%s", d);
                dom[sizeof(dom) - 1] = 0;
                trim_ws(dom);
                str_to_lower(dom);
                if (domain_matches(host, dom, 0)) {
                    snprintf(entry.domain, sizeof(entry.domain) - 1, "%s", dom);
                    entry.domain[sizeof(entry.domain) - 1] = 0;
                    entry.host_only = 0;
                }
            }
        } else if (ci_starts_with(part, "path=")) {
            const char* p = part + 5;
            if (*p == '/') {
                snprintf(entry.path, sizeof(entry.path) - 1, "%s", p);
                entry.path[sizeof(entry.path) - 1] = 0;
                trim_ws(entry.path);
            }
        } else if (ci_equals(part, "secure")) {
            entry.secure = 1;
        } else if (ci_equals(part, "httponly")) {
            if (!is_dom)
                entry.http_only = 1;
        } else if (ci_starts_with(part, "max-age=")) {
            long ma = strtol(part + 8, NULL, 10);
            if (ma <= 0)
                expired = 1;
        }
        attrs = next ? (next + 1) : NULL;
    }

    /* Update existing or find free slot (thread-safe across Core 1 & Core 2) */
    xc_rt_mutex_lock(&g_cookie_mtx);
    int free_idx = -1;
    for (int i = 0; i < XC_MAX_COOKIES; ++i) {
        if (!g_cookies[i].used) {
            if (free_idx < 0) free_idx = i;
            continue;
        }
        if (ci_equals(g_cookies[i].domain, entry.domain) &&
            strcmp(g_cookies[i].path, entry.path) == 0 &&
            strcmp(g_cookies[i].name, entry.name) == 0) {
            if (is_dom && g_cookies[i].http_only) {
                xc_rt_mutex_unlock(&g_cookie_mtx);
                return 0; /* DOM cannot overwrite HttpOnly cookie */
            }
            if (expired) {
                g_cookies[i].used = 0;
                xc_rt_mutex_unlock(&g_cookie_mtx);
                return 1;
            }
            g_cookies[i] = entry;
            xc_rt_mutex_unlock(&g_cookie_mtx);
            return 1;
        }
    }

    if (expired) {
        xc_rt_mutex_unlock(&g_cookie_mtx);
        return 1;
    }
    if (free_idx < 0) {
        static int s_evict_next = 0;
        free_idx = s_evict_next;
        s_evict_next = (s_evict_next + 1) % XC_MAX_COOKIES;
    }
    g_cookies[free_idx] = entry;
    xc_rt_mutex_unlock(&g_cookie_mtx);
    return 1;
}

unsigned xc_cookie_jar_get(const char* url, int is_dom, char* out_buf, unsigned out_cap)
{
    if (!out_buf || out_cap == 0) return 0;
    out_buf[0] = 0;
    int is_https = 0;
    char host[XC_COOKIE_HOST_MAX];
    char path[XC_COOKIE_PATH_MAX];
    if (!parse_url_parts(url, &is_https, host, sizeof(host), path, sizeof(path)))
        return 0;

    xc_rt_mutex_lock(&g_cookie_mtx);
    unsigned pos = 0;
    for (int i = 0; i < XC_MAX_COOKIES; ++i) {
        const XcCookieEntry* c = &g_cookies[i];
        if (!c->used) continue;
        if (is_dom && c->http_only) continue;
        if (c->secure && !is_https) continue;
        if (!domain_matches(host, c->domain, c->host_only)) continue;
        if (!path_matches(path, c->path)) continue;

        int n = snprintf(out_buf + pos, out_cap - pos, "%s%s=%s",
            pos ? "; " : "", c->name, c->value);
        if (n < 0 || (unsigned)n >= out_cap - pos) {
            out_buf[pos] = 0;
            break;
        }
        pos += (unsigned)n;
    }
    xc_rt_mutex_unlock(&g_cookie_mtx);
    return pos;
}

void xc_cookie_jar_delete(const char* url, const char* name)
{
    if (!name || !name[0]) return;
    int is_https = 0;
    char host[XC_COOKIE_HOST_MAX];
    char path[XC_COOKIE_PATH_MAX];
    if (!parse_url_parts(url, &is_https, host, sizeof(host), path, sizeof(path)))
        return;
    xc_rt_mutex_lock(&g_cookie_mtx);
    for (int i = 0; i < XC_MAX_COOKIES; ++i) {
        if (g_cookies[i].used &&
            domain_matches(host, g_cookies[i].domain, g_cookies[i].host_only) &&
            strcmp(g_cookies[i].name, name) == 0) {
            g_cookies[i].used = 0;
        }
    }
    xc_rt_mutex_unlock(&g_cookie_mtx);
}

void xc_cookie_jar_delete_host(const char* host)
{
    if (!host || !host[0]) return;
    xc_rt_mutex_lock(&g_cookie_mtx);
    for (int i = 0; i < XC_MAX_COOKIES; ++i) {
        if (g_cookies[i].used && domain_matches(host, g_cookies[i].domain, 0))
            g_cookies[i].used = 0;
    }
    xc_rt_mutex_unlock(&g_cookie_mtx);
}

void xc_cookie_jar_clear(void)
{
    xc_rt_mutex_lock(&g_cookie_mtx);
    memset(g_cookies, 0, sizeof(g_cookies));
    xc_rt_mutex_unlock(&g_cookie_mtx);
}

unsigned xc_cookie_jar_count(void)
{
    xc_rt_mutex_lock(&g_cookie_mtx);
    unsigned cnt = 0;
    for (int i = 0; i < XC_MAX_COOKIES; ++i) {
        if (g_cookies[i].used) ++cnt;
    }
    xc_rt_mutex_unlock(&g_cookie_mtx);
    return cnt;
}
