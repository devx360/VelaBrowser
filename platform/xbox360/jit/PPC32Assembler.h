/*
 * PowerPC 32-bit Big-Endian (PowerISA 2.02 / Xbox 360 Xenon) Machine Code Assembler
 * Inspired by TenFourFox PPC32BE Assembler & WebKit JSC MacroAssembler architecture.
 */
#pragma once

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <vector>

extern "C" {
void* xc_rt_vm_alloc_rwx(unsigned long size);
int xc_rt_vm_protect_rwx(void* address, unsigned long size);
int xc_rt_vm_free_rwx(void* address);
void xc_rt_vm_flush_icache(void* address, unsigned long size);
}

namespace XcJit {

enum GPR : uint8_t {
    r0 = 0, r1 = 1, r2 = 2, r3 = 3, r4 = 4, r5 = 5, r6 = 6, r7 = 7,
    r8 = 8, r9 = 9, r10 = 10, r11 = 11, r12 = 12, r13 = 13, r14 = 14, r15 = 15,
    r16 = 16, r17 = 17, r18 = 18, r19 = 19, r20 = 20, r21 = 21, r22 = 22, r23 = 23,
    r24 = 24, r25 = 25, r26 = 26, r27 = 27, r28 = 28, r29 = 29, r30 = 30, r31 = 31,
    sp = r1
};

enum FPR : uint8_t {
    f0 = 0, f1 = 1, f2 = 2, f3 = 3, f4 = 4, f5 = 5, f6 = 6, f7 = 7,
    f8 = 8, f9 = 9, f10 = 10, f11 = 11, f12 = 12, f13 = 13, f14 = 14, f15 = 15,
    f16 = 16, f17 = 17, f18 = 18, f19 = 19, f20 = 20, f21 = 21, f22 = 22, f23 = 23,
    f24 = 24, f25 = 25, f26 = 26, f27 = 27, f28 = 28, f29 = 29, f30 = 30, f31 = 31
};

/* PowerPC CR0 condition encodings: (BO << 5) | BI */
enum Condition : uint16_t {
    /* CR0 bits: 0=LT, 1=GT, 2=EQ, 3=SO/UN */
    /* BO=12 (01100): branch if CR[BI]==1; BO=4 (00100): branch if CR[BI]==0 */
    CondLT = (12u << 5) | 0u,
    CondGT = (12u << 5) | 1u,
    CondEQ = (12u << 5) | 2u,
    CondSO = (12u << 5) | 3u, /* Summary Overflow / FP Unordered */
    CondGE = (4u  << 5) | 0u, /* !LT */
    CondLE = (4u  << 5) | 1u, /* !GT */
    CondNE = (4u  << 5) | 2u, /* !EQ */
    CondNS = (4u  << 5) | 3u, /* !SO / FP Ordered */
};

class PPC32Assembler {
public:
    PPC32Assembler() { m_code.reserve(256); }

    size_t pos() const { return m_code.size(); } /* in 32-bit instructions */
    size_t byteSize() const { return m_code.size() * 4u; }
    const uint32_t* data() const { return m_code.data(); }
    bool hasOverflowed() const { return m_overflow; }

    void emit(uint32_t insn) { m_code.push_back(insn); }

