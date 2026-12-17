#pragma once

#if defined(__cplusplus) && defined(BUILDING_WebCore__)
namespace WebCore {
class LocalFrame;
}
void xc_install_xbox_web_apis(WebCore::LocalFrame& frame);
#endif

#ifdef __cplusplus
extern "C" {
#endif

void xc_idb_clear_all(void);

#ifdef __cplusplus
}
#endif
