/* XDK-only entropy backend. Caller must successfully start XNet first.
 * XNetRandom was exercised by the earlier device HTTPS experiment. This
 * integration still needs device verification; no predictable fallback. */
#include <xtl.h>
#include <stdlib.h>

extern "C" void CRYPTO_sysrand(unsigned char *out, unsigned int length) {
  // BoringSSL's OS entropy API has no recoverable-error return. Match its
  // existing backends: fail closed if the OS source cannot supply bytes.
  while (length) {
    unsigned int count = length > 65536 ? 65536 : length;
    int result = XNetRandom(out, count);
    if (result != 0) {
      OutputDebugStringA("BoringSSL: XNetRandom failed; aborting.\r\n");
      abort();
    }
    out += count;
    length -= count;
  }
}
