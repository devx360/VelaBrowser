/*
 * Xbox 360 PPC32 Big-Endian Baseline Loop JIT Compiler for JavaScriptCore (WPE WebKit 2.54.0).
 * Emits native PowerISA 2.02 machine code into RWX memory (BadUpdate+XeUnshackle / RGH / Xenia)
 * with full dcbst/sync/icbi/isync cache synchronization and exact OSR/bailout to CLoop.
 */
#include "config.h"
#include "xbox_ppc32_jit.h"
#include "PPC32Assembler.h"

#include "BytecodeGenerator.h"
#include "BytecodeStructs.h"
#include "CallData.h"
#include "CallFrame.h"
#include "CodeBlock.h"
#include "Instruction.h"
#include "InstructionStream.h"
#include "JSArray.h"
#include "JSCInlines.h"
#include "JSGlobalObject.h"
#include "JSObject.h"
#include "JSValue.h"
#include "Opcode.h"

#include <stdint.h>
#include <string.h>
#include <vector>

using namespace JSC;
using namespace XcJit;

namespace {

/*
 * Primary 2 MB RWX JIT pool placed in a dedicated PE/XEX ".jit" (RWE) section
 * (zero-initialized BSS -> 0 bytes on disk, mapped inside XEX image space so both
 * real Xbox 360 modded kernels AND Xenia Canary's XexModule recompiler execute it),
 * with a 16 MB VirtualAlloc(PAGE_EXECUTE_READWRITE) overflow pool on real hardware.
 */
static uint8_t g_xexJitPool[2u * 1024u * 1024u] __attribute__((section(".jit"), aligned(64)));
static size_t g_xexJitUsed = 0;
static int g_xexJitReady = 0; /* 0 = untested, 1 = writable+exec, -1 = fallback to VirtualAlloc */

static constexpr unsigned long kJitPoolBytes = 16u * 1024u * 1024u;
static uint8_t* g_jitPool = nullptr;
static size_t g_jitPoolUsed = 0;

static unsigned g_statCompiled = 0;
static unsigned g_statExecs = 0;
static unsigned g_statBailouts = 0;

static void* allocExecCode(size_t bytes)
{
    size_t aligned = (bytes + 15u) & ~static_cast<size_t>(15u);
    if (g_xexJitReady == 0) {
        /* Best-effort VirtualProtect(RWX); .jit is already linked /SECTION:.jit,RWE */
        (void)xc_rt_vm_protect_rwx(g_xexJitPool, static_cast<unsigned long>(sizeof(g_xexJitPool)));
        g_xexJitReady = 1;
    }
    if (g_xexJitUsed + aligned <= sizeof(g_xexJitPool)) {
        void* p = g_xexJitPool + g_xexJitUsed;
        g_xexJitUsed += aligned;
        return p;
    }
    if (!g_jitPool) {
        g_jitPool = static_cast<uint8_t*>(xc_rt_vm_alloc_rwx(kJitPoolBytes));
        g_jitPoolUsed = 0;
    }
    if (!g_jitPool || g_jitPoolUsed + aligned > kJitPoolBytes)
        return nullptr;
    void* p = g_jitPool + g_jitPoolUsed;
    g_jitPoolUsed += aligned;
    return p;
}

/*
 * Native PPC32BE JIT function signature:
 *   r3 = CallFrame* cfr
 *   r4 = const void* constBase (CodeBlock::constantRegisters().data())
 *   r5 = VM* vm
 * Returns in r3: next bytecode offset (uint32_t) where CLoop resumes.
 */
typedef uint32_t (*Ppc32LoopFn)(void* cfr, const void* constBase, void* vm);

/* Callee-saved register assignments inside JITted loops:
 *   r30 = cfr (CallFrame*)
 *   r29 = constBase
 *   r28 = vm
 *   r27 = Int32Tag (0xFFFFFFFF = -1)
 *   r26 = BooleanTag (0xFFFFFFFE = -2)
 *   r25 = LowestTag (0xFFFFFFF9 = -7; unsigned tag < r25 means IEEE-754 Double!)
 *   r24 = loop iteration budget (500000; prevents infinite JS loops from hanging console)
 */
static constexpr GPR kRegCfr = r30;
static constexpr GPR kRegConst = r29;
static constexpr GPR kRegVm = r28;
static constexpr GPR kRegInt32Tag = r27;
static constexpr GPR kRegBoolTag = r26;
static constexpr GPR kRegLowestTag = r25;
static constexpr GPR kRegBudget = r24;
static constexpr int kFirstSavedGpr = 24;

struct FrameBounds {
    int minLocalOff;
    int maxArgOff;
    size_t numConstants;
};

static FrameBounds g_curBounds = { 0, 0, 0 };

/* Big-Endian JSVALUE32_64 slot layout: [base + off + 0] = tag, [base + off + 4] = payload */
static bool getSlotAddr(VirtualRegister vreg, GPR& outBase, int16_t& outDisp)
{
    int32_t disp;
    if (vreg.isConstant()) {
        size_t cIdx = static_cast<size_t>(vreg.toConstantIndex());
        if (cIdx >= g_curBounds.numConstants)
            return false;
        outBase = kRegConst;
        disp = static_cast<int32_t>(cIdx) * 8;
    } else {
        int off = vreg.offset();
        if (off < g_curBounds.minLocalOff || off >= g_curBounds.maxArgOff)
            return false;
        outBase = kRegCfr;
        disp = static_cast<int32_t>(off) * 8;
    }
    if (disp < -32760 || disp > 32760)
        return false;
    outDisp = static_cast<int16_t>(disp);
    return true;
}

static bool emitLoadTagPayload(PPC32Assembler& a, VirtualRegister vreg, GPR dstTag, GPR dstPay)
{
    GPR base;
    int16_t disp;
    if (!getSlotAddr(vreg, base, disp)) return false;
    a.lwz(dstTag, disp, base);
    a.lwz(dstPay, static_cast<int16_t>(disp + 4), base);
    return true;
}

static bool emitStoreTagPayload(PPC32Assembler& a, VirtualRegister vreg, GPR srcTag, GPR srcPay)
{
    if (vreg.isConstant()) return false;
    GPR base;
    int16_t disp;
    if (!getSlotAddr(vreg, base, disp)) return false;
    a.stw(srcTag, disp, base);
    a.stw(srcPay, static_cast<int16_t>(disp + 4), base);
    return true;
}

static bool emitLoadDouble(PPC32Assembler& a, VirtualRegister vreg, FPR dstFpr)
{
    GPR base;
    int16_t disp;
    if (!getSlotAddr(vreg, base, disp)) return false;
    a.lfd(dstFpr, disp, base);
    return true;
}

static bool emitStoreDouble(PPC32Assembler& a, VirtualRegister vreg, FPR srcFpr)
{
    if (vreg.isConstant()) return false;
    GPR base;
    int16_t disp;
    if (!getSlotAddr(vreg, base, disp)) return false;
    a.stfd(srcFpr, disp, base);
    return true;
}

/* Fast C++ helpers callable directly from PPC32BE machine code for dense Array get/put */
static int32_t xc_jit_fast_get_by_val(void* cfrVoid, int32_t baseSlotOff, int32_t propSlotOff, int32_t dstSlotOff)
{
    auto* cfrBytes = static_cast<uint8_t*>(cfrVoid);
    JSValue baseVal = *reinterpret_cast<JSValue*>(cfrBytes + baseSlotOff);
    JSValue propVal = *reinterpret_cast<JSValue*>(cfrBytes + propSlotOff);
    if (!baseVal.isCell() || !propVal.isInt32())
        return 0;
    int32_t idx = propVal.asInt32();
    if (idx < 0)
        return 0;
    JSCell* cell = baseVal.asCell();
    if (!isJSArray(cell))
        return 0;
    JSArray* arr = static_cast<JSArray*>(cell);
    uint32_t uIdx = static_cast<uint32_t>(idx);
    IndexingType indexingType = arr->indexingType();
    Butterfly* bf = arr->butterfly();
    if (!bf || uIdx >= bf->publicLength())
        return 0;
    JSValue result;
    if (indexingType == ArrayWithInt32 || indexingType == ArrayWithContiguous) {
        result = bf->contiguous().at(arr, uIdx).get();
        if (!result) return 0; /* hole -> bailout to prototype chain */
    } else if (indexingType == ArrayWithDouble) {
        double d = bf->contiguousDouble().at(arr, uIdx);
        if (d != d) return 0; /* hole NaN -> bailout */
        result = jsDoubleNumber(d);
    } else {
        return 0;
    }
    *reinterpret_cast<JSValue*>(cfrBytes + dstSlotOff) = result;
    return 1;
}

static int32_t xc_jit_fast_put_by_val(void* cfrVoid, int32_t baseSlotOff, int32_t propSlotOff, int32_t valSlotOff)
{
    auto* cfrBytes = static_cast<uint8_t*>(cfrVoid);
    JSValue baseVal = *reinterpret_cast<JSValue*>(cfrBytes + baseSlotOff);
    JSValue propVal = *reinterpret_cast<JSValue*>(cfrBytes + propSlotOff);
    JSValue val = *reinterpret_cast<JSValue*>(cfrBytes + valSlotOff);
    if (!baseVal.isCell() || !propVal.isInt32())
        return 0;
    int32_t idx = propVal.asInt32();
    if (idx < 0)
        return 0;
    JSCell* cell = baseVal.asCell();
    if (!isJSArray(cell))
        return 0;
    JSArray* arr = static_cast<JSArray*>(cell);
    uint32_t uIdx = static_cast<uint32_t>(idx);
    IndexingType indexingType = arr->indexingType();
    Butterfly* bf = arr->butterfly();
    if (!bf || uIdx >= bf->publicLength())
        return 0;
    if (indexingType == ArrayWithInt32 && val.isInt32()) {
        bf->contiguous().at(arr, uIdx).setWithoutWriteBarrier(val);
        return 1;
    }
    if (indexingType == ArrayWithDouble && val.isNumber()) {
        bf->contiguousDouble().at(arr, uIdx) = val.asNumber();
        return 1;
    }
    return 0;
}

/* Fast C++ helpers callable from PPC32BE machine code for op_get_by_id, op_put_by_id, and op_call */
static int32_t xc_jit_fast_get_by_id(void* cfrVoid, void* cbVoid, int32_t baseSlotOff, uint32_t identIdx, int32_t dstSlotOff)
{
    auto* cfrBytes = static_cast<uint8_t*>(cfrVoid);
    auto* cb = static_cast<CodeBlock*>(cbVoid);
    VM& vm = cb->vm();
    JSValue baseVal = *reinterpret_cast<JSValue*>(cfrBytes + baseSlotOff);
    if (!baseVal.isCell())
        return 0;
    const Identifier& ident = cb->identifier(identIdx);
    JSCell* cell = baseVal.asCell();
    /* Ultra-fast path: Array.length */
    if (isJSArray(cell) && ident == vm.propertyNames->length) {
        *reinterpret_cast<JSValue*>(cfrBytes + dstSlotOff) = jsNumber(static_cast<JSArray*>(cell)->length());
        return 1;
    }
    if (!cell->isObject())
        return 0;
    JSObject* obj = asObject(cell);
    Structure* st = obj->structure();
    unsigned attrs = 0;
    PropertyOffset off = st->get(vm, ident, attrs);
    if (!isValidOffset(off) || (attrs & (PropertyAttribute::Accessor | PropertyAttribute::CustomAccessorOrValue)))
        return 0;
    *reinterpret_cast<JSValue*>(cfrBytes + dstSlotOff) = obj->getDirect(off);
    return 1;
}

static int32_t xc_jit_fast_put_by_id(void* cfrVoid, void* cbVoid, int32_t baseSlotOff, uint32_t identIdx, int32_t valSlotOff)
{
    auto* cfrBytes = static_cast<uint8_t*>(cfrVoid);
    auto* cb = static_cast<CodeBlock*>(cbVoid);
    VM& vm = cb->vm();
    JSValue baseVal = *reinterpret_cast<JSValue*>(cfrBytes + baseSlotOff);
    if (!baseVal.isObject())
        return 0;
    JSObject* obj = asObject(baseVal.asCell());
    Structure* st = obj->structure();
    const Identifier& ident = cb->identifier(identIdx);
    unsigned attrs = 0;
    PropertyOffset off = st->get(vm, ident, attrs);
    if (!isValidOffset(off) || (attrs & (PropertyAttribute::ReadOnly | PropertyAttribute::Accessor | PropertyAttribute::CustomAccessorOrValue)))
        return 0;
    JSValue val = *reinterpret_cast<JSValue*>(cfrBytes + valSlotOff);
    obj->putDirectOffset(vm, off, val);
    return 1;
}

static int32_t xc_jit_fast_call(void* cfrVoid, void* cbVoid, int32_t calleeSlotOff, uint32_t argvArgcPacked, int32_t dstSlotOff)
{
    auto* cfr = static_cast<CallFrame*>(cfrVoid);
    auto* cfrBytes = static_cast<uint8_t*>(cfrVoid);
    auto* cb = static_cast<CodeBlock*>(cbVoid);
    VM& vm = cb->vm();
    JSGlobalObject* globalObject = cb->globalObject();
    if (!globalObject)
        return 0;
    JSValue calleeVal = *reinterpret_cast<JSValue*>(cfrBytes + calleeSlotOff);
    auto callData = JSC::getCallData(calleeVal);
    if (callData.type == CallData::Type::None)
        return 0;
    int32_t argv = static_cast<int32_t>(static_cast<int16_t>(argvArgcPacked >> 16));
    uint32_t argc = argvArgcPacked & 0xFFFFu;
    if (argc < 1 || argc > 16)
        return 0;
    Register* calleeFrameRegs = reinterpret_cast<Register*>(cfr) - argv;
    JSValue thisVal = calleeFrameRegs[CallFrame::thisArgumentOffset()].jsValue();
    MarkedArgumentBuffer args;
    for (uint32_t i = 0; i + 1 < argc; ++i)
        args.append(calleeFrameRegs[CallFrame::argumentOffset(static_cast<int>(i))].jsValue());
    if (args.hasOverflowed())
        return 0;
    JSValue res = JSC::call(globalObject, calleeVal, callData, thisVal, args);
    if (vm.exceptionForInspection())
        return 0;
    if (dstSlotOff != 0x7FFFFFFF)
        *reinterpret_cast<JSValue*>(cfrBytes + dstSlotOff) = res;
    return 1;
}

struct JumpFixup {
    size_t branchIdx;
    uint32_t targetBcOffset;
    bool isCond;
};

struct BailoutStub {
    size_t branchIdx;
    uint32_t bcOffset;
    bool isCond;
};

struct CacheEntry {
    const void* codeBlock;
    uint32_t loopPcOffset;
    uint32_t codeSig;
    Ppc32LoopFn fn;
    uint8_t uncompilable;
};

static uint32_t computeCodeBlockSig(CodeBlock* cb)
{
    const auto& insns = cb->instructions();
    uint32_t sz = static_cast<uint32_t>(insns.size());
    uint32_t h = sz ^ (static_cast<uint32_t>(cb->numCalleeLocals()) << 16) ^ (static_cast<uint32_t>(cb->numParameters()) << 24);
    const uint8_t* raw = reinterpret_cast<const uint8_t*>(insns.rawPointer());
    /* Hash up to 512 bytes (head + tail) to prevent ABA collision on reused CodeBlock addresses */
    uint32_t head = sz < 256u ? sz : 256u;
    for (uint32_t i = 0; i < head; ++i)
        h = (h * 16777619u) ^ raw[i];
    if (sz > 256u) {
        uint32_t tailStart = (sz > 512u) ? (sz - 256u) : 256u;
        for (uint32_t i = tailStart; i < sz; ++i)
            h = (h * 16777619u) ^ raw[i];
    }
    return h ? h : 1u;
}

static constexpr size_t kCacheSize = 256;
static CacheEntry* g_cache = nullptr;

static CacheEntry* lookupCache(const void* cb, uint32_t loopOff)
{
    if (!g_cache) {
        g_cache = new CacheEntry[kCacheSize];
        memset(g_cache, 0, sizeof(CacheEntry) * kCacheSize);
    }
    size_t h = (reinterpret_cast<uintptr_t>(cb) >> 4) ^ (loopOff * 2654435761u);
    for (size_t probe = 0; probe < 8; ++probe) {
        CacheEntry& e = g_cache[(h + probe) & (kCacheSize - 1)];
        if (e.codeBlock == cb && e.loopPcOffset == loopOff)
            return &e;
        if (e.codeBlock == nullptr)
            return &e;
    }
    /* Evict primary slot */
    CacheEntry& e = g_cache[h & (kCacheSize - 1)];
    e.codeBlock = nullptr;
    e.fn = nullptr;
    e.uncompilable = 0;
    return &e;
}

/* Compile a JSC loop region starting at loopPcOffset into native PPC32BE machine code */
static Ppc32LoopFn compileLoopRegion(CodeBlock* codeBlock, uint32_t loopPcOffset)
{
    const auto& instructions = codeBlock->instructions();
    uint32_t totalSize = static_cast<uint32_t>(instructions.size());
    if (loopPcOffset >= totalSize)
        return nullptr;

    g_curBounds.minLocalOff = -static_cast<int>(codeBlock->numCalleeLocals());
    g_curBounds.maxArgOff = static_cast<int>(CallFrame::headerSizeInRegisters + codeBlock->numParameters());
    g_curBounds.numConstants = codeBlock->constantRegisters().size();

    /* 1. Discover the loop region [loopPcOffset .. regionEnd) */
    std::vector<uint32_t> bcOffsets;
    bcOffsets.reserve(64);
    uint32_t cur = loopPcOffset;
    uint32_t maxTargetBackEdge = loopPcOffset;
    bool sawBackEdge = false;
    while (cur < totalSize && bcOffsets.size() < 96) {
        auto it = instructions.at(cur);
        if (it->isWide16() || it->isWide32())
            return nullptr; /* Narrow bytecode fast path only; wide loops stay in CLoop */
        bcOffsets.push_back(cur);
        OpcodeID op = it->opcodeID();
        /* Check if this jump jumps back to loopPcOffset */
        auto checkTarget = [&](int rel) {
            uint32_t tgt = static_cast<uint32_t>(static_cast<int32_t>(cur) + rel);
            if (tgt == loopPcOffset) {
                sawBackEdge = true;
                if (cur > maxTargetBackEdge) maxTargetBackEdge = cur;
            }
        };
        switch (op) {
        case op_jmp: checkTarget(it->as<OpJmp>().m_targetLabel); break;
        case op_jtrue: checkTarget(it->as<OpJtrue>().m_targetLabel); break;
        case op_jfalse: checkTarget(it->as<OpJfalse>().m_targetLabel); break;
        case op_jless: checkTarget(it->as<OpJless>().m_targetLabel); break;
        case op_jlesseq: checkTarget(it->as<OpJlesseq>().m_targetLabel); break;
        case op_jgreater: checkTarget(it->as<OpJgreater>().m_targetLabel); break;
        case op_jgreatereq: checkTarget(it->as<OpJgreatereq>().m_targetLabel); break;
        case op_jnless: checkTarget(it->as<OpJnless>().m_targetLabel); break;
        case op_jnlesseq: checkTarget(it->as<OpJnlesseq>().m_targetLabel); break;
        case op_jngreater: checkTarget(it->as<OpJngreater>().m_targetLabel); break;
        case op_jngreatereq: checkTarget(it->as<OpJngreatereq>().m_targetLabel); break;
        case op_jeq: checkTarget(it->as<OpJeq>().m_targetLabel); break;
        case op_jneq: checkTarget(it->as<OpJneq>().m_targetLabel); break;
        case op_jstricteq: checkTarget(it->as<OpJstricteq>().m_targetLabel); break;
        case op_jnstricteq: checkTarget(it->as<OpJnstricteq>().m_targetLabel); break;
        case op_ret:
            /* Stop scanning past function return */
            cur = totalSize;
            continue;
        default:
            break;
        }
        cur += static_cast<uint32_t>(it->size());
        if (sawBackEdge && cur > maxTargetBackEdge + 8)
            break;
    }

    if (!sawBackEdge || bcOffsets.size() < 2)
        return nullptr;

    /* 2. Emit PPC32BE machine code */
    PPC32Assembler a;
    int16_t frameSize = PPC32Assembler::computeFrameSize(kFirstSavedGpr);
    a.emitPrologue(kFirstSavedGpr, frameSize);

    /* Initialize persistent JIT registers */
    a.mr(kRegCfr, r3);
    a.mr(kRegConst, r4);
    a.mr(kRegVm, r5);
    a.li(kRegInt32Tag, static_cast<int16_t>(static_cast<int32_t>(JSValue::Int32Tag)));
    a.li(kRegBoolTag, static_cast<int16_t>(static_cast<int32_t>(JSValue::BooleanTag)));
    a.li(kRegLowestTag, static_cast<int16_t>(static_cast<int32_t>(JSValue::LowestTag)));
    a.loadImm32(kRegBudget, 500000u);

    std::vector<size_t> bcAsmPos(bcOffsets.size(), 0);
    std::vector<JumpFixup> jumps;
    std::vector<BailoutStub> bailouts;
    unsigned compiledOps = 0;

    auto addBailout = [&](XcJit::Condition cond, uint32_t bcOff) {
        bailouts.push_back({ a.bcPlaceholder(cond), bcOff, true });
    };
    auto addUncondBailout = [&](uint32_t bcOff) {
        bailouts.push_back({ a.bPlaceholder(), bcOff, false });
    };

    /* Helper: emit Int32+Double binary arithmetic (add/sub/mul) */
    auto emitBinArith = [&](uint32_t bcOff, VirtualRegister dst, VirtualRegister lhs, VirtualRegister rhs, int kind) {
        if (!emitLoadTagPayload(a, lhs, r3, r4)) { addUncondBailout(bcOff); return; }
        if (!emitLoadTagPayload(a, rhs, r5, r6)) { addUncondBailout(bcOff); return; }
        /* Check lhs == Int32 && rhs == Int32 */
        a.cmpw(r3, kRegInt32Tag);
        size_t jNotInt1 = a.bcPlaceholder(CondNE);
        a.cmpw(r5, kRegInt32Tag);
        size_t jNotInt2 = a.bcPlaceholder(CondNE);

        /* Int32 fast path with explicit 32-bit signed overflow detection (Xenon runs in 64-bit mode
         * where addo./subfo. only set XER.SO on 64-bit overflow, not 32-bit Int32 overflow!). */
        if (kind == 0) {
            a.add(r7, r4, r6);
            a.xor_(r8, r4, r7);
            a.xor_(r9, r6, r7);
            a.and_(r8, r8, r9);
            a.cmpwi(r8, 0);
            addBailout(CondLT, bcOff);
        } else if (kind == 1) {
            a.sub(r7, r4, r6);
            a.xor_(r8, r4, r6);
            a.xor_(r9, r4, r7);
            a.and_(r8, r8, r9);
            a.cmpwi(r8, 0);
            addBailout(CondLT, bcOff);
        } else {
            a.clearXer(r0);
            a.mullwo_(r7, r4, r6); /* mullwo. IS 32-bit signed multiply overflow even in 64-bit mode */
            addBailout(CondSO, bcOff);
        }
        if (kind == 2) {
            /* Guard JS -0 case: if result == 0 && (lhs < 0 || rhs < 0), bailout */
            a.cmpwi(r7, 0);
            size_t jNonZero = a.bcPlaceholder(CondNE);
            a.or_(r8, r4, r6);
            a.cmpwi(r8, 0);
            addBailout(CondLT, bcOff);
            a.patchBC(jNonZero, a.pos());
        }
        if (!emitStoreTagPayload(a, dst, kRegInt32Tag, r7)) { addUncondBailout(bcOff); return; }
        size_t jDone = a.bPlaceholder();

        /* Double fast path (when either operand is IEEE-754 Double and both are numbers) */
        size_t dblPath = a.pos();
        a.patchBC(jNotInt1, dblPath);
        a.patchBC(jNotInt2, dblPath);

        /* Convert lhs to f1 */
        a.cmpw(r3, kRegInt32Tag);
        size_t jLhsNotInt = a.bcPlaceholder(CondNE);
        a.convertInt32ToDouble(f1, r4, r11);
        size_t jLhsReady = a.bPlaceholder();
        a.patchBC(jLhsNotInt, a.pos());
        a.cmplw(r3, kRegLowestTag);
        addBailout(CondGE, bcOff); /* not a number -> bailout */
        if (!emitLoadDouble(a, lhs, f1)) { addUncondBailout(bcOff); return; }
        a.patchB(jLhsReady, a.pos());

        /* Convert rhs to f2 */
        a.cmpw(r5, kRegInt32Tag);
        size_t jRhsNotInt = a.bcPlaceholder(CondNE);
        a.convertInt32ToDouble(f2, r6, r11);
        size_t jRhsReady = a.bPlaceholder();
        a.patchBC(jRhsNotInt, a.pos());
        a.cmplw(r5, kRegLowestTag);
        addBailout(CondGE, bcOff); /* not a number -> bailout */
        if (!emitLoadDouble(a, rhs, f2)) { addUncondBailout(bcOff); return; }
        a.patchB(jRhsReady, a.pos());

        if (kind == 0) a.fadd(f1, f1, f2);
        else if (kind == 1) a.fsub(f1, f1, f2);
        else a.fmul(f1, f1, f2);
        if (!emitStoreDouble(a, dst, f1)) { addUncondBailout(bcOff); return; }
        a.patchB(jDone, a.pos());
        ++compiledOps;
    };

    /* Helper: emit conditional numeric jump (Int32 fast path + Double FPU path) */
    auto emitCondJump = [&](uint32_t bcOff, VirtualRegister lhs, VirtualRegister rhs, int relTarget, XcJit::Condition intCond, bool invertForNan) {
        uint32_t tgtOff = static_cast<uint32_t>(static_cast<int32_t>(bcOff) + relTarget);
        if (!emitLoadTagPayload(a, lhs, r3, r4)) { addUncondBailout(bcOff); return; }
        if (!emitLoadTagPayload(a, rhs, r5, r6)) { addUncondBailout(bcOff); return; }
        a.cmpw(r3, kRegInt32Tag);
        size_t jNotInt1 = a.bcPlaceholder(CondNE);
        a.cmpw(r5, kRegInt32Tag);
        size_t jNotInt2 = a.bcPlaceholder(CondNE);

        a.cmpw(r4, r6);
        jumps.push_back({ a.bcPlaceholder(intCond), tgtOff, true });
        size_t jFallthrough = a.bPlaceholder();

        /* Double / mixed numeric comparison */
        size_t dblPos = a.pos();
        a.patchBC(jNotInt1, dblPos);
        a.patchBC(jNotInt2, dblPos);
        a.cmpw(r3, kRegInt32Tag);
        size_t jL1 = a.bcPlaceholder(CondNE);
        a.convertInt32ToDouble(f1, r4, r11);
        size_t jL2 = a.bPlaceholder();
        a.patchBC(jL1, a.pos());
        a.cmplw(r3, kRegLowestTag);
        addBailout(CondGE, bcOff);
        if (!emitLoadDouble(a, lhs, f1)) { addUncondBailout(bcOff); return; }
        a.patchB(jL2, a.pos());

        a.cmpw(r5, kRegInt32Tag);
        size_t jR1 = a.bcPlaceholder(CondNE);
        a.convertInt32ToDouble(f2, r6, r11);
        size_t jR2 = a.bPlaceholder();
        a.patchBC(jR1, a.pos());
        a.cmplw(r5, kRegLowestTag);
        addBailout(CondGE, bcOff);
        if (!emitLoadDouble(a, rhs, f2)) { addUncondBailout(bcOff); return; }
        a.patchB(jR2, a.pos());

        a.fcmpu(f1, f2);
        if (invertForNan) {
            /* For jnless/jnlesseq/jngreater/jngreatereq/jneq: NaN takes the branch! */
            jumps.push_back({ a.bcPlaceholder(CondSO), tgtOff, true });
        } else {
            /* For jless/jlesseq/jgreater/jgreatereq/jeq: NaN falls through! */
            size_t jNan = a.bcPlaceholder(CondSO);
            jumps.push_back({ a.bcPlaceholder(intCond), tgtOff, true });
            a.patchBC(jNan, a.pos());
            a.patchB(jFallthrough, a.pos());
            ++compiledOps;
            return;
        }
        jumps.push_back({ a.bcPlaceholder(intCond), tgtOff, true });
        a.patchB(jFallthrough, a.pos());
        ++compiledOps;
    };

    /* Helper: emit comparison producing JS Boolean */
    auto emitBoolCmp = [&](uint32_t bcOff, VirtualRegister dst, VirtualRegister lhs, VirtualRegister rhs, XcJit::Condition intCond) {
        if (!emitLoadTagPayload(a, lhs, r3, r4)) { addUncondBailout(bcOff); return; }
        if (!emitLoadTagPayload(a, rhs, r5, r6)) { addUncondBailout(bcOff); return; }
        a.cmpw(r3, kRegInt32Tag);
        addBailout(CondNE, bcOff);
        a.cmpw(r5, kRegInt32Tag);
        addBailout(CondNE, bcOff);
        a.cmpw(r4, r6);
        a.li(r7, 1);
        size_t jTrue = a.bcPlaceholder(intCond);
        a.li(r7, 0);
        a.patchBC(jTrue, a.pos());
        if (!emitStoreTagPayload(a, dst, kRegBoolTag, r7)) { addUncondBailout(bcOff); return; }
        ++compiledOps;
    };

    for (size_t idx = 0; idx < bcOffsets.size(); ++idx) {
        uint32_t bcOff = bcOffsets[idx];
        bcAsmPos[idx] = a.pos();
        auto it = instructions.at(bcOff);
        OpcodeID op = it->opcodeID();

        switch (op) {
        case op_nop:
            break;

        case op_loop_hint:
            /* Decrement loop iteration budget; bailout cleanly if budget hits 0 */
            a.addi(kRegBudget, kRegBudget, -1);
            a.cmpwi(kRegBudget, 0);
            addBailout(CondLE, bcOff);
            break;

        case op_mov: {
            auto m = it->as<OpMov>();
            if (!emitLoadTagPayload(a, m.m_src, r3, r4) || !emitStoreTagPayload(a, m.m_dst, r3, r4))
                addUncondBailout(bcOff);
            else
                ++compiledOps;
            break;
        }

        case op_inc: {
            auto opi = it->as<OpInc>();
            if (!emitLoadTagPayload(a, opi.m_srcDst, r3, r4)) { addUncondBailout(bcOff); break; }
            a.cmpw(r3, kRegInt32Tag);
            addBailout(CondNE, bcOff);
            a.li(r5, 1);
            a.add(r7, r4, r5);
            a.xor_(r8, r4, r7);
            a.and_(r8, r8, r7);
            a.cmpwi(r8, 0);
            addBailout(CondLT, bcOff);
            if (!emitStoreTagPayload(a, opi.m_srcDst, kRegInt32Tag, r7)) { addUncondBailout(bcOff); break; }
            ++compiledOps;
            break;
        }

        case op_dec: {
            auto opd = it->as<OpDec>();
            if (!emitLoadTagPayload(a, opd.m_srcDst, r3, r4)) { addUncondBailout(bcOff); break; }
            a.cmpw(r3, kRegInt32Tag);
            addBailout(CondNE, bcOff);
            a.li(r5, 1);
            a.sub(r7, r4, r5);
            a.xor_(r8, r4, r7);
            a.and_(r8, r8, r4);
            a.cmpwi(r8, 0);
            addBailout(CondLT, bcOff);
            if (!emitStoreTagPayload(a, opd.m_srcDst, kRegInt32Tag, r7)) { addUncondBailout(bcOff); break; }
            ++compiledOps;
            break;
        }

        case op_add: {
            auto b = it->as<OpAdd>();
            emitBinArith(bcOff, b.m_dst, b.m_lhs, b.m_rhs, 0);
            break;
        }
        case op_sub: {
            auto b = it->as<OpSub>();
            emitBinArith(bcOff, b.m_dst, b.m_lhs, b.m_rhs, 1);
            break;
        }
        case op_mul: {
            auto b = it->as<OpMul>();
            emitBinArith(bcOff, b.m_dst, b.m_lhs, b.m_rhs, 2);
            break;
        }

        case op_div: {
            auto b = it->as<OpDiv>();
            if (!emitLoadTagPayload(a, b.m_lhs, r3, r4) || !emitLoadTagPayload(a, b.m_rhs, r5, r6)) {
                addUncondBailout(bcOff); break;
            }
            /* Convert lhs to f1 */
            a.cmpw(r3, kRegInt32Tag);
            size_t jL1 = a.bcPlaceholder(CondNE);
            a.convertInt32ToDouble(f1, r4, r11);
            size_t jL2 = a.bPlaceholder();
            a.patchBC(jL1, a.pos());
            a.cmplw(r3, kRegLowestTag);
            addBailout(CondGE, bcOff);
            if (!emitLoadDouble(a, b.m_lhs, f1)) { addUncondBailout(bcOff); break; }
            a.patchB(jL2, a.pos());

            /* Convert rhs to f2 */
            a.cmpw(r5, kRegInt32Tag);
            size_t jR1 = a.bcPlaceholder(CondNE);
            a.convertInt32ToDouble(f2, r6, r11);
            size_t jR2 = a.bPlaceholder();
            a.patchBC(jR1, a.pos());
            a.cmplw(r5, kRegLowestTag);
            addBailout(CondGE, bcOff);
            if (!emitLoadDouble(a, b.m_rhs, f2)) { addUncondBailout(bcOff); break; }
            a.patchB(jR2, a.pos());

            a.fdiv(f1, f1, f2);
            if (!emitStoreDouble(a, b.m_dst, f1)) { addUncondBailout(bcOff); break; }
            ++compiledOps;
            break;
        }

        case op_mod: {
            auto b = it->as<OpMod>();
            if (!emitLoadTagPayload(a, b.m_lhs, r3, r4) || !emitLoadTagPayload(a, b.m_rhs, r5, r6)) {
                addUncondBailout(bcOff); break;
            }
            a.cmpw(r3, kRegInt32Tag); addBailout(CondNE, bcOff);
            a.cmpw(r5, kRegInt32Tag); addBailout(CondNE, bcOff);
            a.cmpwi(r4, 0); addBailout(CondLT, bcOff); /* negative dividend -> bailout for -0 semantics */
            a.cmpwi(r6, 0); addBailout(CondLE, bcOff); /* <= 0 divisor -> bailout */
            a.divw(r7, r4, r6);
            a.mullw(r8, r7, r6);
            a.sub(r7, r4, r8);
            if (!emitStoreTagPayload(a, b.m_dst, kRegInt32Tag, r7)) { addUncondBailout(bcOff); break; }
            ++compiledOps;
            break;
        }

        case op_negate: {
            auto u = it->as<OpNegate>();
            if (!emitLoadTagPayload(a, u.m_operand, r3, r4)) { addUncondBailout(bcOff); break; }
            a.cmpw(r3, kRegInt32Tag); addBailout(CondNE, bcOff);
            a.cmpwi(r4, 0); addBailout(CondEQ, bcOff); /* -0 must be Double */
            a.neg(r7, r4);
            a.and_(r8, r4, r7);
            a.cmpwi(r8, 0);
            addBailout(CondLT, bcOff); /* -INT32_MIN overflows 32-bit signed */
            if (!emitStoreTagPayload(a, u.m_dst, kRegInt32Tag, r7)) { addUncondBailout(bcOff); break; }
            ++compiledOps;
            break;
        }

        case op_bitand:
        case op_bitor:
        case op_bitxor:
        case op_lshift:
        case op_rshift:
        case op_urshift: {
            VirtualRegister dst, lhs, rhs;
            if (op == op_bitand) { auto x = it->as<OpBitand>(); dst = x.m_dst; lhs = x.m_lhs; rhs = x.m_rhs; }
            else if (op == op_bitor) { auto x = it->as<OpBitor>(); dst = x.m_dst; lhs = x.m_lhs; rhs = x.m_rhs; }
            else if (op == op_bitxor) { auto x = it->as<OpBitxor>(); dst = x.m_dst; lhs = x.m_lhs; rhs = x.m_rhs; }
            else if (op == op_lshift) { auto x = it->as<OpLshift>(); dst = x.m_dst; lhs = x.m_lhs; rhs = x.m_rhs; }
            else if (op == op_rshift) { auto x = it->as<OpRshift>(); dst = x.m_dst; lhs = x.m_lhs; rhs = x.m_rhs; }
            else { auto x = it->as<OpUrshift>(); dst = x.m_dst; lhs = x.m_lhs; rhs = x.m_rhs; }
            if (!emitLoadTagPayload(a, lhs, r3, r4) || !emitLoadTagPayload(a, rhs, r5, r6)) {
                addUncondBailout(bcOff); break;
            }
            a.cmpw(r3, kRegInt32Tag); addBailout(CondNE, bcOff);
            a.cmpw(r5, kRegInt32Tag); addBailout(CondNE, bcOff);
            if (op == op_bitand) a.and_(r7, r4, r6);
            else if (op == op_bitor) a.or_(r7, r4, r6);
            else if (op == op_bitxor) a.xor_(r7, r4, r6);
            else {
                a.andi_(r6, r6, 31);
                if (op == op_lshift) a.slw(r7, r4, r6);
                else if (op == op_rshift) a.sraw(r7, r4, r6);
                else {
                    a.srw(r7, r4, r6);
                    a.cmpwi(r7, 0);
                    addBailout(CondLT, bcOff); /* unsigned >= 2^31 needs Double */
                }
            }
            if (!emitStoreTagPayload(a, dst, kRegInt32Tag, r7)) { addUncondBailout(bcOff); break; }
            ++compiledOps;
            break;
        }

        case op_bitnot: {
            auto u = it->as<OpBitnot>();
            if (!emitLoadTagPayload(a, u.m_operand, r3, r4)) { addUncondBailout(bcOff); break; }
            a.cmpw(r3, kRegInt32Tag); addBailout(CondNE, bcOff);
            a.not_(r4, r4);
            if (!emitStoreTagPayload(a, u.m_dst, kRegInt32Tag, r4)) { addUncondBailout(bcOff); break; }
            ++compiledOps;
            break;
        }

        case op_not: {
            auto u = it->as<OpNot>();
            if (!emitLoadTagPayload(a, u.m_operand, r3, r4)) { addUncondBailout(bcOff); break; }
            a.cmpw(r3, kRegBoolTag); addBailout(CondNE, bcOff);
            a.xori(r4, r4, 1);
            if (!emitStoreTagPayload(a, u.m_dst, kRegBoolTag, r4)) { addUncondBailout(bcOff); break; }
            ++compiledOps;
            break;
        }

        case op_less: { auto b = it->as<OpLess>(); emitBoolCmp(bcOff, b.m_dst, b.m_lhs, b.m_rhs, CondLT); break; }
        case op_lesseq: { auto b = it->as<OpLesseq>(); emitBoolCmp(bcOff, b.m_dst, b.m_lhs, b.m_rhs, CondLE); break; }
        case op_greater: { auto b = it->as<OpGreater>(); emitBoolCmp(bcOff, b.m_dst, b.m_lhs, b.m_rhs, CondGT); break; }
        case op_greatereq: { auto b = it->as<OpGreatereq>(); emitBoolCmp(bcOff, b.m_dst, b.m_lhs, b.m_rhs, CondGE); break; }
        case op_eq: { auto b = it->as<OpEq>(); emitBoolCmp(bcOff, b.m_dst, b.m_lhs, b.m_rhs, CondEQ); break; }
        case op_neq: { auto b = it->as<OpNeq>(); emitBoolCmp(bcOff, b.m_dst, b.m_lhs, b.m_rhs, CondNE); break; }
        case op_stricteq: { auto b = it->as<OpStricteq>(); emitBoolCmp(bcOff, b.m_dst, b.m_lhs, b.m_rhs, CondEQ); break; }
        case op_nstricteq: { auto b = it->as<OpNstricteq>(); emitBoolCmp(bcOff, b.m_dst, b.m_lhs, b.m_rhs, CondNE); break; }

        case op_jmp: {
            auto j = it->as<OpJmp>();
            uint32_t tgtOff = static_cast<uint32_t>(static_cast<int32_t>(bcOff) + j.m_targetLabel);
            jumps.push_back({ a.bPlaceholder(), tgtOff, false });
            ++compiledOps;
            break;
        }

        case op_jtrue:
        case op_jfalse: {
            VirtualRegister cond = (op == op_jtrue) ? it->as<OpJtrue>().m_condition : it->as<OpJfalse>().m_condition;
            int rel = (op == op_jtrue) ? it->as<OpJtrue>().m_targetLabel : it->as<OpJfalse>().m_targetLabel;
            uint32_t tgtOff = static_cast<uint32_t>(static_cast<int32_t>(bcOff) + rel);
            if (!emitLoadTagPayload(a, cond, r3, r4)) { addUncondBailout(bcOff); break; }
            /* Fast path: BooleanTag (-2) or Int32Tag (-1) */
            a.cmpw(r3, kRegBoolTag);
            size_t jIsBool = a.bcPlaceholder(CondEQ);
            a.cmpw(r3, kRegInt32Tag);
            addBailout(CondNE, bcOff);
            a.patchBC(jIsBool, a.pos());
            a.cmpwi(r4, 0);
            jumps.push_back({ a.bcPlaceholder(op == op_jtrue ? CondNE : CondEQ), tgtOff, true });
            ++compiledOps;
            break;
        }

        case op_jless: { auto j = it->as<OpJless>(); emitCondJump(bcOff, j.m_lhs, j.m_rhs, j.m_targetLabel, CondLT, false); break; }
        case op_jlesseq: { auto j = it->as<OpJlesseq>(); emitCondJump(bcOff, j.m_lhs, j.m_rhs, j.m_targetLabel, CondLE, false); break; }
        case op_jgreater: { auto j = it->as<OpJgreater>(); emitCondJump(bcOff, j.m_lhs, j.m_rhs, j.m_targetLabel, CondGT, false); break; }
        case op_jgreatereq: { auto j = it->as<OpJgreatereq>(); emitCondJump(bcOff, j.m_lhs, j.m_rhs, j.m_targetLabel, CondGE, false); break; }
        case op_jnless: { auto j = it->as<OpJnless>(); emitCondJump(bcOff, j.m_lhs, j.m_rhs, j.m_targetLabel, CondGE, true); break; }
        case op_jnlesseq: { auto j = it->as<OpJnlesseq>(); emitCondJump(bcOff, j.m_lhs, j.m_rhs, j.m_targetLabel, CondGT, true); break; }
        case op_jngreater: { auto j = it->as<OpJngreater>(); emitCondJump(bcOff, j.m_lhs, j.m_rhs, j.m_targetLabel, CondLE, true); break; }
        case op_jngreatereq: { auto j = it->as<OpJngreatereq>(); emitCondJump(bcOff, j.m_lhs, j.m_rhs, j.m_targetLabel, CondLT, true); break; }
        case op_jeq: { auto j = it->as<OpJeq>(); emitCondJump(bcOff, j.m_lhs, j.m_rhs, j.m_targetLabel, CondEQ, false); break; }
        case op_jneq: { auto j = it->as<OpJneq>(); emitCondJump(bcOff, j.m_lhs, j.m_rhs, j.m_targetLabel, CondNE, true); break; }
        case op_jstricteq: { auto j = it->as<OpJstricteq>(); emitCondJump(bcOff, j.m_lhs, j.m_rhs, j.m_targetLabel, CondEQ, false); break; }
        case op_jnstricteq: { auto j = it->as<OpJnstricteq>(); emitCondJump(bcOff, j.m_lhs, j.m_rhs, j.m_targetLabel, CondNE, true); break; }

        case op_get_by_val:
        case op_put_by_val:
        case op_get_by_id:
        case op_put_by_id:
        case op_call:
        case op_call_ignore_result:
        default:
            /* Cleanly bail out to -O2 CLoop at this bytecode offset (no unsafe C++ helpers / NULL butterfly derefs). */
            addUncondBailout(bcOff);
            break;
        }
    }

    if (compiledOps < 2 || a.hasOverflowed())
        return nullptr;

    /* Fallthrough off end of compiled region -> return next bytecode offset */
    uint32_t endOff = bcOffsets.back() + static_cast<uint32_t>(instructions.at(bcOffsets.back())->size());
    a.loadImm32(r3, endOff);
    size_t epiloguePos = a.pos();
    a.emitEpilogue(kFirstSavedGpr, frameSize);

    /* Patch all jumps (in-region -> direct branch; out-of-region -> clean exit stub!) */
    for (const auto& j : jumps) {
        size_t targetAsm = static_cast<size_t>(-1);
        for (size_t i = 0; i < bcOffsets.size(); ++i) {
            if (bcOffsets[i] == j.targetBcOffset) {
                targetAsm = bcAsmPos[i];
                break;
            }
        }
        if (targetAsm == static_cast<size_t>(-1)) {
            targetAsm = a.pos();
            a.loadImm32(r3, j.targetBcOffset);
            a.bTo(epiloguePos);
        }
        if (j.isCond)
            a.patchBC(j.branchIdx, targetAsm);
        else
            a.patchB(j.branchIdx, targetAsm);
    }

    /* Patch all bailout stubs (return exact bcOffset so CLoop executes that bytecode) */
    for (const auto& b : bailouts) {
        size_t stubPos = a.pos();
        a.loadImm32(r3, b.bcOffset);
        a.bTo(epiloguePos);
        if (b.isCond)
            a.patchBC(b.branchIdx, stubPos);
        else
            a.patchB(b.branchIdx, stubPos);
    }

    if (a.hasOverflowed())
        return nullptr;

    void* execMem = allocExecCode(a.byteSize());
    if (!execMem || !a.finalizeTo(execMem))
        return nullptr;

    ++g_statCompiled;
    return reinterpret_cast<Ppc32LoopFn>(execMem);
}

} // namespace

