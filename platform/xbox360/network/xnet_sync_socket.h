#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Hardware-verified Xbox 360 XNet synchronous TCP + DNS helper for Stage 6.
 * Uses XNET_STARTUP_BYPASS_SECURITY + SO_MARKINSECURE (0x5801) per NETWORK_10065.md.
 * Returns 0 on success (writes socket fd to *out_socket), nonzero WSA/XNet error otherwise.
 */
int xc_xnet_sync_startup(void (*trace)(const char*));
int xc_xnet_sync_connect(
    const char* host,
    unsigned port,
    unsigned timeout_ms,
    const volatile int* cancel_flag,
    void (*trace)(const char*),
    int* out_socket,
    int* out_error);
void xc_xnet_sync_close(int sock);
int xc_xnet_sync_send(int sock, const void* buf, int len);
int xc_xnet_sync_recv(int sock, void* buf, int len);
unsigned xc_xnet_now_ms(void);
int xc_xnet_has_link(void);

#ifdef __cplusplus
}
#endif
