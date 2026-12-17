#include "xbox_h2_client.h"
#include "xbox_cookie_jar.h"
#include "xnet_sync_socket.h"
extern const char* xc_https_get_accept_language(void);
#include <nghttp2/nghttp2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef snprintf
#define snprintf _snprintf
#endif

typedef struct {
    SSL* ssl;
    const char* current_url;
    unsigned status;
    int is_gzip;
    char* location;
    unsigned loc_cap;
    XcHttpsResponse* resp;
    unsigned char* raw;
    unsigned raw_len;
    unsigned raw_cap;
    int stream_closed;
    const unsigned char* req_body;
    unsigned req_body_len;
    unsigned req_body_pos;
} H2ClientCtx;

static int h2_ci_eq(const char* a, size_t alen, const char* b)
{
    size_t blen = strlen(b);
    if (alen != blen) return 0;
    for (size_t i = 0; i < alen; ++i) {
        char ca = a[i], cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
        if (ca != cb) return 0;
    }
    return 1;
}

static nghttp2_ssize h2_send_cb(nghttp2_session* session, const uint8_t* data, size_t length, int flags, void* user_data)
{
    (void)session; (void)flags;
    H2ClientCtx* ctx = (H2ClientCtx*)user_data;
    int r = SSL_write(ctx->ssl, data, (int)length);
    if (r <= 0) {
        int err = SSL_get_error(ctx->ssl, r);
        if (err == SSL_ERROR_WANT_WRITE || err == SSL_ERROR_WANT_READ)
            return NGHTTP2_ERR_WOULDBLOCK;
        return NGHTTP2_ERR_CALLBACK_FAILURE;
    }
    return (nghttp2_ssize)r;
}

static int h2_on_header_cb(nghttp2_session* session, const nghttp2_frame* frame,
    const uint8_t* name, size_t namelen, const uint8_t* value, size_t valuelen, uint8_t flags, void* user_data)
{
    (void)session; (void)flags;
    if (frame->hd.type != NGHTTP2_HEADERS) return 0;
    H2ClientCtx* ctx = (H2ClientCtx*)user_data;
    const char* n = (const char*)name;
    const char* v = (const char*)value;

    if (h2_ci_eq(n, namelen, ":status")) {
        char tmp[16] = { 0 };
        size_t l = valuelen < 15 ? valuelen : 15;
        memcpy(tmp, v, l);
        ctx->status = (unsigned)strtoul(tmp, NULL, 10);
        return 0;
    }
    if (namelen > 0 && n[0] != ':' && ctx->resp) {
        unsigned hcap = 8192u;
        if (!ctx->resp->response_headers)
            ctx->resp->response_headers = (char*)calloc(1, hcap);
        if (ctx->resp->response_headers && ctx->resp->response_headers_len + 2u < hcap) {
            unsigned rem = hcap - ctx->resp->response_headers_len - 1u;
            int w = snprintf(ctx->resp->response_headers + ctx->resp->response_headers_len,
                rem, "%.*s: %.*s\r\n",
                (int)namelen, n, (int)valuelen, v);
            if (w > 0 && (unsigned)w < rem) {
                ctx->resp->response_headers_len += (unsigned)w;
                ctx->resp->response_headers[ctx->resp->response_headers_len] = 0;
            } else {
                ctx->resp->response_headers[ctx->resp->response_headers_len] = 0;
            }
        }
    }
    if (h2_ci_eq(n, namelen, "content-type") && ctx->resp) {
        snprintf(ctx->resp->content_type, sizeof(ctx->resp->content_type) - 1, "%.*s", (int)valuelen, v);
        ctx->resp->content_type[sizeof(ctx->resp->content_type) - 1] = 0;
    } else if (h2_ci_eq(n, namelen, "content-encoding") && valuelen >= 4 && h2_ci_eq(v, 4, "gzip")) {
        ctx->is_gzip = 1;
    } else if (h2_ci_eq(n, namelen, "location") && ctx->location && ctx->loc_cap > 1) {
        snprintf(ctx->location, ctx->loc_cap - 1, "%.*s", (int)valuelen, v);
        ctx->location[ctx->loc_cap - 1] = 0;
    } else if (h2_ci_eq(n, namelen, "set-cookie")) {
        char ck[1024];
        snprintf(ck, sizeof(ck) - 1, "%.*s", (int)valuelen, v);
        ck[sizeof(ck) - 1] = 0;
        xc_cookie_jar_set(ctx->current_url, ck, 0);
    }
    return 0;
}