    /* ---- Basic encoding helpers (PowerISA 2.02) ---- */
    static constexpr uint32_t dsForm(uint32_t op, uint32_t r, uint32_t a, int16_t disp)
    {
        return (op << 26) | ((r & 31u) << 21) | ((a & 31u) << 16) | (static_cast<uint16_t>(disp) & 0xFFFCu);
    }
    static constexpr uint32_t dForm(uint32_t op, uint32_t d, uint32_t a, int16_t imm)
    {
        return (op << 26) | ((d & 31u) << 21) | ((a & 31u) << 16) | (static_cast<uint16_t>(imm));
    }
    static constexpr uint32_t dFormU(uint32_t op, uint32_t s, uint32_t a, uint16_t uimm)
    {
        return (op << 26) | ((s & 31u) << 21) | ((a & 31u) << 16) | uimm;
    }
    static constexpr uint32_t xForm(uint32_t op, uint32_t d, uint32_t a, uint32_t b, uint32_t xo, bool rc = false)
    {
        return (op << 26) | ((d & 31u) << 21) | ((a & 31u) << 16) | ((b & 31u) << 11) | ((xo & 1023u) << 1) | (rc ? 1u : 0u);
    }
    static constexpr uint32_t xoForm(uint32_t op, uint32_t d, uint32_t a, uint32_t b, uint32_t xo, bool oe = false, bool rc = false)
    {
        return (op << 26) | ((d & 31u) << 21) | ((a & 31u) << 16) | ((b & 31u) << 11)
            | (oe ? (1u << 10) : 0u) | ((xo & 511u) << 1) | (rc ? 1u : 0u);
    }
    static constexpr uint32_t mForm(uint32_t op, uint32_t s, uint32_t a, uint32_t sh, uint32_t mb, uint32_t me, bool rc = false)
    {
        return (op << 26) | ((s & 31u) << 21) | ((a & 31u) << 16) | ((sh & 31u) << 11)
            | ((mb & 31u) << 6) | ((me & 31u) << 1) | (rc ? 1u : 0u);
    }
    static constexpr uint32_t aForm(uint32_t op, uint32_t d, uint32_t a, uint32_t b, uint32_t c, uint32_t xo, bool rc = false)
    {
        return (op << 26) | ((d & 31u) << 21) | ((a & 31u) << 16) | ((b & 31u) << 11)
            | ((c & 31u) << 6) | ((xo & 31u) << 1) | (rc ? 1u : 0u);
    }

    /* ---- Immediates & Moves ---- */
    void nop() { emit(0x60000000u); }
    void li(GPR rd, int16_t imm) { emit(dForm(14, rd, 0, imm)); }
    void lis(GPR rd, int16_t imm) { emit(dForm(15, rd, 0, imm)); }
    void mr(GPR rd, GPR rs) { if (rd != rs) or_(rd, rs, rs); }

    void loadImm32(GPR rd, uint32_t val)
    {
        int32_t sval = static_cast<int32_t>(val);
        if (sval >= -32768 && sval <= 32767) {
            li(rd, static_cast<int16_t>(sval));
        } else {
            lis(rd, static_cast<int16_t>(val >> 16));
            uint16_t lo = static_cast<uint16_t>(val & 0xFFFFu);
            if (lo != 0)
                ori(rd, rd, lo);
        }
    }

    /* ---- Integer ALU ---- */
    void addi(GPR rd, GPR ra, int16_t imm) { emit(dForm(14, rd, ra, imm)); }
    void addis(GPR rd, GPR ra, int16_t imm) { emit(dForm(15, rd, ra, imm)); }
    void add(GPR rd, GPR ra, GPR rb) { emit(xoForm(31, rd, ra, rb, 266, false, false)); }
    void add_(GPR rd, GPR ra, GPR rb) { emit(xoForm(31, rd, ra, rb, 266, false, true)); }
    void addo_(GPR rd, GPR ra, GPR rb) { emit(xoForm(31, rd, ra, rb, 266, true, true)); }
    /* Note PowerPC subf rd, ra, rb computes rd = rb - ra */
    void subf(GPR rd, GPR ra, GPR rb) { emit(xoForm(31, rd, ra, rb, 40, false, false)); }
    void subf_(GPR rd, GPR ra, GPR rb) { emit(xoForm(31, rd, ra, rb, 40, false, true)); }
    void subfo_(GPR rd, GPR ra, GPR rb) { emit(xoForm(31, rd, ra, rb, 40, true, true)); }
    void sub(GPR rd, GPR lhs, GPR rhs) { subf(rd, rhs, lhs); } /* rd = lhs - rhs */
    void subo_(GPR rd, GPR lhs, GPR rhs) { subfo_(rd, rhs, lhs); } /* rd = lhs - rhs, sets XER.SO & CR0.SO */

