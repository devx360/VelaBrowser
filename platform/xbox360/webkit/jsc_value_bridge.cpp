// Uses *unmodified* WPE WebKit 2.54.0 JavaScriptCore value implementation.
// This is a value-representation test, NOT a JS parser or evaluator test.
#include "jsc_value_bridge.h"
#include <JavaScriptCore/JSCJSValue.h>
#include <JavaScriptCore/EncodedValueDescriptor.h>
#include <JavaScriptCore/PureNaN.h>
#include <stddef.h>

#if !OS(XBOX360) || OS(WINDOWS)
#error JSC value gate must select the real Xbox platform backend
#endif
#if !CPU(PPC) || !CPU(BIG_ENDIAN) || CPU(ADDRESS64)
#error JSC value gate expects PPC32 big-endian
#endif
#if !USE(JSVALUE32_64) || USE(JSVALUE64)
#error JSC value gate requires 32_64 tag/payload JSValues
#endif
#if !ENABLE(C_LOOP) || ENABLE(JIT) || ENABLE(WEBASSEMBLY)
#error JSC value gate must use CLoop without JIT/WebAssembly
#endif
static_assert(sizeof(void*) == 4, "Xbox PPC pointers must be 32 bit");
static_assert(sizeof(JSC::EncodedJSValue) == 8, "JSC encoded values must be 64 bit");
static_assert(sizeof(JSC::EncodedValueDescriptor) == 8, "JSC union must be 8 bytes");
static_assert(sizeof(JSC::JSValue) == 8, "JSC boxed values must be 8 bytes");
static_assert(offsetof(JSC::EncodedValueDescriptor, asBits.tag) == 0, "PPC32 BE tag must be at byte offset zero");
static_assert(offsetof(JSC::EncodedValueDescriptor, asBits.payload) == 4, "PPC32 BE payload must be at byte offset four");

extern "C" int xc_jsc_value_test(xc_jsc_value_result* out)
{
    if (!out)
        return 0;
    *out = { };
    out->encoded_size = sizeof(JSC::EncodedJSValue);
    out->descriptor_size = sizeof(JSC::EncodedValueDescriptor);
    out->value_size = sizeof(JSC::JSValue);
    out->tag_offset = offsetof(JSC::EncodedValueDescriptor, asBits.tag);
    out->payload_offset = offsetof(JSC::EncodedValueDescriptor, asBits.payload);

    JSC::EncodedValueDescriptor layout { };
    layout.asBits.tag = 0x11223344;
    layout.asBits.payload = 0x55667788;
    volatile const unsigned char* raw = reinterpret_cast<volatile const unsigned char*>(&layout);
    out->endian_bytes_ok = raw[0] == 0x11 && raw[1] == 0x22 && raw[2] == 0x33 && raw[3] == 0x44
        && raw[4] == 0x55 && raw[5] == 0x66 && raw[6] == 0x77 && raw[7] == 0x88;

    JSC::JSValue integer(42);
    out->int32_ok = integer.isInt32() && integer.asInt32() == 42 && integer.tag() == JSC::JSValue::Int32Tag;
    JSC::JSValue negative(-2147483647);
    out->negative_int32_ok = negative.isInt32() && negative.asInt32() == -2147483647;
    JSC::JSValue roundTrip = JSC::JSValue::decode(JSC::JSValue::encode(integer));
    out->encoded_int32_ok = roundTrip.isInt32() && roundTrip.asInt32() == 42
        && JSC::JSValue::encode(roundTrip) == JSC::JSValue::encode(integer);

    JSC::JSValue yes(JSC::JSValue::JSTrue);
    JSC::JSValue no(JSC::JSValue::JSFalse);
    out->boolean_ok = yes.isBoolean() && yes.isTrue() && yes.asBoolean()
        && no.isBoolean() && no.isFalse() && !no.asBoolean();

    JSC::JSValue nil(JSC::JSValue::JSNull);
    JSC::JSValue missing(JSC::JSValue::JSUndefined);
    out->null_undefined_ok = nil.isNull() && !nil.isUndefined()
        && missing.isUndefined() && !missing.isNull();

    JSC::JSValue doubleValue(JSC::JSValue::EncodeAsDouble, 2.5);
    JSC::JSValue decodedDouble = JSC::JSValue::decode(JSC::JSValue::encode(doubleValue));
    out->double_ok = doubleValue.isDouble() && decodedDouble.isDouble()
        && doubleValue.asDouble() == 2.5 && decodedDouble.asDouble() == 2.5;

    JSC::JSValue minusZero(JSC::JSValue::EncodeAsDouble, -0.0);
    // IEEE-754 +0.0 and -0.0 compare equal but must keep distinct bit patterns.
    JSC::JSValue plusZero(JSC::JSValue::EncodeAsDouble, 0.0);
    out->negative_zero_ok = minusZero.isDouble() && plusZero.isDouble() && minusZero.asDouble() == 0.0
        && JSC::JSValue::encode(minusZero) != JSC::JSValue::encode(plusZero);

    const double pure = JSC::purifyNaN(JSC::ImpureNaN);
    JSC::JSValue nan(JSC::JSValue::EncodeAsDouble, pure);
    out->nan_purification_ok = !JSC::isImpureNaN(pure) && nan.isDouble()
        && nan.asDouble() != nan.asDouble();

    return out->endian_bytes_ok && out->int32_ok && out->negative_int32_ok
        && out->encoded_int32_ok && out->boolean_ok && out->null_undefined_ok
        && out->double_ok && out->negative_zero_ok && out->nan_purification_ok;
}