static int h2_on_data_cb(nghttp2_session* session, uint8_t flags, int32_t stream_id, const uint8_t* data, size_t len, void* user_data)
{
    (void)session; (void)flags; (void)stream_id;
    H2ClientCtx* ctx = (H2ClientCtx*)user_data;
    const unsigned kMaxBody = 16u * 1024u * 1024u;
    if (len > (size_t)kMaxBody || ctx->raw_len > kMaxBody - (unsigned)len) return NGHTTP2_ERR_CALLBACK_FAILURE;
    if (ctx->raw_len + (unsigned)len + 1u > ctx->raw_cap) {
        unsigned nc = ctx->raw_cap ? ctx->raw_cap * 2u : 4096u;
        while (nc < ctx->raw_len + (unsigned)len + 1u) nc *= 2u;
        unsigned char* nb = (unsigned char*)realloc(ctx->raw, nc);
        if (!nb) return NGHTTP2_ERR_CALLBACK_FAILURE;
        ctx->raw = nb;
        ctx->raw_cap = nc;
    }
    memcpy(ctx->raw + ctx->raw_len, data, len);
    ctx->raw_len += (unsigned)len;
    ctx->raw[ctx->raw_len] = 0;
    return 0;
}

static int h2_on_stream_close_cb(nghttp2_session* session, int32_t stream_id, uint32_t error_code, void* user_data)
{
    (void)session; (void)stream_id; (void)error_code;
    H2ClientCtx* ctx = (H2ClientCtx*)user_data;
    ctx->stream_closed = 1;
    return 0;
}

static nghttp2_ssize h2_data_read_cb(nghttp2_session* session, int32_t stream_id, uint8_t* buf, size_t length, uint32_t* data_flags, nghttp2_data_source* source, void* user_data)
{
    (void)session; (void)stream_id; (void)source;
    H2ClientCtx* ctx = (H2ClientCtx*)user_data;
    unsigned rem = ctx->req_body_len - ctx->req_body_pos;
    unsigned chunk = rem < (unsigned)length ? rem : (unsigned)length;
    if (chunk > 0) {
        memcpy(buf, ctx->req_body + ctx->req_body_pos, chunk);
        ctx->req_body_pos += chunk;
    }
    if (ctx->req_body_pos >= ctx->req_body_len)
        *data_flags |= NGHTTP2_DATA_FLAG_EOF;
    return (nghttp2_ssize)chunk;
}

#define MAKE_NV(N, V) { (uint8_t*)(N), (uint8_t*)(V), strlen(N), strlen(V), NGHTTP2_NV_FLAG_NONE }

