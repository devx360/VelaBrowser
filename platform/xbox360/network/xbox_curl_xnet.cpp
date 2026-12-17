/*
 * XDK-compiled Xbox 360 XNet socket & 80ms UDP DNS backend for libcurl 8.11.1.
 * Maps Xbox 360 XNet SOCKET handles (which can be large pointers >= FD_SETSIZE)
 * onto small POSIX-compatible fd numbers 3..63 so libcurl's select() never
 * rejects them with CURLE_BAD_FUNCTION_ARGUMENT (rc=43).
 */
#include <xtl.h>
#include <winsockx.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include "xnet_sync_socket.h"

#define XC_FD_MIN 3
#define XC_FD_MAX 64

static volatile LONG g_fd_init_state = 0;
static CRITICAL_SECTION g_fd_lock;
static SOCKET g_fd_table[XC_FD_MAX];
static DWORD g_curl_tls_idx = TLS_OUT_OF_INDEXES;

struct XcHostent {
    char* h_name;
    char** h_aliases;
    int h_addrtype;
    int h_length;
    char** h_addr_list;
};

struct XcCurlTls {
    int last_sock_errno;
    char he_name[256];
    char* he_aliases[1];
    unsigned he_addrs[8];
    char* he_addr_ptrs[9];
    XcHostent he;
};

static void ensure_fd_table(void)
{
    if (InterlockedCompareExchange(&g_fd_init_state, 0, 0) == 2)
        return;
    if (InterlockedCompareExchange(&g_fd_init_state, 1, 0) == 0) {
        InitializeCriticalSection(&g_fd_lock);
        for (int i = 0; i < XC_FD_MAX; ++i)
            g_fd_table[i] = INVALID_SOCKET;
        g_curl_tls_idx = TlsAlloc();
        InterlockedExchange(&g_fd_init_state, 2);
    } else {
        while (InterlockedCompareExchange(&g_fd_init_state, 2, 2) != 2)
            Sleep(0);
    }
}

static XcCurlTls* get_curl_tls(void)
{
    ensure_fd_table();
    static XcCurlTls s_fallback = { 0 };
    if (g_curl_tls_idx == TLS_OUT_OF_INDEXES)
        return &s_fallback;
    XcCurlTls* t = (XcCurlTls*)TlsGetValue(g_curl_tls_idx);
    if (!t) {
        t = (XcCurlTls*)calloc(1, sizeof(XcCurlTls));
        if (!t)
            return &s_fallback;
        TlsSetValue(g_curl_tls_idx, t);
    }
    return t;
}

static int alloc_fd(SOCKET s)
{
    ensure_fd_table();
    EnterCriticalSection(&g_fd_lock);
    for (int i = XC_FD_MIN; i < XC_FD_MAX; ++i) {
        if (g_fd_table[i] == INVALID_SOCKET) {
            g_fd_table[i] = s;
            LeaveCriticalSection(&g_fd_lock);
            return i;
        }
    }
    LeaveCriticalSection(&g_fd_lock);
    return -1;
}

static SOCKET lookup_fd(int fd)
{
    ensure_fd_table();
    if (fd < XC_FD_MIN || fd >= XC_FD_MAX)
        return INVALID_SOCKET;
    EnterCriticalSection(&g_fd_lock);
    SOCKET s = g_fd_table[fd];
    LeaveCriticalSection(&g_fd_lock);
    return s;
}

static void release_fd(int fd)
{
    ensure_fd_table();
    if (fd >= XC_FD_MIN && fd < XC_FD_MAX) {
        EnterCriticalSection(&g_fd_lock);
        g_fd_table[fd] = INVALID_SOCKET;
        LeaveCriticalSection(&g_fd_lock);
    }
}

