/* XDK-owned OS objects never cross the C ABI; only opaque pointers do. */
#if defined(XC_CRYPTO_HOST_THREADS)
#include <windows.h>
#else
#include <xtl.h>
#endif
#include <stdlib.h>
#include "thread_bridge.h"

static void acquire_barrier(void) {
#if defined(XC_CRYPTO_HOST_THREADS)
  MemoryBarrier();
#else
  AcquireLockBarrier();
#endif
}
static void release_barrier(void) {
#if defined(XC_CRYPTO_HOST_THREADS)
  MemoryBarrier();
#else
  ReleaseLockBarrier();
#endif
}

void xc_crypto_once(volatile unsigned long *state, void (*init)(void)) {
  LONG prior = InterlockedCompareExchange((volatile LONG *)state, 1, 0);
  if (prior == 0) {
    init();
    release_barrier();
    InterlockedExchange((volatile LONG *)state, 2);
  } else {
    while (InterlockedCompareExchange((volatile LONG *)state, 2, 2) != 2)
      Sleep(0);
  }
  acquire_barrier();
}

static CRITICAL_SECTION *get_lock(void **slot) {
  CRITICAL_SECTION *lock = (CRITICAL_SECTION *)
      InterlockedCompareExchangePointer((PVOID volatile *)slot, NULL, NULL);
  acquire_barrier();
  if (!lock) {
    CRITICAL_SECTION *created = (CRITICAL_SECTION *)malloc(sizeof(*created));
    if (!created) abort();
    InitializeCriticalSection(created);
    release_barrier();
    lock = (CRITICAL_SECTION *)InterlockedCompareExchangePointer(
        (PVOID volatile *)slot, created, NULL);
    acquire_barrier();
    if (lock) {
      DeleteCriticalSection(created);
      free(created);
    } else {
      lock = created;
    }
  }
  return lock;
}

void xc_crypto_lock(void **slot) { EnterCriticalSection(get_lock(slot)); }
void xc_crypto_unlock(void **slot) { LeaveCriticalSection(get_lock(slot)); }
void xc_crypto_lock_cleanup(void **slot) {
  // Caller guarantees no concurrent users, matching CRYPTO_MUTEX_cleanup.
  CRITICAL_SECTION *lock = (CRITICAL_SECTION *)*slot;
  if (lock) { DeleteCriticalSection(lock); free(lock); *slot = NULL; }
}

enum { kSlots = 3 };
struct ThreadData {
  void *values[kSlots];
  void (*destroy[kSlots])(void *);
};
static volatile unsigned long tls_once;
static DWORD tls_key;
static void init_tls(void) { tls_key = TlsAlloc(); }

static ThreadData *get_data(void) {
  xc_crypto_once(&tls_once, init_tls);
  if (tls_key == TLS_OUT_OF_INDEXES) return NULL;
  DWORD saved = GetLastError();
  ThreadData *data = (ThreadData *)TlsGetValue(tls_key);
  SetLastError(saved);
  return data;
}

void *xc_crypto_tls_get(unsigned index) {
  if (index >= kSlots) abort();
  ThreadData *data = get_data();
  return data ? data->values[index] : NULL;
}

int xc_crypto_tls_set(unsigned index, void *value, void (*destroy)(void *)) {
  if (index >= kSlots) abort();
  ThreadData *data = get_data();
  if (!data && tls_key != TLS_OUT_OF_INDEXES) {
    data = (ThreadData *)calloc(1, sizeof(*data));
    if (data && !TlsSetValue(tls_key, data)) { free(data); data = NULL; }
  }
  if (!data) { if (destroy) destroy(value); return 0; }
  // Upstream allows only one set per index per thread.
  if (data->values[index] || data->destroy[index]) abort();
  data->values[index] = value;
  data->destroy[index] = destroy;
  return 1;
}

void xc_crypto_thread_cleanup(void) {
  ThreadData *data = get_data();
  if (!data) return;
  // Keep the block available to destructors that query other TLS slots.
  for (unsigned i = 0; i < kSlots; ++i) {
    void *value = data->values[i];
    void (*destroy)(void *) = data->destroy[i];
    data->values[i] = NULL; data->destroy[i] = NULL;
    if (destroy) destroy(value);
  }
  if (!TlsSetValue(tls_key, NULL)) abort();
  free(data);
}
