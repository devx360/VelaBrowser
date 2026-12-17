#include <windows.h>
#include <stdio.h>
#include "thread_bridge.h"
static volatile unsigned long once_state;
static LONG initialized, destroyed, failures;
static void *lock_slot;
static unsigned counter;
static void init(void) { InterlockedIncrement(&initialized); Sleep(2); }
static void destroy(void *p) {
  if (!p) InterlockedIncrement(&failures);
  InterlockedIncrement(&destroyed);
}
static DWORD WINAPI worker(void *arg) {
  xc_crypto_once(&once_state, init);
  if (initialized != 1) InterlockedIncrement(&failures);
  if (xc_crypto_tls_get(0)) InterlockedIncrement(&failures);
  if (!xc_crypto_tls_set(0, arg, destroy)) InterlockedIncrement(&failures);
  for (unsigned i = 0; i < 10000; ++i) {
    xc_crypto_lock(&lock_slot); ++counter; xc_crypto_unlock(&lock_slot);
    SetLastError(123);
    if (xc_crypto_tls_get(0) != arg || GetLastError() != 123)
      InterlockedIncrement(&failures);
  }
  xc_crypto_thread_cleanup();
  xc_crypto_thread_cleanup();
  return 0;
}
int main(void) {
  HANDLE threads[12];
  for (unsigned i = 0; i < 12; ++i) {
    threads[i] = CreateThread(NULL, 0, worker, (void *)(size_t)(i + 1), 0, NULL);
    if (!threads[i]) return 2;
  }
  if (WaitForMultipleObjects(12, threads, TRUE, INFINITE) != WAIT_OBJECT_0) return 3;
  for (unsigned i = 0; i < 12; ++i) CloseHandle(threads[i]);
  xc_crypto_lock_cleanup(&lock_slot);
  printf("threads=12 increments=%u once=%ld destructors=%ld failures=%ld device=0\n",
         counter, initialized, destroyed, failures);
  return counter != 120000 || initialized != 1 || destroyed != 12 || failures != 0;
}
