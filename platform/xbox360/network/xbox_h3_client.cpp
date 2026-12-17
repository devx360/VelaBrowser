#include "config.h"
#include "xbox_h3_client.h"

#include <ngtcp2/ngtcp2.h>
#include <ngtcp2/ngtcp2_crypto.h>
#include <ngtcp2/ngtcp2_crypto_boringssl.h>
#include <nghttp3/nghttp3.h>

#include <openssl/rand.h>
#include <openssl/ssl.h>

#include <cstdint>
#include <cstring>
#include <string>

namespace {

struct QuicTestCtx {
    ngtcp2_crypto_conn_ref connRef;
    ngtcp2_conn* conn = nullptr;
};

static ngtcp2_conn* getConnCb(ngtcp2_crypto_conn_ref* ref)
{
    return static_cast<QuicTestCtx*>(ref->user_data)->conn;
}

static void quicRandCb(uint8_t* dest, size_t destlen, const ngtcp2_rand_ctx*)
{
    RAND_bytes(dest, destlen);
}

static int getNewConnIdCb(ngtcp2_conn*, ngtcp2_cid* cid, uint8_t* token, size_t cidlen, void*)
{
    cid->datalen = cidlen;
    RAND_bytes(cid->data, cidlen);
    RAND_bytes(token, NGTCP2_STATELESS_RESET_TOKENLEN);
    return 0;
}

struct H3ServerRecvState {
    bool gotMethodGet = false;
    bool gotPathH3Test = false;
    bool gotSchemeHttps = false;
    int headerCount = 0;
};

static int h3RecvHeaderCb(nghttp3_conn*, int64_t, int32_t,
                          nghttp3_rcbuf* name, nghttp3_rcbuf* value,
                          uint8_t, void* connUserData, void*)
{
    auto* st = static_cast<H3ServerRecvState*>(connUserData);
    nghttp3_vec nv = nghttp3_rcbuf_get_buf(name);
    nghttp3_vec vv = nghttp3_rcbuf_get_buf(value);
    std::string k(reinterpret_cast<const char*>(nv.base), nv.len);
    std::string v(reinterpret_cast<const char*>(vv.base), vv.len);
    st->headerCount++;
    if (k == ":method" && v == "GET") st->gotMethodGet = true;
    if (k == ":path" && v == "/h3-test") st->gotPathH3Test = true;
    if (k == ":scheme" && v == "https") st->gotSchemeHttps = true;
    return 0;
}

static nghttp3_nv makeNv(const char* name, const char* value)
{
    nghttp3_nv nv;
    nv.name = reinterpret_cast<const uint8_t*>(name);
    nv.value = reinterpret_cast<const uint8_t*>(value);
    nv.namelen = std::strlen(name);
    nv.valuelen = std::strlen(value);
    nv.flags = NGHTTP3_NV_FLAG_NONE;
    return nv;
}

} // namespace

