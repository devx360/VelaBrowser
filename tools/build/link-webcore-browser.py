"""Link Stage 7 XenoWebKitBrowser.xex (Modern Rounded Browser Shell + WebCore + BoringSSL)."""
from __future__ import annotations

from collections import Counter
import hashlib
import os
from pathlib import Path
import re
import struct
import subprocess

ROOT = Path(__file__).resolve().parents[2]
WC_OUT = ROOT / "out/webcore-build"
STAGE4_OUT = ROOT / "out/webcore-static-html"
STAGE5_OUT = ROOT / "out/webcore-dom-jsc"
BSSL_OUT = ROOT / "out/boringssl-full"
GFX_OUT = ROOT / "out/graphics-build"
JSC_OUT = ROOT / "out/jsc-evaluation-device"
OUT = ROOT / "out/webcore-browser"
XDK = Path(os.environ.get("XEDK", r"C:/Program Files (x86)/Microsoft Xbox 360 SDK"))

ENV = os.environ.copy()
ENV["INCLUDE"] = str(XDK / "include/xbox")
ENV["LIB"] = str(XDK / "lib/xbox")


def digest(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def run(name: str, args: list, fatal: bool = True) -> int:
    cmd = list(map(str, args))
    log = OUT / (name + ".log")
    with log.open("wb") as f:
        res = subprocess.run(cmd, cwd=ROOT, env=ENV, stdout=f, stderr=subprocess.STDOUT)
    print(f"{name}: {res.returncode}", flush=True)
    if res.returncode != 0 and fatal:
        text = log.read_text(encoding="utf-8", errors="replace")
        unresolved = re.findall(r"unresolved external symbol (.+?) referenced", text)
        if unresolved:
            uniq = Counter(unresolved)
            print(f"=== Total unresolved external symbols: {len(uniq)} unique ({len(unresolved)} refs) ===")
            for sym, cnt in uniq.most_common(40):
                print(f"  {cnt:3}x  {sym[:110]}")
            (OUT / "unresolved-summary.txt").write_text(
                "\n".join(f"{cnt:4}x  {sym}" for sym, cnt in uniq.most_common()) + "\n", encoding="utf-8")
        else:
            print(text[-8000:], flush=True)
        raise SystemExit(res.returncode)
    return res.returncode


def main() -> int:
    OUT.mkdir(parents=True, exist_ok=True)

    stage7_objs = [
        WC_OUT / "obj/wc__xbox__browser_shell_state_cpp.obj",
        WC_OUT / "obj/wc__xbox__browser_chrome_cairo_cpp.obj",
        WC_OUT / "obj/wc__xbox__webcore_browser_bridge_cpp.obj",
        WC_OUT / "obj/wc__xbox__xbox_storage_provider_cpp.obj",
        WC_OUT / "obj/wc__xbox__xbox_websocket_provider_cpp.obj",
        WC_OUT / "obj/wc__xbox__xbox_webcrypto_boringssl_cpp.obj",
        WC_OUT / "obj/wc__crypto__openssl__OpenSSLUtilities_cpp.obj",
        WC_OUT / "obj/wc__crypto__openssl__CryptoKeyECOpenSSL_cpp.obj",
        WC_OUT / "obj/wc__crypto__openssl__CryptoAlgorithmECDSAOpenSSL_cpp.obj",
        WC_OUT / "obj/wc__crypto__openssl__CryptoAlgorithmECDHOpenSSL_cpp.obj",
        WC_OUT / "obj/wc__crypto__openssl__CryptoKeyRSAOpenSSL_cpp.obj",
        WC_OUT / "obj/wc__crypto__openssl__CryptoAlgorithmRSA_PSSOpenSSL_cpp.obj",
        WC_OUT / "obj/wc__crypto__openssl__CryptoAlgorithmRSASSA_PKCS1_v1_5OpenSSL_cpp.obj",
        WC_OUT / "obj/wc__crypto__openssl__CryptoAlgorithmRSA_OAEPOpenSSL_cpp.obj",
        WC_OUT / "obj/wc__xbox__xbox_web_apis_bridge_cpp.obj",
        WC_OUT / "obj/wc__xbox__xbox_wasm_bridge_cpp.obj",
        WC_OUT / "obj/wc__xbox__xbox_idb_full_cpp.obj",
        WC_OUT / "obj/wc__xbox__xbox_media_mse_bridge_cpp.obj",
        WC_OUT / "obj/wc__xbox__xbox_sw_cache_cpp.obj",
        WC_OUT / "obj/wc__xbox__xbox_webrtc_cpp.obj",
        WC_OUT / "obj/wc__xbox_media__xbox_codec_pipeline_cpp.obj",
        WC_OUT / "obj/wc__xbox_gpu__xbox_webgl_3d_cpp.obj",
        WC_OUT / "obj/wc__xbox_gpu__xbox_glsl_vm_cpp.obj",
        WC_OUT / "obj/wc__xbox_net__xbox_webrtc_net_cpp.obj",
        WC_OUT / "obj/wc__xbox_net__xbox_h3_client_cpp.obj",
        WC_OUT / "obj/wc__xbox__xbox_image_decoder_cpp.obj",
        WC_OUT / "obj/wc__platform__image-decoders__ScalableImageDecoderFrame_cpp.obj",
        WC_OUT / "obj/wc__platform__image-decoders__cairo__ImageBackingStoreCairo_cpp.obj",
    ]
    for p in stage7_objs:
        if not p.is_file():
            raise SystemExit(f"Missing compiled Stage 7/8/9 object: {p}")

    # Refresh updated xbox_font_provider & xbox_webcore_platform in webcore_3.lib (only if newer)
    lib3 = STAGE4_OUT / "webcore_3.lib"
    lib3_mtime = lib3.stat().st_mtime if lib3.is_file() else 0.0
    need_lib3 = any((WC_OUT / "obj" / n).is_file() and (WC_OUT / "obj" / n).stat().st_mtime > lib3_mtime
                    for n in ("wc__xbox__xbox_font_provider_cpp.obj", "wc__xbox__xbox_webcore_platform_cpp.obj"))
    if need_lib3:
        members = subprocess.check_output([str(XDK / "bin/win32/lib.exe"), "/NOLOGO", "/LIST", str(lib3)],
                                          cwd=ROOT, env=ENV, text=True, errors="replace").splitlines()
        for tag, obj_name in (("xbox_font_provider", "wc__xbox__xbox_font_provider_cpp.obj"),
                              ("xbox_webcore_platform", "wc__xbox__xbox_webcore_platform_cpp.obj")):
            obj_p = WC_OUT / "obj" / obj_name
            hit = [m.strip() for m in members if tag in m]
            if hit and obj_p.is_file() and obj_p.stat().st_mtime > lib3_mtime:
                tmp = OUT / f"webcore_3_{tag}_tmp.lib"
                run(f"strip-old-{tag}", [XDK / "bin/win32/lib.exe", "/NOLOGO", f"/OUT:{tmp}", lib3, f"/REMOVE:{hit[0]}"])
                run(f"update-{tag}-lib", [XDK / "bin/win32/lib.exe", "/NOLOGO", f"/OUT:{lib3}", tmp, obj_p])
                tmp.unlink(missing_ok=True)

    # Refresh Big-Endian UTF-16 fixed HTMLDocumentParserFastPath in webcore_0.lib (only if newer)
    lib0 = STAGE4_OUT / "webcore_0.lib"
    fp_obj = WC_OUT / "obj/wc__derived__unified-sources__UnifiedSource-html-31_cpp.obj"
    if fp_obj.is_file() and (not lib0.is_file() or fp_obj.stat().st_mtime > lib0.stat().st_mtime):
        m0 = subprocess.check_output([str(XDK / "bin/win32/lib.exe"), "/NOLOGO", "/LIST", str(lib0)],
                                     cwd=ROOT, env=ENV, text=True, errors="replace").splitlines()
        hit0 = [m.strip() for m in m0 if "UnifiedSource-html-31_cpp.obj" in m]
        if hit0:
            tmp0 = OUT / "webcore_0_fastpath_tmp.lib"
            run("strip-old-fastpath", [XDK / "bin/win32/lib.exe", "/NOLOGO", f"/OUT:{tmp0}", lib0, f"/REMOVE:{hit0[0]}"])
            run("update-fastpath-lib", [XDK / "bin/win32/lib.exe", "/NOLOGO", f"/OUT:{lib0}", tmp0, fp_obj])
            tmp0.unlink(missing_ok=True)

    wc_libs = [STAGE4_OUT / f"webcore_{i}.lib" for i in range(4)]
    bssl_lib = BSSL_OUT / "boringssl.lib"
    jsc_clean = STAGE5_OUT / "jsc_clean.lib"

    native_sources = [
        ROOT / "tests/webcore_browser_main.cpp",
        *(ROOT / "platform/xbox360/runtime" / (n + ".cpp") for n in
          ("thread_api", "vm_api", "c99_api", "locale_api", "process_api", "atomic8")),
        ROOT / "platform/xbox360/runtime/xbox_sqlite_vfs.cpp",
        ROOT / "platform/xbox360/crypto/entropy_bridge.cpp",
        ROOT / "platform/xbox360/media/xbox_xaudio2_sink.cpp",
        ROOT / "platform/xbox360/media/xbox_media_capture.cpp",
        ROOT / "platform/xbox360/gpu/xbox_d3d9_webgl.cpp",
    ]
    natives = []
    for src in native_sources:
        obj = OUT / (src.stem + ".obj")
        if not obj.is_file() or obj.stat().st_mtime < src.stat().st_mtime:
            run("native-" + src.stem, [
                XDK / "bin/win32/cl.exe", "/nologo", "/c", "/O2", "/MT", "/GS-", "/GR-", "/W4",
                "/D_XBOX", "/DNDEBUG", "/D_CRT_SECURE_NO_WARNINGS", "/DXC_WITH_BORINGSSL",
                "/I" + str(ROOT / "platform/xbox360/runtime"),
                "/I" + str(ROOT / "out/graphics-src/sqlite3"),
                "/I" + str(ROOT / "platform/xbox360/webkit"),
                "/I" + str(ROOT / "platform/xbox360/network"),
                "/I" + str(ROOT / "platform/xbox360/media"),
                "/I" + str(ROOT / "platform/xbox360/gpu"),
                "/Fo" + str(obj), src,
            ])
        natives.append(obj)

    exe = OUT / "VelaBrowser.exe"
    xex = OUT / "VelaBrowser.xex"
    xex.unlink(missing_ok=True)

    link_args = [
        "/NOLOGO", "/XEX:NO", "/SUBSYSTEM:XBOX", "/MACHINE:PPCBE",
        "/BASE:0x82000000", "/FIXED", "/STACK:4194304,4194304", "/ALIGN:4096",
        "/OPT:REF", "/OPT:ICF", "/SECTION:.jit,RWE",
        "/OUT:" + str(exe),
        "/MAP:" + str(OUT / "VelaBrowser.map"),
        *natives,
        *stage7_objs,
        bssl_lib,
        GFX_OUT / "libcurl.lib",
        *wc_libs,
        WC_OUT / "pal.lib",
        WC_OUT / "harfbuzz.lib",
        WC_OUT / "sqlite3.lib",
        GFX_OUT / "cairo.lib",
        GFX_OUT / "pixman.lib",
        GFX_OUT / "freetype.lib",
        GFX_OUT / "libwebp.lib",
        GFX_OUT / "libwoff2.lib",
        GFX_OUT / "libxml2.lib",
        GFX_OUT / "libnghttp2.lib",
        GFX_OUT / "libsrtp2.lib",
        GFX_OUT / "libffmpeg_demux.lib",
        GFX_OUT / "libhttp3.lib",
        GFX_OUT / "libwasm3.lib",
        GFX_OUT / "libopenh264.lib",
        GFX_OUT / "libvpx.lib",
        GFX_OUT / "libdav1d.lib",
        GFX_OUT / "libaudiocodecs.lib",
        GFX_OUT / "libmedia.lib",
        GFX_OUT / "zlib.lib",
        jsc_clean,
        JSC_OUT / "wtf.lib",
        JSC_OUT / "icu.lib",
        JSC_OUT / "support.lib",
        "d3d9.lib", "d3dx9.lib", "xgraphics.lib", "xapilib.lib", "xmcore.lib", "xboxkrnl.lib", "xnet.lib", "xaudio2.lib", "nuiapi.lib", "st.lib", "xhv2.lib",
    ]
    rsp = OUT / "link.rsp"
    rsp.write_text("\n".join('"' + str(a) + '"' for a in link_args), encoding="utf-8")
    run("link", [XDK / "bin/win32/link.exe", "@" + str(rsp)])
    run("imports", [XDK / "bin/win32/dumpbin.exe", "/imports", exe])
    if "xbdm" in (OUT / "imports.log").read_text(errors="replace").lower():
        raise SystemExit("Retail target must not import XBDM.")

    pe = exe.read_bytes()
    off = struct.unpack_from("<I", pe, 60)[0]
    if pe[off:off + 4] != b"PE\0\0" or struct.unpack_from("<H", pe, off + 4)[0] != 0x1f2:
        raise SystemExit("Linker output is not PPCBE PE.")

    run("imagexex", [XDK / "bin/win32/imagexex.exe",
        "/config:" + str(ROOT / "platform/xbox360/shell.xex.xml"),
        "/out:" + str(xex), exe])
    if xex.read_bytes()[:4] != b"XEX2":
        raise SystemExit("Invalid XEX2 output.")

    print(f"BUILT (not device tested): {xex} ({xex.stat().st_size} bytes, sha256={digest(xex)[:16]}...)", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
