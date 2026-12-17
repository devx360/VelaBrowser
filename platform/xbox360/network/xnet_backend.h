#ifndef XC_XNET_BACKEND_H
#define XC_XNET_BACKEND_H
#include "transport.h"
void xc_xnet_ops(XcNetOps*);
void xc_network_trace(const char*);
// Called only when the title is exiting. Returns 0 if a DNS request or blocking
// connect worker remains alive; their static storage survives until teardown.
int xc_xnet_shutdown();
#endif
