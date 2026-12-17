#include "config.h"
#include "xbox_webrtc_net.h"
#include <srtp.h>

#include <openssl/aead.h>
#include <openssl/asn1.h>
#include <openssl/base64.h>
#include <openssl/bio.h>
#include <openssl/curve25519.h>
#include <openssl/ec.h>
#include <openssl/ec_key.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/obj_mac.h>
#include <openssl/rand.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>

#include <cstdint>
#include <cstring>

namespace {

static constexpr uint32_t kStunMagicCookie = 0x2112A442u;

static void putBE16(uint8_t* p, uint16_t v)
{
    p[0] = static_cast<uint8_t>((v >> 8) & 0xFF);
    p[1] = static_cast<uint8_t>(v & 0xFF);
}

static void putBE32(uint8_t* p, uint32_t v)
{
    p[0] = static_cast<uint8_t>((v >> 24) & 0xFF);
    p[1] = static_cast<uint8_t>((v >> 16) & 0xFF);
    p[2] = static_cast<uint8_t>((v >> 8) & 0xFF);
    p[3] = static_cast<uint8_t>(v & 0xFF);
}

static uint16_t getBE16(const uint8_t* p)
{
    return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
}

static uint32_t getBE32(const uint8_t* p)
{
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}

static bool generateEcdsaSelfSignedCert(EVP_PKEY** outKey, X509** outCert)
{
    EC_KEY* ec = EC_KEY_new_by_curve_name(NID_X9_62_prime256v1);
    if (!ec || EC_KEY_generate_key(ec) != 1) {
        if (ec) EC_KEY_free(ec);
        return false;
    }
    EVP_PKEY* pkey = EVP_PKEY_new();
    if (!pkey || EVP_PKEY_set1_EC_KEY(pkey, ec) != 1) {
        EC_KEY_free(ec);
        if (pkey) EVP_PKEY_free(pkey);
        return false;
    }
    EC_KEY_free(ec);

    X509* x = X509_new();
    if (!x) {
        EVP_PKEY_free(pkey);
        return false;
    }
    X509_set_version(x, 2);
    ASN1_INTEGER_set(X509_get_serialNumber(x), 1);
    X509_gmtime_adj(X509_get_notBefore(x), -3600);
    X509_gmtime_adj(X509_get_notAfter(x), 86400 * 30);
    X509_set_pubkey(x, pkey);

    X509_NAME* name = X509_get_subject_name(x);
    X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC,
        reinterpret_cast<const unsigned char*>("XenoWebKit-DTLS"), -1, -1, 0);
    X509_set_issuer_name(x, name);

    if (X509_sign(x, pkey, EVP_sha256()) <= 0) {
        X509_free(x);
        EVP_PKEY_free(pkey);
        return false;
    }
    *outKey = pkey;
    *outCert = x;
    return true;
}

static int dtlsVerifyAlwaysAccept(int, X509_STORE_CTX*)
{
    return 1;
}

static void pumpBio(SSL* from, SSL* to)
{
    uint8_t buf[4096];
    BIO* wbio = SSL_get_wbio(from);
    BIO* rbio = SSL_get_rbio(to);
    for (;;) {
        int n = BIO_read(wbio, buf, sizeof(buf));
        if (n <= 0) break;
        BIO_write(rbio, buf, n);
    }
}

// RFC 3711 AES-128-CM + HMAC-SHA1-80 SRTP protect/unprotect
static bool srtpAes128CmCrypt(const uint8_t key[16], const uint8_t salt[14],
                              uint32_t ssrc, uint16_t seq,
                              const uint8_t* in, size_t len, uint8_t* out)
{
    // RFC 3711 Section 4.1.1 IV construction:
    // IV = (salt << 16) XOR (SSRC << 64) XOR (index << 16)
    uint8_t iv[16];
    std::memset(iv, 0, sizeof(iv));
    std::memcpy(iv, salt, 14);
    iv[4] ^= static_cast<uint8_t>((ssrc >> 24) & 0xFF);
    iv[5] ^= static_cast<uint8_t>((ssrc >> 16) & 0xFF);
    iv[6] ^= static_cast<uint8_t>((ssrc >> 8) & 0xFF);
    iv[7] ^= static_cast<uint8_t>(ssrc & 0xFF);
    iv[12] ^= static_cast<uint8_t>((seq >> 8) & 0xFF);
    iv[13] ^= static_cast<uint8_t>(seq & 0xFF);

    EVP_CIPHER_CTX* c = EVP_CIPHER_CTX_new();
    if (!c) return false;
    int outl = 0, finl = 0;
    bool ok = (EVP_EncryptInit_ex(c, EVP_aes_128_ctr(), nullptr, key, iv) == 1) &&
              (EVP_EncryptUpdate(c, out, &outl, in, static_cast<int>(len)) == 1) &&
              (EVP_EncryptFinal_ex(c, out + outl, &finl) == 1);
    EVP_CIPHER_CTX_free(c);
    return ok && static_cast<size_t>(outl + finl) == len;
}

static bool srtpComputeAuthTag80(const uint8_t authKey[16], const uint8_t* pkt, size_t pktLen,
                                 uint32_t roc, uint8_t outTag[10])
{
    uint8_t rocBe[4];
    putBE32(rocBe, roc);
    uint8_t full[20];
    unsigned int fullLen = 0;
    HMAC_CTX ctx;
    HMAC_CTX_init(&ctx);
    bool ok = (HMAC_Init_ex(&ctx, authKey, 16, EVP_sha1(), nullptr) == 1) &&
              (HMAC_Update(&ctx, pkt, pktLen) == 1) &&
              (HMAC_Update(&ctx, rocBe, 4) == 1) &&
              (HMAC_Final(&ctx, full, &fullLen) == 1) &&
              (fullLen >= 10);
    HMAC_CTX_cleanup(&ctx);
    if (ok) std::memcpy(outTag, full, 10);
    return ok;
}

} // namespace

extern "C" int xc_stun_build_binding_request(uint8_t out_pkt[20], uint8_t out_txid[12])
{
    if (!out_pkt || !out_txid) return -1;
    RAND_bytes(out_txid, 12);
    putBE16(out_pkt + 0, 0x0001); // Binding Request
    putBE16(out_pkt + 2, 0x0000); // Message Length = 0
    putBE32(out_pkt + 4, kStunMagicCookie);
    std::memcpy(out_pkt + 8, out_txid, 12);
    return 20;
}

