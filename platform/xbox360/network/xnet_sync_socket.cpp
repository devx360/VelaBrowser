#include <xtl.h>
#include <winsockx.h>
#include <stdio.h>
#include <string.h>
#include "xnet_sync_socket.h"

static volatile LONG g_xnet_lock_state = 0;
static CRITICAL_SECTION g_xnet_lock;
static bool g_xnet_ready = false;
static volatile LONG g_dns_txid = 0x5836;

#define XC_SYNC_SOCK_MAX 64
static SOCKET g_sync_socks[XC_SYNC_SOCK_MAX];

static void ensure_xnet_lock(void)
{
    if (InterlockedCompareExchange(&g_xnet_lock_state, 0, 0) == 2)
        return;
    if (InterlockedCompareExchange(&g_xnet_lock_state, 1, 0) == 0) {
        InitializeCriticalSection(&g_xnet_lock);
        for (int i = 0; i < XC_SYNC_SOCK_MAX; ++i)
            g_sync_socks[i] = INVALID_SOCKET;
        InterlockedExchange(&g_xnet_lock_state, 2);
    } else {
        while (InterlockedCompareExchange(&g_xnet_lock_state, 2, 2) != 2)
            Sleep(0);
    }
}

static int sync_sock_alloc(SOCKET s)
{
    ensure_xnet_lock();
    EnterCriticalSection(&g_xnet_lock);
    for (int i = 0; i < XC_SYNC_SOCK_MAX; ++i) {
        if (g_sync_socks[i] == INVALID_SOCKET) {
            g_sync_socks[i] = s;
            LeaveCriticalSection(&g_xnet_lock);
            return i + 1;
        }
    }
    LeaveCriticalSection(&g_xnet_lock);
    return -1;
}

static SOCKET sync_sock_get(int fd)
{
    if (fd <= 0 || fd > XC_SYNC_SOCK_MAX)
        return INVALID_SOCKET;
    ensure_xnet_lock();
    EnterCriticalSection(&g_xnet_lock);
    SOCKET s = g_sync_socks[fd - 1];
    LeaveCriticalSection(&g_xnet_lock);
    return s;
}

static SOCKET sync_sock_take(int fd)
{
    if (fd <= 0 || fd > XC_SYNC_SOCK_MAX)
        return INVALID_SOCKET;
    ensure_xnet_lock();
    EnterCriticalSection(&g_xnet_lock);
    SOCKET s = g_sync_socks[fd - 1];
    g_sync_socks[fd - 1] = INVALID_SOCKET;
    LeaveCriticalSection(&g_xnet_lock);
    return s;
}

struct DnsCacheEntry {
    char host[128];
    unsigned addrs[4];
    unsigned count;
    DWORD timestamp_ms;
};
static DnsCacheEntry g_dns_cache[64];
static unsigned g_dns_cache_next = 0;

static unsigned dns_cache_lookup(const char* host, unsigned* out_addrs, unsigned max_addrs)
{
    ensure_xnet_lock();
    EnterCriticalSection(&g_xnet_lock);
    DWORD now = GetTickCount();
    for (unsigned i = 0; i < 64; ++i) {
        if (g_dns_cache[i].count > 0 && _stricmp(g_dns_cache[i].host, host) == 0) {
            if (now - g_dns_cache[i].timestamp_ms < 300000u) { // 5 min TTL
                unsigned n = g_dns_cache[i].count < max_addrs ? g_dns_cache[i].count : max_addrs;
                for (unsigned j = 0; j < n; ++j) out_addrs[j] = g_dns_cache[i].addrs[j];
                LeaveCriticalSection(&g_xnet_lock);
                return n;
            }
            g_dns_cache[i].count = 0;
        }
    }
    LeaveCriticalSection(&g_xnet_lock);
    return 0;
}

static void dns_cache_store(const char* host, const unsigned* addrs, unsigned count)
{
    if (!host || !*host || count == 0 || strlen(host) >= 127) return;
    ensure_xnet_lock();
    EnterCriticalSection(&g_xnet_lock);
    unsigned slot = g_dns_cache_next++ & 63u;
    for (unsigned i = 0; i < 64; ++i) {
        if (g_dns_cache[i].count > 0 && _stricmp(g_dns_cache[i].host, host) == 0) {
            slot = i;
            break;
        }
    }
    _snprintf(g_dns_cache[slot].host, sizeof(g_dns_cache[slot].host) - 1, "%s", host);
    g_dns_cache[slot].host[sizeof(g_dns_cache[slot].host) - 1] = 0;
    unsigned n = count > 4 ? 4 : count;
    for (unsigned j = 0; j < n; ++j) g_dns_cache[slot].addrs[j] = addrs[j];
    g_dns_cache[slot].count = n;
    g_dns_cache[slot].timestamp_ms = GetTickCount();
    LeaveCriticalSection(&g_xnet_lock);
}

