/*
 * Xbox 360 PPC32 Big-Endian Baseline Loop JIT for JavaScriptCore (WPE WebKit 2.54.0).
 * Compiles hot JSC CodeBlock bytecodes into native PowerISA 2.02 machine code in RWX memory.
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Called from LLIntSlowPaths::llint_loop_osr when a JS loop becomes hot.
 * Returns 0 if not JITted (CLoop continues normally).
 * Returns nextPcOffset (>= 1) if native PPC32BE machine code executed and exited/bailed out.
 */
uint32_t xc_ppc32_jit_try_loop_osr(void* callFrame, const void* pc);

/*
 * Self-test gate: emits & executes raw PPC32BE machine code (ALU, loops, FPU double)
 * in Xbox 360 RWX memory with dcbst/sync/icbi/isync cache flush.
 * Returns 1 on PASS, negative error code on FAIL.
 */
int xc_ppc32_jit_verify_raw_exec(void);

/* Query live JSC PPC32BE JIT compilation & execution statistics. */
void xc_ppc32_jit_get_stats(unsigned* outCompiled, unsigned* outExecs, unsigned* outBailouts, unsigned* outCodeBytes);

/* Invalidate cached CodeBlock* entries on page navigation/GC (prevents stale reused CodeBlock* crashes). */
void xc_ppc32_jit_invalidate_all(void);

#ifdef __cplusplus
}
#endif