static int map_wsa_to_errno(int w)
{
    switch (w) {
    case 0: return 0;
    case WSAEWOULDBLOCK: return EAGAIN;
    case WSAEINPROGRESS: return EINPROGRESS;
    case WSAEALREADY: return EALREADY;
    case WSAEINTR: return EINTR;
    case WSAECONNREFUSED: return ECONNREFUSED;
    case WSAECONNRESET: return ECONNRESET;
    case WSAETIMEDOUT: return ETIMEDOUT;
    case WSAEHOSTUNREACH: return EHOSTUNREACH;
    case WSAENETUNREACH: return ENETUNREACH;
    case WSAEISCONN: return EISCONN;
    case WSAENOTCONN: return ENOTCONN;
    case WSAEBADF: return EBADF;
    case WSAEINVAL: return EINVAL;
    case WSAEMSGSIZE: return EMSGSIZE;
    default: return EIO;
    }
}

extern "C" int xc_curl_sock_errno(void)
{
    return get_curl_tls()->last_sock_errno;
}

extern "C" void xc_curl_sock_set_errno(int e)
{
    get_curl_tls()->last_sock_errno = e;
    errno = e;
    if (e == 0) WSASetLastError(0);
}

static void set_wsa_errno(int w)
{
    int e = map_wsa_to_errno(w);
    get_curl_tls()->last_sock_errno = e;
    errno = e;
}

extern "C" int xc_curl_socket(int domain, int type, int proto)
{
    xc_xnet_sync_startup(NULL);
    SOCKET s = socket(domain, type, proto);
    if (s == INVALID_SOCKET) {
        set_wsa_errno(WSAGetLastError());
        return -1;
    }
    const int markInsecure = 0x5801;
    BOOL enabled = TRUE;
    setsockopt(s, SOL_SOCKET, markInsecure, (const char*)&enabled, sizeof(enabled));
    int rcvbuf = 262144;
    int sndbuf = 65536;
    setsockopt(s, SOL_SOCKET, SO_RCVBUF, (const char*)&rcvbuf, sizeof(rcvbuf));
    setsockopt(s, SOL_SOCKET, SO_SNDBUF, (const char*)&sndbuf, sizeof(sndbuf));
    BOOL nodelay = TRUE;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char*)&nodelay, sizeof(nodelay));
    int fd = alloc_fd(s);
    if (fd < 0) {
        closesocket(s);
        xc_curl_sock_set_errno(EMFILE);
        return -1;
    }
    xc_curl_sock_set_errno(0);
    return fd;
}

extern "C" int xc_curl_connect(int fd, const void* addr, int addrlen)
{
    SOCKET s = lookup_fd(fd);
    if (s == INVALID_SOCKET) { xc_curl_sock_set_errno(EBADF); return -1; }
    int r = connect(s, (const sockaddr*)addr, addrlen);
    if (r == SOCKET_ERROR) {
        int w = WSAGetLastError();
        /* On POSIX, non-blocking connect() reports EINPROGRESS (Winsock reports WSAEWOULDBLOCK) */
        if (w == WSAEWOULDBLOCK || w == WSAEINPROGRESS) {
            xc_curl_sock_set_errno(EINPROGRESS);
        } else {
            set_wsa_errno(w);
        }
        return -1;
    }
    xc_curl_sock_set_errno(0);
    return 0;
}

extern "C" int xc_curl_bind(int fd, const void* addr, int addrlen)
{
    SOCKET s = lookup_fd(fd);
    if (s == INVALID_SOCKET) { xc_curl_sock_set_errno(EBADF); return -1; }
    int r = bind(s, (const sockaddr*)addr, addrlen);
    if (r == SOCKET_ERROR) {
        set_wsa_errno(WSAGetLastError());
        return -1;
    }
    xc_curl_sock_set_errno(0);
    return 0;
}

extern "C" int xc_xnet_get_tls_sni_split(void);

