# VelaBrowser Architecture

Target: native Xbox 360 title, single address space, tri-core Xenon (PPC32BE).  
WPE WebKit 2.54.0 upstream sources are preserved unmodified under `third_party/wpewebkit/`; all Xbox 360 platform layers and patches live separately under `platform/xbox360/` and `patches/`.

## Core Threading & Runtime Topology

```text
Core 0 (UI / Presentation / Input)        Core 1 (WebCore / JSC / Cairo)         Core 2 (Async Networking)
  Xenos D3D9 60 FPS Present                 Page / Frame / Document / DOM          libcurl 8.11.1 curl_multi
  60 FPS GPU Hardware Cursor                JavaScriptCore (CLoop + PPC32 JIT)     BoringSSL TLS 1.3 + HTTP/2
  XInput Gamepad + OSK                      Cairo CPU Surface Rasterization        DoH / Proxy / DPI Bypass
           \                                       |                                     /
            -------------------- C / POD Xbox 360 Service Bridges -----------------------
                     XDK Native Threads / VM / FATX File / D3D9 / XNet / XAudio2
                                      Retail Modded XEX Title
```

## Platform ABI & Engineering Rules
- **Architecture:** PPC32 big-endian, 64-bit GPRs (`MSR[SF]=0` user mode), 32-bit pointers, 16-bit `wchar_t`, 64-bit `long double`.
- **ABI Boundary:** Clang-compiled C++ engine code never touches XDK C++ ABI/STL objects directly; all cross-compiler boundaries are plain `extern "C"` / POD APIs.
- **Compiler Split:** XDK-native entry/runtime files compile with XDK `cl.exe`; the WebKit/JSC/WebCore C++20 engine compiles with patched OpenXeChain LLVM 20.1.5 (`tools/build/xbox360-clang.cfg`).
- **TLS & VM:** `ThreadSpecific` uses native Xbox TLS slots; virtual memory reserve/commit/decommit/guard pages map directly to `VirtualAlloc`/`VirtualFree`/`VirtualProtect`.
- **GC Safety:** JSC runs synchronous GC on Core 1 (`useConcurrentGC=false`) to avoid Xbox 360 concurrent-GC race faults.
- **Single-Process Model:** Multi-threaded single process without OS sandboxing; `XBDM` imports and `/FORCE` linking are strictly prohibited.

## Rendering & Input Flow
1. Core 1 renders WebCore `LocalFrameView` into an offscreen Cairo ARGB32 viewport buffer and composites the browser chrome into a private backbuffer (`g_worker_pixels`).
2. Core 1 swaps `g_worker_pixels` ↔ `g_frame_pixels` under a sub-microsecond pointer swap lock.
3. Core 0 uploads `g_frame_pixels` to a D3D9 texture only when dirty and presents at 60 FPS with the hardware GPU cursor and loading indicator.
4. XInput gamepad commands are posted into a thread-safe FIFO command queue from Core 0 to Core 1, with instant load cancellation (`g_nav_cancel` + `g_xbox_net_gen`).
