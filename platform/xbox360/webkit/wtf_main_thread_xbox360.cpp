#include <wtf/MainThread.h>
#include <atomic>
#include "thread_api.h"

namespace WTF {
static std::atomic<unsigned long> mainThreadID { 0 };
void initializeMainThreadPlatform()
{
    const auto id = xc_rt_thread_id();
    RELEASE_ASSERT(id);
    mainThreadID.store(id, std::memory_order_release);
}
bool isMainThread()
{
    return mainThreadID.load(std::memory_order_acquire) == xc_rt_thread_id();
}
}
