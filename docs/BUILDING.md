# VelaBrowser — Build, Test & Deployment Notes

This guide provides the exact commands and engineering constraints required to rebuild, audit, test, and package `VelaBrowser.xex` for Xbox 360.

---

## 0. Prerequisites & External Downloads (Clean Machine Setup)
1. **Microsoft Xbox 360 SDK (XEDK — Full Installation):**
   - A full installation of the Xbox 360 SDK is required (headers, libraries, `cl.exe`, `link.exe`, `lib.exe`, and `imagexex.exe`). *(Not included or linked here due to proprietary licensing.)*
   - Set the `XEDK` environment variable to your SDK root (default: `C:\Program Files (x86)\Microsoft Xbox 360 SDK`).
2. **Python 3.12+ & Git (Windows x64):**
   - Python: https://www.python.org/downloads/
   - Git: https://git-scm.com/download/win
3. **OpenXeChain LLVM 20.1.5 / Clang (PPC32BE):**
   - **Option A (Recommended):** Download `OpenXeChain-LLVM20-Xbox360-Toolchain.zip` from **[GitHub Releases](https://github.com/devx360/VelaBrowser/releases/tag/v1.0-archive)** and extract it into the repository root so `toolchain\build-msvc-clean\bin\clang.exe` exists.
   - **Option B (Build from Source):** Clone https://github.com/OpenXeChain/llvm (pin `890b83f6c8259a8899e182a5f7d9cf39c64131cc`) under `toolchain\llvm`, apply `patches\llvm\0001..0004*.patch`, and run `tools\build\configure-openxechain.ps1 -Compile` (requires Visual Studio / MSVC Build Tools + CMake + Ninja).
4. **WPE WebKit 2.54.0 Upstream Source:**
   - Download `wpewebkit-2.54.0.tar.xz` from https://wpewebkit.org/releases/wpewebkit-2.54.0.tar.xz and extract it so `third_party\wpewebkit\Source\WebCore` exists. *(Never edit files inside `third_party/wpewebkit/`.)*
5. **Automated Upstream Dependency Fetchers:**
   All remaining open-source libraries (BoringSSL, LLVM `libc++`/`libc++abi` 20.1.5, ICU 74.2, musl 1.2.5, `zlib`, `FreeType`, `Pixman`, `Cairo`, `HarfBuzz`, `nghttp2`, `libcurl`, `FFmpeg`, `OpenH264`, `libvpx`, `dav1d`, `FAAD2`, `opus`, `libsrtp`, `usrsctp`, `wasm3`, `libwebp`, `woff2`, `libxml2`, `sqlite3`, etc.) are automatically downloaded by the scripts in `tools\build\`:
   ```powershell
   python tools/build/fetch-boringssl.py
   python tools/build/fetch-libcxx.py
   python tools/build/fetch-libcxxabi20.py
   python tools/build/fetch-icu74.py
   python tools/build/fetch-icu74-data.py
   python tools/build/fetch-musl-math.py
   python tools/build/fetch-graphics-deps.py
   python tools/build/fetch-extra-deps.py
   ```
6. **Xenia Canary (Optional — for 64-Gate Automated Self-Test):**
   - Download from https://github.com/xenia-canary/xenia-canary/releases

---

## 1. Critical Rules & Constraints
1. **Repository Root:** Keep the repository root directory named `VelaBrowser` (e.g., `C:\VelaBrowser`).
2. **Upstream Rule:** Do **not** edit files under `third_party/wpewebkit/` in place; keep all platform adaptations under `platform/xbox360/`, `tests/`, and `tools/`.
3. **Host Memory Limit:** On low-RAM build hosts (e.g., 2C/4T, 6 GB RAM), cap parallel compilation to `--jobs 2`.
4. **Mandatory PPC32BE Clang Flags (`tools/build/xbox360-clang.cfg`):**
   - `-mllvm -disable-ppc-cmp-opt` (prevents 64-bit `Rc=1` upper-32-bit corruption under `MSR[SF]=0`)
   - `-mllvm -enable-global-merge=false` (prevents COFF `.L_MergedGlobals` symbol collisions)
   - `-mllvm -disable-ppc-preinc` (prevents 64-bit `ldu`/`stdu` instruction emission)
5. **Forbidden Link Options:** `/FORCE` and `XBDM` imports are **strictly forbidden** (they crash retail modded consoles at launch).
6. **Header / ABI Layout Rule:** If any struct layout or size changes in `platform/xbox360/webkit/browser_shell_state.h`, you **must** recompile all 4 units:
   - `browser_shell_state.cpp`
   - `browser_chrome_cairo.cpp`
   - `webcore_browser_bridge.cpp`
   - `tests/webcore_browser_main.cpp`

---

## 2. Full Build Sequence (From Fresh Checkout)

Run the following steps from the repository root (`C:\VelaBrowser`):

### A. Networking, JSC VM, Graphics & Media Libraries
```powershell
.\build.cmd
python tools/build/build-boringssl-lib.py
python tools/build/build-nghttp2.py
python tools/build/build-libcurl.py
python tools/build/build-http3.py

.\build.cmd --jsc-evaluation-device --jobs 2
python tools/build/link-webcore-dom-jsc.py

python tools/build/build-graphics-stack.py
python tools/build/build-harfbuzz-and-pal.py
python tools/build/build-libwebp.py
python tools/build/build-libxml2.py
python tools/build/build-woff2.py
python tools/build/build-wasm3.py
python tools/build/build-openh264.py
python tools/build/build-libvpx.py
python tools/build/build-dav1d.py
python tools/build/build-audio-codecs.py
python tools/build/build-ffmpeg-demux.py
python tools/build/build-media.py
python tools/build/build-usrsctp.py
python tools/build/build-libsrtp.py
```

### B. WebCore + Xbox 360 Bridge Units (`-O2`)
```powershell
python tools/build/prepare-webcore-codegen.py
python tools/build/prepare-webcore-bindings.py
python tools/build/build-webcore.py --jobs 2
python tools/build/repack-webcore-libs.py
```

### C. Recompiling Individual `.cpp` Units (`-O2`)
Once `build-webcore.py` has run, each unit's exact `-O2` command line is saved in `out/webcore-build/logs/wc__xbox__*.cmd.json`, allowing fast single-file rebuilds from the repository root:

```powershell
python -c "
import json, subprocess, sys
cmd = json.loads(open(r'out\webcore-build\logs\wc__xbox__webcore_browser_bridge_cpp.cmd.json', 'r', encoding='utf-8').read())
sys.exit(subprocess.run(cmd).returncode)
"
```

### Units Requiring Extra `-I` Include Paths
- **`platform/xbox360/media/xbox_codec_pipeline.cpp`** (`wc__xbox_media__xbox_codec_pipeline_cpp.cmd.json`):
  - `-I<REPO_ROOT>\out\graphics-src\depth\FFmpeg-n7.1`
  - `-I<REPO_ROOT>\out\graphics-build\include\ffmpeg-cfg`
- **`platform/xbox360/network/xbox_webrtc_net.cpp`** (`wc__xbox_net__xbox_webrtc_net_cpp.cmd.json`):
  - `-I<REPO_ROOT>\out\graphics-src\depth\libsrtp-2.6.0\include`

---

## 3. Rebuilding Networking & Subsystem Libraries

- **`libcurl` (including `xbox_curl_xnet.cpp`):**
  If `xbox_curl_xnet.cpp` changed, delete `out\graphics-build\curl-obj\xbox_curl_xnet.obj` first, then run:
  ```powershell
  python tools/build/build-libcurl.py
  ```
- **`BoringSSL` / `xbox_https_client.c` / `xnet_sync_socket.cpp`:**
  ```powershell
  python tools/build/build-boringssl-lib.py
  ```
- **Runtime (`vm_api.cpp`, `thread_api.cpp`, `xbox_sqlite_vfs.cpp`) & Entry Point (`tests/webcore_browser_main.cpp`):**
  Automatically compiled by `link-webcore-browser.py`.

---

## 4. Final Link & PPC32BE Binary Integrity Audit

### Linking
```powershell
python tools/build/link-webcore-browser.py
```
Expected clean output:
```text
link: 0
imports: 0
imagexex: 0
BUILT (not device tested): <REPO_ROOT>\out\webcore-browser\VelaBrowser.xex
```

### Binary Audit
```powershell
python tools/build/audit-ppc32be-binary.py
```
Required zero-violation checks: `upper32_rc1: 0`, `ldu_stdu: 0`, `vmx128_unsupported: 0`, `xbdm_imports: 0`.

---

## 5. Xenia Canary Automated Self-Test (64/64 Gates)

Xenia Canary executable: `<XENIA_DIR>\xenia_canary.exe`  
Working directory: `<REPO_ROOT>\out\webcore-browser\`

1. Delete any previous `vela.log`.
2. Create an empty file named `run-selftest.flag`.
3. Run:
   ```powershell
   xenia_canary.exe --gpu=null --writable_code_segments=true VelaBrowser.xex
   ```
4. Verify `vela.log` ends with `COMPLETE pass=1 failures=0` (64/64 PASS).
5. **CRITICAL:** Delete all `*.flag` files from `out/webcore-browser/` immediately after testing so real Xbox 360 consoles never boot into self-test mode.

Other diagnostic flags:
- `run-bench.flag`: Offline HTML snapshot performance benchmark.
- `run-showcase.flag`: Renders UI showcase screenshots (`*.ppm`).

---

## 6. Xbox 360 Deployment Folder (`VelaBrowser-App/`)

Copy the following structure to USB/HDD (ensure **0 `.flag` files** and no leftover logs/cookies):

```text
VelaBrowser-App/
├── VelaBrowser.xex        (~89 MB main executable)
├── icudt74b.dat           (~30 MB ICU big-endian data table)
├── cacert.pem             (Mozilla root CA bundle)
├── DejaVuSans.ttf         (Base fallback font)
├── fonts/                 (NotoSans, DroidSansFallback CJK, NotoEmoji)
├── lang/                  (en.lang, tr.lang, es.lang, ar.lang)
├── adblock/               (Shields filter lists)
└── userscripts/           (Optional @match userscripts)
```

Verify with `Get-FileHash ... -Algorithm SHA256` that the deployed `VelaBrowser.xex` matches `out/webcore-browser/VelaBrowser.xex`.