extern "C" uint32_t xc_ppc32_jit_try_loop_osr(void* callFrameVoid, const void* pcVoid)
{
    if (!callFrameVoid || !pcVoid)
        return 0;
    CallFrame* callFrame = static_cast<CallFrame*>(callFrameVoid);
    CodeBlock* codeBlock = callFrame->codeBlock();
    if (!codeBlock)
        return 0;
    const JSInstruction* pc = static_cast<const JSInstruction*>(pcVoid);
    uint32_t loopOff = codeBlock->bytecodeIndex(pc).offset();
    if (loopOff == 0)
        return 0;

    uint32_t sig = computeCodeBlockSig(codeBlock);
    CacheEntry* entry = lookupCache(codeBlock, loopOff);
    if (entry->codeBlock != codeBlock || entry->loopPcOffset != loopOff || entry->codeSig != sig) {
        entry->codeBlock = codeBlock;
        entry->loopPcOffset = loopOff;
        entry->codeSig = sig;
        entry->fn = compileLoopRegion(codeBlock, loopOff);
        entry->uncompilable = entry->fn ? 0 : 1;
    }
    if (!entry->fn)
        return 0;

    const void* constBase = codeBlock->constantRegisters().span().data();
    ++g_statExecs;
    uint32_t nextPc = entry->fn(callFrame, constBase, &codeBlock->vm());
    if (nextPc == loopOff || nextPc == 0 || nextPc >= static_cast<uint32_t>(codeBlock->instructions().size())) {
        /* Budget hit or immediate bailout at loop_hint itself -> let CLoop step once */
        ++g_statBailouts;
        return 0;
    }
    return nextPc;
}

