#include <wtf/CPUTime.h>
#include <wtf/Language.h>
#include <wtf/MemoryFootprint.h>
#include <wtf/WTFConfig.h>
#include <wtf/threads/Signals.h>
#include "locale_api.h"
#include "process_api.h"

namespace WTF {
// The no-JIT interpreter uses polling traps, not POSIX signal handlers.
// Preserve the upstream configuration lifecycle and reject any attempt to
// finalize a configuration that actually requires native signal delivery.
void SignalHandlers::initialize()
{
    auto& handlers = g_wtfConfig.signalHandlers;
    RELEASE_ASSERT(handlers.initState == InitState::Uninitialized);
    handlers.initState = InitState::Initializing;
}
void SignalHandlers::finalize()
{
    Config::AssertNotFrozenScope scope;
    auto& handlers = g_wtfConfig.signalHandlers;
    RELEASE_ASSERT(handlers.initState == InitState::Initializing);
    for (auto count : handlers.numberOfHandlers)
        RELEASE_ASSERT(!count);
    handlers.initState = InitState::Finalized;
}
const char* currentTextBreakLocaleID() { return xc_runtime_default_locale(); }
const char* currentSearchLocaleID() { return xc_runtime_default_locale(); }

size_t memoryFootprint()
{
    // Conservative usage of the pool reported by XDK, including reservations
    // outside the JS heap. This is not precise per-title/per-component RSS.
    unsigned long total, available;
    xc_runtime_physical_memory(&total, &available);
    RELEASE_ASSERT(total && available <= total);
    return static_cast<size_t>(total - available);
}
// Xbox exposes thread CPU time; no aggregate title CPU counter is supplied.
std::optional<CPUTime> CPUTime::get() { return std::nullopt; }
Seconds CPUTime::forCurrentThread()
{
    long long nanoseconds;
    RELEASE_ASSERT(xc_runtime_thread_cpu_ns(&nanoseconds));
    return Seconds::fromNanoseconds(nanoseconds);
}
Vector<String> platformUserPreferredLanguages(ShouldMinimizeLanguages)
{
    Vector<String> languages;
    languages.append(makeStringByReplacingAll(String::fromLatin1(xc_runtime_default_locale()), '_', '-'));
    return languages;
}
}
