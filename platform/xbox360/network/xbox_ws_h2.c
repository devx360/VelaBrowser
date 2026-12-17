#include "xbox_ws_h2.h"
#include "xnet_sync_socket.h"
#ifdef _WIN32
#undef _WIN32
#define _XC_WS_RESTORE_WIN32 1
#endif
#include <curl/curl.h>
#ifdef _XC_WS_RESTORE_WIN32
#define _WIN32 1
#undef _XC_WS_RESTORE_WIN32
#endif
#include <openssl/base64.h>
#include <openssl/rand.h>
#include <openssl/sha.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef snprintf
#define snprintf _snprintf
#endif

static const char kWsGuid[] = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
static const char kH2Preface[] = "PRI * HTTP/2.0\r\n\r\nSM\r\n\r\n";

int xc_ws_compute_accept(const char* client_key, char* out_accept, unsigned out_cap)
{
    if (!client_key || !client_key[0] || !out_accept || out_cap < 32)
        return 0;
    char concat[256];
    int n = snprintf(concat, sizeof(concat), "%s%s", client_key, kWsGuid);
    if (n <= 0 || (unsigned)n >= sizeof(concat))
        return 0;
    uint8_t sha1[SHA_DIGEST_LENGTH];
    SHA1((const uint8_t*)concat, (size_t)n, sha1);
    size_t b64_len = EVP_EncodeBlock((uint8_t*)out_accept, sha1, SHA_DIGEST_LENGTH);
    out_accept[b64_len] = 0;
    return b64_len > 0 ? 1 : 0;
}

unsigned xc_ws_encode_frame(
    uint8_t opcode,
    int fin,
    int masked,
    const uint8_t mask_key[4],
    const uint8_t* payload,
    unsigned payload_len,
    uint8_t* out_buf,
    unsigned out_cap)
{
    if (!out_buf)
        return 0;
    unsigned hdr_len = 2;
    if (payload_len > 65535u) hdr_len += 8;
    else if (payload_len >= 126u) hdr_len += 2;
    if (masked) hdr_len += 4;
    if (hdr_len + payload_len > out_cap)
        return 0;

    out_buf[0] = (uint8_t)((fin ? 0x80u : 0x00u) | (opcode & 0x0Fu));
    unsigned pos = 2;
    if (payload_len < 126u) {
        out_buf[1] = (uint8_t)((masked ? 0x80u : 0x00u) | payload_len);
    } else if (payload_len <= 65535u) {
        out_buf[1] = (uint8_t)((masked ? 0x80u : 0x00u) | 126u);
        out_buf[pos++] = (uint8_t)((payload_len >> 8) & 0xFFu);
        out_buf[pos++] = (uint8_t)(payload_len & 0xFFu);
    } else {
        out_buf[1] = (uint8_t)((masked ? 0x80u : 0x00u) | 127u);
        out_buf[pos++] = 0; out_buf[pos++] = 0; out_buf[pos++] = 0; out_buf[pos++] = 0;
        out_buf[pos++] = (uint8_t)((payload_len >> 24) & 0xFFu);
        out_buf[pos++] = (uint8_t)((payload_len >> 16) & 0xFFu);
        out_buf[pos++] = (uint8_t)((payload_len >> 8) & 0xFFu);
        out_buf[pos++] = (uint8_t)(payload_len & 0xFFu);
    }

    if (masked) {
        for (int i = 0; i < 4; ++i)
            out_buf[pos++] = mask_key ? mask_key[i] : 0;
        for (unsigned i = 0; i < payload_len; ++i)
            out_buf[pos + i] = (uint8_t)(payload[i] ^ (mask_key ? mask_key[i & 3u] : 0));
    } else if (payload_len > 0 && payload) {
        memcpy(out_buf + pos, payload, payload_len);
    }
    return pos + payload_len;
}