static void trace_msg(void (*trace)(const char*), const char* s)
{
    if (trace && s)
        trace(s);
}

extern "C" unsigned xc_xnet_now_ms(void)
{
    return (unsigned)GetTickCount();
}

extern "C" int xc_xnet_has_link(void)
{
    return XNetGetEthernetLinkStatus() != 0 ? 1 : 0;
}

extern "C" int xc_xnet_sync_startup(void (*trace)(const char*))
{
    ensure_xnet_lock();
    EnterCriticalSection(&g_xnet_lock);
    if (g_xnet_ready) {
        LeaveCriticalSection(&g_xnet_lock);
        return 0;
    }

    XNetStartupParams params;
    ZeroMemory(&params, sizeof(params));
    params.cfgSizeOfStruct = sizeof(params);
    params.cfgFlags = XNET_STARTUP_BYPASS_SECURITY;
    int rc = XNetStartup(&params);
    char msg[160];
    _snprintf(msg, sizeof(msg) - 1, "xnet-startup flags=0x%02x rc=%d\r\n", (unsigned)params.cfgFlags, rc);
    msg[sizeof(msg) - 1] = 0;
    trace_msg(trace, msg);
    if (rc != 0) {
        LeaveCriticalSection(&g_xnet_lock);
        return rc;
    }

    WSADATA data;
    ZeroMemory(&data, sizeof(data));
    rc = WSAStartup(MAKEWORD(2, 2), &data);
    if (rc != 0) {
        XNetCleanup();
        LeaveCriticalSection(&g_xnet_lock);
        return rc;
    }

    XNADDR local;
    ZeroMemory(&local, sizeof(local));
    DWORD flags = XNetGetTitleXnAddr(&local);
    _snprintf(msg, sizeof(msg) - 1, "xnet-addr flags=0x%08lx link=0x%08lx\r\n",
        flags, XNetGetEthernetLinkStatus());
    msg[sizeof(msg) - 1] = 0;
    trace_msg(trace, msg);

    g_xnet_ready = true;
    LeaveCriticalSection(&g_xnet_lock);
    return 0;
}

