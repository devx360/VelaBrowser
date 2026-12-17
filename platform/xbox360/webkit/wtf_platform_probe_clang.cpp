#include "wtf_platform_probe.h"

/*
 * Xbox 360 user code keeps its per-thread processor control region in r13.
 * The first fields below are deliberately treated as a capability probe, not
 * as a permanent ABI contract.  Device validation is required before WTF's
 * StackBounds implementation is allowed to depend on them.
 *
 * The field ordering is corroborated by public Xbox 360 emulator research;
 * the probe also performs strict sanity checks before reporting success.
 */
extern "C" int xc_wtf_probe_stack(xc_wtf_stack_info* out_info)
{
    if (!out_info)
        return 0;

    unsigned long stack_pointer = 0;
    unsigned long pcr_pointer = 0;
    __asm__ volatile("mr %0, 1" : "=r"(stack_pointer));
    __asm__ volatile("mr %0, 13" : "=r"(pcr_pointer));

    out_info->stack_pointer = stack_pointer;
    out_info->pcr_pointer = pcr_pointer;
    out_info->pcr_self = 0;
    out_info->current_thread = 0;
    out_info->stack_base = 0;
    out_info->stack_limit = 0;

    /* r13 should always be a naturally aligned mapped PCR for an Xbox thread. */
    if (!pcr_pointer || (pcr_pointer & 3u))
        return 0;

    /*
     * Xbox 360 KPCR layout used by title code (r13):
     *   +0x30 PCR self pointer
     *   +0x70 current stack base (high address)
     *   +0x74 current stack limit/end (low address)
     *   +0x100 current KTHREAD pointer
     *
     * Keep the accesses byte-offset based so the probe does not accidentally
     * depend on a host/compiler struct packing choice.  These offsets are
     * still device-gated below before they can become a WTF ABI assumption.
     */
    volatile const unsigned char* pcr = reinterpret_cast<volatile const unsigned char*>(pcr_pointer);
    out_info->pcr_self = *reinterpret_cast<volatile const unsigned long*>(pcr + 0x30);
    out_info->stack_base = *reinterpret_cast<volatile const unsigned long*>(pcr + 0x70);
    out_info->stack_limit = *reinterpret_cast<volatile const unsigned long*>(pcr + 0x74);
    out_info->current_thread = *reinterpret_cast<volatile const unsigned long*>(pcr + 0x100);

    const unsigned long base = out_info->stack_base;
    const unsigned long limit = out_info->stack_limit;
    const unsigned long span = base - limit;

    /*
     * Retail title testing showed the +0x30 self slot is zero even though the
     * stack fields and current-thread slot are valid.  Treat it as diagnostic
     * only: WTF StackBounds needs base/limit, not a KPCR self pointer.
     *
     * Require independent invariants instead: a live current-thread pointer,
     * a down-growing stack containing r1, sensible size, and the 64 KiB
     * alignment observed/required by the Xbox title stack model.
     */
    if (!out_info->current_thread || (out_info->current_thread & 3u))
        return 0;
    if (base <= limit)
        return 0;
    if (stack_pointer < limit || stack_pointer > base)
        return 0;
    if (span < 64u * 1024u || span > 16u * 1024u * 1024u)
        return 0;
    if ((base & 0xffffu) || (limit & 0xffffu) || (span & 0xffffu))
        return 0;
    return 1;
}
