#include <xtl.h>
#include "thread_bridge.h"
extern "C" int xc_boringssl_link_probe(void);
void main(void) {
  // This image is a link probe only; not a deployable browser package.
  XNetStartupParams params = {0};
  params.cfgSizeOfStruct = sizeof(params);
  if (XNetStartup(&params) != 0) return;
  int result = xc_boringssl_link_probe();
  OutputDebugStringA(result ? "BoringSSL link probe failed\r\n" : "BoringSSL context created\r\n");
  xc_crypto_thread_cleanup();
  XNetCleanup();
}
