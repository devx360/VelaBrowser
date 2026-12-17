# WPE WebKit 2.54.0 Xbox 360 Porting Roadmap (Historical Record)

This table documents the stage-by-stage progression from initial JSC bootstrap to the archived 64/64-gate `VelaBrowser.xex` build.

| Stage | Milestone | Outcome |
|---|---|---|
| 0 | Initial JSC evaluation XEX on hardware | **PASS** — 16 scripts, syntax-error, 16 GC rounds, `COMPLETE pass=1 failures=0` (`docs/evidence/jsc-evaluation-device.log`) |
| 1 | JSC correctness & runtime hardening | **PASS** — 39 scripts + 12-round GC stress (`COMPLETE pass=1 failures=0`) |
| 2 | WebCore minimal dependency & build map | **DONE** — Selected Cairo + Pixman + FreeType + HarfBuzz; rejected big-endian-unsupported Skia (`docs/WEBCORE_PORT_MAP.md`) |
| 3 | CPU Cairo surface + FreeType text + D3D9 upload | **PASS** — `CairoD3DSurfaceTest.xex` (`pitch=5120`, `upload_ms=11.28`, `COMPLETE pass=1 failures=0`) |
| 4 | Real static WebCore HTML rendering | **PASS** — `WebCoreStaticHtmlTest.xex` (`COMPLETE pass=1 failures=0`) |
| 5 | CSS + DOM / JSC bindings + Canvas 2D | **PASS** — `WebCoreDomJscTest.xex` (7/7 PASS, big-endian Canvas 2D fix) |
| 6 | WebCore resource loading + BoringSSL TLS 1.3 | **PASS** — `boringssl.lib` (260/260 PPC32BE) + XNet + `cacert.pem` + gzip + redirect + cancel |
| 7 | Interactive browser shell, tabs & storage | **PASS** — Cairo browser chrome, fullscreen mode, up to 12 sleeping tabs, smart Omnibox, external `lang/*.lang` packs, settings UI, XInput + OSK |
| 8 | Modern Web APIs, HTTP/2, HTTP/3, SQLite, WebCrypto, Wasm | **PASS** — `libcurl 8.11.1`, `nghttp2 1.64.0`, `ngtcp2`/`nghttp3`, `libxml2 2.13.5`, `libwebp 1.4.0`, `libwoff2` + `brotli`, `libwasm3`, full BoringSSL WebCrypto, SQLite3 FATX VFS (`localstorage.db`, `idb.db`, `cache.db`), ServiceWorker, WebSocket, WebRTC |
| 9 | Media codecs & audio/video bridges | **PASS (Self-Test)** — FFmpeg 7.1 `libavformat`, `dav1d 1.4.3`, `OpenH264 2.4.1`, `libvpx 1.14.1`, `FAAD2 2.11.1`, `libopus 1.5.2`, `nestegg`, XAudio2 sink, Xenos D3D9 `ps_3_0` YUV420→RGB shader |
| 10 | WebGL 1.0/2.0 API, GLSL→HLSL SM3.0 & PPC32BE Audit | **PASS (64/64)** — `xbox_webgl_3d.cpp` + `xbox_glsl_vm.cpp` + `xc_gpu_d3d9_compile_glsl_sm3`, full 1,903-object PPC32BE audit (`0` `upper32_rc1`, `0` `ldu/stdu`, `0` VMX128 hazards, `0` `XBDM`) |

## Remaining Real-World Limits
- **Native `<video>` (`ENABLE_VIDEO=1`):** Current media bridge runs in JS over `ENABLE_VIDEO=0`; real-time streaming playback requires rebuilding WebCore with `ENABLE_VIDEO=1`, adding `libavcodec`, and writing a native `MediaPlayerPrivateXbox`.
- **DRM / Widevine:** Not supported (out of scope).
- **Hardware Ceiling:** 512 MiB unified RAM (no swap) and 2005 in-order Xenon CPU limit heavy desktop SPAs and anti-bot JS VMs.
