/* Compile with Clang and BoringSSL headers, not XDK C++ headers. */
#include "crypto/internal.h"
#include "thread_bridge.h"
#include <string.h>
OPENSSL_STATIC_ASSERT(sizeof(unsigned long) == sizeof(CRYPTO_once_t), "once ABI");
OPENSSL_STATIC_ASSERT(NUM_OPENSSL_THREAD_LOCALS == 3, "TLS index ABI");
OPENSSL_STATIC_ASSERT(sizeof(CRYPTO_MUTEX) >= sizeof(void *), "mutex ABI");
void CRYPTO_once(CRYPTO_once_t *once, void (*init)(void)) {
  xc_crypto_once((volatile unsigned long *)once, init);
}
void CRYPTO_MUTEX_init(CRYPTO_MUTEX *lock) { memset(lock, 0, sizeof(*lock)); }
void CRYPTO_MUTEX_lock_read(CRYPTO_MUTEX *lock) { xc_crypto_lock((void **)lock); }
void CRYPTO_MUTEX_lock_write(CRYPTO_MUTEX *lock) { xc_crypto_lock((void **)lock); }
void CRYPTO_MUTEX_unlock_read(CRYPTO_MUTEX *lock) { xc_crypto_unlock((void **)lock); }
void CRYPTO_MUTEX_unlock_write(CRYPTO_MUTEX *lock) { xc_crypto_unlock((void **)lock); }
void CRYPTO_MUTEX_cleanup(CRYPTO_MUTEX *lock) { xc_crypto_lock_cleanup((void **)lock); }
void CRYPTO_STATIC_MUTEX_lock_read(struct CRYPTO_STATIC_MUTEX *lock) { xc_crypto_lock(&lock->opaque); }
void CRYPTO_STATIC_MUTEX_lock_write(struct CRYPTO_STATIC_MUTEX *lock) { xc_crypto_lock(&lock->opaque); }
void CRYPTO_STATIC_MUTEX_unlock_read(struct CRYPTO_STATIC_MUTEX *lock) { xc_crypto_unlock(&lock->opaque); }
void CRYPTO_STATIC_MUTEX_unlock_write(struct CRYPTO_STATIC_MUTEX *lock) { xc_crypto_unlock(&lock->opaque); }
void *CRYPTO_get_thread_local(thread_local_data_t index) { return xc_crypto_tls_get(index); }
int CRYPTO_set_thread_local(thread_local_data_t index, void *value,
                           thread_local_destructor_t destroy) {
  return xc_crypto_tls_set(index, value, destroy);
}