    void mullw(GPR rd, GPR ra, GPR rb) { emit(xoForm(31, rd, ra, rb, 235, false, false)); }
    void mullwo_(GPR rd, GPR ra, GPR rb) { emit(xoForm(31, rd, ra, rb, 235, true, true)); }
    void divw(GPR rd, GPR ra, GPR rb) { emit(xoForm(31, rd, ra, rb, 491, false, false)); }
    void divwu(GPR rd, GPR ra, GPR rb) { emit(xoForm(31, rd, ra, rb, 459, false, false)); }
    void neg(GPR rd, GPR ra) { emit(xoForm(31, rd, ra, 0, 104, false, false)); }
    void nego_(GPR rd, GPR ra) { emit(xoForm(31, rd, ra, 0, 104, true, true)); }

    /* ---- Bitwise & Shifts (note: PowerPC X-form puts rS in D field, rA in A field!) ---- */
    void and_(GPR ra, GPR rs, GPR rb) { emit(xForm(31, rs, ra, rb, 28, false)); }
    void andi_(GPR ra, GPR rs, uint16_t uimm) { emit(dFormU(28, rs, ra, uimm)); }
    void or_(GPR ra, GPR rs, GPR rb) { emit(xForm(31, rs, ra, rb, 444, false)); }
    void ori(GPR ra, GPR rs, uint16_t uimm) { emit(dFormU(24, rs, ra, uimm)); }
    void oris(GPR ra, GPR rs, uint16_t uimm) { emit(dFormU(25, rs, ra, uimm)); }
    void xor_(GPR ra, GPR rs, GPR rb) { emit(xForm(31, rs, ra, rb, 316, false)); }
    void xori(GPR ra, GPR rs, uint16_t uimm) { emit(dFormU(26, rs, ra, uimm)); }
    void nor(GPR ra, GPR rs, GPR rb) { emit(xForm(31, rs, ra, rb, 124, false)); }
    void not_(GPR ra, GPR rs) { nor(ra, rs, rs); }
    void slw(GPR ra, GPR rs, GPR rb) { emit(xForm(31, rs, ra, rb, 24, false)); }
    void srw(GPR ra, GPR rs, GPR rb) { emit(xForm(31, rs, ra, rb, 536, false)); }
    void sraw(GPR ra, GPR rs, GPR rb) { emit(xForm(31, rs, ra, rb, 792, false)); }
    void srawi(GPR ra, GPR rs, uint8_t sh) { emit(xForm(31, rs, ra, sh & 31u, 824, false)); }
    void rlwinm(GPR ra, GPR rs, uint8_t sh, uint8_t mb, uint8_t me) { emit(mForm(21, rs, ra, sh, mb, me, false)); }
    void extsb(GPR ra, GPR rs) { emit(xForm(31, rs, ra, 0, 954, false)); }
    void extsh(GPR ra, GPR rs) { emit(xForm(31, rs, ra, 0, 922, false)); }

    /* ---- Compares (CR0) ---- */
    void cmpw(GPR ra, GPR rb) { emit(xForm(31, 0, ra, rb, 0, false)); }
    void cmpwi(GPR ra, int16_t imm) { emit(dForm(11, 0, ra, imm)); }
    void cmplw(GPR ra, GPR rb) { emit(xForm(31, 0, ra, rb, 32, false)); }
    void cmplwi(GPR ra, uint16_t uimm) { emit(dFormU(10, 0, ra, uimm)); }

    /* ---- Special Registers ---- */
    void mflr(GPR rd) { emit(0x7C0802A6u | (static_cast<uint32_t>(rd) << 21)); }
    void mtlr(GPR rs) { emit(0x7C0803A6u | (static_cast<uint32_t>(rs) << 21)); }
    void mtctr(GPR rs) { emit(0x7C0903A6u | (static_cast<uint32_t>(rs) << 21)); }
    void mtxer(GPR rs) { emit(0x7C0103A6u | (static_cast<uint32_t>(rs) << 21)); }
    void clearXer(GPR tmp = r0) { li(tmp, 0); mtxer(tmp); }

