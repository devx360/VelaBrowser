#pragma once

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Build RFC 5389 STUN Binding Request (returns 20 on success) */
int xc_stun_build_binding_request(uint8_t out_pkt[20], uint8_t out_txid[12]);

/* Parse RFC 5389 STUN Binding Response XOR-MAPPED-ADDRESS (returns 1 on success) */
int xc_stun_parse_xor_mapped_addr(const uint8_t* pkt, size_t len, const uint8_t txid[12],
                                  uint32_t* out_ipv4_be, uint16_t* out_port_host);

/* Verify full RFC 5389 STUN + BoringSSL DTLS 1.2 + RFC 5764 SRTP key export +
   RFC 3711 AES-128-CM/HMAC-SHA1-80 SRTP Opus-RTP protect/unprotect pipeline.
   Returns 1 on full pass, negative error code on failure. */
int xc_webrtc_verify_stun_dtls_srtp(void);

/* Stage 9: Live XNet UDP STUN reflexive candidate gather & UDP ICE transport verification */
int xc_webrtc_stun_gather_srflx(uint32_t stun_ipv4_be, uint16_t stun_port,
                                uint32_t* out_pub_ip_be, uint16_t* out_pub_port);
int xc_webrtc_verify_udp_ice_pipeline(void);

/* Complete live multi-peer WebRTC ICE/STUN/DTLS 1.2/SRTP UDP engine */
int xc_rtc_peer_create(char* out_fp, size_t fp_cap, char* out_ufrag, size_t uf_cap, char* out_pwd, size_t pwd_cap);
int xc_rtc_peer_gather_ice(int peer_id, const char* stun_ip_or_host, uint16_t stun_port, char* out_ip, size_t ip_cap, uint16_t* out_port);
int xc_rtc_peer_add_remote_candidate(int peer_id, const char* ip_str, uint16_t port);
int xc_rtc_peer_start_dtls(int peer_id, int is_client);
int xc_rtc_peer_poll(int peer_id, uint8_t* out_msg, size_t msg_cap, int* out_is_media);
int xc_rtc_peer_send_data(int peer_id, const uint8_t* data, size_t len);
int xc_rtc_peer_send_rtp(int peer_id, const uint8_t* payload, size_t len, uint8_t pt);
int xc_rtc_peer_is_connected(int peer_id);
void xc_rtc_peer_close(int peer_id);
int xc_rtc_peer_verify_live_engine(void);

/* WireGuard / Cloudflare WARP (.conf parser + X25519 ECDH + ChaCha20-Poly1305 + XNet UDP) */
int xc_wireguard_load_conf(const char* path);
int xc_wireguard_set_enabled(int enabled);
int xc_wireguard_is_enabled(void);
void xc_wireguard_get_status(char* out_buf, size_t cap);
int xc_wireguard_verify_crypto(void);

#ifdef __cplusplus
}
#endif