unsigned xc_ws_decode_frame(
    const uint8_t* in_buf,
    unsigned in_len,
    uint8_t* out_opcode,
    int* out_fin,
    uint8_t* out_payload,
    unsigned out_payload_cap,
    unsigned* out_payload_len)
{
    if (!in_buf || in_len < 2)
        return 0;
    int fin = (in_buf[0] & 0x80u) ? 1 : 0;
    uint8_t opcode = (uint8_t)(in_buf[0] & 0x0Fu);
    int masked = (in_buf[1] & 0x80u) ? 1 : 0;
    unsigned plen = (unsigned)(in_buf[1] & 0x7Fu);
    unsigned pos = 2;

    if (plen == 126u) {
        if (in_len < pos + 2u) return 0;
        plen = ((unsigned)in_buf[pos] << 8) | (unsigned)in_buf[pos + 1];
        pos += 2;
    } else if (plen == 127u) {
        if (in_len < pos + 8u) return 0;
        if (in_buf[pos] || in_buf[pos + 1] || in_buf[pos + 2] || in_buf[pos + 3])
            return 0; /* >4GB unsupported */
        plen = ((unsigned)in_buf[pos + 4] << 24) | ((unsigned)in_buf[pos + 5] << 16)
             | ((unsigned)in_buf[pos + 6] << 8)  | (unsigned)in_buf[pos + 7];
        pos += 8;
    }

    uint8_t mask[4] = { 0, 0, 0, 0 };
    if (masked) {
        if (in_len < pos + 4u) return 0;
        memcpy(mask, in_buf + pos, 4);
        pos += 4;
    }
    if (in_len < pos + plen)
        return 0;
    if (out_payload && plen > out_payload_cap)
        return 0;

    if (out_payload && plen > 0) {
        for (unsigned i = 0; i < plen; ++i)
            out_payload[i] = masked ? (uint8_t)(in_buf[pos + i] ^ mask[i & 3u]) : in_buf[pos + i];
    }
    if (out_opcode) *out_opcode = opcode;
    if (out_fin) *out_fin = fin;
    if (out_payload_len) *out_payload_len = plen;
    return pos + plen;
}

const char* xc_h2_client_preface(unsigned* out_len)
{
    if (out_len) *out_len = 24u;
    return kH2Preface;
}

unsigned xc_h2_encode_frame(
    uint8_t type,
    uint8_t flags,
    uint32_t stream_id,
    const uint8_t* payload,
    unsigned payload_len,
    uint8_t* out_buf,
    unsigned out_cap)
{
    if (!out_buf || payload_len > 0x00FFFFFFu || 9u + payload_len > out_cap)
        return 0;
    out_buf[0] = (uint8_t)((payload_len >> 16) & 0xFFu);
    out_buf[1] = (uint8_t)((payload_len >> 8) & 0xFFu);
    out_buf[2] = (uint8_t)(payload_len & 0xFFu);
    out_buf[3] = type;
    out_buf[4] = flags;
    uint32_t sid = stream_id & 0x7FFFFFFFu;
    out_buf[5] = (uint8_t)((sid >> 24) & 0xFFu);
    out_buf[6] = (uint8_t)((sid >> 16) & 0xFFu);
    out_buf[7] = (uint8_t)((sid >> 8) & 0xFFu);
    out_buf[8] = (uint8_t)(sid & 0xFFu);
    if (payload_len > 0 && payload)
        memcpy(out_buf + 9, payload, payload_len);
    return 9u + payload_len;
}

unsigned xc_h2_decode_frame(
    const uint8_t* in_buf,
    unsigned in_len,
    uint8_t* out_type,
    uint8_t* out_flags,
    uint32_t* out_stream_id,
    const uint8_t** out_payload,
    unsigned* out_payload_len)
{
    if (!in_buf || in_len < 9u)
        return 0;
    unsigned plen = ((unsigned)in_buf[0] << 16) | ((unsigned)in_buf[1] << 8) | (unsigned)in_buf[2];
    if (in_len < 9u + plen)
        return 0;
    if (out_type) *out_type = in_buf[3];
    if (out_flags) *out_flags = in_buf[4];
    if (out_stream_id) {
        *out_stream_id = (((uint32_t)in_buf[5] & 0x7Fu) << 24)
            | ((uint32_t)in_buf[6] << 16)
            | ((uint32_t)in_buf[7] << 8)
            | (uint32_t)in_buf[8];
    }
    if (out_payload) *out_payload = in_buf + 9;
    if (out_payload_len) *out_payload_len = plen;
    return 9u + plen;
}

/* --- Live WebSocket Client powered by official libcurl 8.11.1 ws.c (ws:// and wss://) --- */
struct XcWsSocket {
    CURL* curl;
    struct curl_slist* hdrs;
};

