# WebCore Minimal Dependency, Feature & Build Map (Xbox 360)

This document records the architectural audit of `third_party/wpewebkit` (WPE WebKit 2.54.0) performed via `tools/build/audit-webcore-deps.py`. No Linux services (GLib, libsoup, Fontconfig, Wayland, EGL, GStreamer, ATSPI, libwpe) are assumed.

## 1. Graphics / Raster Backend Decision: **Cairo + Pixman + FreeType + HarfBuzz**

| Criterion | `USE(SKIA)` (Rejected) | `USE(CAIRO)` + Pixman (Selected) |
|---|---|---|
| Source size | 869 `.cpp` + 48 WebCore glue files | Only 18 WebCore glue `.cpp` files |
| Big-Endian PPC32 | Explicitly requires `I_ACKNOWLEDGE_SKIA_DOES_NOT_SUPPORT_BIG_ENDIAN` | Pure C, native big-endian; `CAIRO_FORMAT_ARGB32` `[A][R][G][B]` matches Xbox 360 `D3DFMT_A8R8G8B8` with **zero swizzle** |
| GPU / EGL dependency | WPE Skia CMake hardcodes `SK_GL` + `SK_GANESH` | `ImageBufferCairoImageSurfaceBackend` is pure CPU memory; zero GL/EGL/Vulkan |
| Linker footprint | Heavy C++20 template bloat on 32-bit XDK `link.exe` | Pure C (Pixman, Cairo, FreeType, zlib) + single-TU HarfBuzz (`harfbuzz.cc`) |
| Fontconfig | Expects Linux `Fontconfig` + `expat` | No Fontconfig on Xbox 360: loads `game:\fonts\*.ttf` via `FT_New_Memory_Face` + `cairo_ft_font_face_create_for_ft_face` |

## 2. WebCore + PAL Feature Matrix

- `Source/WebCore/Sources.txt`: 5,367 source entries + 1,826 `.idl` files.
- `Source/WebCore/PAL/pal/Sources.txt`: 22 core `.cpp` files (`ClockGeneric.cpp`, `CryptoDigestOpenSSL.cpp`, etc.).

| Subsystem | WebCore Flag | Xbox 360 Implementation |
|---|---|---|
| HTML5 Parser, DOM, CSS, Style, Layout, Rendering, Page, Frame | **ON** | Core engine (`html/`, `dom/`, `css/`, `style/`, `layout/`, `rendering/`, `page/`, `loader/`) |
| DOM ↔ JSC Bindings | **ON** | Generated via `prepare-webcore-bindings.py` |
| 2D CPU Rendering & Text | **ON** | `USE(CAIRO)=1`, `USE(FREETYPE)=1`, `USE(HARFBUZZ)=1`, `USE(SKIA)=0`, `USE(FONTCONFIG)=0` |
| Crypto Backend | **ON (OpenSSL)** | `USE(OPENSSL)=1`, `USE(GCRYPT)=0` backed by BoringSSL |
| Image Decoders | **ON** | `libpng`, `libjpeg-turbo`, `libwebp`, GIF, BMP, `libxml2` SVG |
| WebFonts (`@font-face`) | **ON** | `libwoff2` + `brotli` (`BROTLI_BUILD_BIG_ENDIAN=1`, `WOFF_BIG_ENDIAN=1`) |
| Video / Audio / Media / WebAudio | **OFF in WebCore** | `ENABLE_VIDEO=0`, `ENABLE_MEDIA_SOURCE=0`, `USE_GSTREAMER=0` (bridged in JS via `xbox_media_mse_bridge.cpp` + FFmpeg `libavformat`/OpenH264/libvpx/FAAD2/libopus/XAudio2) |
| WebGL / WebGPU / ANGLE | **OFF in WebCore** | `ENABLE_WEBGL=0`, `USE_ANGLE=0` (bridged via `xbox_webgl_3d.cpp` + `xbox_d3d9_webgl.cpp`) |
| WebRTC | **OFF in WebCore** | `ENABLE_WEB_RTC=0` (bridged via `xbox_webrtc.cpp` + `xbox_webrtc_net.cpp` XNet UDP/DTLS/SRTP) |
| IndexedDB / Storage | **OFF in WebCore** | Backed by native C++ SQLite3 FATX VFS bridges (`xbox_idb_full.cpp`, `xbox_storage_provider.cpp`, `xbox_sw_cache.cpp`) |
| Linux WPE / GLib / libsoup / Wayland / EGL | **NONE** | Replaced by native Xbox 360 platform bridges |

## 3. Platform Service Adapters

| Service | Upstream WPE (Linux) | VelaBrowser (Xbox 360) |
|---|---|---|
| `RunLoop` / `MainThread` / `Timer` | `RunLoopGLib` | `WTF/generic/RunLoopGeneric.cpp` + XDK thread/event wakeup |
| `SystemFontDatabase` / `FontCache` | `Fontconfig` | `platform/xbox360/webkit/xbox_font_provider.cpp` (`NotoSans`, `DejaVuSans`, `DroidSansFallback` CJK, `NotoEmoji`) |
| `GraphicsContext` / `ImageBuffer` | `Skia` + `EGL/GBM` | `GraphicsContextCairo` (`ARGB32` → D3D9 `D3DFMT_A8R8G8B8`) |
| `PlatformScreen` / `HostWindow` | `libwpe` | Fixed 1280×720 D3D9 viewport, 1.0 scale factor |
| `ResourceLoader` / `NetworkingContext` | `libsoup3` + `GLib` | `libcurl 8.11.1` `curl_multi` (Core 2) + BoringSSL + XNet → `RunLoop` delivery |
| `CryptoDigest` / WebCrypto | `libgcrypt` | `CryptoDigestOpenSSL.cpp` + BoringSSL |

## 4. Endianness & ISA Rules
Every third-party C/C++ library is built with `WORDS_BIGENDIAN=1`, 32-bit pointers, unaligned-access safety, and scalar C (Altivec/VSX intrinsics disabled because Xbox 360 VMX128 is not standard Altivec).
