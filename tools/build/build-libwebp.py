"""Compile libwebp 1.4.0 decoder (pure C, big-endian safe) for Xbox 360 PPC32BE."""
from __future__ import annotations

import concurrent.futures
import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[2]
WEBP_DIR = ROOT / "out/graphics-src/libwebp-1.4.0"
OUT = ROOT / "out/graphics-build"
OBJ_DIR = OUT / "webp-obj"
XDK = Path(os.environ.get("XEDK", r"C:/Program Files (x86)/Microsoft Xbox 360 SDK"))
CLANG = Path(os.environ.get("XC_TOOLCHAIN", str(ROOT / "toolchain/build-msvc-clean/bin"))) / "clang.exe"
CLANG_INC = CLANG.parent.parent / "lib/clang/20/include"

ENV = os.environ.copy()
ENV["INCLUDE"] = str(XDK / "include/xbox")
ENV["LIB"] = str(XDK / "lib/xbox")


def collect_sources() -> list[Path]:
    srcs: list[Path] = []
    # Decoder core
    srcs.extend(sorted((WEBP_DIR / "src/dec").glob("*.c")))
    # Decoder DSP (pure C, no arch SIMD or encoder-only files)
    skip_dsp = ("_sse", "_avx", "_neon", "_mips", "_msa", "_enc", "cost", "enc", "ssim")
    for p in sorted((WEBP_DIR / "src/dsp").glob("*.c")):
        name = p.name.lower()
        if any(k in name for k in skip_dsp):
            continue
        srcs.append(p)
    # Decoder utils (exclude encoder-only files)
    skip_util = ("bit_writer", "huffman_encode", "quant_levels_utils")
    for p in sorted((WEBP_DIR / "src/utils").glob("*.c")):
        if any(k in p.name.lower() for k in skip_util):
            continue
        srcs.append(p)
    return srcs


def compile_one(src: Path, base_flags: list[str]) -> tuple[str, int, Path, str]:
    rel = src.relative_to(WEBP_DIR).as_posix()
    obj = OBJ_DIR / (rel.replace("/", "__").replace(".", "_") + ".obj")
    if obj.is_file() and obj.stat().st_size > 0 and obj.read_bytes()[:2] == b"\xf2\x01":
        return rel, 0, obj, ""
    cmd = [*base_flags, "-c", str(src), "-o", str(obj)]
    res = subprocess.run(cmd, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if res.returncode != 0:
        return rel, res.returncode, obj, res.stdout.decode(errors="replace")[-1200:]
    return rel, 0, obj, ""


def main() -> int:
    OBJ_DIR.mkdir(parents=True, exist_ok=True)
    srcs = collect_sources()
    base_flags = [
        str(CLANG),
        "--config=" + str(ROOT / "tools/build/xbox360-clang.cfg"),
        "-O2", "-std=c11", "-ffreestanding", "-nostdinc", "-fms-extensions",
        "-I" + str(ROOT / "platform/xbox360/runtime/c_headers"),
        "-isystem", str(CLANG_INC),
        "-isystem", str(XDK / "include/xbox"),
        "-D_WIN32", "-D_XBOX", "-DNDEBUG",
        "-UWEBP_USE_THREAD",
        "-I" + str(WEBP_DIR),
        "-I" + str(WEBP_DIR / "src"),
    ]
    print(f"Compiling {len(srcs)} libwebp decoder C files with --jobs 4...", flush=True)
    objs: list[Path] = []
    failed = 0
    with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
        futs = [pool.submit(compile_one, s, base_flags) for s in srcs]
        for f in concurrent.futures.as_completed(futs):
            rel, rc, obj, err = f.result()
            if rc == 0:
                objs.append(obj)
            else:
                failed += 1
                print(f"FAIL {rel}:\n{err}", flush=True)
    if failed:
        raise SystemExit(f"libwebp build failed: {failed} errors")

    lib = OUT / "libwebp.lib"
    rsp = OBJ_DIR / "archive_webp.rsp"
    rsp.write_text("\n".join('"' + str(a) + '"' for a in ["/NOLOGO", "/MACHINE:PPCBE", "/OUT:" + str(lib), *sorted(objs)]), encoding="utf-8")
    res = subprocess.run([str(XDK / "bin/win32/lib.exe"), "@" + str(rsp)], cwd=ROOT, env=ENV, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    print(f"archive-libwebp: {res.returncode}", flush=True)
    if res.returncode != 0:
        print(res.stdout.decode(errors="replace"), flush=True)
        raise SystemExit(res.returncode)
    print(f"ARCHIVED: {lib} ({lib.stat().st_size} bytes, {len(objs)} objs)", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