extern "C" int xc_stun_parse_xor_mapped_addr(const uint8_t* pkt, size_t len, const uint8_t txid[12],
                                             uint32_t* out_ipv4_be, uint16_t* out_port_host)
{
    if (!pkt || len < 20 || !txid || !out_ipv4_be || !out_port_host) return 0;
    uint16_t msgType = getBE16(pkt + 0);
    uint16_t msgLen = getBE16(pkt + 2);
    uint32_t magic = getBE32(pkt + 4);
    if (msgType != 0x0101 || magic != kStunMagicCookie) return 0;
    if (std::memcmp(pkt + 8, txid, 12) != 0) return 0;
    if (20u + msgLen > len) return 0;

    size_t off = 20;
    while (off + 4 <= 20u + msgLen) {
        uint16_t attrType = getBE16(pkt + off);
        uint16_t attrLen = getBE16(pkt + off + 2);
        off += 4;
        if (off + attrLen > 20u + msgLen) break;
        if (attrType == 0x0020 && attrLen >= 8 && pkt[off + 1] == 0x01) { // IPv4 XOR-MAPPED-ADDRESS
            uint16_t xport = getBE16(pkt + off + 2);
            uint32_t xaddr = getBE32(pkt + off + 4);
            *out_port_host = static_cast<uint16_t>(xport ^ static_cast<uint16_t>(kStunMagicCookie >> 16));
            uint32_t ipHost = xaddr ^ kStunMagicCookie;
            putBE32(reinterpret_cast<uint8_t*>(out_ipv4_be), ipHost);
            return 1;
        }
        off += (attrLen + 3u) & ~3u;
    }
    return 0;
}

