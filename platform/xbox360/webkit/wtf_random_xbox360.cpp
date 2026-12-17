#include <wtf/RandomDevice.h>
// Existing native XDK entropy backend. The shell must start XNet first.
extern "C" void CRYPTO_sysrand(unsigned char*, unsigned int);
namespace WTF {
void RandomDevice::cryptographicallyRandomValues(std::span<uint8_t> bytes)
{
    CRYPTO_sysrand(bytes.data(), static_cast<unsigned int>(bytes.size()));
}
}
