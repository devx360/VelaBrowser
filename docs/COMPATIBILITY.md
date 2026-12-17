# Compatibility & Verification Matrix

| Subsystem | Current Status |
|---|---|
| Native retail title / D3D9 / XInput / FATX files | Verified on Xenia Canary and retail modded Xbox 360 |
| IPv4 DNS / TCP / XNet | Verified on physical Xbox 360; IPv6 not supported by XNet |
| BoringSSL TLS 1.3 / SNI / CA verification | Verified (`cacert.pem` bundle); certificate bypass is never used as a compatibility hack |
| HTTP/2 (`nghttp2`), `zlib`, `brotli`, `libcurl 8.11.1` | Verified (64/64 self-test + live Xbox 360 browsing) |
| WPE WebKit 2.54.0 / JSC / WebCore | Full engine compiled and linked (`64/64 PASS` on Xenia Canary) |
| HTML5 / CSS3 / Flexbox / Grid / DOM / `<iframe>` / Canvas 2D | Working on live websites (Google, Wikipedia, GitHub, Reddit, DuckDuckGo) |
| Images (PNG / JPEG / WebP / GIF / BMP / SVG) | Native decoders working with 1280px downscale cap |
| Fonts (NotoSans / DejaVuSans / CJK / NotoEmoji / WOFF2) | 4-tier fallback chain + Brotli WOFF2 verified |
| Cookies / `localStorage` / `IndexedDB` / `CacheStorage` | SQLite FATX VFS backed, verified |
| WebSocket / `fetch` / XHR / ServiceWorker | Verified |
| WebCrypto (`SHA-256`, `ECDSA P-256`) & `WebAssembly` (`wasm3`) | Verified |
| WebGL 1.0 / 2.0 API + GLSL→HLSL SM3.0 | API and shader transpiler verified; full WebGL 2.0 GPU rasterization is partial |
| WebRTC (`RTCPeerConnection`, DataChannel, XNet UDP STUN/DTLS/SRTP) | Verified in self-test |
| HTML5 `<video>` / MSE | JS/MSE + FFmpeg `libavformat` + OpenH264/libvpx bridge only (`ENABLE_VIDEO=0` in WebCore); real-time streaming playback requires `ENABLE_VIDEO=1` + `libavcodec` + native `MediaPlayerPrivateXbox` |
| DRM / Widevine / Sandboxing | Not supported (out of scope) |

## Verification Strategy
- **Self-Test Gate:** 64 automated deterministic checks (`run-selftest.flag`) run on Xenia Canary (`COMPLETE pass=1 failures=0`).
- **Binary Integrity Gate:** `tools/build/audit-ppc32be-binary.py` verifies `0` `upper32_rc1`, `0` `ldu/stdu`, `0` unsupported VMX128 instructions, and `0` `XBDM` imports.
- **Live Hardware Smoke Tests:** Real websites tested on physical Xbox 360 hardware with `vela.log` telemetry.