extern "C" int xc_curl_send(int fd, const void* buf, int len, int flags)
{
    SOCKET s = lookup_fd(fd);
    if (s == INVALID_SOCKET) { xc_curl_sock_set_errno(EBADF); return -1; }
    /* Real ByeDPI / GoodbyeDPI TLS ClientHello SNI fragmentation directly on BoringSSL's send():
     * Send only the first 2 bytes of a TLS ClientHello (0x16 0x03 ... 0x01) so BoringSSL sends
     * the remaining SNI payload in a separate TCP segment, bypassing ISP DPI without a kernel driver! */
    const unsigned char* p = (const unsigned char*)buf;
    int send_len = len;
    if (xc_xnet_get_tls_sni_split() && p && len >= 40 && p[0] == 0x16 && p[1] == 0x03 && p[5] == 0x01)
        send_len = 2;
    int r = send(s, (const char*)buf, send_len, flags);
    if (r == SOCKET_ERROR) {
        set_wsa_errno(WSAGetLastError());
        return -1;
    }
    xc_curl_sock_set_errno(0);
    return r;
}

extern "C" int xc_curl_recv(int fd, void* buf, int len, int flags)
{
    SOCKET s = lookup_fd(fd);
    if (s == INVALID_SOCKET) { xc_curl_sock_set_errno(EBADF); return -1; }
    int r = recv(s, (char*)buf, len, flags);
    if (r == SOCKET_ERROR) {
        set_wsa_errno(WSAGetLastError());
        return -1;
    }
    xc_curl_sock_set_errno(0);
    return r;
}

extern "C" int xc_curl_sendto(int fd, const void* buf, int len, int flags, const void* to, int tolen)
{
    SOCKET s = lookup_fd(fd);
    if (s == INVALID_SOCKET) { xc_curl_sock_set_errno(EBADF); return -1; }
    int r = sendto(s, (const char*)buf, len, flags, (const sockaddr*)to, tolen);
    if (r == SOCKET_ERROR) {
        set_wsa_errno(WSAGetLastError());
        return -1;
    }
    xc_curl_sock_set_errno(0);
    return r;
}

extern "C" int xc_curl_recvfrom(int fd, void* buf, int len, int flags, void* from, int* fromlen)
{
    SOCKET s = lookup_fd(fd);
    if (s == INVALID_SOCKET) { xc_curl_sock_set_errno(EBADF); return -1; }
    int r = recvfrom(s, (char*)buf, len, flags, (sockaddr*)from, fromlen);
    if (r == SOCKET_ERROR) {
        set_wsa_errno(WSAGetLastError());
        return -1;
    }
    xc_curl_sock_set_errno(0);
    return r;
}

extern "C" int xc_curl_close(int fd)
{
    SOCKET s = lookup_fd(fd);
    if (s == INVALID_SOCKET) { xc_curl_sock_set_errno(EBADF); return -1; }
    release_fd(fd);
    int r = closesocket(s);
    if (r == SOCKET_ERROR) {
        set_wsa_errno(WSAGetLastError());
        return -1;
    }
    xc_curl_sock_set_errno(0);
    return 0;
}

extern "C" int xc_curl_shutdown(int fd, int how)
{
    SOCKET s = lookup_fd(fd);
    if (s == INVALID_SOCKET) { xc_curl_sock_set_errno(EBADF); return -1; }
    int r = shutdown(s, how);
    if (r == SOCKET_ERROR) {
        set_wsa_errno(WSAGetLastError());
        return -1;
    }
    xc_curl_sock_set_errno(0);
    return 0;
}

extern "C" int xc_curl_setsockopt(int fd, int level, int optname, const void* optval, int optlen)
{
    SOCKET s = lookup_fd(fd);
    if (s == INVALID_SOCKET) { xc_curl_sock_set_errno(EBADF); return -1; }
    int r = setsockopt(s, level, optname, (const char*)optval, optlen);
    if (r == SOCKET_ERROR) {
        set_wsa_errno(WSAGetLastError());
        return -1;
    }
    xc_curl_sock_set_errno(0);
    return 0;
}