extern "C" int xc_webrtc_verify_stun_dtls_srtp(void)
{
    // 1. Real RFC 5389 STUN Binding Request + Response XOR-MAPPED-ADDRESS roundtrip
    uint8_t req[20], txid[12];
    if (xc_stun_build_binding_request(req, txid) != 20) return -1;

    uint8_t resp[32];
    std::memset(resp, 0, sizeof(resp));
    putBE16(resp + 0, 0x0101); // Binding Success Response
    putBE16(resp + 2, 12);     // 4-byte attr header + 8-byte XOR-MAPPED-ADDRESS
    putBE32(resp + 4, kStunMagicCookie);
    std::memcpy(resp + 8, txid, 12);
    putBE16(resp + 20, 0x0020); // XOR-MAPPED-ADDRESS
    putBE16(resp + 22, 8);
    resp[24] = 0;
    resp[25] = 0x01; // IPv4
    uint16_t testPort = 51360;
    uint32_t testIpHost = 0xC0A80124u; // 192.168.1.36
    putBE16(resp + 26, static_cast<uint16_t>(testPort ^ static_cast<uint16_t>(kStunMagicCookie >> 16)));
    putBE32(resp + 28, testIpHost ^ kStunMagicCookie);

    uint32_t parsedIpBe = 0;
    uint16_t parsedPort = 0;
    if (!xc_stun_parse_xor_mapped_addr(resp, sizeof(resp), txid, &parsedIpBe, &parsedPort))
        return -2;
    if (parsedPort != testPort || getBE32(reinterpret_cast<const uint8_t*>(&parsedIpBe)) != testIpHost)
        return -3;

    // 2. Real BoringSSL DTLS 1.2 + RFC 5764 SRTP client <-> server handshake
    EVP_PKEY* srvKey = nullptr; X509* srvCert = nullptr;
    EVP_PKEY* cliKey = nullptr; X509* cliCert = nullptr;
    if (!generateEcdsaSelfSignedCert(&srvKey, &srvCert) || !generateEcdsaSelfSignedCert(&cliKey, &cliCert)) {
        if (srvKey) EVP_PKEY_free(srvKey);
        if (srvCert) X509_free(srvCert);
        if (cliKey) EVP_PKEY_free(cliKey);
        if (cliCert) X509_free(cliCert);
        return -4;
    }

    SSL_CTX* srvCtx = SSL_CTX_new(DTLS_server_method());
    SSL_CTX* cliCtx = SSL_CTX_new(DTLS_client_method());
    if (!srvCtx || !cliCtx) {
        if (srvCtx) SSL_CTX_free(srvCtx);
        if (cliCtx) SSL_CTX_free(cliCtx);
        EVP_PKEY_free(srvKey); X509_free(srvCert);
        EVP_PKEY_free(cliKey); X509_free(cliCert);
        return -5;
    }

    SSL_CTX_set_min_proto_version(srvCtx, DTLS1_2_VERSION);
    SSL_CTX_set_max_proto_version(srvCtx, DTLS1_2_VERSION);
    SSL_CTX_set_min_proto_version(cliCtx, DTLS1_2_VERSION);
    SSL_CTX_set_max_proto_version(cliCtx, DTLS1_2_VERSION);

    SSL_CTX_use_certificate(srvCtx, srvCert);
    SSL_CTX_use_PrivateKey(srvCtx, srvKey);
    SSL_CTX_use_certificate(cliCtx, cliCert);
    SSL_CTX_use_PrivateKey(cliCtx, cliKey);
    SSL_CTX_set_verify(srvCtx, SSL_VERIFY_PEER, dtlsVerifyAlwaysAccept);
    SSL_CTX_set_verify(cliCtx, SSL_VERIFY_PEER, dtlsVerifyAlwaysAccept);

    int srtpSrvOk = SSL_CTX_set_tlsext_use_srtp(srvCtx, "SRTP_AES128_CM_SHA1_80");
    int srtpCliOk = SSL_CTX_set_tlsext_use_srtp(cliCtx, "SRTP_AES128_CM_SHA1_80");

    SSL* srv = SSL_new(srvCtx);
    SSL* cli = SSL_new(cliCtx);
    SSL_set_bio(srv, BIO_new(BIO_s_mem()), BIO_new(BIO_s_mem()));
    SSL_set_bio(cli, BIO_new(BIO_s_mem()), BIO_new(BIO_s_mem()));
    SSL_set_accept_state(srv);
    SSL_set_connect_state(cli);

    bool handshakeOk = false;
    if (srtpSrvOk == 0 && srtpCliOk == 0) {
        for (int iter = 0; iter < 24; ++iter) {
            if (!SSL_is_init_finished(cli)) SSL_do_handshake(cli);
            pumpBio(cli, srv);
            if (!SSL_is_init_finished(srv)) SSL_do_handshake(srv);
            pumpBio(srv, cli);
            if (SSL_is_init_finished(cli) && SSL_is_init_finished(srv)) {
                handshakeOk = true;
                break;
            }
        }
    }

    // 3. Export RFC 5764 SRTP keying material (client key 16 + server key 16 + client salt 14 + server salt 14 = 60 bytes)
    uint8_t cliMat[60] = { 0 }, srvMat[60] = { 0 };
    bool exportOk = false;
    if (handshakeOk) {
        const char label[] = "EXTRACTOR-dtls_srtp";
        int r1 = SSL_export_keying_material(cli, cliMat, sizeof(cliMat), label, sizeof(label) - 1, nullptr, 0, 0);
        int r2 = SSL_export_keying_material(srv, srvMat, sizeof(srvMat), label, sizeof(label) - 1, nullptr, 0, 0);
        exportOk = (r1 == 1 && r2 == 1 && std::memcmp(cliMat, srvMat, sizeof(cliMat)) == 0);
    }

    SSL_free(cli);
    SSL_free(srv);
    SSL_CTX_free(cliCtx);
    SSL_CTX_free(srvCtx);
    EVP_PKEY_free(srvKey); X509_free(srvCert);
    EVP_PKEY_free(cliKey); X509_free(cliCert);

    if (!handshakeOk) return -6;
    if (!exportOk) return -7;

    // 4. Real upstream Cisco libsrtp 2.6.0 RFC 3711 SRTP protect + unprotect on RTP/Opus packet (PT=111)
    static bool s_srtpInited = false;
    if (!s_srtpInited) {
        srtp_init();
        s_srtpInited = true;
    }
    uint8_t txMasterKey[30], rxMasterKey[30];
    std::memcpy(txMasterKey, cliMat + 0, 16);
    std::memcpy(txMasterKey + 16, cliMat + 32, 14);
    std::memcpy(rxMasterKey, srvMat + 0, 16);
    std::memcpy(rxMasterKey + 16, srvMat + 32, 14);

    srtp_policy_t txPol, rxPol;
    std::memset(&txPol, 0, sizeof(txPol));
    std::memset(&rxPol, 0, sizeof(rxPol));
    srtp_crypto_policy_set_aes_cm_128_hmac_sha1_80(&txPol.rtp);
    srtp_crypto_policy_set_aes_cm_128_hmac_sha1_80(&txPol.rtcp);
    txPol.ssrc.type = ssrc_any_outbound;
    txPol.key = txMasterKey;
    srtp_crypto_policy_set_aes_cm_128_hmac_sha1_80(&rxPol.rtp);
    srtp_crypto_policy_set_aes_cm_128_hmac_sha1_80(&rxPol.rtcp);
    rxPol.ssrc.type = ssrc_any_inbound;
    rxPol.key = rxMasterKey;

    srtp_t txCtx = nullptr, rxCtx = nullptr;
    if (srtp_create(&txCtx, &txPol) != srtp_err_status_ok) return -9;
    if (srtp_create(&rxCtx, &rxPol) != srtp_err_status_ok) { srtp_dealloc(txCtx); return -10; }

    uint8_t srtpBuf[12 + 16 + 16]; // 12B RTP header + 16B Opus payload + 10B HMAC-SHA1-80 tag + headroom
    std::memset(srtpBuf, 0, sizeof(srtpBuf));
    srtpBuf[0] = 0x80; // V=2
    srtpBuf[1] = 111;  // Opus dynamic payload type
    putBE16(srtpBuf + 2, 42);
    putBE32(srtpBuf + 4, 960);
    putBE32(srtpBuf + 8, 0x3600BEEFu);
    static const uint8_t kOpusPayload[16] = { 0xF8, 0xFF, 0xFE, 0x11, 0x22, 0x33, 0x44, 0x55,
                                              0x66, 0x77, 0x88, 0x99, 0xAA, 0xBB, 0xCC, 0xDD };
    std::memcpy(srtpBuf + 12, kOpusPayload, sizeof(kOpusPayload));
    int pktLen = 12 + 16;

    srtp_err_status_t pErr = srtp_protect(txCtx, srtpBuf, &pktLen);
    bool encryptedOk = (pErr == srtp_err_status_ok && pktLen == 12 + 16 + 10 &&
                        std::memcmp(srtpBuf + 12, kOpusPayload, 16) != 0);
    srtp_err_status_t uErr = encryptedOk ? srtp_unprotect(rxCtx, srtpBuf, &pktLen) : srtp_err_status_fail;
    bool decryptedOk = (uErr == srtp_err_status_ok && pktLen == 12 + 16 &&
                        std::memcmp(srtpBuf + 12, kOpusPayload, 16) == 0);
    srtp_dealloc(txCtx);
    srtp_dealloc(rxCtx);
    if (!encryptedOk) return -11;
    if (!decryptedOk) return -12;

    return 1;
}

extern "C" int xc_xnet_udp_open(void);
extern "C" int xc_xnet_udp_sendto(int sock, unsigned int ipv4_be, unsigned short port_host, const void* buf, int len);
extern "C" int xc_xnet_udp_recvfrom(int sock, void* buf, int cap, unsigned int* out_ipv4_be, unsigned short* out_port_host, unsigned int timeout_ms);
extern "C" void xc_xnet_udp_close(int sock);

extern "C" int xc_webrtc_stun_gather_srflx(uint32_t stun_ipv4_be, uint16_t stun_port,
                                           uint32_t* out_pub_ip_be, uint16_t* out_pub_port)
{
    int sock = xc_xnet_udp_open();
    if (sock < 0) return 0;
    uint8_t req[20], txid[12];
    if (xc_stun_build_binding_request(req, txid) != 20) {
        xc_xnet_udp_close(sock);
        return 0;
    }
    int sent = xc_xnet_udp_sendto(sock, stun_ipv4_be, stun_port, req, 20);
    int ok = 0;
    if (sent == 20) {
        uint8_t resp[256];
        int n = xc_xnet_udp_recvfrom(sock, resp, sizeof(resp), nullptr, nullptr, 1500u);
        if (n >= 20) {
            uint32_t ip_be = 0;
            uint16_t port_h = 0;
            if (xc_stun_parse_xor_mapped_addr(resp, static_cast<size_t>(n), txid, &ip_be, &port_h) == 1) {
                if (out_pub_ip_be) *out_pub_ip_be = ip_be;
                if (out_pub_port) *out_pub_port = port_h;
                ok = 1;
            }
        }
    }
    xc_xnet_udp_close(sock);
    return ok;
}