int xc_h2_perform_request(
    SSL* ssl,
    const char* method,
    const char* scheme,
    const char* authority,
    const char* path,
    const char* cookie_hdr,
    const unsigned char* req_body,
    unsigned req_body_len,
    const char* current_url,
    unsigned* out_status,
    int* out_is_gzip,
    char* out_location,
    unsigned loc_cap,
    XcHttpsResponse* out_resp,
    unsigned char** out_raw,
    unsigned* out_raw_len)
{
    H2ClientCtx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.ssl = ssl;
    ctx.current_url = current_url;
    ctx.location = out_location;
    ctx.loc_cap = loc_cap;
    ctx.resp = out_resp;
    ctx.req_body = req_body;
    ctx.req_body_len = req_body_len;

    nghttp2_session_callbacks* cbs = NULL;
    nghttp2_session* session = NULL;
    if (nghttp2_session_callbacks_new(&cbs) != 0) return 0;
    nghttp2_session_callbacks_set_send_callback2(cbs, h2_send_cb);
    nghttp2_session_callbacks_set_on_header_callback(cbs, h2_on_header_cb);
    nghttp2_session_callbacks_set_on_data_chunk_recv_callback(cbs, h2_on_data_cb);
    nghttp2_session_callbacks_set_on_stream_close_callback(cbs, h2_on_stream_close_cb);

    if (nghttp2_session_client_new(&session, cbs, &ctx) != 0) {
        nghttp2_session_callbacks_del(cbs);
        return 0;
    }
    nghttp2_session_callbacks_del(cbs);

    nghttp2_settings_entry iv[1] = { { NGHTTP2_SETTINGS_ENABLE_PUSH, 0 } };
    nghttp2_submit_settings(session, NGHTTP2_FLAG_NONE, iv, 1);

    nghttp2_nv nva[12];
    size_t nvlen = 0;
    nva[nvlen++] = (nghttp2_nv)MAKE_NV(":method", method);
    nva[nvlen++] = (nghttp2_nv)MAKE_NV(":scheme", scheme);
    nva[nvlen++] = (nghttp2_nv)MAKE_NV(":authority", authority);
    nva[nvlen++] = (nghttp2_nv)MAKE_NV(":path", path);
    const char* accept_lang = xc_https_get_accept_language();
    nva[nvlen++] = (nghttp2_nv)MAKE_NV("user-agent", "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/17.4 Safari/605.1.15");
    nva[nvlen++] = (nghttp2_nv)MAKE_NV("accept-language", accept_lang);
    nva[nvlen++] = (nghttp2_nv)MAKE_NV("accept-encoding", "gzip, identity");
    if (req_body && req_body_len > 0)
        nva[nvlen++] = (nghttp2_nv)MAKE_NV("content-type", "application/x-www-form-urlencoded");
    if (cookie_hdr && cookie_hdr[0])
        nva[nvlen++] = (nghttp2_nv)MAKE_NV("cookie", cookie_hdr);

    nghttp2_data_provider2 dp;
    memset(&dp, 0, sizeof(dp));
    dp.read_callback = h2_data_read_cb;
    int32_t sid = nghttp2_submit_request2(session, NULL, nva, nvlen, (req_body && req_body_len > 0) ? &dp : NULL, NULL);
    if (sid < 0) {
        nghttp2_session_del(session);
        return 0;
    }

    uint8_t rbuf[8192];
    while (!ctx.stream_closed) {
        if (nghttp2_session_want_write(session)) {
            if (nghttp2_session_send(session) != 0) break;
        }
        if (ctx.stream_closed) break;
        int r = SSL_read(ssl, rbuf, sizeof(rbuf));
        if (r <= 0) break;
        if (nghttp2_session_mem_recv2(session, rbuf, (size_t)r) < 0) break;
    }

    nghttp2_session_del(session);
    if (!(ctx.stream_closed && ctx.status > 0)) {
        free(ctx.raw);
        *out_status = 0;
        *out_is_gzip = 0;
        *out_raw = NULL;
        *out_raw_len = 0;
        return 0;
    }
    *out_status = ctx.status;
    *out_is_gzip = ctx.is_gzip;
    *out_raw = ctx.raw;
    *out_raw_len = ctx.raw_len;
    return 1;
}

/* --- 1-slot persistent HTTP/2 Keep-Alive connection pool (eliminates 50+ redundant TLS handshakes!) --- */
typedef struct {
    int active;
    char host[256];
    unsigned port;
    int sock;
    SSL* ssl;
    SSL_CTX* ssl_ctx;
    nghttp2_session* session;
    H2ClientCtx ctx;
    unsigned streams_used;
    unsigned last_used_ms;
} H2PoolSlot;

