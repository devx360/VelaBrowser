# VelaBrowser Dependency & License Inventory

This file is a local source inventory, not a completed release SBOM or legal compliance review. **A license for newly authored project code has not yet been selected.**

| Dependency | Current Scope / License Notices |
|---|---|
| WPE WebKit 2.54.0 / WTF / JSC / WebCore | Upstream per-file LGPL/BSD and other notices; `Source/*/LICENSE*` and file headers preserved. No single umbrella license applies. |
| LLVM libc++ 20.1.5 / libc++abi 20.1.5 | `third_party/*20-upstream/LICENSE.TXT`; Apache-2.0 WITH LLVM-exception and per-file notices. |
| HTTPS legacy libc++ pin | `d9040c75cfea5928c804ab7c235fed06a63f743a`; `LICENSE.TXT` preserved; kept separate from the modern JSC runtime. |
| ICU 74.2 source/data | `out/icu74-source/icu/LICENSE`, `resources/icu/LICENSE.txt`; Unicode/ICU and bundled notices. |
| musl 1.2.5 selected math | `third_party/musl-math/COPYRIGHT` and per-file notices; MIT alongside Sun/Arm/BSD notices preserved. |
| BoringSSL `5298ef99bf2b2d77600b3bb74dd572027bf495be` | `third_party/boringssl-upstream/LICENSE`; OpenSSL/SSLeay/ISC/third-party terms for this exact pin apply. |
| SIMDe & other bundled WebKit third-party code | Upstream per-file `LICENSE`; full linked closure must be audited before public binary distribution. |
| OpenXeChain LLVM 20.1.5 compiler | `patches/llvm/README.md`; LLVM Apache-2.0 WITH LLVM-exception and fork source notices. |
| CA bundle | Provenance and notices under `resources/certs`. |
| Microsoft XDK / CRT / SDK | Proprietary external installation; no XDK headers, libs, tools, docs, or binaries are included in the source repository. |

`xkelib`, `xsdk`, `Input360Manager`, `XboxTLS`, and `BearSSL` are not active linked dependencies.

## Reproducible Sources

`FETCH.json` files record dependency pins, hashes, and provenance. Keeping original upstream and Xbox-staged trees separate is intentional so patch and provenance verification remain reproducible. Source exports never include proprietary XDK files or compiled `.xex` binaries.

Before any public binary release, complete a full linked-source closure, third-party notices, SBOM, project license selection, and proprietary-file audit. When statically linking LGPL WebKit code into an `.xex`, corresponding source and relinking obligations apply per file license. Codec source licenses do not grant patent licenses. DRM/Widevine and proprietary browser components are out of scope.
