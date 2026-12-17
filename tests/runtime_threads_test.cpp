#include <windows.h>
#include <stdio.h>
#include <errno.h>
#include "thread_api.h"
static void *mutex_slot, *condition_slot;
static volatile unsigned long once_state;
static LONG failures, initialized, destroyed;
static unsigned long tls_key;
static unsigned ready, counter;
static bool go;
#define CHECK(x) do { if (!(x)) { InterlockedIncrement(&failures); printf("FAIL line=%d\n",__LINE__); } } while(0)
static void init() { InterlockedIncrement(&initialized); Sleep(1); }
static void destroy(void *value) {
  InterlockedIncrement(&destroyed);
  /* A second pass must pick this up; value is a tag, never dereferenced. */
  if (value==(void*)1) CHECK(xc_rt_tls_set(tls_key,(void*)2)==0);
}
static void *worker(void*) {
  CHECK(xc_rt_once(&once_state,init)==0);
  CHECK(initialized==1);
  CHECK(xc_rt_tls_get(tls_key)==NULL);
  CHECK(xc_rt_tls_set(tls_key,(void*)1)==0);
  CHECK(xc_rt_mutex_lock(&mutex_slot)==0);
  ++ready; CHECK(xc_rt_cond_signal(&condition_slot,1)==0);
  while (!go) CHECK(xc_rt_cond_wait(&condition_slot,&mutex_slot,NULL)==0);
  CHECK(xc_rt_mutex_unlock(&mutex_slot)==0);
  for (unsigned i=0;i<10000;++i) {
    CHECK(xc_rt_mutex_lock(&mutex_slot)==0); ++counter;
    CHECK(xc_rt_mutex_unlock(&mutex_slot)==0);
  }
  CHECK(xc_rt_tls_get(tls_key)==(void*)1);
  return NULL;
}
static void *try_locked(void*) { CHECK(xc_rt_mutex_trylock(&mutex_slot)==EBUSY); return NULL; }
static HANDLE detached_done;
static unsigned long detached_key;
static void detached_destroy(void*) { SetEvent(detached_done); }
static void *detached_worker(void*) { CHECK(xc_rt_tls_set(detached_key,(void*)1)==0); return NULL; }
int main() {
  CHECK(xc_rt_tls_create(&tls_key,destroy)==0);
  xc_rt_thread threads[8];
  for (unsigned i=0;i<8;++i) CHECK(xc_rt_thread_create(&threads[i],worker,NULL)==0);
  CHECK(xc_rt_mutex_lock(&mutex_slot)==0);
  while (ready!=8) CHECK(xc_rt_cond_wait(&condition_slot,&mutex_slot,NULL)==0);
  CHECK(xc_rt_cond_destroy(&condition_slot)==EBUSY); // live waiters
  go=true; CHECK(xc_rt_cond_signal(&condition_slot,1)==0);
  CHECK(xc_rt_mutex_unlock(&mutex_slot)==0);
  for (unsigned i=0;i<8;++i) { CHECK(xc_rt_thread_join(&threads[i])==0); CHECK(!threads[i].handle); }
  CHECK(counter==80000 && initialized==1 && destroyed==16);
  CHECK(xc_rt_tls_get(tls_key)==NULL);
  CHECK(xc_rt_tls_delete(tls_key)==0);
  CHECK(xc_rt_tls_get(tls_key)==NULL);
  CHECK(xc_rt_tls_set(tls_key,(void*)1)==EINVAL);
  CHECK(xc_rt_mutex_lock(&mutex_slot)==0);
  xc_rt_thread contender; CHECK(xc_rt_thread_create_with_stack(&contender,try_locked,NULL,512u*1024u)==0);
  CHECK(xc_rt_thread_join(&contender)==0);
  xc_rt_timespec expired={0,0};
  CHECK(xc_rt_cond_wait(&condition_slot,&mutex_slot,&expired)==ETIMEDOUT);
  xc_rt_timespec invalid={0,-1};
  CHECK(xc_rt_cond_wait(&condition_slot,&mutex_slot,&invalid)==EINVAL);
  FILETIME ft; GetSystemTimeAsFileTime(&ft);
  unsigned long long ticks=((unsigned long long)ft.dwHighDateTime<<32)|ft.dwLowDateTime;
  ticks+=300000; // 30 ms
  xc_rt_timespec soon={(long long)(ticks/10000000)-11644473600LL,(long)(ticks%10000000)*100};
  CHECK(xc_rt_cond_wait(&condition_slot,&mutex_slot,&soon)==ETIMEDOUT);
  CHECK(xc_rt_mutex_unlock(&mutex_slot)==0);
  CHECK(xc_rt_mutex_trylock(&mutex_slot)==0);
  CHECK(xc_rt_mutex_trylock(&mutex_slot)==EBUSY); // non-recursive mutex contract
  CHECK(xc_rt_mutex_unlock(&mutex_slot)==0);
  CHECK(xc_rt_mutex_unlock(&mutex_slot)==EINVAL);
  detached_done=CreateEvent(NULL,TRUE,FALSE,NULL);
  CHECK(xc_rt_tls_create(&detached_key,detached_destroy)==0);
  xc_rt_thread detached; CHECK(xc_rt_thread_create(&detached,detached_worker,NULL)==0);
  CHECK(xc_rt_thread_detach(&detached)==0);
  CHECK(WaitForSingleObject(detached_done,10000)==WAIT_OBJECT_0);
  CHECK(xc_rt_tls_delete(detached_key)==0);
  // Detached thread still returns from cleanup; keep its event alive until process exit.
  CHECK(xc_rt_cond_destroy(&condition_slot)==0);
  CHECK(xc_rt_mutex_destroy(&mutex_slot)==0);
  printf("threads=8 increments=%u once=%ld TLS_destructors=%ld failures=%ld device=0\n",counter,initialized,destroyed,failures);
  return failures?1:0;
}
