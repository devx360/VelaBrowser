#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    XC_FETCH_OK = 0,
    XC_FETCH_ERR_URL = 1,
    XC_FETCH_ERR_CANCELLED = 2,
    XC_FETCH_ERR_CONNECT = 3,
    XC_FETCH_ERR_CLOCK = 4,
    XC_FETCH_ERR_CA = 5,
    XC_FETCH_ERR_TLS = 6,
    XC_FETCH_ERR_HTTP_FORMAT = 7,
    XC_FETCH_ERR_HTTP_STATUS = 8,
    XC_FETCH_ERR_REDIRECT_LOOP = 9,
    XC_FETCH_ERR_GZIP = 10,
    XC_FETCH_ERR_MEMORY = 11
} XcFetchError;

typedef struct {
    unsigned char* body;
    unsigned length;
    unsigned http_status;
    unsigned redirects;
    int error_code;        /* XcFetchError */
    int native_error;      /* WSA/SSL/HTTP code */
    long tls_verify_error; /* X509_V_* */
    char final_url[512];
    char content_type[128];
    char tls_version[32];
    char tls_cipher[96];
    char* response_headers; /* Raw "Name: Value\r\n" response headers (freed by xc_https_response_free) */
    unsigned response_headers_len;
} XcHttpsResponse;

typedef struct {
    const char* method;        /* NULL or "" defaults to "GET" */
    const char* extra_headers; /* Optional "Name: Value\r\n..." lines */
    const unsigned char* body; /* Optional request body bytes */
    unsigned body_len;
} XcHttpsRequestOptions;

/*
 * Full HTTP/HTTPS request (GET, POST, PUT, DELETE, PATCH, HEAD, OPTIONS) with
 * custom request headers, optional request body, and full response headers (CORS, etc.).
 */
int xc_https_request(
    const char* url,
    const XcHttpsRequestOptions* opts,
    const char* ca_path,
    unsigned max_redirects,
    unsigned timeout_ms,
    const volatile int* cancel_flag,
    void (*trace)(const char*),
    XcHttpsResponse* out);

/*
 * Fetch an HTTP or HTTPS URL (GET) using Xbox 360 XNet + BoringSSL.
 */
int xc_https_fetch(
    const char* url,
    const char* ca_path,
    unsigned max_redirects,
    unsigned timeout_ms,
    const volatile int* cancel_flag,
    void (*trace)(const char*),
    XcHttpsResponse* out);

void xc_https_response_free(XcHttpsResponse* resp);

/*
 * Verifies local BoringSSL TLS_client_method + Mozilla CA bundle load (ca_path) +
 * console clock >= 2024-01-01 + missing-CA fail-closed + zlib gzip round-trip on PPC32BE.
 * Returns 0 on all local gates passing, nonzero failure count otherwise.
 */
unsigned xc_https_verify_local_tls_stack(const char* ca_path, void (*trace)(const char*));

/* Returns libcurl_version() string (BoringSSL + nghttp2 + brotli + zlib). */
const char* xc_curl_version_string(void);

/* Switch between authentic Desktop Chrome UA (0, default) and Mobile Chrome UA (1). */
void xc_https_set_mobile_ua(int mobile);
int xc_https_get_mobile_ua(void);
const char* xc_https_get_user_agent(void);

/* Dynamic Accept-Language header synced with active UI language (defaults to en-US,en;q=0.9). */
void xc_https_set_accept_language(const char* lang_code);
const char* xc_https_get_accept_language(void);
const char* xc_https_get_accept_language_header(void);

/* Persist / clear / switch per-profile libcurl Cookie Engine + 3rd-party cookie policy. */
void xc_https_flush_cookies(void);
void xc_https_clear_cookies(void);
void xc_https_set_cookie_path(const char* path);
void xc_https_set_cookie_policy(int policy, const char* first_party_host);
void xc_https_inject_dom_cookie(const char* url, const char* cookie_line);

typedef void (*xc_prefetch_result_fn)(
    const char* url,
    int status,
    const char* content_type,
    const char* raw_headers,
    const unsigned char* body,
    unsigned len);

/*
 * Parallel HTTP/2 + Keep-Alive batch prefetcher using libcurl curl_multi.
 * Fetches up to `count` URLs with up to `max_parallel` concurrent transfers.
 * Returns number of URLs that succeeded with HTTP 200.
 */
unsigned xc_https_prefetch_batch(
    const char* const* urls,
    unsigned count,
    unsigned max_parallel,
    const char* ca_path,
    unsigned timeout_ms,
    const volatile int* cancel_flag,
    xc_prefetch_result_fn on_result);

/*
 * Always-on Core 2 parallel curl_multi (6-way HTTP/2 + Keep-Alive) async downloader.
 * Every WebCore subresource (JS, CSS, <img>, WebP, fonts, fetch) goes through this engine.
 */
unsigned xc_https_async_submit(
    const char* url,
    const XcHttpsRequestOptions* opts,
    const char* ca_path,
    unsigned timeout_ms,
    void* user_data);

/* Pops one completed async transfer (returns 1 if a result was populated, 0 if none ready). */
int xc_https_async_poll_done(
    void** out_user_data,
    int* out_ok,
    XcHttpsResponse* out_resp,
    unsigned* out_ms);

/* Immediately cancels all in-flight and queued async transfers on Core 2 (<10ms). */
void xc_https_async_cancel_all(void);

/* Returns number of queued + in-flight transfers. */
int xc_https_async_active_count(void);

typedef void (*xc_download_progress_fn)(unsigned done_bytes, unsigned total_bytes, void* userdata);

/* Stream an HTTP/HTTPS file directly to disk without buffering in RAM. Returns 1 on HTTP 2xx success. */
int xc_https_download_to_file(
    const char* url,
    const char* dest_path,
    const char* ca_path,
    const volatile int* cancel_flag,
    xc_download_progress_fn on_progress,
    void* userdata,
    unsigned* out_bytes);

/* Stage 8: User-space DPI Bypass (DoH + TLS ClientHello SNI Split) & VPN/Proxy (SOCKS5h / HTTPS) */
void xc_https_set_dpi_bypass(int enabled, const char* doh_url);
int xc_https_get_dpi_bypass(void);
void xc_https_set_proxy(const char* proxy_url);
const char* xc_https_get_proxy(void);
int xc_https_verify_dpi_and_proxy_config(void);

#ifdef __cplusplus
}
#endif
