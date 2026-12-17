#include "wtf_upstream_bridge.h"
#include <wtf/StackBounds.h>

namespace WTF {
/* StackBounds intentionally grants Thread private access.  This tiny test-only
 * definition lets the device smoke test exercise the same private entry point
 * used by the real WTF::Thread implementation without pulling all of Threading
 * into the first upstream gate. */
class Thread {
public:
    static StackBounds xbox360SmokeTestCurrentStackBounds()
    {
        return StackBounds::currentThreadStackBounds();
    }
};
}

extern "C" int xc_wtf_upstream_stack_bounds(xc_wtf_upstream_stack_info* out_info)
{
    if (!out_info)
        return 0;

    unsigned long stackPointer = 0;
    __asm__ volatile("mr %0, 1" : "=r"(stackPointer));

    WTF::StackBounds bounds = WTF::Thread::xbox360SmokeTestCurrentStackBounds();
    if (bounds.isEmpty())
        return 0;

    out_info->stack_pointer = stackPointer;
    out_info->origin = reinterpret_cast<unsigned long>(bounds.origin());
    out_info->end = reinterpret_cast<unsigned long>(bounds.end());
    out_info->size = static_cast<unsigned long>(bounds.size());
    out_info->contains_stack_pointer = bounds.contains(reinterpret_cast<void*>(stackPointer)) ? 1u : 0u;

    return out_info->origin > out_info->end
        && out_info->size == out_info->origin - out_info->end
        && out_info->contains_stack_pointer;
}