static unsigned udp_dns_resolve_a(const char* host, unsigned* addrs, unsigned max_addrs, unsigned timeout_ms, void (*trace)(const char*))
{
    if (!host || !*host || max_addrs == 0)
        return 0;
    if (XNetGetEthernetLinkStatus() == 0) {
        trace_msg(trace, "udp-dns skipped=no-ethernet-link\r\n");
        return 0;
    }

    unsigned char pkt[512];
    ZeroMemory(pkt, sizeof(pkt));
    // Per-query Transaction ID + standard query RD=1, QDCOUNT=1
    unsigned short txid = (unsigned short)InterlockedIncrement(&g_dns_txid);
    pkt[0] = (unsigned char)(txid >> 8);
    pkt[1] = (unsigned char)(txid & 0xFFu);
    pkt[2] = 0x01; pkt[3] = 0x00;
    pkt[4] = 0x00; pkt[5] = 0x01;
    int pos = 12;
    const char* p = host;
    while (*p) {
        const char* dot = strchr(p, '.');
        int len = dot ? (int)(dot - p) : (int)strlen(p);
        if (len <= 0 || len > 63 || pos + 1 + len + 6 >= (int)sizeof(pkt))
            return 0;
        pkt[pos++] = (unsigned char)len;
        memcpy(pkt + pos, p, (size_t)len);
        pos += len;
        if (!dot) break;
        p = dot + 1;
    }
    pkt[pos++] = 0; // root label
    pkt[pos++] = 0x00; pkt[pos++] = 0x01; // QTYPE = A
    pkt[pos++] = 0x00; pkt[pos++] = 0x01; // QCLASS = IN

    const char* resolvers[2] = { "1.1.1.1", "8.8.8.8" };
    for (int ri = 0; ri < 2; ++ri) {
        SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (s == INVALID_SOCKET)
            continue;
        const int markInsecure = 0x5801;
        BOOL enabled = TRUE;
        setsockopt(s, SOL_SOCKET, markInsecure, (const char*)&enabled, sizeof(enabled));
        DWORD tv = (timeout_ms && timeout_ms < 4000) ? timeout_ms : 4000;
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tv, sizeof(tv));
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char*)&tv, sizeof(tv));

        sockaddr_in dst;
        ZeroMemory(&dst, sizeof(dst));
        dst.sin_family = AF_INET;
        dst.sin_port = htons(53);
        dst.sin_addr.s_addr = inet_addr(resolvers[ri]);

        int sent = sendto(s, (const char*)pkt, pos, 0, (const sockaddr*)&dst, sizeof(dst));
        unsigned char resp[512];
        sockaddr_in from;
        int fromlen = sizeof(from);
        int rlen = -1;
        if (sent == pos) {
            fd_set rfds;
            FD_ZERO(&rfds);
            FD_SET(s, &rfds);
            timeval tv_sel;
            unsigned sel_ms = (timeout_ms >= 500u && timeout_ms <= 3000u) ? timeout_ms : 2000u;
            tv_sel.tv_sec = (long)(sel_ms / 1000u);
            tv_sel.tv_usec = (long)((sel_ms % 1000u) * 1000u);
            if (select(0, &rfds, NULL, NULL, &tv_sel) > 0)
                rlen = recvfrom(s, (char*)resp, sizeof(resp), 0, (sockaddr*)&from, &fromlen);
        }
        int werr = WSAGetLastError();
        closesocket(s);

        if (rlen < 12) {
            char msg[160];
            _snprintf(msg, sizeof(msg) - 1, "udp-dns server=%s host=%s sent=%d rlen=%d werr=%d\r\n",
                resolvers[ri], host, sent, rlen, werr);
            msg[sizeof(msg) - 1] = 0;
            trace_msg(trace, msg);
            continue;
        }
        if (resp[0] != pkt[0] || resp[1] != pkt[1])
            continue;
        unsigned qdcount = ((unsigned)resp[4] << 8) | resp[5];
        unsigned ancount = ((unsigned)resp[6] << 8) | resp[7];
        int off = 12;
        for (unsigned q = 0; q < qdcount && off < rlen; ++q) {
            while (off < rlen) {
                unsigned char l = resp[off];
                if (l == 0) { off++; break; }
                if ((l & 0xC0) == 0xC0) { off += 2; break; }
                off += 1 + l;
            }
            off += 4;
        }
        unsigned found = 0;
        for (unsigned a = 0; a < ancount && off + 12 <= rlen && found < max_addrs; ++a) {
            while (off < rlen) {
                unsigned char l = resp[off];
                if (l == 0) { off++; break; }
                if ((l & 0xC0) == 0xC0) { off += 2; break; }
                off += 1 + l;
            }
            if (off + 10 > rlen) break;
            unsigned rtype = ((unsigned)resp[off] << 8) | resp[off + 1];
            unsigned rdlen = ((unsigned)resp[off + 8] << 8) | resp[off + 9];
            off += 10;
            if (off + (int)rdlen > rlen) break;
            if (rtype == 1 && rdlen == 4) {
                unsigned ip = 0;
                memcpy(&ip, resp + off, 4);
                addrs[found++] = ip;
            }
            off += (int)rdlen;
        }
        if (found > 0) {
            const unsigned char* b = (const unsigned char*)&addrs[0];
            char msg[160];
            _snprintf(msg, sizeof(msg) - 1, "udp-dns server=%s host=%s resolved=%u.%u.%u.%u count=%u\r\n",
                resolvers[ri], host, (unsigned)b[0], (unsigned)b[1], (unsigned)b[2], (unsigned)b[3], found);
            msg[sizeof(msg) - 1] = 0;
            trace_msg(trace, msg);
            return found;
        }
    }
    return 0;
}

extern "C" int xc_xnet_resolve_host_ipv4(const char* host, unsigned* out_addrs, unsigned max_addrs)
{
    if (!host || !*host || !out_addrs || max_addrs == 0)
        return 0;
    xc_xnet_sync_startup(NULL);
    unsigned long direct_ip = inet_addr(host);
    if (direct_ip != INADDR_NONE) {
        out_addrs[0] = (unsigned)direct_ip;
        return 1;
    }
    unsigned n = dns_cache_lookup(host, out_addrs, max_addrs);
    if (n > 0) return (int)n;
    n = udp_dns_resolve_a(host, out_addrs, max_addrs, 2500, NULL);
    if (n > 0) {
        dns_cache_store(host, out_addrs, n);
        return (int)n;
    }
    return 0;
}

