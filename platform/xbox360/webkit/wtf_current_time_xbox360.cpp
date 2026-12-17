#include <wtf/WallTime.h>
#include <wtf/MonotonicTime.h>
#include <wtf/ApproximateTime.h>
#include <wtf/ContinuousTime.h>
#include <wtf/ContinuousApproximateTime.h>
#include <wtf/UnbarrieredMonotonicTime.h>
#include <wtf/Int128.h>

extern "C" long long xc_runtime_clock_ns(int steady);

namespace WTF {
Int128 currentTimeInNanoseconds() { return xc_runtime_clock_ns(0); }
WallTime WallTime::now() { return fromRawSeconds(xc_runtime_clock_ns(0) / 1.0e9); }
MonotonicTime MonotonicTime::now() { return fromRawSeconds(xc_runtime_clock_ns(1) / 1.0e9); }
ApproximateTime ApproximateTime::now() { return fromRawSeconds(xc_runtime_clock_ns(1) / 1.0e9); }
ContinuousTime ContinuousTime::now() { return fromRawSeconds(xc_runtime_clock_ns(1) / 1.0e9); }
ContinuousApproximateTime ContinuousApproximateTime::now() { return fromRawSeconds(xc_runtime_clock_ns(1) / 1.0e9); }
#if !USE(HARDWARE_UNBARRIERED_MONOTONIC_TIME)
UnbarrieredMonotonicTime UnbarrieredMonotonicTime::now() { return UnbarrieredMonotonicTime(xc_runtime_clock_ns(1) / 1.0e9); }
#endif
}
