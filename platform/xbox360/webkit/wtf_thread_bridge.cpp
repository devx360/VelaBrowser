#include "wtf_thread_bridge.h"
#include "thread_api.h"
#include "wtf_upstream_bridge.h"
#include <wtf/ThreadingPrimitives.h>

#if !OS(XBOX360)
#error "WTF thread gate must compile as OS(XBOX360)"
#endif
#if OS(WINDOWS)
#error "Xbox 360 must not use desktop Windows WTF threading"
#endif

namespace {

struct SharedState {
    WTF::Mutex mutex;
    WTF::ThreadCondition condition;
    WTF::ThreadSpecificKey tlsKey { WTF::InvalidThreadSpecificKey };
    unsigned long ready { 0 };
    unsigned long counter { 0 };
    unsigned long tlsDestructors { 0 };
    bool go { false };
};

struct WorkerState {
    SharedState* shared { nullptr };
    unsigned long failures { 0 };
};

static void tlsDestructor(void* value)
{
    auto* shared = static_cast<SharedState*>(value);
    if (!shared)
        return;
    shared->mutex.lock();
    ++shared->tlsDestructors;
    shared->mutex.unlock();
}

static void* workerMain(void* opaque)
{
    auto* worker = static_cast<WorkerState*>(opaque);
    SharedState& shared = *worker->shared;

    WTF::threadSpecificSet(shared.tlsKey, &shared);
    if (WTF::threadSpecificGet(shared.tlsKey) != &shared)
        ++worker->failures;

    shared.mutex.lock();
    ++shared.ready;
    shared.condition.signal();
    while (!shared.go)
        shared.condition.wait(shared.mutex);
    shared.mutex.unlock();

    for (unsigned i = 0; i < 5000; ++i) {
        shared.mutex.lock();
        ++shared.counter;
        shared.mutex.unlock();
    }

    if (WTF::threadSpecificGet(shared.tlsKey) != &shared)
        ++worker->failures;
    return nullptr;
}

struct TryLockState {
    WTF::Mutex* mutex { nullptr };
    unsigned long wasBusy { 0 };
};

static void* tryLockWorker(void* opaque)
{
    auto* state = static_cast<TryLockState*>(opaque);
    if (!state->mutex->tryLock())
        state->wasBusy = 1;
    else
        state->mutex->unlock();
    return nullptr;
}

} // namespace

extern "C" int xc_wtf_thread_primitives_test(xc_wtf_thread_result* outResult)
{
    if (!outResult)
        return 0;

    *outResult = { };
    SharedState shared;
    WTF::threadSpecificKeyCreate(&shared.tlsKey, tlsDestructor);

    constexpr unsigned workerCount = 4;
    WorkerState workers[workerCount];
    xc_rt_thread threads[workerCount] = { };

    unsigned createdWorkers = 0;
    shared.mutex.lock();
    for (unsigned i = 0; i < workerCount; ++i) {
        workers[i].shared = &shared;
        if (xc_rt_thread_create_with_stack(&threads[i], workerMain, &workers[i], 256u * 1024u)) {
            ++workers[i].failures;
            continue;
        }
        ++createdWorkers;
    }
    while (shared.ready < createdWorkers)
        shared.condition.wait(shared.mutex);
    shared.go = true;
    shared.condition.broadcast();
    shared.mutex.unlock();

    for (unsigned i = 0; i < workerCount; ++i) {
        if (threads[i].handle && xc_rt_thread_join(&threads[i]))
            ++workers[i].failures;
    }

    unsigned long workerFailures = 0;
    for (unsigned i = 0; i < workerCount; ++i)
        workerFailures += workers[i].failures;

    // Verify that tryLock observes contention through the WTF API.
    TryLockState tryState { &shared.mutex, 0 };
    xc_rt_thread contender = { };
    shared.mutex.lock();
    if (xc_rt_thread_create_with_stack(&contender, tryLockWorker, &tryState, 256u * 1024u))
        ++workerFailures;
    else if (xc_rt_thread_join(&contender))
        ++workerFailures;
    // Same-thread tryLock must also report busy: the backing XDK
    // CRITICAL_SECTION is recursive, but WTF::Mutex is intentionally not.
    const bool sameThreadBusy = !shared.mutex.tryLock();
    shared.mutex.unlock();

    shared.mutex.lock();
    const bool expiredTimedWait = !shared.condition.timedWait(shared.mutex, WallTime::fromRawSeconds(0));
    shared.mutex.unlock();

    xc_wtf_upstream_stack_info bounds = { };
    const bool stackBoundsOK = xc_wtf_upstream_stack_bounds(&bounds) != 0;

    outResult->mutex_counter = shared.counter;
    outResult->tls_destructors = shared.tlsDestructors;
    outResult->workers_ready = shared.ready;
    outResult->worker_failures = workerFailures;
    outResult->trylock_busy = (tryState.wasBusy && sameThreadBusy) ? 1u : 0u;
    outResult->expired_timed_wait = expiredTimedWait ? 1u : 0u;
    outResult->stack_bounds_ok = stackBoundsOK ? 1u : 0u;

    WTF::threadSpecificKeyDelete(shared.tlsKey);

    return shared.counter == workerCount * 5000u
        && createdWorkers == workerCount
        && shared.ready == workerCount
        && shared.tlsDestructors == workerCount
        && !workerFailures
        && outResult->trylock_busy
        && outResult->expired_timed_wait
        && outResult->stack_bounds_ok;
}