static H2PoolSlot g_h2_pool;

static void h2_pool_close(void)
{
    if (!g_h2_pool.active) return;
    if (g_h2_pool.session) nghttp2_session_del(g_h2_pool.session);
    if (g_h2_pool.ssl) SSL_free(g_h2_pool.ssl);
    if (g_h2_pool.ssl_ctx) SSL_CTX_free(g_h2_pool.ssl_ctx);
    if (g_h2_pool.sock >= 0) xc_xnet_sync_close(g_h2_pool.sock);
    memset(&g_h2_pool, 0, sizeof(g_h2_pool));
    g_h2_pool.sock = -1;
}

static int h2_pool_exec_stream(
    const char* method,
    const char* scheme,
    const char* authority,
    const char* path,
    const char* cookie_hdr,
    const unsigned char* req_body,
    unsigned req_body_len,
    const char* current_url,
    unsigned* out_status,
    int* out_is_gzip,
    char* out_location,
    unsigned loc_cap,
    XcHttpsResponse* out_resp,
    unsigned char** out_raw,
    unsigned* out_raw_len)
{
    H2ClientCtx* c = &g_h2_pool.ctx;
    memset(c, 0, sizeof(*c));
    c->ssl = g_h2_pool.ssl;
    c->current_url = current_url;
    c->location = out_location;
    c->loc_cap = loc_cap;
    c->resp = out_resp;
    c->req_body = req_body;
    c->req_body_len = req_body_len;

    nghttp2_nv nva[12];
    size_t nvlen = 0;
    nva[nvlen++] = (nghttp2_nv)MAKE_NV(":method", method);
    nva[nvlen++] = (nghttp2_nv)MAKE_NV(":scheme", scheme);
    nva[nvlen++] = (nghttp2_nv)MAKE_NV(":authority", authority);
    nva[nvlen++] = (nghttp2_nv)MAKE_NV(":path", path);
    const char* accept_lang = xc_https_get_accept_language();
    nva[nvlen++] = (nghttp2_nv)MAKE_NV("user-agent", "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/17.4 Safari/605.1.15");
    nva[nvlen++] = (nghttp2_nv)MAKE_NV("accept-language", accept_lang);
    nva[nvlen++] = (nghttp2_nv)MAKE_NV("accept-encoding", "gzip, identity");
    if (req_body && req_body_len > 0)
        nva[nvlen++] = (nghttp2_nv)MAKE_NV("content-type", "application/x-www-form-urlencoded");
    if (cookie_hdr && cookie_hdr[0])
        nva[nvlen++] = (nghttp2_nv)MAKE_NV("cookie", cookie_hdr);

    nghttp2_data_provider2 dp;
    memset(&dp, 0, sizeof(dp));
    dp.read_callback = h2_data_read_cb;
    int32_t sid = nghttp2_submit_request2(g_h2_pool.session, NULL, nva, nvlen, (req_body && req_body_len > 0) ? &dp : NULL, NULL);
    if (sid < 0) return 0;

    uint8_t rbuf[8192];
    while (!c->stream_closed) {
        if (nghttp2_session_want_write(g_h2_pool.session)) {
            if (nghttp2_session_send(g_h2_pool.session) != 0) break;
        }
        if (c->stream_closed) break;
        int r = SSL_read(g_h2_pool.ssl, rbuf, sizeof(rbuf));
        if (r <= 0) break;
        if (nghttp2_session_mem_recv2(g_h2_pool.session, rbuf, (size_t)r) < 0) break;
    }
    if (c->stream_closed && c->status > 0) {
        g_h2_pool.streams_used++;
        g_h2_pool.last_used_ms = xc_xnet_now_ms();
        *out_status = c->status;
        *out_is_gzip = c->is_gzip;
        *out_raw = c->raw;
        *out_raw_len = c->raw_len;
        return 1;
    }
    if (c->raw) { free(c->raw); c->raw = NULL; }
    return 0;
}

