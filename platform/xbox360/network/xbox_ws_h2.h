#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* --- RFC 6455 WebSocket Protocol (SHA-1 + Base64 via BoringSSL) --- */

#define XC_WS_OP_CONT   0x0
#define XC_WS_OP_TEXT   0x1
#define XC_WS_OP_BINARY 0x2
#define XC_WS_OP_CLOSE  0x8
#define XC_WS_OP_PING   0x9
#define XC_WS_OP_PONG   0xA

/* Compute Sec-WebSocket-Accept = Base64(SHA1(client_key + RFC6455_GUID)) */
int xc_ws_compute_accept(const char* client_key, char* out_accept, unsigned out_cap);

/* Encode an RFC 6455 WebSocket frame (supports 7/16/64-bit length + client masking). Returns frame size or 0 on error. */
unsigned xc_ws_encode_frame(
    uint8_t opcode,
    int fin,
    int masked,
    const uint8_t mask_key[4],
    const uint8_t* payload,
    unsigned payload_len,
    uint8_t* out_buf,
    unsigned out_cap);

/* Decode an RFC 6455 WebSocket frame (unmasks if masked). Returns total bytes consumed or 0 if incomplete/invalid. */
unsigned xc_ws_decode_frame(
    const uint8_t* in_buf,
    unsigned in_len,
    uint8_t* out_opcode,
    int* out_fin,
    uint8_t* out_payload,
    unsigned out_payload_cap,
    unsigned* out_payload_len);

/* Live XNet + BoringSSL TLS WebSocket socket handle (ws:// and wss://) */
typedef struct XcWsSocket XcWsSocket;
XcWsSocket* xc_ws_open(const char* url, const char* protocol, const char* ca_path, unsigned timeout_ms);
int xc_ws_send(XcWsSocket* ws, uint8_t opcode, const uint8_t* data, unsigned len);
/* Returns 1 if a frame was received, 0 if no data ready yet, -1 on closed/error */
int xc_ws_poll_recv(XcWsSocket* ws, uint8_t* out_opcode, uint8_t* out_buf, unsigned out_cap, unsigned* out_len);
void xc_ws_close(XcWsSocket* ws, uint16_t code);

/* --- RFC 7540 HTTP/2 Binary Framing Layer --- */

#define XC_H2_FRAME_DATA          0x0
#define XC_H2_FRAME_HEADERS       0x1
#define XC_H2_FRAME_RST_STREAM    0x3
#define XC_H2_FRAME_SETTINGS      0x4
#define XC_H2_FRAME_PING          0x6
#define XC_H2_FRAME_GOAWAY        0x7
#define XC_H2_FRAME_WINDOW_UPDATE 0x8

#define XC_H2_FLAG_END_STREAM     0x1
#define XC_H2_FLAG_ACK            0x1
#define XC_H2_FLAG_END_HEADERS    0x4

/* Returns the 24-byte RFC 7540 HTTP/2 client connection preface ("PRI * HTTP/2.0\r\n\r\nSM\r\n\r\n") */
const char* xc_h2_client_preface(unsigned* out_len);

/* Encode an RFC 7540 9-byte big-endian HTTP/2 frame header + payload. Returns total frame bytes or 0. */
unsigned xc_h2_encode_frame(
    uint8_t type,
    uint8_t flags,
    uint32_t stream_id,
    const uint8_t* payload,
    unsigned payload_len,
    uint8_t* out_buf,
    unsigned out_cap);

/* Decode an RFC 7540 HTTP/2 frame. Returns total frame bytes consumed or 0 if incomplete/invalid. */
unsigned xc_h2_decode_frame(
    const uint8_t* in_buf,
    unsigned in_len,
    uint8_t* out_type,
    uint8_t* out_flags,
    uint32_t* out_stream_id,
    const uint8_t** out_payload,
    unsigned* out_payload_len);

#ifdef __cplusplus
}
#endif
