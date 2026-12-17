/* Explicit no-exceptions runtime profile. Failure paths terminate, never succeed silently. */
#include <new>
#include <chrono>
#include <cstdlib>
#include <exception>
#include <string>
#include <__verbose_abort>
#include "thread_api.h"
extern "C" void xc_runtime_log(const char *, unsigned, unsigned);
extern "C" long long xc_runtime_clock_ns(int);
extern "C" void *xc_runtime_aligned_alloc(unsigned, unsigned);
extern "C" void xc_runtime_aligned_free(void *);
void *operator new(std::size_t n) { void *p=std::malloc(n?n:1); if(!p) std::abort(); return p; }
void *operator new[](std::size_t n) { return ::operator new(n); }
void operator delete(void *p) noexcept { std::free(p); }
void operator delete[](void *p) noexcept { std::free(p); }
void operator delete(void *p,std::size_t) noexcept { std::free(p); }
void operator delete[](void *p,std::size_t) noexcept { std::free(p); }
void *operator new(std::size_t n,const std::nothrow_t&) noexcept { return std::malloc(n?n:1); }
void *operator new[](std::size_t n,const std::nothrow_t& t) noexcept { return ::operator new(n,t); }
void operator delete(void *p,const std::nothrow_t&) noexcept { std::free(p); }
void operator delete[](void *p,const std::nothrow_t&) noexcept { std::free(p); }
void *operator new(std::size_t n,std::align_val_t a) { void *p=xc_runtime_aligned_alloc(n?n:1,(unsigned)a); if(!p) std::abort(); return p; }
void *operator new[](std::size_t n,std::align_val_t a) { return ::operator new(n,a); }
void operator delete(void *p,std::align_val_t) noexcept { xc_runtime_aligned_free(p); }
void operator delete[](void *p,std::align_val_t) noexcept { xc_runtime_aligned_free(p); }
void operator delete(void *p,std::size_t,std::align_val_t) noexcept { xc_runtime_aligned_free(p); }
void operator delete[](void *p,std::size_t,std::align_val_t) noexcept { xc_runtime_aligned_free(p); }
namespace std {
const nothrow_t nothrow{};
exception::~exception() noexcept {}
const char *exception::what() const noexcept { return "std::exception"; }
[[noreturn]] void terminate() noexcept { xc_runtime_log("terminate",0,1); abort(); __builtin_trap(); }
// Null exception_ptr is used by future/shared state even with EH disabled.
// Non-null values cannot originate in this profile and are rejected explicitly.
exception_ptr::exception_ptr(const exception_ptr &p) noexcept : __ptr_(nullptr) { if(p) terminate(); }
exception_ptr &exception_ptr::operator=(const exception_ptr &p) noexcept { if(*this || p) terminate(); return *this; }
exception_ptr::~exception_ptr() noexcept { if(*this) terminate(); }
[[noreturn]] void rethrow_exception(exception_ptr) { terminate(); }
}
_LIBCPP_BEGIN_NAMESPACE_STD
// Narrow link closure for this probe, using upstream template definitions.
// Full string.cpp and its conversion/locale dependencies are not yet ported.
template basic_string<char>& basic_string<char>::append(const char*);
template basic_string<char>& basic_string<char>::append(const char*,size_type);
template void basic_string<char>::__grow_by_and_replace(size_type,size_type,size_type,size_type,size_type,size_type,const char*);
[[noreturn]] void __libcpp_verbose_abort(const char *message,...) noexcept { xc_runtime_log(message,0,1); std::abort(); __builtin_trap(); }
chrono::steady_clock::time_point chrono::steady_clock::now() noexcept {
  return time_point(duration_cast<duration>(nanoseconds(xc_runtime_clock_ns(1))));
}
chrono::system_clock::time_point chrono::system_clock::now() noexcept {
  return time_point(duration_cast<duration>(nanoseconds(xc_runtime_clock_ns(0))));
}
_LIBCPP_END_NAMESPACE_STD
// Guard byte 0 is ABI initialized marker; remaining bytes store lock state.
// Coarse recursive lock permits one static initializer to initialize another.
static void *guard_mutex;
static unsigned long guard_owner;
static unsigned guard_depth;
static void guard_lock() {
  const unsigned long self=xc_rt_thread_id();
  if(__atomic_load_n(&guard_owner,__ATOMIC_ACQUIRE)==self) { ++guard_depth; return; }
  if(xc_rt_mutex_lock(&guard_mutex)) std::abort();
  guard_depth=1;
  __atomic_store_n(&guard_owner,self,__ATOMIC_RELEASE);
}
static void guard_unlock() {
  if(__atomic_load_n(&guard_owner,__ATOMIC_ACQUIRE)!=xc_rt_thread_id() || !guard_depth) std::abort();
  if(--guard_depth) return;
  __atomic_store_n(&guard_owner,0,__ATOMIC_RELEASE);
  if(xc_rt_mutex_unlock(&guard_mutex)) std::abort();
}
extern "C" int __cxa_guard_acquire(unsigned long long *g) {
  guard_lock();
  if(*reinterpret_cast<unsigned char*>(g)) { guard_unlock(); return 0; }
  return 1;
}
extern "C" void __cxa_guard_release(unsigned long long *g) {
  __atomic_store_n(reinterpret_cast<unsigned char*>(g),1,__ATOMIC_RELEASE);
  guard_unlock();
}
extern "C" void __cxa_guard_abort(unsigned long long*) { guard_unlock(); }
extern "C" void __cxa_pure_virtual() { std::terminate(); }
extern "C" { void *__dso_handle=nullptr; }
struct ExitEntry { void (*fn)(void*); void *arg; };
static ExitEntry exits[128]; static unsigned exit_count; static void *exit_mutex;
static void finalize() {
  for (;;) {
    if(xc_rt_mutex_lock(&exit_mutex)) std::abort();
    if(!exit_count) { xc_rt_mutex_unlock(&exit_mutex); break; }
    ExitEntry e=exits[--exit_count]; xc_rt_mutex_unlock(&exit_mutex); e.fn(e.arg);
  }
}
extern "C" int __cxa_atexit(void (*fn)(void*),void *arg,void*) {
  if(xc_rt_mutex_lock(&exit_mutex)) return -1;
  static bool registered=false;
  if(!registered) { if(std::atexit(finalize)) { xc_rt_mutex_unlock(&exit_mutex); return -1; } registered=true; }
  if(exit_count==128) { xc_rt_mutex_unlock(&exit_mutex); return -1; }
  exits[exit_count++]={fn,arg}; xc_rt_mutex_unlock(&exit_mutex); return 0;
}