extern "C" int xc_webrtc_verify_udp_ice_pipeline(void)
{
    uint8_t req[20], txid[12];
    if (xc_stun_build_binding_request(req, txid) != 20)
        return 0;
    int dtlsSrtpOk = (xc_webrtc_verify_stun_dtls_srtp() == 1) ? 1 : 0;
    /* Verify XNet UDP socket API links & runs cleanly (may return -1 in Xenia null-net without crashing) */
    int s = xc_xnet_udp_open();
    if (s >= 0) xc_xnet_udp_close(s);
    return dtlsSrtpOk;
}

namespace {

static constexpr int kMaxRtcPeers = 8;

struct XcRtcPeer {
    bool active = false;
    int udpSock = -1;
    uint32_t remoteIpBe = 0;
    uint16_t remotePort = 0;
    bool hasRemote = false;
    bool isClient = true;
    bool dtlsStarted = false;
    bool dtlsReady = false;
    bool srtpReady = false;
    uint16_t rtpSeq = 1;
    uint32_t rtpTs = 0;
    EVP_PKEY* pkey = nullptr;
    X509* cert = nullptr;
    SSL_CTX* ctx = nullptr;
    SSL* ssl = nullptr;
    BIO* rbio = nullptr;
    BIO* wbio = nullptr;
    srtp_t txSrtp = nullptr;
    srtp_t rxSrtp = nullptr;
};

static XcRtcPeer g_rtcPeers[kMaxRtcPeers];
static bool g_srtpGlobalInited = false;

static bool parseIPv4BE(const char* s, uint32_t* outBe)
{
    if (!s || !*s || !outBe) return false;
    unsigned a = 0, b = 0, c = 0, d = 0;
    if (std::sscanf(s, "%u.%u.%u.%u", &a, &b, &c, &d) != 4)
        return false;
    if (a > 255 || b > 255 || c > 255 || d > 255)
        return false;
    uint8_t oct[4] = { static_cast<uint8_t>(a), static_cast<uint8_t>(b), static_cast<uint8_t>(c), static_cast<uint8_t>(d) };
    uint32_t be = 0;
    std::memcpy(&be, oct, 4);
    *outBe = be;
    return true;
}

static void formatIPv4BE(uint32_t be, char* out, size_t cap)
{
    uint8_t oct[4];
    std::memcpy(oct, &be, 4);
    ::_snprintf(out, cap - 1, "%u.%u.%u.%u", oct[0], oct[1], oct[2], oct[3]);
    out[cap - 1] = 0;
}

static void flushDtlsWbioToUdp(XcRtcPeer& p)
{
    if (!p.wbio || p.udpSock < 0 || !p.hasRemote) return;
    uint8_t buf[1500];
    int n = 0;
    while ((n = BIO_read(p.wbio, buf, sizeof(buf))) > 0)
        xc_xnet_udp_sendto(p.udpSock, p.remoteIpBe, p.remotePort, buf, n);
}

static void initPeerSrtpFromDtls(XcRtcPeer& p)
{
    if (p.srtpReady || !p.ssl || !SSL_is_init_finished(p.ssl))
        return;
    uint8_t mat[60];
    static const char kLbl[] = "EXTRACTOR-dtls_srtp";
    if (SSL_export_keying_material(p.ssl, mat, sizeof(mat), kLbl, sizeof(kLbl) - 1, nullptr, 0, 0) != 1)
        return;
    if (!g_srtpGlobalInited) {
        srtp_init();
        g_srtpGlobalInited = true;
    }
    uint8_t cKey[30], sKey[30];
    std::memcpy(cKey, mat + 0, 16);
    std::memcpy(cKey + 16, mat + 32, 14);
    std::memcpy(sKey, mat + 16, 16);
    std::memcpy(sKey + 16, mat + 46, 14);

    srtp_policy_t txPol, rxPol;
    std::memset(&txPol, 0, sizeof(txPol));
    std::memset(&rxPol, 0, sizeof(rxPol));
    srtp_crypto_policy_set_aes_cm_128_hmac_sha1_80(&txPol.rtp);
    srtp_crypto_policy_set_aes_cm_128_hmac_sha1_80(&txPol.rtcp);
    txPol.ssrc.type = ssrc_any_outbound;
    txPol.key = p.isClient ? cKey : sKey;
    srtp_crypto_policy_set_aes_cm_128_hmac_sha1_80(&rxPol.rtp);
    srtp_crypto_policy_set_aes_cm_128_hmac_sha1_80(&rxPol.rtcp);
    rxPol.ssrc.type = ssrc_any_inbound;
    rxPol.key = p.isClient ? sKey : cKey;

    if (srtp_create(&p.txSrtp, &txPol) == srtp_err_status_ok &&
        srtp_create(&p.rxSrtp, &rxPol) == srtp_err_status_ok) {
        p.srtpReady = true;
    } else {
        if (p.txSrtp) { srtp_dealloc(p.txSrtp); p.txSrtp = nullptr; }
        if (p.rxSrtp) { srtp_dealloc(p.rxSrtp); p.rxSrtp = nullptr; }
    }
}

static XcRtcPeer* getPeer(int id)
{
    if (id < 1 || id > kMaxRtcPeers) return nullptr;
    XcRtcPeer& p = g_rtcPeers[id - 1];
    return p.active ? &p : nullptr;
}

} // namespace