extern "C" int xc_curl_getsockopt(int fd, int level, int optname, void* optval, int* optlen)
{
    SOCKET s = lookup_fd(fd);
    if (s == INVALID_SOCKET) { xc_curl_sock_set_errno(EBADF); return -1; }
    int r = getsockopt(s, level, optname, (char*)optval, optlen);
    if (r == SOCKET_ERROR) {
        int w = WSAGetLastError();
        if (level == SOL_SOCKET && optname == 0x1007 && optval && optlen && *optlen >= 4) {
            /* Xbox 360 XNet does not implement SO_ERROR; treat as no pending error */
            *(int*)optval = 0;
            xc_curl_sock_set_errno(0);
            return 0;
        }
        set_wsa_errno(w);
        return -1;
    }
    if (level == SOL_SOCKET && optname == 0x1007 && optval && optlen && *optlen >= 4) {
        int werr = *(int*)optval;
        *(int*)optval = map_wsa_to_errno(werr);
    }
    xc_curl_sock_set_errno(0);
    return 0;
}

extern "C" int xc_curl_getsockname(int fd, void* addr, int* addrlen)
{
    SOCKET s = lookup_fd(fd);
    if (s == INVALID_SOCKET) { xc_curl_sock_set_errno(EBADF); return -1; }
    int r = getsockname(s, (sockaddr*)addr, addrlen);
    if (r == SOCKET_ERROR) {
        set_wsa_errno(WSAGetLastError());
        return -1;
    }
    xc_curl_sock_set_errno(0);
    return 0;
}

extern "C" int xc_curl_getpeername(int fd, void* addr, int* addrlen)
{
    SOCKET s = lookup_fd(fd);
    if (s == INVALID_SOCKET) { xc_curl_sock_set_errno(EBADF); return -1; }
    int r = getpeername(s, (sockaddr*)addr, addrlen);
    if (r == SOCKET_ERROR) {
        set_wsa_errno(WSAGetLastError());
        return -1;
    }
    xc_curl_sock_set_errno(0);
    return 0;
}

extern "C" int xc_curl_set_nonblock(int fd, int nonblock)
{
    SOCKET s = lookup_fd(fd);
    if (s == INVALID_SOCKET) { xc_curl_sock_set_errno(EBADF); return -1; }
    unsigned long mode = nonblock ? 1UL : 0UL;
    int r = ioctlsocket(s, FIONBIO, &mode);
    if (r == SOCKET_ERROR) {
        set_wsa_errno(WSAGetLastError());
        return -1;
    }
    xc_curl_sock_set_errno(0);
    return 0;
}

struct XcTimeval {
    long tv_sec;
    long tv_usec;
};

struct XcFdSet {
    unsigned int fd_count;
    int fd_array[64];
};

