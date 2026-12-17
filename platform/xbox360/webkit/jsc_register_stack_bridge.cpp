// Genuine upstream JSC::Register slots on genuine upstream WTF::PageReservation.
// This validates the physical register-stack representation used by CLoopStack.
// It is NOT an invocation of CLoopStack, LLInt, or a JavaScript evaluator.
#include "jsc_register_stack_bridge.h"
#include <JavaScriptCore/Register.h>
#include <JavaScriptCore/JSCJSValue.h>
#include <wtf/PageReservation.h>
#include <bit>
#include <new>
#include <stdint.h>
#include <type_traits>

#if !OS(XBOX360) || OS(WINDOWS) || !CPU(PPC) || !CPU(BIG_ENDIAN) || CPU(ADDRESS64)
#error JSC Register test requires the real Xbox PPC32 big-endian platform
#endif
#if !ENABLE(C_LOOP) || ENABLE(JIT) || ENABLE(WEBASSEMBLY) || !USE(JSVALUE32_64)
#error JSC Register test requires 32_64 tagged JSValues and CLoop without JIT
#endif
static_assert(sizeof(void*) == 4);
static_assert(sizeof(JSC::JSValue) == 8);
static_assert(sizeof(JSC::EncodedJSValue) == 8);
static_assert(sizeof(JSC::Register) == 8);
static_assert(alignof(JSC::Register) <= 8);
static_assert(std::is_trivially_copyable_v<JSC::Register>);
static_assert(std::is_trivially_destructible_v<JSC::Register>);

namespace {

bool allZero(volatile const unsigned char* p, unsigned n)
{
    for (unsigned i = 0; i < n; ++i) {
        if (p[i])
            return false;
    }
    return true;
}

// Construct each real Register object by copying a bit-cast of an encoded
// upstream JSValue. Using placement construction avoids relying on object
// lifetime starting automatically in VirtualAlloc memory.
void putRegister(JSC::Register* p, JSC::JSValue value)
{
    const JSC::EncodedJSValue encoded = JSC::JSValue::encode(value);
    JSC::Register initial = std::bit_cast<JSC::Register>(encoded);
    ::new (static_cast<void*>(p)) JSC::Register(initial);
}

JSC::JSValue getRegister(const JSC::Register* p)
{
    return JSC::JSValue::decode(std::bit_cast<JSC::EncodedJSValue>(*p));
}

} // namespace

