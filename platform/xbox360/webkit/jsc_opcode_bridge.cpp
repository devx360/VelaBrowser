// Real WebKit 2.54.0 JSC Opcode.h and Instruction.h, backed by the unmodified
// Bytecodes.h output of upstream JavaScriptCore/generator/main.rb.
// This decodes opcodes; it does NOT execute LLInt or JavaScript.
#include "jsc_opcode_bridge.h"
#include <JavaScriptCore/Instruction.h>
#include <stdint.h>
#include <stddef.h>

#if !OS(XBOX360) || OS(WINDOWS) || !CPU(PPC) || !CPU(BIG_ENDIAN) || CPU(ADDRESS64)
#error JSC opcode gate requires Xbox 360 PPC32 big-endian
#endif
#if !ENABLE(C_LOOP) || ENABLE(JIT) || ENABLE(WEBASSEMBLY) || !USE(JSVALUE32_64)
#error JSC opcode gate must use 32_64 JSValue, CLoop enabled and JIT disabled
#endif

static_assert(sizeof(void*) == 4, "PPC32 pointers");
static_assert(sizeof(JSC::JSInstruction) == 1, "Byte-precise upstream bytecode layout");
static_assert(NUMBER_OF_BYTECODE_IDS < 255, "JSC bytecode IDs must fit one byte");
static_assert(JSC::op_add < NUMBER_OF_BYTECODE_IDS);
static_assert(JSC::op_wide16 < NUMBER_OF_BYTECODE_IDS);
static_assert(JSC::op_wide32 < NUMBER_OF_BYTECODE_IDS);

// Equivalent to the upstream Opcode.cpp table initializers. Do not reassign
// opcode IDs or lengths: derive both strictly from the Ruby-generated macros.
namespace JSC {
const unsigned opcodeLengths[] = {
#define XC_OPCODE_LENGTH(opcode, length) length,
    FOR_EACH_OPCODE_ID(XC_OPCODE_LENGTH)
#undef XC_OPCODE_LENGTH
};
const ASCIILiteral opcodeNames[] = {
#define XC_OPCODE_NAME(opcode, length) #opcode ## _s,
    FOR_EACH_OPCODE_ID(XC_OPCODE_NAME)
#undef XC_OPCODE_NAME
};
}

namespace {

bool asciiEqual(const char* a, const char* b)
{
    if (!a || !b)
        return false;
    while (*a && *b) {
        if (*a++ != *b++)
            return false;
    }
    return *a == *b;
}

const JSC::JSInstruction* instructionAt(const uint8_t* bytes)
{
    return reinterpret_cast<const JSC::JSInstruction*>(bytes);
}

} // namespace