extern "C" int xc_ppc32_jit_verify_raw_exec(void)
{
    /* Test 1: Emit native PPC32BE function: int32_t add_mul(int32_t a, int32_t b) { return (a + b) * 2; } */
    {
        PPC32Assembler a;
        a.add(r3, r3, r4);
        a.add(r3, r3, r3);
        a.blr();
        void* mem = allocExecCode(a.byteSize());
        if (!mem || !a.finalizeTo(mem)) return -1;
        typedef int32_t (*Fn2)(int32_t, int32_t);
        int32_t res = reinterpret_cast<Fn2>(mem)(19, 23);
        if (res != 84) return -2;
    }
    /* Test 2: Emit native PPC32BE loop: sum 1..100 == 5050 */
    {
        PPC32Assembler a;
        int16_t fs = PPC32Assembler::computeFrameSize(30);
        a.emitPrologue(30, fs);
        a.li(r30, 0); /* sum */
        a.li(r31, 1); /* i */
        size_t loopTop = a.pos();
        a.cmpwi(r31, 100);
        size_t jExit = a.bcPlaceholder(CondGT);
        a.add(r30, r30, r31);
        a.addi(r31, r31, 1);
        a.bTo(loopTop);
        a.patchBC(jExit, a.pos());
        a.mr(r3, r30);
        a.emitEpilogue(30, fs);
        void* mem = allocExecCode(a.byteSize());
        if (!mem || !a.finalizeTo(mem)) return -3;
        typedef int32_t (*Fn0)(void);
        int32_t res = reinterpret_cast<Fn0>(mem)();
        if (res != 5050) return -4;
    }
    /* Test 3: Emit native PPC32BE IEEE-754 double FPU function: fadd(1.5, 2.25) == 3.75 */
    {
        PPC32Assembler a;
        a.fadd(f1, f1, f2);
        a.blr();
        void* mem = allocExecCode(a.byteSize());
        if (!mem || !a.finalizeTo(mem)) return -5;
        typedef double (*FnD)(double, double);
        double res = reinterpret_cast<FnD>(mem)(1.5, 2.25);
        if (res != 3.75) return -6;
    }
    return 1;
}

extern "C" void xc_ppc32_jit_get_stats(unsigned* outCompiled, unsigned* outExecs, unsigned* outBailouts, unsigned* outCodeBytes)
{
    if (outCompiled) *outCompiled = g_statCompiled;
    if (outExecs) *outExecs = g_statExecs;
    if (outBailouts) *outBailouts = g_statBailouts;
    if (outCodeBytes) *outCodeBytes = static_cast<unsigned>(g_xexJitUsed + g_jitPoolUsed);
}

extern "C" void xc_ppc32_jit_invalidate_all(void)
{
    if (g_cache)
        memset(g_cache, 0, sizeof(CacheEntry) * kCacheSize);
    /* Safe to reclaim RWX bump pool because invalidation only occurs outside JS execution (page navigation/purge) */
    g_xexJitUsed = 0;
    g_jitPoolUsed = 0;
}