extern "C" int xc_xnet_sync_connect(
    const char* host,
    unsigned port,
    unsigned timeout_ms,
    const volatile int* cancel_flag,
    void (*trace)(const char*),
    int* out_socket,
    int* out_error)
{
    if (out_socket) *out_socket = -1;
    if (out_error) *out_error = 0;
    if (!host || !*host || port == 0 || port > 65535) {
        if (out_error) *out_error = WSAEINVAL;
        return -1;
    }
    if (cancel_flag && *cancel_flag) {
        if (out_error) *out_error = WSAECANCELLED;
        return -2;
    }

    int rc = xc_xnet_sync_startup(trace);
    if (rc != 0) {
        if (out_error) *out_error = rc;
        return -1;
    }

    // Support numeric IPv4 directly as well as DNS hostnames
    unsigned long direct_ip = inet_addr(host);
    unsigned addrs[8];
    unsigned addr_count = 0;
    if (direct_ip != INADDR_NONE) {
        addrs[0] = (unsigned)direct_ip;
        addr_count = 1;
    } else if ((addr_count = dns_cache_lookup(host, addrs, 8)) > 0) {
        // Fast 0 ms DNS cache hit!
    } else {
        // Try fast 80 ms UDP DNS (1.1.1.1 / 8.8.8.8) FIRST — avoids 8000 ms XNetDnsLookup timeout on RGH/liveblock!
        addr_count = udp_dns_resolve_a(host, addrs, 8, timeout_ms, trace);
        if (addr_count == 0) {
            HANDLE ev = CreateEvent(NULL, TRUE, FALSE, NULL);
            if (!ev) {
                if (out_error) *out_error = (int)GetLastError();
                return -1;
            }
            XNDNS* dns = NULL;
            rc = XNetDnsLookup(host, ev, &dns);
            if (rc != 0 || !dns) {
                if (dns) XNetDnsRelease(dns);
                CloseHandle(ev);
                if (out_error) *out_error = rc ? rc : WSAHOST_NOT_FOUND;
                return -1;
            }

            DWORD started = GetTickCount();
            DWORD wait_budget = (timeout_ms && timeout_ms < 2500) ? timeout_ms : 2500;
            while (dns->iStatus == WSAEINPROGRESS) {
                if (cancel_flag && *cancel_flag) {
                    XNetDnsRelease(dns);
                    CloseHandle(ev);
                    if (out_error) *out_error = WSAECANCELLED;
                    return -2;
                }
                if (GetTickCount() - started >= wait_budget) {
                    XNetDnsRelease(dns);
                    CloseHandle(ev);
                    if (out_error) *out_error = WSAETIMEDOUT;
                    return -1;
                }
                WaitForSingleObject(ev, 50);
            }

            int dns_status = dns->iStatus;
            if (dns_status == 0 && dns->cina > 0) {
                addr_count = dns->cina > 8 ? 8 : dns->cina;
                for (unsigned i = 0; i < addr_count; ++i)
                    addrs[i] = (unsigned)dns->aina[i].s_addr;
            }
            XNetDnsRelease(dns);
            CloseHandle(ev);
            if (dns_status != 0 || addr_count == 0) {
                char msg[160];
                _snprintf(msg, sizeof(msg) - 1, "xnet-dns host=%s status=%d count=%u\r\n", host, dns_status, addr_count);
                msg[sizeof(msg) - 1] = 0;
                trace_msg(trace, msg);
                if (out_error) *out_error = dns_status ? dns_status : WSAHOST_NOT_FOUND;
                return -1;
            }
        }
        if (addr_count > 0)
            dns_cache_store(host, addrs, addr_count);
    }

    int last_err = WSAECONNREFUSED;
    for (unsigned i = 0; i < addr_count; ++i) {
        if (cancel_flag && *cancel_flag) {
            if (out_error) *out_error = WSAECANCELLED;
            return -2;
        }
        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == INVALID_SOCKET) {
            last_err = WSAGetLastError();
            continue;
        }
        const int markInsecure = 0x5801;
        BOOL enabled = TRUE;
        if (setsockopt(s, SOL_SOCKET, markInsecure, (const char*)&enabled, sizeof(enabled)) == SOCKET_ERROR) {
            last_err = WSAGetLastError();
            closesocket(s);
            continue;
        }
        DWORD sock_timeout = timeout_ms ? timeout_ms : 10000;
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&sock_timeout, sizeof(sock_timeout));
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char*)&sock_timeout, sizeof(sock_timeout));

        sockaddr_in remote;
        ZeroMemory(&remote, sizeof(remote));
        remote.sin_family = AF_INET;
        remote.sin_port = htons((u_short)port);
        remote.sin_addr.s_addr = addrs[i];

        if (connect(s, (sockaddr*)&remote, sizeof(remote)) == 0) {
            const unsigned char* b = (const unsigned char*)&addrs[i];
            char msg[160];
            _snprintf(msg, sizeof(msg) - 1, "xnet-connect host=%s ip=%u.%u.%u.%u port=%u ok=1\r\n",
                host, (unsigned)b[0], (unsigned)b[1], (unsigned)b[2], (unsigned)b[3], port);
            msg[sizeof(msg) - 1] = 0;
            trace_msg(trace, msg);
            int fd = sync_sock_alloc(s);
            if (fd < 0) {
                closesocket(s);
                last_err = WSAEMFILE;
                continue;
            }
            if (out_socket) *out_socket = fd;
            return 0;
        }
        last_err = WSAGetLastError();
        closesocket(s);
    }

    if (out_error) *out_error = last_err;
    return -1;
}

