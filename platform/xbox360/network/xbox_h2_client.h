#pragma once

#include <openssl/ssl.h>
#include "xbox_https_client.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Execute a single HTTP/2 request over an already-connected BoringSSL SSL* where ALPN negotiated "h2".
 * Populates status, content_type, location, is_gzip, response_headers, and body.
 * Returns 1 on protocol success, 0 on error.
 */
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
    unsigned* out_raw_len);

/*
 * Try executing an HTTP/2 request on an already-open keep-alive TLS+H2 connection for (host, port).
 * Returns 1 on success, 0 on cache miss or stale connection (caller should open a new connection).
 */
int xc_h2_try_pooled_request(
    const char* host,
    unsigned port,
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
    unsigned* out_raw_len);

/*
 * Adopt a newly-connected (sock, ssl, ssl_ctx) into the keep-alive H2 pool and execute the request.
 * Takes ownership of sock, ssl, ssl_ctx (closes them on error or eviction).
 */
int xc_h2_adopt_and_request(
    const char* host,
    unsigned port,
    int sock,
    SSL* ssl,
    SSL_CTX* ssl_ctx,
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
    unsigned* out_raw_len);

/*
 * Verify real nghttp2 client <-> server HPACK + HEADERS + DATA loopback on PPC32BE.
 * Returns 1 on pass, 0 on failure.
 */
int xc_h2_verify_nghttp2_loopback(void);

#ifdef __cplusplus
}
#endif
