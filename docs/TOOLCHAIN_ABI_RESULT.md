# Clang / XDK Scalar ABI Verification Result (2026-10-09)

The patched OpenXeChain LLVM 20.1.5 compiler regression corpus passed across all optimization levels (`O0`/`O1`/`O2`/`O3`): 12 static image checks, 6 frame checks, and 83 host instruction-model checks, linked cleanly with XDK `link.exe` (`10.00.11886`) and `imagexex`. For overall browser status, see [PROJECT_STATUS.md](PROJECT_STATUS.md).

## Key Compiler Fixes
- **64-bit Nonvolatile GPR Preservation:** Saves/restores full 64-bit nonvolatile GPRs via `std`/`ld`, including frame/base pointer aliases, large/dynamic/aligned frames, and LR save slots.
- **Scalar & Mixed Argument Passing:** Separates 32-bit pointers from 64-bit integers in 64-bit GPRs; handles mixed integer/FP arguments, 13 FP registers, and stack spill slots.
- **Varargs & Aggregates:** Implements 8-byte home slots, pointer-based `va_list`, GPR copies for fixed FP args, 64-bit POD aggregate slices, small struct returns, and hidden `sret` pointers preserved across nested calls.
- **Frontend Data Model:** 32-bit pointers/`long`, 64-bit `long double`, 16-bit `wchar_t`, signed `char`, and MSVC bitfield layout.
- **Relocations:** Fixes `REL24`/`REL14` PC-relative addends alongside `REFHI`/`REFLO`/`PAIR` addends, `@h`/`@ha` semantics, and half16 immediate fixups.
- **Safety Guards:** Rejects unsupported call signatures and native TLS instead of silently emitting broken code; disables tail-call reuse on the XDK ABI path.

## Standard Compiler Profile
`tools/build/xbox360-clang.cfg` configures `ppc32-xbox360`, base PPC CPU, 64-bit GPR support, and `-femulated-tls` while disabling Altivec/VSX, exceptions, RTTI, stack protector, unwind tables, and sibling-call optimization. Additional PPC32BE safety flags (`-mllvm -disable-ppc-cmp-opt`, `-mllvm -enable-global-merge=false`, `-mllvm -disable-ppc-preinc`) prevent `MSR[SF]=0` upper-32-bit `Rc=1` hazards, `.L_MergedGlobals` collisions, and `ldu`/`stdu` instructions.

```powershell
.\tools\build\configure-openxechain.ps1 -Compile
.\tools\build\check-toolchain.ps1 -XdkAbi -Optimization O2 -FramePointer
```

## Verification Matrix

| Configuration | Preserved Probe Output (under `toolchain/`) | Static / Frame / Model |
|---|---|---|
| `O0`, shared cfg | `probe-c32eafec786845b98bc49e73f76c6e94` | 12 / 6 / 83 PASS |
| `O1`, shared cfg | `probe-015914f9f8e84e198770709a21511194` | 12 / 6 / 83 PASS |
| `O2`, frame pointer, shared cfg | `probe-25103827b0aa4c868a50068459e1f2a3` | 12 / 6 / 83 PASS |
| `O3`, shared cfg | `probe-53e993e1cf7441a0804fabe6538fe6a2` | 12 / 6 / 83 PASS |

Compiler SHA-256: `6231917B010F8FF10927455F1FBE16F8096381EBBB2B12CAB628A59E5DB70DD8`.

## Patch Series
Base pin: `OpenXeChain/llvm` `890b83f6c8259a8899e182a5f7d9cf39c64131cc`. All four patches live under `patches/llvm/` and are verified via `tools/build/export-llvm-abi-patch.py`.
