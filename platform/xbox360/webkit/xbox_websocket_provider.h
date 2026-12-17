#pragma once

#if defined(__cplusplus) && defined(BUILDING_WebCore__)
#include <wtf/Ref.h>
namespace WebCore {
class SocketProvider;
}
Ref<WebCore::SocketProvider> xc_create_xbox_socket_provider();
#endif

#ifdef __cplusplus
extern "C" {
#endif

void xc_websocket_pump_all(void);

#ifdef __cplusplus
}
#endif
