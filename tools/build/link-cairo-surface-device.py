"""Compile and link Stage 3 CairoD3DSurfaceTest.xex (CPU Cairo+FreeType -> D3D9 Linear Texture)."""
from __future__ import annotations

import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess

ROOT = Path(__file__).resolve().parents[2]
GFX_SRC = ROOT / "out/graphics-src"
GFX_BUILD = ROOT / "out/graphics-build"
OUT = ROOT / "out/cairo-surface-device"
XDK = Path(os.environ.get("XEDK", r"C:/Program Files (x86)/Microsoft Xbox 360 SDK"))
CLANG = Path(os.environ.get("XC_TOOLCHAIN", str(ROOT / "toolchain/build-msvc-clean/bin"))) / "clang.exe"
CLANG_INC = CLANG.parent.parent / "lib/clang/20/include"

ENV = os.environ.copy()
ENV["INCLUDE"] = str(XDK / "include/xbox")
ENV["LIB"] = str(XDK / "lib/xbox")


def digest(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def run(name: str, args: list) -> None:
    cmd = list(map(str, args))
    log = OUT / (name + ".log")
    with log.open("wb") as f:
        res = subprocess.run(cmd, cwd=ROOT, env=ENV, stdout=f, stderr=subprocess.STDOUT)
    print(f"{name}: {res.returncode}", flush=True)
    if res.returncode != 0:
        print(log.read_text(encoding="utf-8", errors="replace")[-12000:], flush=True)
        raise SystemExit(res.returncode)


def main() -> int:
    OUT.mkdir(parents=True, exist_ok=True)
    for lib_name in ("cairo.lib", "pixman.lib", "freetype.lib", "zlib.lib"):
        if not (GFX_BUILD / lib_name).is_file():
            raise SystemExit(f"Missing {lib_name}; run build-graphics-stack.py first.")

    # 1. Compile cairo_surface_bridge.c with LLVM 20 PPC32BE
    bridge_obj = OUT / "cairo_surface_bridge.obj"
    run("clang-bridge", [
        CLANG, "--config=" + str(ROOT / "tools/build/xbox360-clang.cfg"),
        "-x", "c", "-std=c11", "-O2", "-ffreestanding", "-nostdinc",
        "-isystem", CLANG_INC,
        "-isystem", XDK / "include/xbox",
        "-I" + str(ROOT / "platform/xbox360/runtime/c_headers"),
        "-I" + str(ROOT / "platform/xbox360/runtime"),
        "-I" + str(GFX_BUILD / "include/cairo"),
        "-I" + str(GFX_SRC / "cairo-1.18.2/src"),
        "-I" + str(GFX_BUILD / "include/freetype"),
        "-I" + str(GFX_SRC / "freetype-2.13.3/include"),
        "-D_WIN32", "-D_XBOX", "-DNDEBUG", "-fms-extensions", "-fshort-wchar",
        "-include", str(ROOT / "platform/xbox360/runtime/c99_api.h"),
        "-c", ROOT / "platform/xbox360/graphics/cairo_surface_bridge.c",
        "-o", bridge_obj,
    ])
    if bridge_obj.read_bytes()[:2] != b"\xf2\x01":
        raise SystemExit("bridge_obj is not PPCBE COFF")

    # 2. Compile native XDK main + c99_api.cpp (for C99 math/snprintf bridges if referenced)
    main_obj = OUT / "cairo_d3d_surface_main.obj"
    c99_obj = OUT / "c99_api.obj"
    xcl = XDK / "bin/win32/cl.exe"
    xcl_flags = ["/nologo", "/c", "/O2", "/MT", "/GS-", "/GR-", "/W4",
                 "/D_XBOX", "/DNDEBUG", "/D_CRT_SECURE_NO_WARNINGS",
                 "/I" + str(ROOT / "platform/xbox360/graphics"),
                 "/I" + str(ROOT / "platform/xbox360/runtime")]
    run("xdk-main", [xcl, *xcl_flags, "/Fo" + str(main_obj), ROOT / "tests/cairo_d3d_surface_main.cpp"])
    run("xdk-c99", [xcl, *xcl_flags, "/Fo" + str(c99_obj), ROOT / "platform/xbox360/runtime/c99_api.cpp"])

    # Reuse already-compiled musl round/trunc/fmax/math_ppc objects from out/jsc-vm/obj if present
    extra_math = []
    for name in ("Runtime__math_ppc.obj", "Libm__round.obj", "Libm__trunc.obj", "Libm__fmax.obj",
                 "Libm__cbrt.obj", "Libm__log2.obj", "Libm__log2_data.obj"):
        p = ROOT / "out/jsc-vm/obj" / name
        if p.is_file():
            extra_math.append(p)

    # 3. Link with XDK link.exe
    exe = OUT / "CairoD3DSurfaceTest.exe"
    xex = OUT / "CairoD3DSurfaceTest.xex"
    xex.unlink(missing_ok=True)
    rsp = OUT / "link.rsp"
    link_args = [
        "/NOLOGO", "/XEX:NO", "/SUBSYSTEM:XBOX", "/MACHINE:PPCBE",
        "/BASE:0x82000000", "/FIXED", "/STACK:1048576,1048576",
        "/OPT:REF", "/OPT:ICF",
        "/OUT:" + str(exe),
        "/MAP:" + str(OUT / "CairoD3DSurfaceTest.map"),
        main_obj, c99_obj, bridge_obj, *extra_math,
        GFX_BUILD / "cairo.lib",
        GFX_BUILD / "pixman.lib",
        GFX_BUILD / "freetype.lib",
        GFX_BUILD / "zlib.lib",
        "d3d9.lib", "d3dx9.lib", "xgraphics.lib", "xapilib.lib", "xmcore.lib", "xboxkrnl.lib",
    ]
    rsp.write_text("\n".join('"' + str(a) + '"' for a in link_args), encoding="utf-8")
    run("link", [XDK / "bin/win32/link.exe", "@" + str(rsp)])
    run("imports", [XDK / "bin/win32/dumpbin.exe", "/imports", exe])
    if "xbdm" in (OUT / "imports.log").read_text(errors="replace").lower():
        raise SystemExit("Retail target must not import XBDM.")

    pe = exe.read_bytes()
    off = struct.unpack_from("<I", pe, 60)[0]
    if pe[off:off + 4] != b"PE\0\0" or struct.unpack_from("<H", pe, off + 4)[0] != 0x1f2:
        raise SystemExit("Output is not PPCBE PE")

    run("imagexex", [XDK / "bin/win32/imagexex.exe",
        "/config:" + str(ROOT / "platform/xbox360/shell.xex.xml"),
        "/out:" + str(xex), exe])
    if xex.read_bytes()[:4] != b"XEX2":
        raise SystemExit("Invalid XEX2 output")

    shutil.copy2(ROOT / "resources/fonts/DejaVuSans.ttf", OUT / "DejaVuSans.ttf")
    shutil.copy2(ROOT / "resources/fonts/DEJAVU-LICENSE.txt", OUT / "DEJAVU-LICENSE.txt")

    result = {
        "status": "built-not-device-tested",
        "xex": str(xex),
        "xexBytes": xex.stat().st_size,
        "xexSHA256": digest(xex),
        "fontSHA256": digest(OUT / "DejaVuSans.ttf"),
        "deviceLog": r"game:\cairo-surface.log",
    }
    (OUT / "result.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print("BUILT (not device tested):", xex, f"({xex.stat().st_size} bytes, sha256={result['xexSHA256'][:16]}...)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
