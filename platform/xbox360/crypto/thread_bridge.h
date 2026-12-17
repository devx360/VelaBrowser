#ifndef XC_CRYPTO_THREAD_BRIDGE_H
#define XC_CRYPTO_THREAD_BRIDGE_H
#ifdef __cplusplus
extern "C" {
#endif
void xc_crypto_once(volatile unsigned long *state, void (*init)(void));
void xc_crypto_lock(void **slot);
void xc_crypto_unlock(void **slot);
void xc_crypto_lock_cleanup(void **slot);
void *xc_crypto_tls_get(unsigned index);
int xc_crypto_tls_set(unsigned index, void *value, void (*destroy)(void *));
/* Required before returning from every owned thread that called BoringSSL.
 * No assumption that desktop DLL TLS callbacks run in a retail XEX. */
void xc_crypto_thread_cleanup(void);
#ifdef __cplusplus
}
#endif
#endif
