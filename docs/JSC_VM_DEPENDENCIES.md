# JavaScriptCore evaluation target dependencies

The full upstream JavaScriptCore evaluation XEX has been built; its device result is pending. Current handoff status: [PROJECT_STATUS.md](PROJECT_STATUS.md).
The older `JscCLoopTargetTest.xex` only checks opcode decoding and records
successful target compilation. It does not evaluate JavaScript.

## Source and runtime contracts

* WPE WebKit 2.54.0: imported source at `third_party/wpewebkit`, preserved unchanged. JSC
  source selection follows `Source/JavaScriptCore/Sources.txt`; optional
  eight-source bundles come from WebKit's own generator and preserve its
  `@no-unify` annotations. Standalone header entries are not translation units.
* LLVM libc++ 20.1.5: the separate Xbox header/runtime profile; no exceptions,
  localization or `std::filesystem`. Do not link the older libc++ profile used
  by BoringSSL into this executable.
  The real `basic_string` exports are compiled; optional numeric
  `std::sto*`/`to_string`/`to_wstring` exports are omitted while the full C99
  conversion surface is unported. JSC/ICU numeric conversion uses their own
  implementations. This is a limited libc++ profile, not a complete port.
* LLVM libc++abi 20.1.5: upstream RTTI/type-info implementation, including
  `private_typeinfo.cpp`, `stdlib_typeinfo.cpp`, `abort_message.cpp` and
  `cxa_aux_runtime.cpp`. ICU and this RTTI implementation compile with `-frtti`;
  C++ exceptions remain disabled. This is separate from enabling JIT.
* ICU 74.2: full upstream `common/sources.txt` and `i18n/sources.txt`, replacing
  the restricted property/normalization bootstrap shims. Do not link those
  bootstrap shims alongside full ICU: they would duplicate/limit ICU APIs.

The Xbox compiler's emitted IR was inspected: its target is
`ppc32-unknown-xbox360`, big-endian, 32-bit pointers; `dynamic_cast` references
`__dynamic_cast` and `__cxxabiv1` class type-info vtables. Ordinary Microsoft
desktop C++ RTTI is not a compatible replacement.

## ICU data

`resources/icu/icudt74b.dat` is the official big-endian ICU package, 30,782,896
bytes. `fetch-icu74-data.py` verifies its release SHA512 and checks the UDataInfo
endianness/charset/UTF-16/common-package header. Provenance and the data SHA256
are recorded in `resources/icu/FETCH.json`; its license accompanies the data.

The evaluation target loads `game:\icudt74b.dat` into 16-byte-aligned memory,
registers it with `udata_setCommonData`, and calls `u_init` before creating the
JS global context. The buffer remains alive for the title lifetime. Missing,
truncated, wrong-endian or rejected data fails the evaluation test. The data
file must accompany the eventual XEX; no new evaluation XEX has been produced
by the object compilation commands below.
Upstream ICU `stubdata.cpp` supplies its conventional empty default data symbol
for link closure. It cannot satisfy this target's mandatory external-data load
or `u_init` check; it does not replace Unicode property or normalization APIs.

## Xbox adapters and current limits

* Threads/mutex/TLS: real native handles and the existing C runtime bridge.
  The WebKit main thread is the actual thread that initializes WebKit, following
  upstream generic-port semantics; it can be separate from the presentation
  thread.
  Thread yield calls the native scheduler bridge. Static-initializer guards
  track recursion by native thread ID, allowing one initializer to initialize
  another without recursively locking the nonrecursive runtime mutex.
* 64-bit atomics: LLVM's sized libcall ABI is supplied by `runtime/atomic8.cpp`,
  using XDK interlocked 64-bit operations and full `sync` barriers before and
  after each operation (stronger ordering for relaxed/acquire/release requests).
  XDK's `MemoryBarrier` is only `lwsync`, so it is not used for target seq_cst.
  The implementation follows the signatures in LLVM `AtomicExpandPass.cpp`;
  sized calls require eight-byte alignment. Host tests check CAS success and
  failure/expected-value update, arithmetic wraparound, bit operations, and
  200,000 increments across four threads. The PPCBE object compiles, but target
  memory-order behavior still requires device validation.
