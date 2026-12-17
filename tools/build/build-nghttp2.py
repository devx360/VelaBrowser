"""Download and compile nghttp2 1.64.0 (pure C99 HTTP/2 + HPACK) for Xbox 360 PPC32BE."""
from __future__ import annotations

import concurrent.futures
import os
from pathlib import Path
import subprocess
import tarfile
import urllib.request

ROOT = Path(__file__).resolve().parents[2]
SRC_ROOT = ROOT / "out/graphics-src"
OUT = ROOT / "out/graphics-build"
OBJ_DIR = OUT / "nghttp2-obj"
INC_DIR = OUT / "include/nghttp2"
NG_DIR = SRC_ROOT / "nghttp2-1.64.0"

XDK = Path(os.environ.get("XEDK", r"C:/Program Files (x86)/Microsoft Xbox 360 SDK"))
CLANG = Path(os.environ.get("XC_TOOLCHAIN", str(ROOT / "toolchain/build-msvc-clean/bin"))) / "clang.exe"
CLANG_INC = CLANG.parent.parent / "lib/clang/20/include"

ENV = os.environ.copy()
ENV["INCLUDE"] = str(XDK / "include/xbox")
ENV["LIB"] = str(XDK / "lib/xbox")

NG_URL = "https://github.com/nghttp2/nghttp2/releases/download/v1.64.0/nghttp2-1.64.0.tar.gz"


def fetch_nghttp2() -> Path:
    if NG_DIR.is_dir():
        return NG_DIR
    SRC_ROOT.mkdir(parents=True, exist_ok=True)
    tgz = SRC_ROOT / "nghttp2-1.64.0.tar.gz"
    if not tgz.exists():
        print(f"Downloading {NG_URL}...", flush=True)
        urllib.request.urlretrieve(NG_URL, tgz)
    print("Extracting nghttp2-1.64.0...", flush=True)
    with tarfile.open(tgz, "r:gz") as tf:
        tf.extractall(SRC_ROOT)
    return NG_DIR


def main() -> int:
    fetch_nghttp2()
    OBJ_DIR.mkdir(parents=True, exist_ok=True)
    INC_DIR.mkdir(parents=True, exist_ok=True)

    # Generate nghttp2ver.h from nghttp2ver.h.in
    ver_in = (NG_DIR / "lib/includes/nghttp2/nghttp2ver.h.in").read_text(encoding="utf-8")
    ver_out = ver_in.replace("@PACKAGE_VERSION@", "1.64.0").replace("@PACKAGE_VERSION_NUM@", "0x014000")
    (INC_DIR / "nghttp2ver.h").write_text(ver_out, encoding="utf-8")
    cfg_dir = OUT / "include/nghttp2-cfg"
    cfg_dir.mkdir(parents=True, exist_ok=True)
    (cfg_dir / "config.h").write_text(
        "#pragma once\n#define HAVE_STDINT_H 1\n#define HAVE_STDLIB_H 1\n#define HAVE_STRING_H 1\n"
        "#define HAVE_TIME_H 1\n#define WORDS_BIGENDIAN 1\n#define SIZEOF_INT_P 4\n",
        encoding="utf-8",
    )

    srcs = sorted((NG_DIR / "lib").glob("*.c"))
    base_flags = [
        str(CLANG),
        "--config=" + str(ROOT / "tools/build/xbox360-clang.cfg"),
        "-O2", "-std=c11", "-ffreestanding", "-nostdinc", "-fms-extensions",
        "-Wno-everything",
        "-I" + str(cfg_dir),
        "-I" + str(OUT / "include"),
        "-I" + str(ROOT / "platform/xbox360/runtime/c_headers"),
        "-isystem", str(CLANG_INC),
        "-isystem", str(XDK / "include/xbox"),
        "-D_WIN32", "-D_XBOX", "-DNDEBUG",
        "-DBUILDING_NGHTTP2=1", "-DNGHTTP2_STATICLIB=1", "-DWORDS_BIGENDIAN=1",
        "-DHAVE_CONFIG_H=1", "-Dssize_t=long",
        "-I" + str(NG_DIR / "lib/includes"),
        "-I" + str(NG_DIR / "lib"),
    ]

    def compile_one(src: Path) -> tuple[str, int, Path, str]:
        obj = OBJ_DIR / (src.stem + ".obj")
        if obj.is_file() and obj.stat().st_size > 0 and obj.read_bytes()[:2] == b"\xf2\x01":
            return src.name, 0, obj, ""
        res = subprocess.run([*base_flags, "-c", str(src), "-o", str(obj)], cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        return src.name, res.returncode, obj, res.stdout.decode(errors="replace")[-1200:]

    print(f"Compiling {len(srcs)} nghttp2 1.64.0 C files with --jobs 4...", flush=True)
    objs: list[Path] = []
    failed = 0
    with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
        for name, rc, obj, err in pool.map(compile_one, srcs):
            if rc == 0:
                objs.append(obj)
                print(f"OK   {name}", flush=True)
            else:
                failed += 1
                print(f"FAIL {name}:\n{err}", flush=True)

    if failed:
        raise SystemExit(f"nghttp2 build failed: {failed}/{len(srcs)}")

    lib = OUT / "libnghttp2.lib"
    rsp = OBJ_DIR / "archive_nghttp2.rsp"
    rsp.write_text("\n".join('"' + str(a) + '"' for a in ["/NOLOGO", "/MACHINE:PPCBE", "/OUT:" + str(lib), *sorted(objs)]), encoding="utf-8")
    res = subprocess.run([str(XDK / "bin/win32/lib.exe"), "@" + str(rsp)], cwd=ROOT, env=ENV, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    print(f"archive-libnghttp2: {res.returncode}", flush=True)
    if res.returncode != 0:
        print(res.stdout.decode(errors="replace"), flush=True)
        raise SystemExit(res.returncode)
    print(f"ARCHIVED: {lib} ({lib.stat().st_size} bytes, {len(objs)} objs)", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