extern "C" int xc_h3_verify_quic_http3(void)
{
    // 1. Real RFC 9000 QUIC v1 client connection + BoringSSL TLS 1.3 ALPN "h3" Initial packet
    SSL_CTX* sslCtx = SSL_CTX_new(TLS_client_method());
    if (!sslCtx) return -1;
    if (ngtcp2_crypto_boringssl_configure_client_context(sslCtx) != 0) {
        SSL_CTX_free(sslCtx);
        return -2;
    }

    SSL* ssl = SSL_new(sslCtx);
    if (!ssl) {
        SSL_CTX_free(sslCtx);
        return -3;
    }
    static const uint8_t kAlpnH3[] = { 2, 'h', '3' };
    SSL_set_alpn_protos(ssl, kAlpnH3, sizeof(kAlpnH3));
    SSL_set_tlsext_host_name(ssl, "xenowebkit.xbox360");
    SSL_set_connect_state(ssl);

    QuicTestCtx qctx;
    std::memset(&qctx, 0, sizeof(qctx));
    qctx.connRef.get_conn = getConnCb;
    qctx.connRef.user_data = &qctx;
    SSL_set_app_data(ssl, &qctx.connRef);

    ngtcp2_cid dcid, scid;
    dcid.datalen = 8;
    scid.datalen = 8;
    RAND_bytes(dcid.data, dcid.datalen);
    RAND_bytes(scid.data, scid.datalen);

    // Minimal IPv4 sockaddr for path_storage (AF_INET=2, port=443, 127.0.0.1)
    uint8_t localSa[16] = { 0 };
    uint8_t remoteSa[16] = { 0 };
    localSa[1] = 2;  localSa[2] = 0xC3; localSa[3] = 0x50; localSa[4] = 127; localSa[7] = 1;
    remoteSa[1] = 2; remoteSa[2] = 0x01; remoteSa[3] = 0xBB; remoteSa[4] = 127; remoteSa[7] = 1;

    ngtcp2_path_storage ps;
    ngtcp2_path_storage_init(&ps,
        reinterpret_cast<const ngtcp2_sockaddr*>(localSa), sizeof(localSa),
        reinterpret_cast<const ngtcp2_sockaddr*>(remoteSa), sizeof(remoteSa), nullptr);

    ngtcp2_callbacks cbs;
    std::memset(&cbs, 0, sizeof(cbs));
    cbs.client_initial = ngtcp2_crypto_client_initial_cb;
    cbs.recv_crypto_data = ngtcp2_crypto_recv_crypto_data_cb;
    cbs.encrypt = ngtcp2_crypto_encrypt_cb;
    cbs.decrypt = ngtcp2_crypto_decrypt_cb;
    cbs.hp_mask = ngtcp2_crypto_hp_mask_cb;
    cbs.recv_retry = ngtcp2_crypto_recv_retry_cb;
    cbs.rand = quicRandCb;
    cbs.get_new_connection_id = getNewConnIdCb;
    cbs.update_key = ngtcp2_crypto_update_key_cb;
    cbs.delete_crypto_aead_ctx = ngtcp2_crypto_delete_crypto_aead_ctx_cb;
    cbs.delete_crypto_cipher_ctx = ngtcp2_crypto_delete_crypto_cipher_ctx_cb;
    cbs.get_path_challenge_data = ngtcp2_crypto_get_path_challenge_data_cb;
    cbs.version_negotiation = ngtcp2_crypto_version_negotiation_cb;

    ngtcp2_settings settings;
    ngtcp2_settings_default(&settings);
    settings.initial_ts = 1000000000ULL;

    ngtcp2_transport_params params;
    ngtcp2_transport_params_default(&params);
    params.initial_max_streams_uni = 3;
    params.initial_max_streams_bidi = 16;
    params.initial_max_stream_data_bidi_local = 65536;
    params.initial_max_stream_data_bidi_remote = 65536;
    params.initial_max_stream_data_uni = 65536;
    params.initial_max_data = 262144;

    int rv = ngtcp2_conn_client_new(&qctx.conn, &dcid, &scid, &ps.path,
                                    NGTCP2_PROTO_VER_V1, &cbs, &settings, &params,
                                    nullptr, &qctx);
    if (rv != 0 || !qctx.conn) {
        SSL_free(ssl);
        SSL_CTX_free(sslCtx);
        return -4;
    }
    ngtcp2_conn_set_tls_native_handle(qctx.conn, ssl);

    uint8_t quicPkt[1400];
    ngtcp2_pkt_info pi;
    std::memset(&pi, 0, sizeof(pi));
    ngtcp2_ssize pktLen = ngtcp2_conn_write_pkt(qctx.conn, &ps.path, &pi,
                                                quicPkt, sizeof(quicPkt), 1000000000ULL);
    ngtcp2_conn_del(qctx.conn);
    SSL_free(ssl);
    SSL_CTX_free(sslCtx);

    // RFC 9000 Section 14.1: QUIC v1 Initial packet MUST be >= 1200 bytes and have Long Header bit 0x80 set
    if (pktLen < 1200 || (quicPkt[0] & 0x80) == 0)
        return -5;

    // 2. Real RFC 9114 HTTP/3 + QPACK client -> server request encoding & decoding via nghttp3 1.6.0
    nghttp3_callbacks cliCb, srvCb;
    std::memset(&cliCb, 0, sizeof(cliCb));
    std::memset(&srvCb, 0, sizeof(srvCb));
    srvCb.recv_header = h3RecvHeaderCb;

    nghttp3_settings h3Settings;
    nghttp3_settings_default(&h3Settings);

    nghttp3_conn* h3Cli = nullptr;
    nghttp3_conn* h3Srv = nullptr;
    H3ServerRecvState srvState;

    if (nghttp3_conn_client_new(&h3Cli, &cliCb, &h3Settings, nullptr, nullptr) != 0 || !h3Cli)
        return -6;
    if (nghttp3_conn_server_new(&h3Srv, &srvCb, &h3Settings, nullptr, &srvState) != 0 || !h3Srv) {
        nghttp3_conn_del(h3Cli);
        return -7;
    }

    // Bind RFC 9114 unidirectional control (2/3) and QPACK (6/10, 7/11) streams
    if (nghttp3_conn_bind_control_stream(h3Cli, 2) != 0 ||
        nghttp3_conn_bind_qpack_streams(h3Cli, 6, 10) != 0 ||
        nghttp3_conn_bind_control_stream(h3Srv, 3) != 0 ||
        nghttp3_conn_bind_qpack_streams(h3Srv, 7, 11) != 0) {
        nghttp3_conn_del(h3Cli);
        nghttp3_conn_del(h3Srv);
        return -8;
    }

    nghttp3_nv reqHeaders[4] = {
        makeNv(":method", "GET"),
        makeNv(":scheme", "https"),
        makeNv(":authority", "xenowebkit.xbox360"),
        makeNv(":path", "/h3-test")
    };
    if (nghttp3_conn_submit_request(h3Cli, 0, reqHeaders, 4, nullptr, nullptr) != 0) {
        nghttp3_conn_del(h3Cli);
        nghttp3_conn_del(h3Srv);
        return -9;
    }

    // Pump all client HTTP/3 streams (control SETTINGS, QPACK, and stream 0 HEADERS) into server
    for (int step = 0; step < 16; ++step) {
        int64_t sid = -1;
        int fin = 0;
        nghttp3_vec vecs[8];
        nghttp3_ssize vcnt = nghttp3_conn_writev_stream(h3Cli, &sid, &fin, vecs, 8);
        if (vcnt < 0) {
            nghttp3_conn_del(h3Cli);
            nghttp3_conn_del(h3Srv);
            return -10;
        }
        if (sid == -1) break;
        size_t totalSent = 0;
        for (nghttp3_ssize i = 0; i < vcnt; ++i) {
            int isLastFin = (fin && (i + 1 == vcnt)) ? 1 : 0;
            nghttp3_ssize r = nghttp3_conn_read_stream(h3Srv, sid, vecs[i].base, vecs[i].len, isLastFin);
            if (r < 0) {
                nghttp3_conn_del(h3Cli);
                nghttp3_conn_del(h3Srv);
                return -11;
            }
            totalSent += vecs[i].len;
        }
        if (nghttp3_conn_add_write_offset(h3Cli, sid, totalSent) != 0) {
            nghttp3_conn_del(h3Cli);
            nghttp3_conn_del(h3Srv);
            return -12;
        }
        if (totalSent > 0)
            nghttp3_conn_add_ack_offset(h3Cli, sid, totalSent);
    }

    nghttp3_conn_del(h3Cli);
    nghttp3_conn_del(h3Srv);

    if (!srvState.gotMethodGet || !srvState.gotPathH3Test || !srvState.gotSchemeHttps || srvState.headerCount < 4)
        return -13;

    return 1;
}