    /* ---- Memory Load / Store (Big-Endian) ---- */
    void ld(GPR rd, int16_t disp, GPR ra) { emit(dsForm(58, rd, ra, disp)); }
    void std_(GPR rs, int16_t disp, GPR ra) { emit(dsForm(62, rs, ra, disp)); }
    void lwz(GPR rd, int16_t disp, GPR ra) { emit(dForm(32, rd, ra, disp)); }
    void lwzx(GPR rd, GPR ra, GPR rb) { emit(xForm(31, rd, ra, rb, 23, false)); }
    void lhz(GPR rd, int16_t disp, GPR ra) { emit(dForm(40, rd, ra, disp)); }
    void lbz(GPR rd, int16_t disp, GPR ra) { emit(dForm(34, rd, ra, disp)); }
    void stw(GPR rs, int16_t disp, GPR ra) { emit(dForm(36, rs, ra, disp)); }
    void stwx(GPR rs, GPR ra, GPR rb) { emit(xForm(31, rs, ra, rb, 151, false)); }
    void stwu(GPR rs, int16_t disp, GPR ra) { emit(dForm(37, rs, ra, disp)); }
    void sth(GPR rs, int16_t disp, GPR ra) { emit(dForm(44, rs, ra, disp)); }
    void stb(GPR rs, int16_t disp, GPR ra) { emit(dForm(38, rs, ra, disp)); }
    void lfd(FPR fd, int16_t disp, GPR ra) { emit(dForm(50, fd, ra, disp)); }
    void stfd(FPR fs, int16_t disp, GPR ra) { emit(dForm(54, fs, ra, disp)); }
    void lfs(FPR fd, int16_t disp, GPR ra) { emit(dForm(48, fd, ra, disp)); }
    void stfs(FPR fs, int16_t disp, GPR ra) { emit(dForm(52, fs, ra, disp)); }

    /* ---- Floating-Point (64-bit IEEE-754 Double on Xenon) ---- */
    void fmr(FPR fd, FPR fb) { emit(xForm(63, fd, 0, fb, 72, false)); }
    void fneg(FPR fd, FPR fb) { emit(xForm(63, fd, 0, fb, 40, false)); }
    void fabs_(FPR fd, FPR fb) { emit(xForm(63, fd, 0, fb, 264, false)); }
    void fadd(FPR fd, FPR fa, FPR fb) { emit(aForm(63, fd, fa, fb, 0, 21, false)); }
    void fsub(FPR fd, FPR fa, FPR fb) { emit(aForm(63, fd, fa, fb, 0, 20, false)); }
    void fmul(FPR fd, FPR fa, FPR fc) { emit(aForm(63, fd, fa, 0, fc, 25, false)); }
    void fdiv(FPR fd, FPR fa, FPR fb) { emit(aForm(63, fd, fa, fb, 0, 18, false)); }
    void fsqrt(FPR fd, FPR fb) { emit(aForm(63, fd, 0, fb, 0, 22, false)); }
    void fctiwz(FPR fd, FPR fb) { emit(xForm(63, fd, 0, fb, 15, false)); }
    void fcfid(FPR fd, FPR fb) { emit(xForm(63, fd, 0, fb, 846, false)); }
    void fcmpu(FPR fa, FPR fb) { emit(xForm(63, 0, fa, fb, 0, false)); }

    /* ---- Branches & Calls ---- */
    void blr() { emit(0x4E800020u); }
    void bctr() { emit(0x4E800420u); }
    void bctrl() { emit(0x4E800421u); }

    /* Emit unconditional branch placeholder; returns instruction index for patchB() */
    size_t bPlaceholder()
    {
        size_t idx = m_code.size();
        emit(18u << 26); /* b 0 */
        return idx;
    }

    void bTo(size_t targetIdx)
    {
        size_t idx = bPlaceholder();
        patchB(idx, targetIdx);
    }

    /* Emit conditional branch placeholder; returns instruction index for patchBC() */
    size_t bcPlaceholder(Condition cond)
    {
        size_t idx = m_code.size();
        uint32_t bo = (static_cast<uint32_t>(cond) >> 5) & 31u;
        uint32_t bi = static_cast<uint32_t>(cond) & 31u;
        emit((16u << 26) | (bo << 21) | (bi << 16));
        return idx;
    }

    void bcTo(Condition cond, size_t targetIdx)
    {
        size_t idx = bcPlaceholder(cond);
        patchBC(idx, targetIdx);
    }