* Evaluation: one JS mutator, concurrent GC disabled, one GC marker, polling
  traps. GC remains enabled and is exercised between script cases. Cross-thread
  register capture is not implemented; its adapter traps rather than silently
  omitting another thread's roots. Multi-mutator GC remains a later milestone.
  The signal-configuration lifecycle retains upstream state transitions and
  rejects finalization with any registered signal handlers; the Xbox no-JIT
  profile must use polling instead of pretending POSIX delivery is available.
* Entropy: existing `XNetRandom` bridge; XNet must start before ICU/JSC/WTF
  initialization. Both WTF and bmalloc use this real entropy source.
* Memory: normal/aligned bmalloc allocations share a matching allocator/free
  domain. Large virtual allocations continue through the native VM backend.
  Host tests cover alignment, grow/shrink preservation, zeroing, invalid
  alignment, overflow, and failed realloc preserving the original allocation.
* Files: CRT-backed descriptor operations. Read-only private mapping uses an
  owned buffer with a 32 MiB limit. Shared writable mapping and file locking are
  unavailable; callers must handle failure. Stable file identity is unavailable.
  Persistent bytecode-cache/shared-map support is not established by this work.
  Existence/modification-time checks, descriptor-backed temporary files with
  exclusive creation, directory creation/enumeration/deletion and Xbox path
  joining use actual XDK CRT operations. Temporary names use native entropy;
  the default writable directory is `game:\tmp` and failures are propagated.
  Non-ASCII filesystem encoding remains unverified; the first evaluation uses
  ASCII paths. Recursive directory operations reject roots and cap depth at 64.
* Locale: `XGetLanguage` mapped to language/script IDs. Region-specific user
  preferences still need `XGetLocale` integration. Unknown IDs use the shell's
  explicit English fallback. ICU uses XDK reentrant time functions and CRT
  timezone variables; timezone correctness still requires device validation.
* CPU statistics: real `GetThreadTimes` for the current thread; aggregate title
  CPU-time statistics are reported unavailable. The device shell records actual
  `GlobalMemoryStatus` totals/availability before and after evaluation.
  The Xbox memory-footprint backend conservatively uses total minus available
  bytes from the reported physical pool. It includes reservations outside the
  JS heap and is not precise title allocation accounting. Upstream's generic
  pressure backend provides no Xbox OS low-memory notifications. These readings
  must not be presented as per-component/title-heap telemetry.

## Build/verification commands

The selected C99 math functions missing from the XDK CRT come from the pinned
official musl 1.2.5 source archive (see `third_party/musl-math/FETCH.json`). Only
math objects are linked; its Linux/OS/CRT implementation is not used. Private
math headers supply only the requested floating evaluation types and the
compiler's endian constants. Automatic FP contraction is disabled for those
reference implementations. Host numeric regression passes 89 checks, including
tiny `log1p`/`expm1` inputs, subnormal `nextafter`, signed zero and NaN. This
does not establish Xbox FPU mode or exception behavior. `fma` uses native
`fmadd`, and 32-bit `lrint` uses `fctiw` with the current FPSCR rounding mode;
both instructions were confirmed in the emitted PPCBE object.

ICU must leave `U_HAVE_LIB_SUFFIX` undefined: upstream `uvernum.h` tests
`#ifdef`, so defining it to zero erroneously produces `_74U_LIB_SUFFIX_C_NAME`
symbols instead of the `_74` API names expected by JSC. The corrected common
and i18n build passes all 444 units. XNet entropy also requires `xnet.lib` at
link. LLInt's page-aligned configuration storage requires `/ALIGN:4096`.