XcWsSocket* xc_ws_open(const char* url, const char* protocol, const char* ca_path, unsigned timeout_ms)
{
    if (!url || !url[0]) return NULL;
    if (strncmp(url, "wss://", 6) != 0 && strncmp(url, "ws://", 5) != 0)
        return NULL;

    xc_xnet_sync_startup(NULL);
    CURL* curl = curl_easy_init();
    if (!curl) return NULL;

    XcWsSocket* ws = (XcWsSocket*)calloc(1, sizeof(XcWsSocket));
    if (!ws) { curl_easy_cleanup(curl); return NULL; }
    ws->curl = curl;

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_CONNECT_ONLY, 2L); /* Official libcurl RFC 6455 WebSocket mode */
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_TCP_NODELAY, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, (long)(timeout_ms ? timeout_ms : 10000u));
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, (long)(timeout_ms ? timeout_ms : 10000u));
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(curl, CURLOPT_SSLVERSION, CURL_SSLVERSION_TLSv1_2);
    if (ca_path && ca_path[0])
        curl_easy_setopt(curl, CURLOPT_CAINFO, ca_path);
    if (protocol && protocol[0]) {
        char phdr[256];
        snprintf(phdr, sizeof(phdr) - 1, "Sec-WebSocket-Protocol: %s", protocol);
        phdr[sizeof(phdr) - 1] = 0;
        ws->hdrs = curl_slist_append(ws->hdrs, phdr);
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, ws->hdrs);
    }

    CURLcode rc = curl_easy_perform(curl);
    if (rc != CURLE_OK) {
        xc_ws_close(ws, 0);
        return NULL;
    }
    return ws;
}

int xc_ws_send(XcWsSocket* ws, uint8_t opcode, const uint8_t* data, unsigned len)
{
    if (!ws || !ws->curl) return 0;
    unsigned int flags = CURLWS_TEXT;
    if (opcode == XC_WS_OP_BINARY) flags = CURLWS_BINARY;
    else if (opcode == XC_WS_OP_CLOSE) flags = CURLWS_CLOSE;
    else if (opcode == XC_WS_OP_PING) flags = CURLWS_PING;
    else if (opcode == XC_WS_OP_PONG) flags = CURLWS_PONG;
    size_t sent = 0;
    CURLcode rc = curl_ws_send(ws->curl, data ? (const void*)data : (const void*)"", (size_t)len, &sent, 0, flags);
    return (rc == CURLE_OK) ? 1 : 0;
}

int xc_ws_poll_recv(XcWsSocket* ws, uint8_t* out_opcode, uint8_t* out_buf, unsigned out_cap, unsigned* out_len)
{
    if (!ws || !ws->curl) return -1;
    size_t rlen = 0;
    const struct curl_ws_frame* meta = NULL;
    CURLcode rc = curl_ws_recv(ws->curl, out_buf, (size_t)out_cap, &rlen, &meta);
    if (rc == CURLE_AGAIN)
        return 0;
    if (rc != CURLE_OK)
        return -1;
    if (out_opcode) {
        if (meta && (meta->flags & CURLWS_BINARY)) *out_opcode = XC_WS_OP_BINARY;
        else if (meta && (meta->flags & CURLWS_CLOSE)) *out_opcode = XC_WS_OP_CLOSE;
        else if (meta && (meta->flags & CURLWS_PING)) *out_opcode = XC_WS_OP_PING;
        else if (meta && (meta->flags & CURLWS_PONG)) *out_opcode = XC_WS_OP_PONG;
        else *out_opcode = XC_WS_OP_TEXT;
    }
    if (out_len) *out_len = (unsigned)rlen;
    return 1;
}

void xc_ws_close(XcWsSocket* ws, uint16_t code)
{
    if (!ws) return;
    if (ws->curl && code) {
        uint8_t payload[2] = { (uint8_t)(code >> 8), (uint8_t)(code & 0xFFu) };
        size_t sent = 0;
        curl_ws_send(ws->curl, payload, 2, &sent, 0, CURLWS_CLOSE);
    }
    if (ws->hdrs) curl_slist_free_all(ws->hdrs);
    if (ws->curl) curl_easy_cleanup(ws->curl);
    free(ws);
}