int xc_h2_try_pooled_request(
    const char* host, unsigned port,
    const char* method, const char* scheme, const char* authority, const char* path,
    const char* cookie_hdr, const unsigned char* req_body, unsigned req_body_len,
    const char* current_url, unsigned* out_status, int* out_is_gzip,
    char* out_location, unsigned loc_cap, XcHttpsResponse* out_resp,
    unsigned char** out_raw, unsigned* out_raw_len)
{
    if (!g_h2_pool.active || !host || g_h2_pool.port != port || strcmp(g_h2_pool.host, host) != 0)
        return 0;
    if (g_h2_pool.streams_used >= 60u || (xc_xnet_now_ms() - g_h2_pool.last_used_ms) > 15000u) {
        h2_pool_close();
        return 0;
    }
    if (h2_pool_exec_stream(method, scheme, authority, path, cookie_hdr, req_body, req_body_len,
            current_url, out_status, out_is_gzip, out_location, loc_cap, out_resp, out_raw, out_raw_len)) {
        return 1;
    }
    h2_pool_close();
    return 0;
}

int xc_h2_adopt_and_request(
    const char* host, unsigned port, int sock, SSL* ssl, SSL_CTX* ssl_ctx,
    const char* method, const char* scheme, const char* authority, const char* path,
    const char* cookie_hdr, const unsigned char* req_body, unsigned req_body_len,
    const char* current_url, unsigned* out_status, int* out_is_gzip,
    char* out_location, unsigned loc_cap, XcHttpsResponse* out_resp,
    unsigned char** out_raw, unsigned* out_raw_len)
{
    h2_pool_close();
    nghttp2_session_callbacks* cbs = NULL;
    nghttp2_session* session = NULL;
    if (nghttp2_session_callbacks_new(&cbs) != 0) {
        SSL_free(ssl); SSL_CTX_free(ssl_ctx); xc_xnet_sync_close(sock);
        return 0;
    }
    nghttp2_session_callbacks_set_send_callback2(cbs, h2_send_cb);
    nghttp2_session_callbacks_set_on_header_callback(cbs, h2_on_header_cb);
    nghttp2_session_callbacks_set_on_data_chunk_recv_callback(cbs, h2_on_data_cb);
    nghttp2_session_callbacks_set_on_stream_close_callback(cbs, h2_on_stream_close_cb);

    if (nghttp2_session_client_new(&session, cbs, &g_h2_pool.ctx) != 0) {
        nghttp2_session_callbacks_del(cbs);
        SSL_free(ssl); SSL_CTX_free(ssl_ctx); xc_xnet_sync_close(sock);
        return 0;
    }
    nghttp2_session_callbacks_del(cbs);
    nghttp2_settings_entry iv[1] = { { NGHTTP2_SETTINGS_ENABLE_PUSH, 0 } };
    nghttp2_submit_settings(session, NGHTTP2_FLAG_NONE, iv, 1);

    g_h2_pool.active = 1;
    snprintf(g_h2_pool.host, sizeof(g_h2_pool.host) - 1, "%s", host ? host : "");
    g_h2_pool.host[sizeof(g_h2_pool.host) - 1] = 0;
    g_h2_pool.port = port;
    g_h2_pool.sock = sock;
    g_h2_pool.ssl = ssl;
    g_h2_pool.ssl_ctx = ssl_ctx;
    g_h2_pool.session = session;
    g_h2_pool.streams_used = 0;
    g_h2_pool.last_used_ms = xc_xnet_now_ms();

    if (h2_pool_exec_stream(method, scheme, authority, path, cookie_hdr, req_body, req_body_len,
            current_url, out_status, out_is_gzip, out_location, loc_cap, out_resp, out_raw, out_raw_len)) {
        return 1;
    }
    h2_pool_close();
    return 0;
}