extern "C" void xc_xnet_sync_close(int sock)
{
    SOCKET s = sync_sock_take(sock);
    if (s != INVALID_SOCKET)
        closesocket(s);
}

static volatile int g_tls_sni_split = 0;

extern "C" void xc_xnet_set_tls_sni_split(int enabled)
{
    g_tls_sni_split = enabled ? 1 : 0;
}

extern "C" int xc_xnet_get_tls_sni_split(void)
{
    return g_tls_sni_split ? 1 : 0;
}

extern "C" int xc_xnet_sync_send(int sock, const void* buf, int len)
{
    SOCKET s = sync_sock_get(sock);
    if (s == INVALID_SOCKET) return -1;
    const unsigned char* p = (const unsigned char*)buf;
    /* User-space ByeDPI/GoodbyeDPI TLS ClientHello SNI fragmentation (no kernel driver needed) */
    if (g_tls_sni_split && p && len >= 6 && p[0] == 0x16 && p[1] == 0x03 && p[5] == 0x01) {
        int s1 = send(s, (const char*)p, 2, 0);
        if (s1 != 2) return s1;
        int s2 = send(s, (const char*)(p + 2), len - 2, 0);
        if (s2 < 0)
            return (WSAGetLastError() == WSAEWOULDBLOCK) ? s1 : s2;
        return s1 + s2;
    }
    return send(s, (const char*)buf, len, 0);
}

extern "C" int xc_xnet_sync_recv(int sock, void* buf, int len)
{
    SOCKET s = sync_sock_get(sock);
    if (s == INVALID_SOCKET) return -1;
    return recv(s, (char*)buf, len, 0);
}

/* Stage 9: Real Xbox 360 XNet UDP socket primitives for live WebRTC STUN/ICE/DTLS-SRTP */
extern "C" int xc_xnet_udp_open(void)
{
    xc_xnet_sync_startup(NULL);
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET)
        return -1;
    BOOL patch = TRUE;
    setsockopt(s, SOL_SOCKET, 0x5801 /* SO_INSECURE */, (const char*)&patch, sizeof(patch));
    int fd = sync_sock_alloc(s);
    if (fd < 0) {
        closesocket(s);
        return -1;
    }
    return fd;
}

extern "C" int xc_xnet_udp_sendto(int sock, unsigned int ipv4_be, unsigned short port_host, const void* buf, int len)
{
    SOCKET s = sync_sock_get(sock);
    if (s == INVALID_SOCKET || !buf || len <= 0) return -1;
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = ipv4_be;
    sa.sin_port = htons(port_host);
    return sendto(s, (const char*)buf, len, 0, (const struct sockaddr*)&sa, sizeof(sa));
}

extern "C" int xc_xnet_udp_recvfrom(int sock, void* buf, int cap, unsigned int* out_ipv4_be, unsigned short* out_port_host, unsigned int timeout_ms)
{
    SOCKET s = sync_sock_get(sock);
    if (s == INVALID_SOCKET || !buf || cap <= 0) return -1;
    fd_set rfds;
    FD_ZERO(&rfds);
    FD_SET(s, &rfds);
    struct timeval tv;
    tv.tv_sec = (long)(timeout_ms / 1000u);
    tv.tv_usec = (long)((timeout_ms % 1000u) * 1000u);
    int r = select(0, &rfds, NULL, NULL, &tv);
    if (r <= 0) return 0;
    struct sockaddr_in sa;
    int slen = sizeof(sa);
    int n = recvfrom(s, (char*)buf, cap, 0, (struct sockaddr*)&sa, &slen);
    if (n > 0) {
        if (out_ipv4_be) *out_ipv4_be = sa.sin_addr.s_addr;
        if (out_port_host) *out_port_host = ntohs(sa.sin_port);
    }
    return n;
}

extern "C" void xc_xnet_udp_close(int sock)
{
    SOCKET s = sync_sock_take(sock);
    if (s != INVALID_SOCKET)
        closesocket(s);
}
