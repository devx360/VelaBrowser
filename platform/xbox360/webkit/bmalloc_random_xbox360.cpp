#include <bmalloc/CryptoRandom.h>
extern "C" void CRYPTO_sysrand(unsigned char*, unsigned int);
namespace bmalloc {
void cryptoRandom(void* buffer, size_t length)
{
    // The existing XDK entropy bridge aborts if XNetRandom cannot supply bytes.
    CRYPTO_sysrand(static_cast<unsigned char*>(buffer), length);
}
}
