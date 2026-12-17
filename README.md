# VelaBrowser (Xbox 360 — WPE WebKit 2.54.0)

> **Project Status: Archived (2026-12-17)**  
> Latest verified build: **64/64 Xenia Canary Self-Test PASS** · **0 XBDM** · **0 VMX128 / PPC32BE hazards**

**VelaBrowser** is a native **WPE WebKit 2.54.0 / WebCore / JavaScriptCore** web browser ported from scratch to the 2005 Xbox 360 (tri-core PowerPC Xenon, PPC32BE big-endian, 512 MB shared RAM, Xenos D3D9 GPU). It targets modded retail consoles (BadUpdate + XeUnshackle / RGH / Freeboot) and does **not** require DevKit (`XBDM`) libraries.

---

## Author's Note & Future Availability

I tried my best with AI (Gemini Neon) to bring this port as far as possible. HTML, CSS, and JavaScript are ported completely, and websites open and render quite well. All that remains is implementing a few missing bridges along with proper memory management and optimization.

I am stepping away from the project here because I could not succeed in fixing the remaining memory management issues—for example, once RAM fills up after opening and closing a few tabs, memory usage does not drop back down properly. This is a solvable software/allocator issue rather than a dead end, and with proper cleanup and optimization the browser should run much more smoothly.

This repository will remain active on GitHub for **1 week**, after which it will be taken down. During this time, anyone is free to fork, improve, and redistribute it—even under a completely new name—as long as they can get the browser running properly.

### Known Issues
- **Memory Cleanup:** After opening and closing a few tabs, RAM usage stays high and clicking the **Free Memory** button in the top-right corner does not bring it back down.
- **Google Sign-In ("This browser or app may not be secure"):** Until yesterday this worked flawlessly and signing into a Google account worked without any issues. After a later update it started showing the "browser may not be secure" warning and I couldn't get it working again—I'm noting this so contributors know it **was** working before and is definitely achievable.
- **CAPTCHA Interaction:** Sites can trigger CAPTCHAs (e.g., Google reCAPTCHA), but clicking/interacting inside the CAPTCHA widget does not work yet.
- **Video Playback:** Videos do not play on websites yet.
- **GitHub Layout:** On `github.com`, the hero section does not load/render properly.

### Testing & Verification Status
- **Tested on Physical Xbox 360 Hardware:** Core functionality—including **HTML, CSS, JavaScript**, image loading, browser UI features, **history & storage** (cookies, `localStorage`, `IndexedDB`, disk cache), and **DPI Bypass**—has been tested on real retail modded Xbox 360 hardware with live internet browsing.
- **Tested Only in Xenia Canary:** Several subsystems and self-test gates were verified only in the Xenia Canary emulator (`64/64 PASS`).
- **Implemented, Untested:** Features that could not be exercised in Xenia (such as live Kinect/USB Vision camera & headset mic capture, WireGuard/WARP tunneling, HTTP/3 QUIC, and live WebRTC peer sessions) are implemented in the codebase but have not been tested end-to-end on physical hardware.

---

