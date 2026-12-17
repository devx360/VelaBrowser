#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Verify real RFC 9000 QUIC v1 (ngtcp2 1.9.1 + BoringSSL TLS 1.3 ALPN h3) Initial packet
   generation AND real RFC 9114 HTTP/3 + QPACK (nghttp3 1.6.0) client -> server request
   encoding & decoding. Returns 1 on full pass, negative error code on failure. */
int xc_h3_verify_quic_http3(void);

#ifdef __cplusplus
}
#endif
