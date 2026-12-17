// Xbox thread lifecycle adapter. Native handles and TLS are owned by thread_api.
#include <wtf/Threading.h>
#include <wtf/Locker.h>
#include "thread_api.h"

namespace WTF {

Thread::~Thread()
{
    if (m_handle.handle) {
        xc_rt_thread native { m_handle.handle, m_handle.id };
        RELEASE_ASSERT(!xc_rt_thread_detach(&native));
    }
}

void Thread::initializePlatformThreading() { }
void Thread::initializeCurrentThreadInternal(const char*) { }
void Thread::initializeCurrentThreadEvenIfNonWTFCreated() { }

bool Thread::establishHandle(NewThreadContext& context, StackAllocationSpecification spec, QOS, SchedulingPolicy policy)
{
    // Caller-owned stack addresses and realtime scheduling need a separate backend.
    if (spec.kind() == StackAllocationSpecification::Kind::SizeAndLocation || policy == SchedulingPolicy::Realtime)
        return false;
    unsigned long bytes = spec.kind() == StackAllocationSpecification::Kind::SizeOnly ? spec.sizeBytes() : 1024u * 1024u;
    xc_rt_thread native { };
    int result = xc_rt_thread_create_with_stack(&native, [](void* opaque) -> void* {
        Thread::entryPoint(static_cast<NewThreadContext*>(opaque));
        return nullptr;
    }, &context, bytes);
    if (result)
        return false;
    establishPlatformSpecificHandle({ native.handle, native.id }, native.id);
    return true;
}

void Thread::establishPlatformSpecificHandle(PlatformThreadHandle handle, ThreadIdentifier id)
{
    Locker locker { m_mutex };
    m_handle = handle;
    m_handle.id = id;
}

int Thread::waitForCompletion()
{
    xc_rt_thread native;
    {
        Locker locker { m_mutex };
        native = { m_handle.handle, m_handle.id };
    }
    int result = xc_rt_thread_join(&native);
    if (!result) {
        Locker locker { m_mutex };
        m_handle.handle = nullptr;
        if (!hasExited())
            didJoin();
    }
    return result;
}

void Thread::detach()
{
    Locker locker { m_mutex };
    xc_rt_thread native { m_handle.handle, m_handle.id };
    RELEASE_ASSERT(!xc_rt_thread_detach(&native));
    m_handle.handle = nullptr;
    if (!hasExited())
        didBecomeDetached();
}

void Thread::initializeTLSKey() { threadSpecificKeyCreate(&s_key, destructTLS); }

Thread& Thread::initializeTLS(Ref<Thread>&& thread)
{
    Thread& owned = thread.leakRef();
    threadSpecificSet(s_key, &owned);
    return owned;
}

Thread& Thread::initializeCurrentTLS()
{
    WTF::initialize();
    auto thread = adoptRef(*new Thread(SchedulingPolicy::Other));
    const auto id = xc_rt_thread_id();
    thread->establishPlatformSpecificHandle({ nullptr, id }, id);
    thread->initializeInThread();
    return initializeTLS(WTF::move(thread));
}

void Thread::destructTLS(void* opaque)
{
    auto* thread = static_cast<Thread*>(opaque);
    if (thread->m_isDestroyedOnce) {
        thread->didExit();
        thread->deref();
    } else {
        thread->m_isDestroyedOnce = true;
        threadSpecificSet(s_key, thread);
        thread->m_clientData = nullptr;
    }
}

// The first evaluation target has one JS mutator. Never silently omit another
// thread's GC roots: unsupported cross-thread stack capture must fail closed.
Expected<void, Thread::PlatformSuspendError> Thread::suspend(const ThreadSuspendLocker&)
{
    RELEASE_ASSERT_WITH_MESSAGE(false, "Xbox cross-thread GC capture is not implemented");
    __builtin_trap();
}
void Thread::resume(const ThreadSuspendLocker&) { __builtin_trap(); }
size_t Thread::getRegisters(const ThreadSuspendLocker&, PlatformRegisters&) { __builtin_trap(); }

void Thread::yield() { xc_rt_yield(); }

} // namespace WTF
