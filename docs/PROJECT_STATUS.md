# VelaBrowser — Project Status & Evidence Summary

**Status:** Archived (2026-12-17)  
**Product:** Native Xbox 360 port of **WPE WebKit 2.54.0** (`VelaBrowser.xex`)  
**Upstream Engine:** `third_party/wpewebkit/` (gitignored; never modified in place)

## Summary

`VelaBrowser.xex` compiles and links cleanly (`link: 0`, `imports: 0`, `imagexex: 0`, 0 `XBDM`, 0 PPC32BE/VMX128 hazards) and passes **64/64 automated self-test gates** on Xenia Canary (`COMPLETE pass=1 failures=0`). It has also been tested on physical retail modded Xbox 360 hardware with live HTTPS/HTTP2 internet browsing (Google, Wikipedia, GitHub, Reddit, DuckDuckGo).

| Subsystem | Status | Verification Scope |
|---|---|---|
| Retail XEX title, D3D9 60 FPS present, XInput, OSK, FATX I/O | Verified | Physical Xbox 360 + Xenia Canary |
| IPv4 DNS / TCP / XNet + BoringSSL TLS 1.3 + `libcurl 8.11.1` + `nghttp2` | Verified | Physical Xbox 360 + 64/64 self-test |
| WPE WebKit 2.54.0 (WTF, JSC CLoop + PPC32 JIT, WebCore, ICU 74.2 BE) | Verified | Physical Xbox 360 + 64/64 self-test |
| Cairo + Pixman + FreeType + HarfBuzz + Noto/DejaVu/CJK/Emoji + WOFF2 | Verified | Physical Xbox 360 + 64/64 self-test |
| HTML5 / CSS3 / DOM / `<iframe>` / Canvas 2D / SVG (`libxml2`) / WebP | Verified | Physical Xbox 360 + 64/64 self-test |
| SQLite3 FATX VFS (Cookies, `localStorage`, `IndexedDB`, `CacheStorage`) | Verified | Physical Xbox 360 + 64/64 self-test |
| WebCrypto (`BoringSSL`), WebAssembly (`wasm3`), WebSocket, WebRTC | Verified | 64/64 self-test |
| WebGL 1.0/2.0 API + GLSL→HLSL SM3.0 transpiler | Partial | 64/64 self-test (API + SM3.0 compile verified) |
| HTML5 `<video>` / MSE | Partial | JS/MSE + FFmpeg `libavformat` + OpenH264/libvpx bridge (`ENABLE_VIDEO=0`); native streaming playback not completed |
| DRM / Widevine / Multi-process Sandbox | Out of Scope | Not supported |

## Historical Early Hardware Evidence (Preserved)
- `docs/evidence/https-device-confirmation.json`: Early BoringSSL TLS 1.3 + EC 45/45 + CTR-DRBG 1200/1200 verification on hardware.
- `docs/evidence/jsc-evaluation-device.log` & `jsc-evaluation-device-confirmation.json`: Initial JSC VM + big-endian ICU 74.2 + GC verification (`COMPLETE pass=1 failures=0`).
- `docs/evidence/wpe-runtime-device.log`: Native thread/mutex/TLS runtime verification on hardware.

## Known Hardware Constraints
- **512 MiB unified RAM (no swap):** ~280–316 MiB available for web content after OS/executable/ICU/surfaces.
- **2005 in-order Xenon CPU:** Heavy anti-bot JS VMs (reCAPTCHA Enterprise, Cloudflare Turnstile) and multi-megabyte desktop SPAs (desktop YouTube) hit CPU/RAM limits.
- **Native Video:** Requires rebuilding WebCore with `ENABLE_VIDEO=1`, adding `libavcodec`, and implementing a native `MediaPlayerPrivateXbox` directly feeding the Xenos D3D9 YUV→RGB shader.

See [docs/BUILDING.md](BUILDING.md) and [docs/DEVELOPMENT_PLAN.md](DEVELOPMENT_PLAN.md) for complete build commands and milestone history.