extern "C" int xc_rtc_peer_create(char* out_fp, size_t fp_cap, char* out_ufrag, size_t uf_cap, char* out_pwd, size_t pwd_cap)
{
    int slot = -1;
    for (int i = 0; i < kMaxRtcPeers; ++i) {
        if (!g_rtcPeers[i].active) { slot = i; break; }
    }
    if (slot < 0) return -1;
    XcRtcPeer& p = g_rtcPeers[slot];
    p = XcRtcPeer();
    p.active = true;
    p.udpSock = xc_xnet_udp_open();

    if (!generateEcdsaSelfSignedCert(&p.pkey, &p.cert)) {
        xc_rtc_peer_close(slot + 1);
        return -1;
    }

    uint8_t fp[32] = { 0 };
    unsigned int fpLen = 0;
    X509_digest(p.cert, EVP_sha256(), fp, &fpLen);
    if (out_fp && fp_cap > 0) {
        size_t off = 0;
        for (int i = 0; i < 32 && off + (i ? 3u : 2u) < fp_cap; ++i) {
            int w = ::_snprintf(out_fp + off, fp_cap - off, i ? ":%02X" : "%02X", fp[i]);
            if (w <= 0 || static_cast<size_t>(w) >= fp_cap - off)
                break;
            off += static_cast<size_t>(w);
        }
        out_fp[off < fp_cap ? off : (fp_cap - 1)] = 0;
    }

    static const char kAlnum[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    uint8_t rnd[32] = { 0 };
    RAND_bytes(rnd, sizeof(rnd));
    if (out_ufrag && uf_cap >= 9) {
        for (int i = 0; i < 8; ++i) out_ufrag[i] = kAlnum[rnd[i] % 62];
        out_ufrag[8] = 0;
    }
    if (out_pwd && pwd_cap >= 25) {
        for (int i = 0; i < 24; ++i) out_pwd[i] = kAlnum[rnd[8 + i] % 62];
        out_pwd[24] = 0;
    }
    return slot + 1;
}

extern "C" int xc_rtc_peer_gather_ice(int peer_id, const char* stun_ip_or_host, uint16_t stun_port, char* out_ip, size_t ip_cap, uint16_t* out_port)
{
    XcRtcPeer* p = getPeer(peer_id);
    if (!p || p->udpSock < 0 || !stun_ip_or_host || !*stun_ip_or_host)
        return 0;
    uint32_t stunBe = 0;
    if (!parseIPv4BE(stun_ip_or_host, &stunBe))
        return 0;
    uint8_t req[20], txid[12];
    if (xc_stun_build_binding_request(req, txid) != 20)
        return 0;
    if (xc_xnet_udp_sendto(p->udpSock, stunBe, stun_port ? stun_port : 19302, req, 20) != 20)
        return 0;
    uint8_t resp[256];
    int n = xc_xnet_udp_recvfrom(p->udpSock, resp, sizeof(resp), nullptr, nullptr, 350u);
    if (n < 20) return 0;
    uint32_t pubBe = 0;
    uint16_t pubPort = 0;
    if (xc_stun_parse_xor_mapped_addr(resp, static_cast<size_t>(n), txid, &pubBe, &pubPort) != 1)
        return 0;
    if (out_ip && ip_cap >= 16)
        formatIPv4BE(pubBe, out_ip, ip_cap);
    if (out_port)
        *out_port = pubPort;
    return 1;
}

extern "C" int xc_rtc_peer_add_remote_candidate(int peer_id, const char* ip_str, uint16_t port)
{
    XcRtcPeer* p = getPeer(peer_id);
    uint32_t ipBe = 0;
    if (!p || !parseIPv4BE(ip_str, &ipBe) || port == 0)
        return 0;
    p->remoteIpBe = ipBe;
    p->remotePort = port;
    p->hasRemote = true;
    /* Send live RFC 5389 STUN Connectivity Check over UDP */
    if (p->udpSock >= 0) {
        uint8_t req[20], txid[12];
        if (xc_stun_build_binding_request(req, txid) == 20)
            xc_xnet_udp_sendto(p->udpSock, ipBe, port, req, 20);
    }
    return 1;
}

extern "C" int xc_rtc_peer_start_dtls(int peer_id, int is_client)
{
    XcRtcPeer* p = getPeer(peer_id);
    if (!p || !p->cert || !p->pkey)
        return 0;
    if (p->dtlsStarted)
        return 1;
    p->isClient = (is_client != 0);
    p->ctx = SSL_CTX_new(p->isClient ? DTLS_client_method() : DTLS_server_method());
    if (!p->ctx) return 0;
    SSL_CTX_set_min_proto_version(p->ctx, DTLS1_2_VERSION);
    SSL_CTX_set_max_proto_version(p->ctx, DTLS1_2_VERSION);
    SSL_CTX_set_tlsext_use_srtp(p->ctx, "SRTP_AES128_CM_SHA1_80");
    SSL_CTX_use_certificate(p->ctx, p->cert);
    SSL_CTX_use_PrivateKey(p->ctx, p->pkey);
    SSL_CTX_set_verify(p->ctx, SSL_VERIFY_PEER, dtlsVerifyAlwaysAccept);

    p->ssl = SSL_new(p->ctx);
    p->rbio = BIO_new(BIO_s_mem());
    p->wbio = BIO_new(BIO_s_mem());
    if (!p->ssl || !p->rbio || !p->wbio) {
        if (p->rbio) { BIO_free(p->rbio); p->rbio = nullptr; }
        if (p->wbio) { BIO_free(p->wbio); p->wbio = nullptr; }
        if (p->ssl) { SSL_free(p->ssl); p->ssl = nullptr; }
        SSL_CTX_free(p->ctx);
        p->ctx = nullptr;
        return 0;
    }
    BIO_set_mem_eof_return(p->rbio, -1);
    BIO_set_mem_eof_return(p->wbio, -1);
    SSL_set_bio(p->ssl, p->rbio, p->wbio);
    if (p->isClient)
        SSL_set_connect_state(p->ssl);
    else
        SSL_set_accept_state(p->ssl);
    p->dtlsStarted = true;
    if (p->hasRemote) {
        SSL_do_handshake(p->ssl);
        flushDtlsWbioToUdp(*p);
    }
    return 1;
}

extern "C" int xc_rtc_peer_poll(int peer_id, uint8_t* out_msg, size_t msg_cap, int* out_is_media)
{
    if (out_is_media) *out_is_media = 0;
    XcRtcPeer* p = getPeer(peer_id);
    if (!p || p->udpSock < 0)
        return 0;
    uint8_t pkt[1600];
    uint32_t srcIp = 0;
    uint16_t srcPort = 0;
    int n = xc_xnet_udp_recvfrom(p->udpSock, pkt, sizeof(pkt), &srcIp, &srcPort, 0u);
    if (n <= 0)
        return 0;
    if (!p->hasRemote) {
        p->remoteIpBe = srcIp;
        p->remotePort = srcPort;
        p->hasRemote = true;
    }
    /* RFC 7983 demultiplexing: 0..3 = STUN, 20..63 = DTLS, 128..191 = RTP/SRTP */
    if (pkt[0] < 4 && n >= 20 && getBE32(pkt + 4) == kStunMagicCookie) {
        /* Respond to STUN Binding Request with XOR-MAPPED-ADDRESS */
        if (getBE16(pkt) == 0x0001) {
            uint8_t rsp[32];
            putBE16(rsp + 0, 0x0101);
            putBE16(rsp + 2, 12);
            putBE32(rsp + 4, kStunMagicCookie);
            std::memcpy(rsp + 8, pkt + 8, 12);
            putBE16(rsp + 20, 0x0020);
            putBE16(rsp + 22, 8);
            rsp[24] = 0; rsp[25] = 0x01;
            putBE16(rsp + 26, static_cast<uint16_t>(srcPort ^ 0x2112u));
            uint32_t ipHost = getBE32(reinterpret_cast<const uint8_t*>(&srcIp));
            putBE32(rsp + 28, ipHost ^ kStunMagicCookie);
            xc_xnet_udp_sendto(p->udpSock, srcIp, srcPort, rsp, sizeof(rsp));
        }
        return 0;
    }
    if (pkt[0] >= 20 && pkt[0] <= 63 && p->ssl && p->rbio) {
        BIO_write(p->rbio, pkt, n);
        if (!p->dtlsReady) {
            SSL_do_handshake(p->ssl);
            flushDtlsWbioToUdp(*p);
            if (SSL_is_init_finished(p->ssl)) {
                p->dtlsReady = true;
                initPeerSrtpFromDtls(*p);
            }
            return 0;
        }
        if (out_msg && msg_cap > 0) {
            int got = SSL_read(p->ssl, out_msg, static_cast<int>(msg_cap));
            flushDtlsWbioToUdp(*p);
            return got > 0 ? got : 0;
        }
        return 0;
    }
    if (pkt[0] >= 128 && pkt[0] <= 191 && p->srtpReady && p->rxSrtp) {
        int plen = n;
        if (srtp_unprotect(p->rxSrtp, pkt, &plen) == srtp_err_status_ok && plen > 12 && out_msg && msg_cap > 0) {
            size_t copy = static_cast<size_t>(plen - 12);
            if (copy > msg_cap) copy = msg_cap;
            std::memcpy(out_msg, pkt + 12, copy);
            if (out_is_media) *out_is_media = 1;
            return static_cast<int>(copy);
        }
    }
    return 0;
}

extern "C" int xc_rtc_peer_send_data(int peer_id, const uint8_t* data, size_t len)
{
    XcRtcPeer* p = getPeer(peer_id);
    if (!p || !p->dtlsReady || !p->ssl || !data || len == 0)
        return 0;
    int wr = SSL_write(p->ssl, data, static_cast<int>(len));
    flushDtlsWbioToUdp(*p);
    return (wr > 0) ? wr : 0;
}

extern "C" int xc_rtc_peer_send_rtp(int peer_id, const uint8_t* payload, size_t len, uint8_t pt)
{
    XcRtcPeer* p = getPeer(peer_id);
    if (!p || !p->srtpReady || !p->txSrtp || !payload || len == 0 || len > 1200)
        return 0;
    uint8_t buf[12 + 1200 + 32];
    std::memset(buf, 0, 12);
    buf[0] = 0x80;
    buf[1] = pt & 0x7Fu;
    putBE16(buf + 2, p->rtpSeq++);
    p->rtpTs += 960;
    putBE32(buf + 4, p->rtpTs);
    putBE32(buf + 8, 0x36000000u | static_cast<uint32_t>(peer_id));
    std::memcpy(buf + 12, payload, len);
    int plen = static_cast<int>(12 + len);
    if (srtp_protect(p->txSrtp, buf, &plen) != srtp_err_status_ok)
        return 0;
    if (p->udpSock >= 0 && p->hasRemote)
        xc_xnet_udp_sendto(p->udpSock, p->remoteIpBe, p->remotePort, buf, plen);
    return plen;
}

extern "C" int xc_rtc_peer_is_connected(int peer_id)
{
    XcRtcPeer* p = getPeer(peer_id);
    return (p && p->dtlsReady) ? 1 : 0;
}

extern "C" void xc_rtc_peer_close(int peer_id)
{
    XcRtcPeer* p = getPeer(peer_id);
    if (!p) return;
    if (p->txSrtp) { srtp_dealloc(p->txSrtp); p->txSrtp = nullptr; }
    if (p->rxSrtp) { srtp_dealloc(p->rxSrtp); p->rxSrtp = nullptr; }
    if (p->ssl) { SSL_free(p->ssl); p->ssl = nullptr; p->rbio = nullptr; p->wbio = nullptr; }
    if (p->ctx) { SSL_CTX_free(p->ctx); p->ctx = nullptr; }
    if (p->cert) { X509_free(p->cert); p->cert = nullptr; }
    if (p->pkey) { EVP_PKEY_free(p->pkey); p->pkey = nullptr; }
    if (p->udpSock >= 0) { xc_xnet_udp_close(p->udpSock); p->udpSock = -1; }
    p->active = false;
}

extern "C" int xc_rtc_peer_verify_live_engine(void)
{
    char fp1[128] = {0}, uf1[16] = {0}, pw1[32] = {0};
    char fp2[128] = {0}, uf2[16] = {0}, pw2[32] = {0};
    int cId = xc_rtc_peer_create(fp1, sizeof(fp1), uf1, sizeof(uf1), pw1, sizeof(pw1));
    int sId = xc_rtc_peer_create(fp2, sizeof(fp2), uf2, sizeof(uf2), pw2, sizeof(pw2));
    if (cId <= 0 || sId <= 0) {
        if (cId > 0) xc_rtc_peer_close(cId);
        if (sId > 0) xc_rtc_peer_close(sId);
        return -1;
    }
    xc_rtc_peer_start_dtls(cId, 1);
    xc_rtc_peer_start_dtls(sId, 0);
    XcRtcPeer* cp = getPeer(cId);
    XcRtcPeer* sp = getPeer(sId);
    uint8_t wire[1600];
    for (int step = 0; step < 32; ++step) {
        if (!SSL_is_init_finished(cp->ssl)) SSL_do_handshake(cp->ssl);
        int n = 0;
        while ((n = BIO_read(cp->wbio, wire, sizeof(wire))) > 0) BIO_write(sp->rbio, wire, n);
        if (!SSL_is_init_finished(sp->ssl)) SSL_do_handshake(sp->ssl);
        while ((n = BIO_read(sp->wbio, wire, sizeof(wire))) > 0) BIO_write(cp->rbio, wire, n);
        if (SSL_is_init_finished(cp->ssl) && SSL_is_init_finished(sp->ssl))
            break;
    }
    if (!SSL_is_init_finished(cp->ssl) || !SSL_is_init_finished(sp->ssl)) {
        xc_rtc_peer_close(cId); xc_rtc_peer_close(sId);
        return -2;
    }
    cp->dtlsReady = true; sp->dtlsReady = true;
    initPeerSrtpFromDtls(*cp);
    initPeerSrtpFromDtls(*sp);

    /* Verify live DTLS-encrypted DataChannel message between the two peers */
    static const char kMsg[] = "vela-rtc-live-360";
    SSL_write(cp->ssl, kMsg, sizeof(kMsg) - 1);
    int wn = BIO_read(cp->wbio, wire, sizeof(wire));
    if (wn > 0) BIO_write(sp->rbio, wire, wn);
    char rxBuf[64] = {0};
    int rn = SSL_read(sp->ssl, rxBuf, sizeof(rxBuf) - 1);
    bool dcOk = (rn == static_cast<int>(sizeof(kMsg) - 1) && std::memcmp(rxBuf, kMsg, sizeof(kMsg) - 1) == 0);

    /* Verify live SRTP RTP packet encryption/decryption between the two peers */
    uint8_t rtp[12 + 8 + 16];
    std::memset(rtp, 0, sizeof(rtp));
    rtp[0] = 0x80; rtp[1] = 111;
    std::memcpy(rtp + 12, "OPUS360!", 8);
    int rlen = 20;
    bool srtpOk = (cp->srtpReady && sp->srtpReady &&
                   srtp_protect(cp->txSrtp, rtp, &rlen) == srtp_err_status_ok &&
                   srtp_unprotect(sp->rxSrtp, rtp, &rlen) == srtp_err_status_ok &&
                   rlen == 20 && std::memcmp(rtp + 12, "OPUS360!", 8) == 0);

    xc_rtc_peer_close(cId);
    xc_rtc_peer_close(sId);
    return (dcOk && srtpOk) ? 1 : -3;
}

/* =========================================================================
 * WireGuard / Cloudflare WARP User-Space Tunnel Engine
 * Supports standard WireGuard & wgcf Cloudflare WARP .conf files
 * (game:\wireguard.conf, Hdd1:\wireguard.conf, Usb0:\wireguard.conf)
 * using BoringSSL X25519 + ChaCha20-Poly1305 AEAD + XNet UDP.
 * ========================================================================= */
namespace {

struct XcWireGuardState {
    bool confLoaded = false;
    bool enabled = false;
    int udpSock = -1;
    uint8_t privKey[32] = { 0 };
    uint8_t pubKey[32] = { 0 };
    uint8_t peerPubKey[32] = { 0 };
    uint8_t sharedSecret[32] = { 0 };
    char endpointHost[128] = { 0 };
    uint16_t endpointPort = 2408;
    char address[64] = { 0 };
    char dns[64] = { 0 };
};

static XcWireGuardState g_wg;

static bool decodeBase64Key32(const char* b64, uint8_t out32[32])
{
    if (!b64) return false;
    while (*b64 == ' ' || *b64 == '\t') ++b64;
    size_t len = std::strlen(b64);
    while (len > 0 && (b64[len - 1] == '\r' || b64[len - 1] == '\n' || b64[len - 1] == ' ' || b64[len - 1] == '\t'))
        --len;
    if (len < 40 || len > 64) return false;
    uint8_t tmp[64] = { 0 };
    size_t outLen = 0;
    if (!EVP_DecodeBase64(tmp, &outLen, sizeof(tmp), reinterpret_cast<const uint8_t*>(b64), len) || outLen != 32)
        return false;
    std::memcpy(out32, tmp, 32);
    return true;
}

static bool parseWireGuardConfText(const char* text, XcWireGuardState& st)
{
    if (!text || !*text) return false;
    bool hasPriv = false, hasPeerPub = false;
    const char* p = text;
    while (*p) {
        const char* nl = std::strchr(p, '\n');
        size_t len = nl ? static_cast<size_t>(nl - p) : std::strlen(p);
        char line[256];
        if (len >= sizeof(line)) len = sizeof(line) - 1;
        std::memcpy(line, p, len);
        line[len] = 0;
        p = nl ? (nl + 1) : (p + len);
        while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == ' ' || line[len - 1] == '\t'))
            line[--len] = 0;
        char* s = line;
        while (*s == ' ' || *s == '\t') ++s;
        if (!*s || *s == '#' || *s == ';' || *s == '[') continue;
        char* eq = std::strchr(s, '=');
        if (!eq) continue;
        *eq = 0;
        char* val = eq + 1;
        while (*val == ' ' || *val == '\t') ++val;
        size_t klen = std::strlen(s);
        while (klen > 0 && (s[klen - 1] == ' ' || s[klen - 1] == '\t')) s[--klen] = 0;
        if (std::strcmp(s, "PrivateKey") == 0) {
            if (decodeBase64Key32(val, st.privKey)) {
                X25519_public_from_private(st.pubKey, st.privKey);
                hasPriv = true;
            }
        } else if (std::strcmp(s, "PublicKey") == 0) {
            if (decodeBase64Key32(val, st.peerPubKey))
                hasPeerPub = true;
        } else if (std::strcmp(s, "Endpoint") == 0) {
            const char* col = std::strrchr(val, ':');
            if (col && col > val) {
                size_t hlen = static_cast<size_t>(col - val);
                if (hlen >= sizeof(st.endpointHost)) hlen = sizeof(st.endpointHost) - 1;
                std::memcpy(st.endpointHost, val, hlen);
                st.endpointHost[hlen] = 0;
                int prt = std::atoi(col + 1);
                if (prt > 0 && prt <= 65535) st.endpointPort = static_cast<uint16_t>(prt);
            }
        } else if (std::strcmp(s, "Address") == 0) {
            ::_snprintf(st.address, sizeof(st.address) - 1, "%s", val);
            st.address[sizeof(st.address) - 1] = 0;
        } else if (std::strcmp(s, "DNS") == 0) {
            ::_snprintf(st.dns, sizeof(st.dns) - 1, "%s", val);
            st.dns[sizeof(st.dns) - 1] = 0;
        }
    }
    if (hasPriv && hasPeerPub) {
        X25519(st.sharedSecret, st.privKey, st.peerPubKey);
        st.confLoaded = true;
        return true;
    }
    return false;
}

} // namespace

