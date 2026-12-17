#ifndef XC_NETWORK_TRANSPORT_H
#define XC_NETWORK_TRANSPORT_H
// Socket/DNS transport only. A successful TCP connection is NOT HTTPS success.
enum XcNetStage { XC_NET_IDLE, XC_NET_WAIT_DNS, XC_NET_RESOLVING,
    XC_NET_CONNECTING, XC_NET_TLS_REQUIRED, XC_NET_ERROR, XC_NET_HTTPS_DONE };
enum XcNetFailure { XC_NET_OK, XC_NET_URL, XC_NET_STARTUP, XC_NET_DNS,
    XC_NET_DNS_TIMEOUT, XC_NET_SOCKET_POLICY, XC_NET_CONNECT, XC_NET_CONNECT_TIMEOUT, XC_NET_PRIVATE_POLICY,
    XC_NET_TLS, XC_NET_HTTP, XC_NET_SAVE, XC_NET_CRYPTO };
struct XcNetSnapshot { unsigned generation,stage,failure; int native_error; };
struct XcEndpoint { char host[254];unsigned port;char path[256]; };
struct XcNetOps {
    int (*startup)();
    int (*dns_begin)(const char*);
    // 0=pending, 1=finished, -1=error; result storage remains owned by backend.
    int (*dns_poll)(unsigned*,unsigned*,int*);
    void (*dns_release)();
    // connect: 0=pending, 1=connected, -1=error. policy failure is separate.
    int (*connect_begin)(unsigned,const XcEndpoint*,int*,int*);
    // Also -2 for asynchronous socket-policy failure (native error in out).
    int (*connect_poll)(int*);
    void (*socket_close)();
    unsigned (*now_ms)();
    unsigned total_timeout_ms,address_timeout_ms;
};
struct XcTransport {
    XcNetOps ops;
    XcNetSnapshot result;
    XcEndpoint endpoint;
    unsigned addresses[8],address_count,address_index,started,address_started;
    int initialized,dns_live,discard_dns,queued,connect_pending;
};
// No STL, platform headers, or ownership-bearing C++ objects cross the ABI.
extern "C" {
int xc_parse_https_endpoint(const char*,XcEndpoint*);
void xc_transport_init(XcTransport*,const XcNetOps*);
void xc_transport_navigate(XcTransport*,const char*,unsigned);
void xc_transport_poll(XcTransport*);
void xc_transport_cancel(XcTransport*);
}
#endif
