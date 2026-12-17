#include <atomic>
#include <bit>
#include <condition_variable>
#include <expected>
#include <mutex>
#include <span>
#include <thread>
#include <cstdio>
#include <new>
#include "thread_api.h"
extern "C" void xc_runtime_log(const char *, unsigned, unsigned);
static std::atomic<unsigned> failures{0};
static std::atomic<unsigned> guard_calls{0};
static unsigned guarded_value() { static unsigned value=[] { ++guard_calls; return 73u; }(); return value; }
static void check(const char *name, bool pass) {
  if (!pass) ++failures;
  xc_runtime_log(name, pass ? 1 : 0, failures.load());
}
extern "C" unsigned xc_runtime_device_test() {
  check("pointer/endian", sizeof(void*)==4 && std::endian::native==std::endian::big);
  std::expected<unsigned,unsigned> value(42);
  check("expected", value && *value==42);
  unsigned array[]={1,2,3}; std::span<unsigned> view(array);
  check("span", view.size()==3 && view[2]==3);
  char buffer[4]; int length=std::snprintf(buffer,sizeof(buffer),"%s:%d","abc",42);
  check("snprintf-truncation",length==6 && buffer[0]=='a' && buffer[2]=='c' && buffer[3]==0);
  check("snprintf-size-zero",std::snprintf(nullptr,0,"%d",12345)==5);
  struct alignas(64) Aligned { unsigned value; };
  Aligned *aligned=new Aligned{19};
  check("aligned-new",(reinterpret_cast<unsigned long>(aligned)&63)==0 && aligned->value==19);
  delete aligned;
  std::mutex mutex;
  std::condition_variable cv;
  bool go=false;
  unsigned ready=0, count=0;
  std::atomic<unsigned> atomic_count{0};
  std::once_flag once;
  unsigned initialized=0;
  std::thread threads[4];
  for (unsigned i=0;i<4;++i) threads[i]=std::thread([&] {
    if(guarded_value()!=73) ++failures;
    std::call_once(once,[&] { ++initialized; });
    { std::unique_lock<std::mutex> lock(mutex); ++ready; cv.notify_all();
      cv.wait(lock,[&] { return go; }); }
    for (unsigned n=0;n<10000;++n) {
      std::lock_guard<std::mutex> lock(mutex); ++count;
      atomic_count.fetch_add(1,std::memory_order_relaxed);
    }
  });
  { std::unique_lock<std::mutex> lock(mutex);
    cv.wait(lock,[&] { return ready==4; }); go=true; cv.notify_all(); }
  for (auto &thread:threads) thread.join();
  check("std-thread-mutex-cv", count==40000 && atomic_count==40000 && initialized==1);
  check("static-init-guard",guard_calls==1);
  { std::unique_lock<std::mutex> lock(mutex);
    auto before=std::chrono::steady_clock::now();
    bool signaled=cv.wait_for(lock,std::chrono::milliseconds(30),[] { return false; });
    auto elapsed=std::chrono::steady_clock::now()-before;
    check("timed-wait", !signaled && elapsed>=std::chrono::milliseconds(25) && elapsed<std::chrono::seconds(5)); }
  xc_rt_thread_cleanup();
  return failures.load();
}
