# Local Open-Source Dependencies

- `boringssl/`: Xbox-patched BoringSSL sources used by the compiler.
- `boringssl-upstream/`: Unmodified BoringSSL revision `5298ef99bf2b2d77600b3bb74dd572027bf495be`.
- `libcxx-upstream/`: `libc++` revision `d9040c75cfea5928c804ab7c235fed06a63f743a` used by the HTTPS target.
- `libcxx-xbox/include/`: Xbox-configured `libc++` headers.

The JSC target also uses `libcxx20-upstream`, `libcxx20-xbox`, `libcxxabi20-upstream` (20.1.5), `musl-math` (selected math sources from 1.2.5), and `musl-xbox` adaptations. Do not mix or delete the legacy HTTPS runtime files alongside these.
ICU 74.2 public sources live under `../out/icu74-source/icu`, and the big-endian data table lives under `../resources/icu`.

Download provenance is recorded in `FETCH.json` inside the upstream directories. BoringSSL modifications are maintained in `patches/boringssl/xbox360.patch`; keep source changes in that patch so `build.cmd` can regenerate the patched tree cleanly from upstream. Compiled objects and test outputs live only under `out/`. Microsoft XDK headers and libraries are never copied into these directories.
- `wpewebkit/`: Unmodified WPE WebKit 2.54.0 sources (never edit in place).
