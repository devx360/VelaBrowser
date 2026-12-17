# VelaBrowser Xbox 360 — Development History & Archive Status

**Last Updated:** 2026-12-17  
**Status:** Archived  
**Latest Verified Build:** **64/64 Xenia Canary Self-Test PASS** · **0 XBDM** · **0 VMX128 / PPC32BE hazards**

---

## Completed Milestones (1 – 11)

1. **Real `<iframe>` Support + `XboxDatabaseProvider` + `WTF__SIMDUTF` PPC32BE Fix**
   - `XboxFrameLoaderClient::createFrame()` → real `LocalFrame::createSubframe(...)` + cross-origin `postMessage`.
   - `XboxDatabaseProvider` prevents worker `IDBConnectionToServer` crashes.
   - Fixed legacy `and.` (64-bit `Rc=1`) hazard in `WTF__SIMDUTF.obj`.

2. **Mouse / Pointer JS Events & 60 FPS GPU Hardware Cursor** (`e97bbd1`, `f7be3be`, `8bfa96c`)
   - `XboxPlatformMouseEvent` (`WebKit2PlatformMouseEvent`-compatible `m_buttons=1`, `UserDriven`, `mousePointerID`).
   - Eliminated Core 0 ↔ Core 1 Cairo thread race: all Cairo rendering runs exclusively on Core 1.
   - Lock-free double-buffered frame swap (`g_worker_pixels` ↔ `g_frame_pixels`) + optional 60 FPS GPU chrome hover (gated behind `#define XC_ENABLE_HOVER 0` in `tests/webcore_browser_main.cpp` for maximum runtime speed).

3. **Instant Tab Close & Fast Navigation Cancel** (`847c79a`, `f7be3be`)
   - 32 KB chunked HTML feeding (`g_nav_cancel`), instant Core 0→1 `g_xbox_net_gen` cancellation, `post_cmd()` stale-queue pruning, and duplicate `CMD_NAVIGATE` coalescing.

4. **512 MB RAM Management, Leak Fixes & Fast Internal Pages** (`87385bb`, `b170cb2`, `f7be3be`)
   - Child `<iframe>` detachment (`detachFromParent`), `XboxBlobRegistry` cleanup, `FontCache::invalidate()`, JSC `sweepSynchronously()` + `deleteAllCode()` + `shrinkFootprintWhenIdle()`, SQLite memory release, and `_heapmin()`.
   - Skipped redundant synchronous Full GC on internal-to-internal page clicks (`vela://settings`), cutting latency from ~775 ms to ~50 ms.
   - 1280px image decode downscaling (`xbox_image_decoder.cpp`) and tight `2 MB / 6 MB` `MemoryCache` limits.

5. **Parallel Prefetch & Scroll Stability** (`ba43b51`, `b58b874`)
   - CSS-priority parallel prefetch, 1.4 s synchronous parse pump cap, buffered FATX logging, and 5× faster `about:home` paint.

6. **HTTP Disk Cache (`game:\cache\`) & 12 Sleeping Tabs** (`f1eb010`, `b170cb2`)
   - FATX-safe 128 MB binary disk cache (`VCH1`, `>=4 KB` files), 8 MB / 96-entry hot RAM cache, `XC_MAX_TABS = 12`.

7. **Clean Native Web API Parity** (`d3129ba`, `c74e105`)
   - Standard Web API polyfills (`requestIdleCallback`, `URL.canParse`) without `navigator` own-property tampering or fake `window.chrome` so Google Sign-In works cleanly.

8. **Built-in Page Translation, DPI Bypass, Proxy & WireGuard/WARP** (`52fa361`, `6f23edc`, `b170cb2`)
   - Rebuilt `libcurl 8.11.1` with real `doh.c` + `socks.c`.
   - Real TLS `ClientHello` 2-byte SNI split inside `xc_curl_send()` (`xbox_curl_xnet.cpp`).
   - Omnibox translate button (targets the active UI language), OSK Proxy URL input, WireGuard/WARP (`game:\wireguard.conf`, X25519 + ChaCha20-Poly1305), and Userscripts (`game:\userscripts\*.js`).

9. **D3D9 WebGL 1.0/2.0, FFmpeg Media Pipeline & Live WebRTC** (`a34e6da`, `f17d038`, `6f23edc`, `f7be3be`)
   - Real GLSL ES 1.00 → Xenos HLSL SM3.0 transpiler + WebGL 2.0 API (UBO, `texStorage3D`, `TEXTURE_2D_ARRAY`, VAO, Instancing, FBO/RBO).
   - Xenos D3D9 `ps_3_0` BT.709 YUV420→RGB shader + FFmpeg 7.1 `libavformat` → `OpenH264`/`libvpx VP9` + `FAAD2`/`libopus` → XAudio2 bridge.
   - Live multi-peer WebRTC engine (`XcRtcPeer`: XNet UDP + STUN + BoringSSL DTLS 1.2 + `libsrtp 2.6.0`).

10. **Full PPC32BE Binary Integrity Audit & Hardening** (`6f4b9eb`, `503f9ca`, `bc47c75`, `fddb3ca`, `1457674`)
    - Audited 25 libraries / 1,903 COFF objects and rebuilt 51 stale objects (`upper32_rc1: 0`, `ldu_stdu: 0`, `vmx128_unsupported: 0`, `xbdm_imports: 0`).
    - Hardened runtime cond/TLS/icache/atomic8, cross-core network races, XAudio2 DMA UAF, and FATX SQLite VFS.

11. **Modern UX & Multilingual Font Stack** (`00e8dbd`, `239cc3e`)
    - `NotoSans` + `DejaVuSans` + `DroidSansFallback` (CJK) + `NotoEmoji` 4-tier font chain, bookmarks bar, incognito tab, Brave search, time-range history clear, custom PNG wallpaper, and fixed 5 homepage shortcuts (YouTube, GitHub, Wikipedia, Reddit, Google).

---

## Archive Notes for Future Contributors
1. **Native Video Playback (`ENABLE_VIDEO=1`):** Current `<video>` support runs through a JS/MSE + FFmpeg `libavformat` + `<canvas>` bridge. Smooth 360p/480p video playback requires rebuilding WebCore with `ENABLE_VIDEO=1`, adding FFmpeg `libavcodec` (for H.264 High Profile), writing a native `MediaPlayerPrivateXbox` with a background decode thread + A/V sync queue, and presenting YUV420 frames directly via the existing Xenos D3D9 `ps_3_0` YUV→RGB shader.
2. **512 MB RAM & 2005 CPU Limits:** Heavy desktop SPAs (desktop YouTube, reCAPTCHA Enterprise, Cloudflare Turnstile) benefit from automatic mobile-site routing or an optional remote-rendering proxy mode.
3. **LAN Developer Bridge:** Streaming `vela.log` and hot-updating `VelaBrowser.xex` over LAN TCP eliminates USB swap cycles during hardware debugging.