extern "C" int xc_curl_select(int nfds, struct XcFdSet* rfds, struct XcFdSet* wfds, struct XcFdSet* efds, struct XcTimeval* tv)
{
    (void)nfds;
    fd_set wr, ww, we;
    fd_set *pr = NULL, *pw = NULL, *pe = NULL;
    if (rfds) {
        FD_ZERO(&wr);
        for (unsigned i = 0; i < rfds->fd_count && i < 64; ++i) {
            SOCKET s = lookup_fd(rfds->fd_array[i]);
            if (s != INVALID_SOCKET) FD_SET(s, &wr);
        }
        if (wr.fd_count > 0) pr = &wr;
    }
    if (wfds) {
        FD_ZERO(&ww);
        for (unsigned i = 0; i < wfds->fd_count && i < 64; ++i) {
            SOCKET s = lookup_fd(wfds->fd_array[i]);
            if (s != INVALID_SOCKET) FD_SET(s, &ww);
        }
        if (ww.fd_count > 0) pw = &ww;
    }
    if (efds) {
        FD_ZERO(&we);
        for (unsigned i = 0; i < efds->fd_count && i < 64; ++i) {
            SOCKET s = lookup_fd(efds->fd_array[i]);
            if (s != INVALID_SOCKET) FD_SET(s, &we);
        }
        if (we.fd_count > 0) pe = &we;
    }
    unsigned total_fds = (pr ? wr.fd_count : 0u) + (pw ? ww.fd_count : 0u) + (pe ? we.fd_count : 0u);
    if (total_fds == 0) {
        if (tv && (tv->tv_sec > 0 || tv->tv_usec > 0)) {
            unsigned ms = (unsigned)(tv->tv_sec * 1000L + (tv->tv_usec + 999L) / 1000L);
            if (ms > 0) Sleep(ms);
        }
        xc_curl_sock_set_errno(0);
        return 0;
    }
    timeval wtv;
    timeval* ptv = NULL;
    if (tv) {
        wtv.tv_sec = tv->tv_sec;
        wtv.tv_usec = tv->tv_usec;
        ptv = &wtv;
    }
    int r = select(0, pr, pw, pe, ptv);
    if (r == SOCKET_ERROR) {
        set_wsa_errno(WSAGetLastError());
        return -1;
    }
    if (rfds) {
        unsigned out = 0;
        for (unsigned i = 0; i < rfds->fd_count && i < 64; ++i) {
            SOCKET s = lookup_fd(rfds->fd_array[i]);
            if (s != INVALID_SOCKET && FD_ISSET(s, &wr))
                rfds->fd_array[out++] = rfds->fd_array[i];
        }
        rfds->fd_count = out;
    }
    if (wfds) {
        unsigned out = 0;
        for (unsigned i = 0; i < wfds->fd_count && i < 64; ++i) {
            SOCKET s = lookup_fd(wfds->fd_array[i]);
            if (s != INVALID_SOCKET && FD_ISSET(s, &ww))
                wfds->fd_array[out++] = wfds->fd_array[i];
        }
        wfds->fd_count = out;
    }
    if (efds) {
        unsigned out = 0;
        for (unsigned i = 0; i < efds->fd_count && i < 64; ++i) {
            SOCKET s = lookup_fd(efds->fd_array[i]);
            if (s != INVALID_SOCKET && FD_ISSET(s, &we))
                efds->fd_array[out++] = efds->fd_array[i];
        }
        efds->fd_count = out;
    }
    xc_curl_sock_set_errno(0);
    return r;
}

extern "C" int xc_curl_gettimeofday(struct XcTimeval* tv, void* tz)
{
    (void)tz;
    if (!tv) return -1;
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    unsigned __int64 ticks = ((unsigned __int64)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    unsigned __int64 usec = (ticks - 116444736000000000ULL) / 10ULL;
    tv->tv_sec = (long)(usec / 1000000ULL);
    tv->tv_usec = (long)(usec % 1000000ULL);
    return 0;
}

extern "C" void xc_curl_sleep_ms(unsigned ms)
{
    Sleep(ms);
}

/* Fast 80ms UDP DNS (1.1.1.1/8.8.8.8) + 64-entry cache exposed for libcurl gethostbyname */
extern "C" int xc_xnet_resolve_host_ipv4(const char* host, unsigned* out_addrs, unsigned max_addrs);

extern "C" struct XcHostent* xc_curl_gethostbyname(const char* host)
{
    if (!host || !*host) return NULL;
    XcCurlTls* t = get_curl_tls();
    int cnt = xc_xnet_resolve_host_ipv4(host, t->he_addrs, 8);
    if (cnt <= 0) return NULL;
    _snprintf(t->he_name, sizeof(t->he_name) - 1, "%s", host);
    t->he_name[sizeof(t->he_name) - 1] = 0;
    for (int i = 0; i < cnt && i < 8; ++i)
        t->he_addr_ptrs[i] = (char*)&t->he_addrs[i];
    t->he_addr_ptrs[cnt] = NULL;
    t->he_aliases[0] = NULL;
    t->he.h_name = t->he_name;
    t->he.h_aliases = t->he_aliases;
    t->he.h_addrtype = AF_INET;
    t->he.h_length = 4;
    t->he.h_addr_list = t->he_addr_ptrs;
    return &t->he;
}