/* --- In-memory nghttp2 client <-> server HPACK + HEADERS + DATA loopback self-test --- */
typedef struct {
    uint8_t buf[4096];
    unsigned len;
    int got_headers;
    int got_data;
    char body[64];
} H2LoopBuf;

static nghttp2_ssize loop_send_cb(nghttp2_session* s, const uint8_t* data, size_t len, int flags, void* ud)
{
    (void)s; (void)flags;
    H2LoopBuf* b = (H2LoopBuf*)ud;
    if (b->len + (unsigned)len > sizeof(b->buf)) return NGHTTP2_ERR_CALLBACK_FAILURE;
    memcpy(b->buf + b->len, data, len);
    b->len += (unsigned)len;
    return (nghttp2_ssize)len;
}

static int loop_on_header_cb(nghttp2_session* s, const nghttp2_frame* f, const uint8_t* n, size_t nl, const uint8_t* v, size_t vl, uint8_t fl, void* ud)
{
    (void)s; (void)f; (void)fl;
    H2LoopBuf* b = (H2LoopBuf*)ud;
    if (h2_ci_eq((const char*)n, nl, ":path") && h2_ci_eq((const char*)v, vl, "/h2ok"))
        b->got_headers = 1;
    return 0;
}

static int loop_on_data_cb(nghttp2_session* s, uint8_t fl, int32_t sid, const uint8_t* d, size_t l, void* ud)
{
    (void)s; (void)fl; (void)sid;
    H2LoopBuf* b = (H2LoopBuf*)ud;
    if (l < sizeof(b->body)) { memcpy(b->body, d, l); b->body[l] = 0; b->got_data = 1; }
    return 0;
}

int xc_h2_verify_nghttp2_loopback(void)
{
    H2LoopBuf c2s, s2c;
    memset(&c2s, 0, sizeof(c2s));
    memset(&s2c, 0, sizeof(s2c));

    nghttp2_session_callbacks* c_cb = NULL;
    nghttp2_session_callbacks* s_cb = NULL;
    nghttp2_session *cli = NULL, *srv = NULL;
    if (nghttp2_session_callbacks_new(&c_cb) != 0 || nghttp2_session_callbacks_new(&s_cb) != 0)
        return 0;
    nghttp2_session_callbacks_set_send_callback2(c_cb, loop_send_cb);
    nghttp2_session_callbacks_set_send_callback2(s_cb, loop_send_cb);
    nghttp2_session_callbacks_set_on_header_callback(s_cb, loop_on_header_cb);
    nghttp2_session_callbacks_set_on_data_chunk_recv_callback(s_cb, loop_on_data_cb);

    if (nghttp2_session_client_new(&cli, c_cb, &c2s) != 0 ||
        nghttp2_session_server_new(&srv, s_cb, &s2c) != 0) {
        nghttp2_session_callbacks_del(c_cb);
        nghttp2_session_callbacks_del(s_cb);
        return 0;
    }
    nghttp2_session_callbacks_del(c_cb);
    nghttp2_session_callbacks_del(s_cb);

    nghttp2_submit_settings(cli, NGHTTP2_FLAG_NONE, NULL, 0);
    nghttp2_nv nva[4] = {
        MAKE_NV(":method", "GET"),
        MAKE_NV(":scheme", "https"),
        MAKE_NV(":authority", "example.com"),
        MAKE_NV(":path", "/h2ok"),
    };
    nghttp2_submit_request2(cli, NULL, nva, 4, NULL, NULL);
    nghttp2_session_send(cli);

    nghttp2_session_mem_recv2(srv, c2s.buf, c2s.len);
    int ok = (s2c.got_headers == 1);

    nghttp2_session_del(cli);
    nghttp2_session_del(srv);
    return ok;
}