    void patchB(size_t branchIdx, size_t targetIdx)
    {
        int32_t deltaBytes = static_cast<int32_t>(targetIdx - branchIdx) * 4;
        if (deltaBytes < -33554432 || deltaBytes > 33554428) {
            m_overflow = true;
            return;
        }
        uint32_t liField = static_cast<uint32_t>(deltaBytes) & 0x03FFFFFCu;
        m_code[branchIdx] = (m_code[branchIdx] & 0xFC000003u) | liField;
    }

    void patchBC(size_t branchIdx, size_t targetIdx)
    {
        int32_t deltaBytes = static_cast<int32_t>(targetIdx - branchIdx) * 4;
        if (deltaBytes < -32768 || deltaBytes > 32764) {
            m_overflow = true;
            return;
        }
        uint32_t bdField = static_cast<uint32_t>(deltaBytes) & 0x0000FFFCu;
        m_code[branchIdx] = (m_code[branchIdx] & 0xFFFF0003u) | bdField;
    }

    /* Call an absolute 32-bit C/C++ function address via CTR (preserves XDK ABI) */
    void callAbs(void* fnAddr, GPR tmp = r12)
    {
        loadImm32(tmp, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(fnAddr)));
        mtctr(tmp);
        bctrl();
    }

    /*
     * Xbox 360 XDK / Clang PPC32BE standard prologue/epilogue.
     * Reserves 16-byte aligned stack frame with 80 bytes linkage/param area +
     * 16 bytes local scratch (at sp+80..sp+95 for int<->double conversions) +
     * 64-bit saved LR and callee-save GPRs [firstSavedGpr .. r31] using std/ld
     * (matching Clang --target=ppc32-xbox360 which preserves all 64 bits of r14..r31).
     */
    static int16_t computeFrameSize(int firstSavedGpr)
    {
        int numSaved = (firstSavedGpr <= 31) ? (32 - firstSavedGpr) : 0;
        int raw = 96 + (numSaved + 1) * 8 + 16; /* 80 ABI + 16 scratch + 64-bit LR + 64-bit saved GPRs */
        return static_cast<int16_t>((raw + 15) & ~15);
    }

    void emitPrologue(int firstSavedGpr, int16_t frameSize)
    {
        mflr(r0);
        stwu(sp, static_cast<int16_t>(-frameSize), sp);
        std_(r0, static_cast<int16_t>(frameSize - 8), sp);
        int16_t saveOff = static_cast<int16_t>(frameSize - 16);
        for (int g = 31; g >= firstSavedGpr; --g) {
            std_(static_cast<GPR>(g), saveOff, sp);
            saveOff = static_cast<int16_t>(saveOff - 8);
        }
    }

    void emitEpilogue(int firstSavedGpr, int16_t frameSize)
    {
        int16_t saveOff = static_cast<int16_t>(frameSize - 16);
        for (int g = 31; g >= firstSavedGpr; --g) {
            ld(static_cast<GPR>(g), saveOff, sp);
            saveOff = static_cast<int16_t>(saveOff - 8);
        }
        ld(r0, static_cast<int16_t>(frameSize - 8), sp);
        mtlr(r0);
        addi(sp, sp, frameSize);
        blr();
    }

    /* Emit int32 (in srcGpr) -> IEEE-754 double (in dstFpr) using Xenon 64-bit fcfid via stack scratch [sp+80] */
    void convertInt32ToDouble(FPR dstFpr, GPR srcGpr, GPR tmp = r11)
    {
        /* Sign-extend 32-bit int to 64-bit big-endian integer at [sp+80..sp+87]: hi = src >> 31, lo = src */
        srawi(tmp, srcGpr, 31);
        stw(tmp, 80, sp);
        stw(srcGpr, 84, sp);
        lfd(dstFpr, 80, sp);
        fcfid(dstFpr, dstFpr);
    }

    /* Copy generated PPC32BE machine code into RWX buffer and flush Xenon icache */
    bool finalizeTo(void* rwxDst) const
    {
        if (!rwxDst || m_code.empty() || m_overflow)
            return false;
        size_t bytes = byteSize();
        memcpy(rwxDst, m_code.data(), bytes);
        xc_rt_vm_flush_icache(rwxDst, static_cast<unsigned long>(bytes));
        return true;
    }

private:
    std::vector<uint32_t> m_code;
    bool m_overflow = false;
};

} // namespace XcJit