extern "C" int xc_jsc_register_stack_test(xc_jsc_register_stack_result* out)
{
    if (!out)
        return 0;
    *out = { };
    out->register_bytes = sizeof(JSC::Register);
    out->value_bytes = sizeof(JSC::JSValue);
    out->page_bytes = static_cast<unsigned long>(WTF::pageSize());

    const size_t page = WTF::pageSize();
    // A JSC CLoopStack reserves a contiguous region and commits it from its
    // highest address downward. Keep this test below the Xbox 64KiB granularity
    // restrictions on partial release; each PageReservation is freed whole.
    const size_t capacity = 256u * 1024u;
    const size_t chunk = 16u * 1024u;
    out->capacity_bytes = static_cast<unsigned long>(capacity);
    if (!page || chunk % page || capacity % page || chunk % sizeof(JSC::Register))
        return 0;

    WTF::PageReservation reservation = WTF::PageReservation::tryReserve(capacity);
    if (!reservation)
        return 0;
    auto* base = static_cast<unsigned char*>(reservation.base());
    out->reserved_only_ok = reservation.size() == capacity && !reservation.committed();
    if (!out->reserved_only_ok) {
        reservation.deallocate();
        return 0;
    }

    auto* highBytes = base + capacity;
    auto* topChunk = highBytes - chunk;
    auto* nextChunk = topChunk - chunk;
    reservation.commit(topChunk, chunk);
    out->initial_committed = static_cast<unsigned long>(reservation.committed());
    auto* firstTop = reinterpret_cast<JSC::Register*>(highBytes);
    auto* firstBottom = reinterpret_cast<JSC::Register*>(topChunk);

    // Every test operates inside committed memory, never the reserved-only
    // pages below firstBottom. A downward stack uses negative displacements.
    out->backward_growth_ok = out->initial_committed == chunk
        && reinterpret_cast<uintptr_t>(firstTop) - reinterpret_cast<uintptr_t>(firstBottom) == chunk
        && !(reinterpret_cast<uintptr_t>(firstBottom) & (alignof(JSC::Register) - 1));

    // Write 1,024 individual live Register objects into a real committed
    // CLoop-like stack span, then verify decoding in reverse order.
    const unsigned count = 1024;
    auto* slots = firstTop - count;
    bool intsOK = out->backward_growth_ok;
    for (unsigned i = 0; i < count && intsOK; ++i)
        putRegister(&slots[i], JSC::JSValue(static_cast<int32_t>(i) - 511));
    for (unsigned i = count; i-- > 0 && intsOK; ) {
        JSC::JSValue value = getRegister(&slots[i]);
        intsOK = value.isInt32() && value.asInt32() == static_cast<int32_t>(i) - 511;
    }
    out->int_registers_ok = intsOK;

    // Distinct JSC value kinds occupy genuine Register slots, not a homegrown
    // cell layout. The paired encode/decode test catches PPCBE tag/payload
    // orientation mistakes inside an 8-byte slot.
    putRegister(&slots[0], JSC::JSValue(JSC::JSValue::JSTrue));
    putRegister(&slots[1], JSC::JSValue(JSC::JSValue::JSFalse));
    putRegister(&slots[2], JSC::JSValue(JSC::JSValue::JSNull));
    putRegister(&slots[3], JSC::JSValue(JSC::JSValue::JSUndefined));
    putRegister(&slots[4], JSC::JSValue(JSC::JSValue::EncodeAsDouble, 3.5));
    putRegister(&slots[5], JSC::JSValue(-321));
    out->scalar_registers_ok = getRegister(&slots[0]).isTrue()
        && getRegister(&slots[1]).isFalse()
        && getRegister(&slots[2]).isNull()
        && getRegister(&slots[3]).isUndefined()
        && getRegister(&slots[4]).isDouble()
        && getRegister(&slots[4]).asDouble() == 3.5
        && getRegister(&slots[5]).isInt32()
        && getRegister(&slots[5]).asInt32() == -321;
    out->encoded_roundtrip_ok = std::bit_cast<JSC::EncodedJSValue>(slots[5])
        == JSC::JSValue::encode(JSC::JSValue(-321));

    for (unsigned i = 0; i < count; ++i)
        slots[i].~Register();

    reservation.commit(nextChunk, chunk);
    out->expanded_committed = static_cast<unsigned long>(reservation.committed());
    out->stack_boundaries_ok = out->expanded_committed == 2 * chunk
        && reinterpret_cast<uintptr_t>(nextChunk) >= reinterpret_cast<uintptr_t>(base)
        && reinterpret_cast<uintptr_t>(highBytes) - reinterpret_cast<uintptr_t>(nextChunk) == 2 * chunk;

    // Verify both growth and decommit/recommit semantics on a lower stack
    // segment. Do not access a page while it is decommitted.
    volatile unsigned char* lower = nextChunk;
    bool zeroBefore = allZero(lower, 128);
    for (unsigned i = 0; i < 128; ++i)
        lower[i] = static_cast<unsigned char>(i * 17u + 3u);
    reservation.decommit(nextChunk, chunk);
    reservation.commit(nextChunk, chunk);
    out->shrink_recommit_zero_ok = zeroBefore && allZero(lower, 128)
        && reservation.committed() == 2 * chunk;

    reservation.decommit(nextChunk, chunk);
    reservation.decommit(topChunk, chunk);
    reservation.deallocate();

    return out->register_bytes == 8 && out->value_bytes == 8
        && out->reserved_only_ok && out->backward_growth_ok
        && out->int_registers_ok && out->scalar_registers_ok
        && out->encoded_roundtrip_ok && out->stack_boundaries_ok
        && out->shrink_recommit_zero_ok;
}
