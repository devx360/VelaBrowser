#include <wtf/ThreadingPrimitives.h>
#include "thread_api.h"
#include <errno.h>
#include <limits.h>

#if !OS(XBOX360)
#error "Xbox WTF threading primitives must compile as OS(XBOX360)"
#endif
#if OS(WINDOWS)
#error "Xbox 360 must not use the desktop Windows WTF threading backend"
#endif

namespace WTF {

static inline void trapOnRuntimeError(int error)
{
    if (error)
        __builtin_trap();
}

Mutex::~Mutex()
{
    trapOnRuntimeError(xc_rt_mutex_destroy(&m_mutex));
}

void Mutex::lock()
{
    trapOnRuntimeError(xc_rt_mutex_lock(&m_mutex));
}

bool Mutex::tryLock()
{
    int result = xc_rt_mutex_trylock(&m_mutex);
    if (!result)
        return true;
    if (result == EBUSY)
        return false;
    __builtin_trap();
}

void Mutex::unlock()
{
    trapOnRuntimeError(xc_rt_mutex_unlock(&m_mutex));
}

ThreadCondition::~ThreadCondition()
{
    trapOnRuntimeError(xc_rt_cond_destroy(&m_condition));
}

void ThreadCondition::wait(Mutex& mutex)
{
    trapOnRuntimeError(xc_rt_cond_wait(&m_condition, &mutex.impl(), nullptr));
}

bool ThreadCondition::timedWait(Mutex& mutex, WallTime absoluteTime)
{
    if (absoluteTime.isInfinity()) {
        if (absoluteTime < WallTime())
            return false;
        wait(mutex);
        return true;
    }

    const double rawSeconds = (absoluteTime - WallTime()).value();
    if (!(rawSeconds > 0))
        return false;

    // xc_rt_cond_wait accepts an absolute Unix UTC time.  Clamp values that
    // cannot be represented by its signed seconds field to an untimed wait,
    // matching the intent of WebKit's POSIX backend for far-future deadlines.
    constexpr double maxSeconds = static_cast<double>(LLONG_MAX - 1);
    if (rawSeconds >= maxSeconds) {
        wait(mutex);
        return true;
    }

    const long long seconds = static_cast<long long>(rawSeconds);
    long nanoseconds = static_cast<long>((rawSeconds - static_cast<double>(seconds)) * 1000000000.0);
    if (nanoseconds < 0)
        nanoseconds = 0;
    if (nanoseconds >= 1000000000L)
        nanoseconds = 999999999L;

    xc_rt_timespec deadline = { seconds, nanoseconds };
    int result = xc_rt_cond_wait(&m_condition, &mutex.impl(), &deadline);
    if (!result)
        return true;
    if (result == ETIMEDOUT)
        return false;
    __builtin_trap();
}

void ThreadCondition::signal()
{
    trapOnRuntimeError(xc_rt_cond_signal(&m_condition, 0));
}

void ThreadCondition::broadcast()
{
    trapOnRuntimeError(xc_rt_cond_signal(&m_condition, 1));
}

void threadSpecificKeyCreate(ThreadSpecificKey* key, void (*destructor)(void*))
{
    if (!key)
        __builtin_trap();
    unsigned long runtimeKey = 0;
    trapOnRuntimeError(xc_rt_tls_create(&runtimeKey, destructor));
    *key = runtimeKey;
}

void threadSpecificKeyDelete(ThreadSpecificKey key)
{
    trapOnRuntimeError(xc_rt_tls_delete(key));
}

void threadSpecificSet(ThreadSpecificKey key, void* value)
{
    trapOnRuntimeError(xc_rt_tls_set(key, value));
}

void* threadSpecificGet(ThreadSpecificKey key)
{
    return xc_rt_tls_get(key);
}

} // namespace WTF