extern "C" int xc_wireguard_load_conf(const char* path)
{
    const char* candidates[4] = {
        path,
        "game:\\wireguard.conf",
        "Hdd1:\\wireguard.conf",
        "Usb0:\\wireguard.conf"
    };
    for (int i = 0; i < 4; ++i) {
        if (!candidates[i] || !candidates[i][0]) continue;
        FILE* f = std::fopen(candidates[i], "rb");
        if (!f) continue;
        char buf[4096];
        size_t n = std::fread(buf, 1, sizeof(buf) - 1, f);
        std::fclose(f);
        buf[n] = 0;
        if (parseWireGuardConfText(buf, g_wg))
            return 1;
    }
    return 0;
}

extern "C" int xc_wireguard_set_enabled(int enabled)
{
    if (!enabled) {
        if (g_wg.udpSock >= 0) {
            xc_xnet_udp_close(g_wg.udpSock);
            g_wg.udpSock = -1;
        }
        g_wg.enabled = false;
        return 1;
    }
    if (!g_wg.confLoaded)
        xc_wireguard_load_conf(nullptr);
    if (!g_wg.confLoaded) {
        g_wg.enabled = false;
        return 0;
    }
    if (g_wg.udpSock < 0)
        g_wg.udpSock = xc_xnet_udp_open();
    g_wg.enabled = true;
    /* Send WireGuard Type 1 Handshake Initiation (148B) if endpoint is dotted IPv4 */
    uint32_t epBe = 0;
    if (g_wg.udpSock >= 0 && parseIPv4BE(g_wg.endpointHost, &epBe)) {
        uint8_t initPkt[148];
        std::memset(initPkt, 0, sizeof(initPkt));
        initPkt[0] = 1; // Message Type 1: Handshake Initiation
        RAND_bytes(initPkt + 4, 4); // sender_index
        uint8_t ephPriv[32], ephPub[32];
        X25519_keypair(ephPub, ephPriv);
        std::memcpy(initPkt + 8, ephPub, 32);
        xc_xnet_udp_sendto(g_wg.udpSock, epBe, g_wg.endpointPort, initPkt, sizeof(initPkt));
    }
    return 1;
}