## Installing a Prebuilt Release (Xbox 360)
1. Download `VelaBrowser-Xbox360-Release.zip` from **GitHub Releases** and extract the `VelaBrowser-App/` folder.
2. Copy `VelaBrowser-App/` to your Xbox 360 USB drive or internal HDD (`Usb0:\VelaBrowser-App\` or `Hdd1:\Apps\VelaBrowser-App\`).
3. Launch `VelaBrowser.xex` from Aurora / DashLaunch / XeXMenu.
4. *(Optional)* Verify there are no `*.flag` files in the folder so the console boots directly into the browser UI rather than headless self-test mode.

---

## Quick Navigation
- **[Build, Test & Deploy Guide (`docs/BUILDING.md`)](docs/BUILDING.md)** — Compiling individual units, linking, PPC32BE binary auditing, Xenia Canary self-tests, and Xbox 360 packaging.
- **[Development History & Technical Status (`docs/DEVELOPMENT_PLAN.md`)](docs/DEVELOPMENT_PLAN.md)** — All completed milestones, architectural decisions, and real-hardware constraints.
- **[Architecture (`docs/ARCHITECTURE.md`)](docs/ARCHITECTURE.md)** · **[Networking (`docs/NETWORKING.md`)](docs/NETWORKING.md)** · **[Memory Budget (`docs/MEMORY_BUDGET.md`)](docs/MEMORY_BUDGET.md)** · **[Licenses (`LICENSES.md`)](LICENSES.md)**

---

## Implemented Features

### Web Engine & JavaScript
- **WPE WebKit 2.54.0** — Full HTML5, CSS3, Flexbox, CSS Grid, CSS Variables, and DOM support
- **Tri-Core Xenon Architecture** — Dedicated Core 0 (D3D9/XInput), Core 1 (WebCore/JSC/Cairo), and Core 2 (Async `curl_multi` networking)
- **SVG & Canvas 2D** — Native `libxml2` SVG rendering and hardware-backed Canvas 2D
- **Real `<iframe>` Support** — Subframes with cross-origin `postMessage`
- **ES2023 JavaScriptCore** — CLoop interpreter + custom PPC32 JIT compiler
- **WebAssembly 1.0 (`wasm3`)** — Real `WebAssembly.instantiate` / `Module` / `Instance` execution
- **WebCrypto (`BoringSSL`)** — `crypto.subtle` SHA-256, ECDSA P-256, ECDH, RSA, and CSPRNG
- **Fetch, XHR, Blob URLs & ServiceWorker** — Full `URL.createObjectURL`, `blob:` fetch, and `navigator.serviceWorker` container

### Networking, Privacy & Bypass
- **`libcurl 8.11.1` + `BoringSSL` TLS 1.3** — Modern HTTPS with bundled Mozilla Root CAs (`cacert.pem`)
- **HTTP/2 & HTTP/3 QUIC** — `nghttp2` multiplexing + `ngtcp2` / `nghttp3` QUIC client
- **Brotli & Gzip Compression** — Fast `br` / `gzip` / `deflate` decoding
- **DNS-over-HTTPS (`DoH`)** — Encrypted DNS resolution (e.g. `https://1.1.1.1/dns-query`)
- **TLS SNI DPI Bypass** — User-space `ClientHello` 2-byte SNI splitting inside `xc_curl_send()`
- **VPN / Proxy Support** — `SOCKS5h`, `HTTP`, and `HTTPS` proxy tunneling with On-Screen Keyboard address input
- **WireGuard / Cloudflare WARP Crypto** — `game:\wireguard.conf` config support (X25519 + ChaCha20-Poly1305)
- **Insecure HTTP Warning** — Optional warning interstitial for plain `http://` sites
- **WebSocket (RFC 6455)** — Live bidirectional WebSockets over HTTP/2
- **128 MB FATX HTTP Disk Cache** — Persistent `game:\cache\` (`VCH1`) + 8 MB hot RAM cache + CSS-priority parallel prefetching

### Xbox 360 Hardware & Peripherals
- **Kinect & USB Vision Camera** — Live 640×480 RGB capture exposed via `navigator.mediaDevices.getUserMedia()`
- **Kinect & Xbox 360 Headset (XHV2) Microphone** — Hardware audio capture exposed via `enumerateDevices()` & `getUserMedia()` with per-site permission prompts
- **XInput Gamepad API** — Live controller buttons and analog sticks mapped to `navigator.getGamepads()`
- **Region Geolocation** — `XGetLocale()` fallback coordinates via `navigator.geolocation` with per-site permission control
- **On-Screen Keyboard (OSK) & Clipboard** — Native Xbox 360 OSK input + `navigator.clipboard` bridge
- **Retail Console Ready (`0 XBDM`)** — Automatic `Hdd1:\` and `Usb0:\` drive mounting on BadUpdate / XeUnshackle / RGH / Freeboot

### Graphics, Fonts & Media
- **60 FPS Xenos D3D9 Presentation** — Lock-free double-buffered rendering with 60 FPS hardware cursor
- **Cairo + Pixman UI** — Anti-aliased rounded browser chrome and controls
- **4-Tier Multilingual Font Stack** — `NotoSans` + `DejaVuSans` + `DroidSansFallback` (CJK) + `NotoEmoji` + `HarfBuzz` + `WOFF2` webfonts
- **Image Decoding** — PNG, JPEG, WebP, GIF, and BMP with 1280px downscale cap
- **WebGL 1.0 / 2.0 + SM3.0 Transpiler** — VAO, UBO, `texStorage3D`, Instancing, FBO/RBO + GLSL ES 1.00 → Xenos HLSL SM3.0
- **Media & Audio Codecs** — FFmpeg 7.1 `libavformat` + `OpenH264` + `libvpx VP9` + `dav1d AV1` + `FAAD2` + `libopus` + `XAudio2` + Xenos `ps_3_0` YUV420→RGB shader
- **Live WebRTC** — `RTCPeerConnection` & `RTCDataChannel` over XNet UDP (STUN, DTLS 1.2, `libsrtp 2.6.0`)

### Storage, Verification & Browser UX
- **FATX-Hardened SQLite3 VFS** — Persistent Cookies, `localStorage`, `IndexedDB` (indexes & cursors), and `CacheStorage` (`window.caches`)
- **Memory Caps & Low-RAM Trim** — Tight `MemoryCache` (2 MB/6 MB), automatic `LOW_RAM_TRIM` below 64 MiB free, and Free Memory purge button
- **Up to 12 Tabs** — Background sleeping-tab suspension + instant tab close/cancel
- **Incognito Mode** — Private browsing without saving history or cookies
- **Vela Shields** — Built-in AdBlock & Tracker blocker with cosmetic CSS, UTM stripping, and scriptlets
- **Bookmarks Bar & Star Button** — One-click bookmarking from the address bar
- **Built-in Page Translation** — Translates web pages into the active UI language
- **Userscripts Engine** — Load custom `@match` scripts from `game:\userscripts\*.js`
- **4 Search Engines** — Google, DuckDuckGo, Wikipedia, and Brave Search
- **Desktop / Mobile User-Agent Switcher** — Toggle between Chrome Desktop and Android Mobile profiles
- **Themes & Custom Wallpapers** — Dark/Light themes, accent color picker, and custom PNG backgrounds
- **4-Language UI & Profiles** — English, Turkish, Spanish, and Arabic (`_template.lang` for custom translations) + multi-profile support
- **Time-Range History Clear & Autofill** — Clear history by time range (last hour to all time), saved passwords/autofill, and Downloads manager
- **Fixed 5 Homepage Shortcuts** — Quick launch tiles for YouTube, GitHub, Wikipedia, Reddit, and Google
- **64-Gate Automated Self-Test & Binary Audit** — Xenia Canary verification suite (`run-selftest.flag`) + `audit-ppc32be-binary.py` hazard scanner

---

## Why It Was Archived (Real Hardware Limits)
Testing on physical Xbox 360 hardware made the core physical constraints clear:
1. **512 MB Shared RAM (No Swap / Virtual Memory):** After the OS, 89 MB `.xex`, 30 MB ICU table, and D3D9 surfaces, ~280–316 MB remains for the entire web engine. Modern desktop SPAs (e.g., desktop `www.youtube.com` with 8.8 MB compressed JS + 3 MB player.js + 3.2 MB CSS) push a single tab right up to the ceiling.
2. **2005 In-Order PowerPC CPU Speed:** Heavy anti-bot JS VMs (Google reCAPTCHA Enterprise, Cloudflare Turnstile) can lock a single Xenon core for 15–25 seconds and trigger client-side timeouts.
3. **Media Playback Architecture:** WebCore is currently compiled with `ENABLE_VIDEO=0`, using a JS/MSE + FFmpeg + Canvas bridge rather than a native `MediaPlayerPrivate` + `libavcodec` + direct GPU YUV pipeline.
4. **Slow Live-Test Loop:** Xenia Canary lacks full live HTTPS/TLS networking, so live website debugging requires physical Xbox 360 + USB transfer cycles.

---

## Directory Layout
| Directory / File | Description |
| :--- | :--- |
| `platform/xbox360/webkit/` | WebCore/WPE integration, browser shell state, Cairo chrome, input/event bridge, font/image/media/storage bridges |
| `platform/xbox360/network/` | XNet socket bridge, `libcurl`/BoringSSL, HTTP/2, cookie jar, DPI bypass, WireGuard, WebRTC UDP |
| `platform/xbox360/gpu/` | Xenos D3D9 surface/shader pipeline, WebGL 1.0/2.0 API, GLSL→HLSL SM3.0 transpiler |
| `platform/xbox360/media/` | FFmpeg `libavformat`, `OpenH264`, `libvpx`, `dav1d`, `FAAD2`, `libopus`, `XAudio2` audio/video pipeline |
| `platform/xbox360/jit/` | PPC32 JIT compiler and instruction-cache synchronization |
| `platform/xbox360/runtime/` | Virtual memory (`vm_api.cpp`), threads, atomics, FATX SQLite VFS |
| `tests/webcore_browser_main.cpp` | Entry point (`main`), Core 0 D3D9/XInput loop, and Core 1 WebKit worker |
| `tools/build/` | Build, link (`link-webcore-browser.py`), and PPC32BE binary audit (`audit-ppc32be-binary.py`) scripts |
| `third_party/wpewebkit/` | Upstream WPE WebKit 2.54.0 sources *(never edit in place)* |
| `out/webcore-browser/` | Built `VelaBrowser.xex`, `VelaBrowser.map`, and test outputs *(gitignored)* |
