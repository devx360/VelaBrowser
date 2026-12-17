# Xbox 360 XDK Interop LLVM Patches

Base revision: `OpenXeChain/llvm` `890b83f6c8259a8899e182a5f7d9cf39c64131cc` (LLVM 20.1.5).  
The local compiler tree under `toolchain/llvm` is already patched; do not reapply on top of it. Upstream files are licensed under Apache-2.0 WITH LLVM-exception. This package contains no proprietary XDK files.

| Order | Patch | Contents |
|---|---|---|
| 1 | `0001-xdk-relative-branch-addends.patch` | XDK `REL24`/`REL14` PC-relative addend fix |
| 2 | `0002-experimental-xdk-i32-stack.patch` | Initial narrow homogeneous i32 stack experiment (kept for historical negative control) |
| 3 | `0003-experimental-xdk-lr-frame.patch` | Initial LR save slot and frame reservation |
| 4 | `0004-xdk-scalar-abi.patch` | GPR64/FP/BP, mixed/i64/FP/varargs, POD/sret, frontend data model, HI/LO/PAIR, and TLS guard fixes |

On a clean checkout of the exact base revision, apply the patches **in order** with `git apply <patch-path>`, verifying each step. Then run from the repository root:

```powershell
.\tools\build\configure-openxechain.ps1 -Compile
.\tools\build\check-toolchain.ps1 -XdkAbi -Optimization O2 -FramePointer
```

The default work root is `toolchain/` inside the repository (override with `-WorkRoot`). The XDK remains in the user's local `XEDK` installation. The standard compiler profile is `tools/build/xbox360-clang.cfg`; pass `--config=<full-cfg-path>` when invoking the driver directly.

This profile covers the C function boundary and experimental scalar/POD ABI. It does not provide VMX128/vector ABI, C++ class ABI interop, exceptions/unwind, or a full runtime. `-femulated-tls` requires a separate platform runtime. The verified linker chain is XDK linker `10.00.11886` + `imagexex`.

Current evidence: [TOOLCHAIN_ABI_RESULT.md](../../docs/TOOLCHAIN_ABI_RESULT.md) (12 static + 6 frame + 83 host instruction-model checks passing across O0/O1/O2/O3).

`tools/build/export-llvm-abi-patch.py <checkout>` verifies the base pin, applies the first three patches to a temporary index, exports the fourth patch, and checks that the full series matches the tracked working tree without mutating the Git index or working files.