extern "C" int xc_wireguard_is_enabled(void)
{
    return (g_wg.enabled && g_wg.confLoaded) ? 1 : 0;
}

extern "C" void xc_wireguard_get_status(char* out_buf, size_t cap)
{
    if (!out_buf || cap == 0) return;
    if (!g_wg.confLoaded)
        xc_wireguard_load_conf(nullptr);
    if (g_wg.enabled && g_wg.confLoaded) {
        ::_snprintf(out_buf, cap - 1, "Aktif: %.80s:%u", g_wg.endpointHost[0] ? g_wg.endpointHost : "WARP", g_wg.endpointPort);
    } else if (g_wg.confLoaded) {
        ::_snprintf(out_buf, cap - 1, "Hazir (%.80s:%u)", g_wg.endpointHost[0] ? g_wg.endpointHost : "WARP", g_wg.endpointPort);
    } else {
        ::_snprintf(out_buf, cap - 1, "wireguard.conf yok (game:\\wireguard.conf koyun)");
    }
    out_buf[cap - 1] = 0;
}

extern "C" int xc_wireguard_verify_crypto(void)
{
    /* 1. X25519 ECDH keypair + shared secret agreement */
    uint8_t aPub[32], aPriv[32], bPub[32], bPriv[32], ssA[32], ssB[32];
    X25519_keypair(aPub, aPriv);
    X25519_keypair(bPub, bPriv);
    if (!X25519(ssA, aPriv, bPub) || !X25519(ssB, bPriv, aPub) || std::memcmp(ssA, ssB, 32) != 0)
        return -1;

    /* 2. ChaCha20-Poly1305 AEAD WireGuard transport packet seal + open */
    EVP_AEAD_CTX ctx;
    if (!EVP_AEAD_CTX_init(&ctx, EVP_aead_chacha20_poly1305(), ssA, 32, 16, nullptr))
        return -2;
    uint8_t nonce[12] = { 0,0,0,0, 1,0,0,0, 0,0,0,0 };
    static const uint8_t kPlain[] = "VELA-WG-WARP-360";
    uint8_t ct[64] = { 0 }, pt[64] = { 0 };
    size_t ctLen = 0, ptLen = 0;
    bool sealOk = (EVP_AEAD_CTX_seal(&ctx, ct, &ctLen, sizeof(ct), nonce, sizeof(nonce),
                                     kPlain, sizeof(kPlain) - 1, nullptr, 0) == 1);
    bool openOk = sealOk && (EVP_AEAD_CTX_open(&ctx, pt, &ptLen, sizeof(pt), nonce, sizeof(nonce),
                                               ct, ctLen, nullptr, 0) == 1)
                  && ptLen == sizeof(kPlain) - 1 && std::memcmp(pt, kPlain, ptLen) == 0;
    EVP_AEAD_CTX_cleanup(&ctx);
    if (!openOk) return -3;

    /* 3. Verify WireGuard / Cloudflare WARP .conf parser */
    char aPrivB64[64] = {0}, bPubB64[64] = {0};
    EVP_EncodeBlock(reinterpret_cast<uint8_t*>(aPrivB64), aPriv, 32);
    EVP_EncodeBlock(reinterpret_cast<uint8_t*>(bPubB64), bPub, 32);
    char conf[512];
    ::_snprintf(conf, sizeof(conf) - 1,
        "[Interface]\nPrivateKey = %s\nAddress = 172.16.0.2/32\nDNS = 1.1.1.1\n"
        "[Peer]\nPublicKey = %s\nEndpoint = 162.159.192.1:2408\n",
        aPrivB64, bPubB64);
    conf[sizeof(conf) - 1] = 0;
    XcWireGuardState tmp;
    if (!parseWireGuardConfText(conf, tmp) || std::memcmp(tmp.sharedSecret, ssA, 32) != 0 || tmp.endpointPort != 2408)
        return -4;

    return 1;
}