The LiteralParser TU/unity bundle retains `-O0` and disables LLVM's optional PPC
MI peephole pass. An `-O1` experiment reached an unsupported half16ds COFF
relocation and is not the recipe. Further IR inspection found 21,701 stack
allocations in one unoptimized JSON parse function, predominantly in forced
inlined SIMDe vector emulation; stack-slot allocation was also very expensive.
The Xbox-only patch now scans strict/sloppy JSON strings with the exact scalar
predicate already provided by upstream. No global inlining rules, stack-capture
functions or JSON validation rules are replaced. The full 196-unit JSC build
passes with that patch. Device cases cover long UTF-16 strings, Unicode escapes,
escaped backslashes/tabs, rejected raw control characters, unterminated strings
and the permitted raw tab in a sloppy JS literal. Their numeric expectations
also pass host JavaScript validation, which is not Xbox execution proof.

## Produced evaluation artifact — 2026-10-15

`out/jsc-evaluation-device/JscEvaluationTest.xex` was built through the complete
XDK archive/link/import/ImageXex chain, all exit codes zero. Source coverage is
196 JSC, 162 WTF, 444 ICU and 64 support units. The XEX is 35,409,920 bytes;
the PE image size is 33.88 MiB. These are file/image measurements, not measured
VM heap or total title RAM. Hashes and commands are in that directory's
`result.json`, whose status is **built-not-device-tested**.

Copy the XEX and `icudt74b.dat` (30,782,896 bytes) to the same device directory.
Keep the accompanying ICU license and musl COPYRIGHT with the package. It logs
to `game:\jsc-evaluation.log`. Green requires native startup, the actual
Clang-to-XDK 64-bit atomic ABI check, ICU initialization, all 16 numeric script
cases, the syntax-error case and completion without reported failures. Each
script uses real `JSEvaluateScript`; GC runs between cases. The initial expected
line is `evaluate addition expected=3 actual=3 exception=0 pass=1`, with final
`COMPLETE pass=1 failures=0`. Red/timeout or a crash needs the log's last phase;
no successful Xbox VM execution is claimed until device results are received.

These are developer compilation commands, not proof of device execution:

```powershell
py tools/build/build.py --wpe-runtime-check
py tools/build/compile-jsc-llint-target-offsets.py
py tools/build/prepare-jsc-vm-codegen.py
py tools/build/test-bmalloc-heap.py
py tools/build/test-atomic8.py
py tools/build/test-musl-math.py
py tools/build/build-jsc-vm.py --all-wtf --jobs 2
py tools/build/build-jsc-vm.py --all-jsc --unified --jobs 2
py tools/build/build-jsc-vm.py --all-icu --jobs 2
```

Prepare stages must finish before the bulk compiler commands; do not regenerate
or delete `out` while a compilation is running. Headers/flags/objects and target
offsets must be consistent at final link. Reports and per-unit diagnostics are
under `out/jsc-vm`. Failed object compilation does not produce an evaluation XEX.

The integrated entry point is:

```powershell
py tools/build/build.py --jsc-evaluation-device --jobs 2
```

This also compiles the support closure, verifies the actual VM-profile settings
and offsets with upstream offlineasm, archives the target libraries, and then
attempts the real XDK link. A failed link ends the build before ImageXex.
The VM/CLoop comparison passed for all 999 extracted offset/size/constant values
on 2026-10-14. It is an ABI-layout check, not device execution.

## Source provenance and licenses

* [LLVM 20.1.5 libc++abi release](https://github.com/llvm/llvm-project/releases/tag/llvmorg-20.1.5):
  Apache-2.0 WITH LLVM-exception; full license in
  `third_party/libcxxabi20-upstream/LICENSE.TXT`. The fetch script records the
  observed release-archive SHA256 as a reproducibility pin, not as detached
  signature verification.
* [ICU 74.2 release](https://github.com/unicode-org/icu/releases/tag/release-74-2):
  ICU/Unicode terms and bundled third-party notices are in
  `resources/icu/LICENSE.txt` and the ICU source `LICENSE`.
  The data hash is from that release's `SHASUM512.txt`.
* Microsoft XDK remains a local dependency. No XDK headers, libraries or binaries
  are copied into the project by these integrations.