extern "C" int xc_jsc_opcode_test(xc_jsc_opcode_result* out)
{
    if (!out)
        return 0;
    *out = { };
    out->bytecode_ids = NUMBER_OF_BYTECODE_IDS;
    out->total_opcode_ids = JSC::numOpcodeIDs;
    out->add_opcode_id = JSC::op_add;
    out->add_operands = JSC::op_add_length;
    out->instruction_byte_size = sizeof(JSC::JSInstruction);
    // ENABLE() and USE() expand to preprocessor `defined` expressions and
    // must never appear in compiled C++. The #if gate above rejects any
    // non-CLoop/JIT/WebAssembly/JSValue32_64 configuration at compile time.
    out->cloop_no_jit_ok = 1u;
    out->opcode_id_ok = JSC::op_add < NUMBER_OF_BYTECODE_IDS
        && JSC::op_wide16 < NUMBER_OF_BYTECODE_IDS
        && JSC::op_wide32 < NUMBER_OF_BYTECODE_IDS
        && JSC::opcodeLengths[JSC::op_add] == static_cast<unsigned>(JSC::op_add_length)
        && JSC::numOpcodeIDs > NUMBER_OF_BYTECODE_IDS;

    // Lengths are expressed in operand slots; narrow=1 byte/slot, wide16=2,
    // wide32=4. Opcode IDs remain one byte, even for the prefixed forms.
    uint8_t narrow[1 + JSC::op_add_length] = { static_cast<uint8_t>(JSC::op_add) };
    uint8_t wide16[2 + 2 * JSC::op_add_length] = {
        static_cast<uint8_t>(JSC::op_wide16), static_cast<uint8_t>(JSC::op_add)
    };
    uint8_t wide32[2 + 4 * JSC::op_add_length] = {
        static_cast<uint8_t>(JSC::op_wide32), static_cast<uint8_t>(JSC::op_add)
    };
    // The first operand has a deliberately recognizable big-endian pattern.
    wide16[2] = 0x12; wide16[3] = 0x34;
    wide32[2] = 0x12; wide32[3] = 0x34; wide32[4] = 0x56; wide32[5] = 0x78;

    const auto* narrowIns = instructionAt(narrow);
    const auto* wide16Ins = instructionAt(wide16);
    const auto* wide32Ins = instructionAt(wide32);
    out->narrow_decode_ok = narrowIns->opcodeID() == JSC::op_add
        && !narrowIns->isWide16() && !narrowIns->isWide32()
        && narrowIns->width() == JSC::OpcodeSize::Narrow
        && narrowIns->opcodeIDBytes() == 1
        && narrowIns->size() == sizeof(narrow);
    out->wide16_decode_ok = wide16Ins->opcodeID() == JSC::op_add
        && wide16Ins->isWide16() && !wide16Ins->isWide32()
        && wide16Ins->width() == JSC::OpcodeSize::Wide16
        && wide16Ins->opcodeIDBytes() == 1
        && wide16Ins->size() == sizeof(wide16)
        && (static_cast<unsigned>(wide16[2]) << 8 | wide16[3]) == 0x1234;
    out->wide32_decode_ok = wide32Ins->opcodeID() == JSC::op_add
        && !wide32Ins->isWide16() && wide32Ins->isWide32()
        && wide32Ins->width() == JSC::OpcodeSize::Wide32
        && wide32Ins->opcodeIDBytes() == 1
        && wide32Ins->size() == sizeof(wide32)
        && ((static_cast<uint32_t>(wide32[2]) << 24)
          | (static_cast<uint32_t>(wide32[3]) << 16)
          | (static_cast<uint32_t>(wide32[4]) << 8)
          | static_cast<uint32_t>(wide32[5])) == 0x12345678u;

    out->branch_classification_ok = JSC::isBranch(JSC::op_jmp)
        && JSC::isUnconditionalBranch(JSC::op_jmp)
        && JSC::isBranch(JSC::op_jtrue)
        && !JSC::isUnconditionalBranch(JSC::op_jtrue)
        && !JSC::isBranch(JSC::op_add);
    out->terminal_classification_ok = JSC::isTerminal(JSC::op_ret)
        && JSC::isTerminal(JSC::op_unreachable)
        && JSC::isThrow(JSC::op_throw)
        && !JSC::isTerminal(JSC::op_add);
    out->opcode_names_ok = asciiEqual(narrowIns->name().characters(), "op_add")
        && asciiEqual(JSC::opcodeNames[JSC::op_ret].characters(), "op_ret");

    // Traverse an actual mixed-width bytecode stream using the upstream
    // JSInstruction::size() and opcodeID() functions, not hard-coded strides.
    uint8_t stream[sizeof(narrow) + sizeof(wide16) + sizeof(wide32) + 2] = { };
    size_t position = 0;
    for (unsigned i = 0; i < sizeof(narrow); ++i)
        stream[position++] = narrow[i];
    for (unsigned i = 0; i < sizeof(wide16); ++i)
        stream[position++] = wide16[i];
    for (unsigned i = 0; i < sizeof(wide32); ++i)
        stream[position++] = wide32[i];
    stream[position++] = static_cast<uint8_t>(JSC::op_ret);
    // op_ret has one operand; its value is zero for this decoding test.
    stream[position++] = 0;
    size_t cursor = 0;
    bool valid = true;
    for (unsigned i = 0; i < 4 && valid; ++i) {
        const JSC::JSInstruction* ins = instructionAt(stream + cursor);
        const JSC::OpcodeID expected = i == 3 ? JSC::op_ret : JSC::op_add;
        size_t remaining = position - cursor;
        if (ins->opcodeID() != expected || ins->size() > remaining) {
            valid = false;
            break;
        }
        cursor += ins->size();
    }
    out->stream_walk_ok = valid && cursor == position;

    return out->cloop_no_jit_ok && out->opcode_id_ok
        && out->narrow_decode_ok && out->wide16_decode_ok && out->wide32_decode_ok
        && out->branch_classification_ok && out->terminal_classification_ok
        && out->opcode_names_ok && out->stream_walk_ok;
}
