/* Native services behind a C boundary; no XDK structure crosses into libc++. */
#if defined(XC_RUNTIME_HOST_TEST)
#include <windows.h>
#else
#include <xtl.h>
#endif
#include <stdlib.h>
#include <stdio.h>
#include <errno.h>
#include "thread_api.h"
#if defined(XC_WITH_BORINGSSL) && !defined(XC_RUNTIME_HOST_TEST)
extern "C" void xc_crypto_thread_cleanup(void);
#endif

/* Use the target CRT's values, especially ETIMEDOUT (138 on XDK, not Linux 110). */
enum { rt_busy=EBUSY, rt_nomem=ENOMEM, rt_invalid=EINVAL, rt_again=EAGAIN, rt_timeout=ETIMEDOUT, rt_io=EIO };
static void acquire() {
#if defined(XC_RUNTIME_HOST_TEST)
  MemoryBarrier();
#else
  AcquireLockBarrier();
#endif
}
static void release() {
#if defined(XC_RUNTIME_HOST_TEST)
  MemoryBarrier();
#else
  ReleaseLockBarrier();
#endif
}
static void *load(void **slot) {
  void *p=InterlockedCompareExchangePointer((PVOID volatile*)slot, NULL, NULL);
  acquire(); return p;
}
struct RuntimeMutex {
  CRITICAL_SECTION cs;
  volatile LONG owner;
};
static RuntimeMutex *mutex(void **slot) {
  RuntimeMutex *m=(RuntimeMutex*)load(slot);
  if (!m) {
    RuntimeMutex *created=(RuntimeMutex*)calloc(1,sizeof(*created));
    if (!created) return NULL;
    InitializeCriticalSection(&created->cs); release();
    m=(RuntimeMutex*)InterlockedCompareExchangePointer((PVOID volatile*)slot, created, NULL);
    acquire();
    if (m) { DeleteCriticalSection(&created->cs); free(created); } else m=created;
  }
  return m;
}
int xc_rt_mutex_lock(void **s) {
  RuntimeMutex *m=mutex(s); if (!m) return rt_nomem;
  const LONG self=(LONG)GetCurrentThreadId();
  /* CRITICAL_SECTION is recursive, std::mutex/WTF::Mutex is not.  Reject a
     same-thread re-entry instead of silently changing the mutex contract. */
  if (InterlockedCompareExchange(&m->owner,0,0)==self) return rt_busy;
  EnterCriticalSection(&m->cs);
  InterlockedExchange(&m->owner,self);
  return 0;
}
int xc_rt_mutex_trylock(void **s) {
  RuntimeMutex *m=mutex(s); if (!m) return rt_nomem;
  const LONG self=(LONG)GetCurrentThreadId();
  if (InterlockedCompareExchange(&m->owner,0,0)==self) return rt_busy;
  if (!TryEnterCriticalSection(&m->cs)) return rt_busy;
  InterlockedExchange(&m->owner,self);
  return 0;
}
int xc_rt_mutex_unlock(void **s) {
  RuntimeMutex *m=(RuntimeMutex*)*s; if (!m) return rt_invalid;
  const LONG self=(LONG)GetCurrentThreadId();
  if (InterlockedCompareExchange(&m->owner,0,0)!=self) return rt_invalid;
  InterlockedExchange(&m->owner,0);
  LeaveCriticalSection(&m->cs);
  return 0;
}
int xc_rt_mutex_destroy(void **s) {
  /* Like pthread_mutex_destroy, caller must exclude concurrent users. */
  RuntimeMutex *m=(RuntimeMutex*)*s;
  if (m) {
    if (InterlockedCompareExchange(&m->owner,0,0)) return rt_busy;
    DeleteCriticalSection(&m->cs); free(m); *s=NULL;
  }
  return 0;
}
struct Waiter { HANDLE event; Waiter *next; bool signaled; };
struct Condition { CRITICAL_SECTION lock; Waiter *head; };
static Condition *condition(void **slot) {
  Condition *c=(Condition*)load(slot);
  if (!c) {
    Condition *created=(Condition*)calloc(1,sizeof(*created));
    if (!created) return NULL;
    InitializeCriticalSection(&created->lock); release();
    c=(Condition*)InterlockedCompareExchangePointer((PVOID volatile*)slot,created,NULL);
    acquire();
    if (c) { DeleteCriticalSection(&created->lock); free(created); } else c=created;
  }
  return c;
}
int xc_rt_cond_signal(void **slot,int all) {
  Condition *c=condition(slot); if (!c) return rt_nomem;
  EnterCriticalSection(&c->lock);
  int result=0;
  for (Waiter *w=c->head;w;w=w->next) if (!w->signaled) {
    if (!SetEvent(w->event)) { result=rt_io; break; }
    w->signaled=true;
    if (!all) break;
  }
  LeaveCriticalSection(&c->lock); return result;
}
static DWORD remaining(const xc_rt_timespec *t) {
  if (!t) return INFINITE;
  FILETIME ft; GetSystemTimeAsFileTime(&ft);
  unsigned __int64 now=((unsigned __int64)ft.dwHighDateTime<<32)|ft.dwLowDateTime;
  /* time is absolute Unix UTC, at 100 ns precision; cap each wait to one second
     so clock changes are noticed without turning a long timeout into INFINITE. */
  long long secs=(long long)(now/10000000)-11644473600LL;
  if (t->tv_sec<secs) return 0;
  if (t->tv_sec>secs+1) return 1000;
  long long ns=(t->tv_sec-secs)*1000000000LL+t->tv_nsec-(long long)(now%10000000)*100;
  return ns<=0?0:(DWORD)((ns+999999)/1000000);
}
int xc_rt_cond_wait(void **slot,void **m,const xc_rt_timespec *t) {
  if (t && (t->tv_nsec<0 || t->tv_nsec>=1000000000)) return rt_invalid;
  Condition *c=condition(slot); if (!c) return rt_nomem;
  Waiter w; w.event=CreateEvent(NULL,FALSE,FALSE,NULL); w.signaled=false;
  if (!w.event) return rt_nomem;
  EnterCriticalSection(&c->lock);
  w.next=c->head; c->head=&w;
  int result=xc_rt_mutex_unlock(m);
  LeaveCriticalSection(&c->lock);
  if (!result) {
    for (;;) {
      DWORD chunk = t ? remaining(t) : INFINITE;
      DWORD rc=WaitForSingleObject(w.event,chunk);
      if (rc==WAIT_OBJECT_0) break;
      if (rc==WAIT_TIMEOUT && t && remaining(t)>0) continue;
      result=rc==WAIT_TIMEOUT?rt_timeout:rt_io; break;
    }
  }
  EnterCriticalSection(&c->lock);
  Waiter **link=&c->head; while (*link!=&w) link=&(*link)->next;
  *link=w.next;
  if (w.signaled) result=0; /* notification wins the timeout race */
  LeaveCriticalSection(&c->lock);
  CloseHandle(w.event);
  int locked=xc_rt_mutex_lock(m); return locked?locked:result;
}
int xc_rt_cond_destroy(void **slot) {
  Condition *c=(Condition*)load(slot); if (!c) return 0;
  EnterCriticalSection(&c->lock);
  if (c->head) { LeaveCriticalSection(&c->lock); return rt_busy; }
  LeaveCriticalSection(&c->lock);
  DeleteCriticalSection(&c->lock); free(c); *slot=NULL; return 0;
}
int xc_rt_once(volatile unsigned long *s,void (*f)()) {
  LONG prior=InterlockedCompareExchange((volatile LONG*)s,1,0);
  if (!prior) { f(); release(); InterlockedExchange((volatile LONG*)s,2); }
  else while (InterlockedCompareExchange((volatile LONG*)s,2,2)!=2) Sleep(0);
  acquire(); return 0; /* This runtime profile disables C++ exceptions. */
}
enum { tls_capacity=128 };
struct Key { DWORD os; void (*destroy)(void*); };
static Key keys[tls_capacity];
static LONG key_count;
static void *key_lock;
int xc_rt_tls_create(unsigned long *key,void (*destroy)(void*)) {
  int r=xc_rt_mutex_lock(&key_lock); if (r) return r;
  LONG index=-1;
  for (LONG i=0;i<key_count;++i) {
    if (keys[i].os==TLS_OUT_OF_INDEXES) { index=i; break; }
  }
  if (index<0) {
    if (key_count==tls_capacity) { xc_rt_mutex_unlock(&key_lock); return rt_again; }
    index=key_count;
  }
  DWORD os=TlsAlloc();
  if (os==TLS_OUT_OF_INDEXES) { xc_rt_mutex_unlock(&key_lock); return rt_again; }
  keys[index].os=os; keys[index].destroy=destroy;
  release();
  if (index==key_count) InterlockedExchange(&key_count,index+1);
  *key=(unsigned long)index;
  xc_rt_mutex_unlock(&key_lock); return 0;
}
static LONG key_limit() { LONG n=InterlockedCompareExchange(&key_count,0,0); acquire(); return n; }
void *xc_rt_tls_get(unsigned long key) {
  if (key>=(unsigned long)key_limit() || keys[key].os==TLS_OUT_OF_INDEXES) return NULL;
  DWORD saved=GetLastError(); void *p=TlsGetValue(keys[key].os); SetLastError(saved); return p;
}
int xc_rt_tls_set(unsigned long key,void *p) {
  if (key>=(unsigned long)key_limit() || keys[key].os==TLS_OUT_OF_INDEXES) return rt_invalid;
  return TlsSetValue(keys[key].os,p)?0:rt_nomem;
}
int xc_rt_tls_delete(unsigned long key) {
  int r=xc_rt_mutex_lock(&key_lock); if (r) return r;
  if (key>=(unsigned long)key_limit() || keys[key].os==TLS_OUT_OF_INDEXES) { xc_rt_mutex_unlock(&key_lock); return rt_invalid; }
  DWORD os=keys[key].os; keys[key].os=TLS_OUT_OF_INDEXES; keys[key].destroy=NULL; release();
  int result=TlsFree(os)?0:rt_io; xc_rt_mutex_unlock(&key_lock); return result;
}
void xc_rt_thread_cleanup() {
  /* POSIX-style four passes allow a destructor to set another value. */
  for (int pass=0;pass<4;++pass) {
    bool called=false; LONG n=key_limit();
    for (LONG i=0;i<n;++i) {
      DWORD os=TLS_OUT_OF_INDEXES;
      void (*fn)(void*)=NULL;
      if (xc_rt_mutex_lock(&key_lock)==0) {
        os=keys[i].os;
        fn=keys[i].destroy;
        xc_rt_mutex_unlock(&key_lock);
      }
      if (os==TLS_OUT_OF_INDEXES || !fn) continue;
      DWORD saved=GetLastError();
      void *p=TlsGetValue(os);
      SetLastError(saved);
      if (p) {
        TlsSetValue(os,NULL);
        fn(p); called=true;
      }
    }
    if (!called) break;
  }
#if defined(XC_WITH_BORINGSSL) && !defined(XC_RUNTIME_HOST_TEST)
  xc_crypto_thread_cleanup();
#endif
}
struct Start { void *(*fn)(void*); void *arg; };
static DWORD WINAPI entry(void *p) {
  Start data=*(Start*)p; free(p); data.fn(data.arg); xc_rt_thread_cleanup(); return 0;
}
static volatile LONG g_xc_next_hw_slot = 0;
int xc_rt_thread_create_with_stack(xc_rt_thread *t,void *(*fn)(void*),void *arg,unsigned long stack_size) {
  if (!t || !fn) return rt_invalid;
  Start *s=(Start*)malloc(sizeof(*s)); if (!s) return rt_nomem;
  s->fn=fn; s->arg=arg;
  /* Distribute background / GC / network threads across Core 2 (HW 4, 5) and Core 1 SMT (HW 3)
   * so Core 0 (UI/D3D9) and Core 1 HW 2 (WebKit main worker) never contend on L1 cache. */
  static const DWORD kBgHwThreads[3] = { 4, 5, 3 };
  t->handle=CreateThread(NULL,(SIZE_T)stack_size,entry,s,CREATE_SUSPENDED,&t->id);
  if (!t->handle) { free(s); t->id=0; return rt_again; }
  LONG slot = InterlockedIncrement(&g_xc_next_hw_slot) - 1;
  XSetThreadProcessor(t->handle, kBgHwThreads[(unsigned long)slot % 3u]);
  ResumeThread(t->handle);
  return 0;
}
int xc_rt_thread_create(xc_rt_thread *t,void *(*fn)(void*),void *arg) {
  return xc_rt_thread_create_with_stack(t,fn,arg,0);
}
unsigned long xc_rt_thread_id() { return GetCurrentThreadId(); }
int xc_rt_thread_join(xc_rt_thread *t) {
  if (!t->handle || t->id==GetCurrentThreadId()) return rt_invalid;
  if (WaitForSingleObject(t->handle,INFINITE)!=WAIT_OBJECT_0) return rt_io;
  return xc_rt_thread_detach(t);
}
int xc_rt_thread_detach(xc_rt_thread *t) {
  if (!t->handle) return rt_invalid;
  if (!CloseHandle(t->handle)) return rt_io;
  t->handle=NULL; t->id=0; return 0;
}
void xc_rt_yield() { Sleep(0); }
void xc_rt_sleep_ns(long long ns) {
  while (ns>0) { DWORD ms=ns>1000000000LL?1000:(DWORD)((ns+999999)/1000000); Sleep(ms); ns-=(long long)ms*1000000; }
}
