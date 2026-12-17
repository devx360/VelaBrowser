"""Compile Xbox 360 media decoders (WAV, MP3 via dr_mp3, MPEG-1/YUV420 via pl_mpeg) into libmedia.lib."""
from __future__ import annotations

import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "out/graphics-build"
OBJ_DIR = OUT / "media-obj"
XDK = Path(os.environ.get("XEDK", r"C:/Program Files (x86)/Microsoft Xbox 360 SDK"))
CLANG = Path(os.environ.get("XC_TOOLCHAIN", str(ROOT / "toolchain/build-msvc-clean/bin"))) / "clang.exe"
CLANG_INC = CLANG.parent.parent / "lib/clang/20/include"

ENV = os.environ.copy()
ENV["INCLUDE"] = str(XDK / "include/xbox")
ENV["LIB"] = str(XDK / "lib/xbox")


def main() -> int:
    OBJ_DIR.mkdir(parents=True, exist_ok=True)
    src = ROOT / "platform/xbox360/media/xbox_media_decoders.c"
    obj = OBJ_DIR / "xbox_media_decoders.obj"
    cmd = [
        str(CLANG),
        "--config=" + str(ROOT / "tools/build/xbox360-clang.cfg"),
        "-O2", "-std=c11", "-ffreestanding", "-nostdinc", "-fms-extensions",
        "-Wno-everything",
        "-I" + str(ROOT / "platform/xbox360/runtime/c_headers"),
        "-isystem", str(CLANG_INC),
        "-isystem", str(XDK / "include/xbox"),
        "-D_WIN32", "-D_XBOX", "-DNDEBUG",
        "-I" + str(ROOT / "platform/xbox360/media"),
        "-I" + str(ROOT / "out/graphics-src/media"),
        "-c", str(src), "-o", str(obj),
    ]
    res = subprocess.run(cmd, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if res.returncode != 0:
        print(res.stdout.decode(errors="replace"), flush=True)
        raise SystemExit(res.returncode)
    print(f"OK   xbox_media_decoders.c ({obj.stat().st_size} bytes)", flush=True)

    lib = OUT / "libmedia.lib"
    res2 = subprocess.run(
        [str(XDK / "bin/win32/lib.exe"), "/NOLOGO", "/MACHINE:PPCBE", "/OUT:" + str(lib), str(obj)],
        cwd=ROOT, env=ENV, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
    )
    print(f"archive-libmedia: {res2.returncode}", flush=True)
    if res2.returncode != 0:
        print(res2.stdout.decode(errors="replace"), flush=True)
        raise SystemExit(res2.returncode)
    print(f"ARCHIVED: {lib} ({lib.stat().st_size} bytes)", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
