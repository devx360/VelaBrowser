"""Compile brotli 1.1.0 decoder (C) + woff2 1.0.2 decoder (C++) for Xbox 360 PPC32BE."""
from __future__ import annotations

import concurrent.futures
import json
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
SRC_ROOT = ROOT / "out/graphics-src"
OUT = ROOT / "out/graphics-build"
OBJ_DIR = OUT / "woff2-obj"
BROTLI_DIR = SRC_ROOT / "brotli-1.1.0"
WOFF2_DIR = SRC_ROOT / "woff2-1.0.2"

XDK = Path(os.environ.get("XEDK", r"C:/Program Files (x86)/Microsoft Xbox 360 SDK"))
CLANG = Path(os.environ.get("XC_TOOLCHAIN", str(ROOT / "toolchain/build-msvc-clean/bin"))) / "clang.exe"
CLANG_INC = CLANG.parent.parent / "lib/clang/20/include"

ENV = os.environ.copy()
ENV["INCLUDE"] = str(XDK / "include/xbox")
ENV["LIB"] = str(XDK / "lib/xbox")


def main() -> int:
    OBJ_DIR.mkdir(parents=True, exist_ok=True)

    c_flags = [
        str(CLANG),
        "--config=" + str(ROOT / "tools/build/xbox360-clang.cfg"),
        "-O2", "-std=c11", "-ffreestanding", "-nostdinc", "-fms-extensions",
        "-I" + str(ROOT / "platform/xbox360/runtime/c_headers"),
        "-isystem", str(CLANG_INC),
        "-isystem", str(XDK / "include/xbox"),
        "-D_WIN32", "-D_XBOX", "-DNDEBUG",
        "-DBROTLI_BUILD_32_BIT=1",
        "-DBROTLI_BUILD_BIG_ENDIAN=1",
        "-DBROTLI_BUILD_NO_UNALIGNED_READ_FAST=1",
        "-I" + str(BROTLI_DIR / "c/include"),
    ]

    cmd_json = json.loads((ROOT / "out/jsc-smoke-device/logs/cloop.command.json").read_text(encoding="utf-8"))
    cxx_flags = cmd_json[:cmd_json.index("-c")] + [
        "-Wno-everything",
        "-DNDEBUG",
        "-DWOFF_BIG_ENDIAN=1",
        "-DFONT_COMPRESSION_BIN=0",
        "-I" + str(BROTLI_DIR / "c/include"),
        "-I" + str(WOFF2_DIR / "include"),
        "-I" + str(WOFF2_DIR / "src"),
    ]

    brotli_srcs = sorted((BROTLI_DIR / "c/common").glob("*.c")) + sorted((BROTLI_DIR / "c/dec").glob("*.c"))
    woff2_names = [
        "table_tags.cc",
        "variable_length.cc",
        "woff2_common.cc",
        "woff2_dec.cc",
        "woff2_out.cc",
    ]
    woff2_srcs = [WOFF2_DIR / "src" / n for n in woff2_names]

    jobs: list[tuple[str, Path, list[str]]] = []
    for s in brotli_srcs:
        obj = OBJ_DIR / f"brotli_{s.stem}.obj"
        jobs.append((s.name, obj, [*c_flags, "-c", str(s), "-o", str(obj)]))
    for s in woff2_srcs:
        obj = OBJ_DIR / f"woff2_{s.stem}.obj"
        jobs.append((s.name, obj, [*cxx_flags, "-c", str(s), "-o", str(obj)]))

    def run_one(item: tuple[str, Path, list[str]]) -> tuple[str, Path, int, str]:
        name, obj, cmd = item
        if obj.is_file() and obj.stat().st_size > 0 and obj.read_bytes()[:2] == b"\xf2\x01":
            return name, obj, 0, ""
        res = subprocess.run(cmd, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        return name, obj, res.returncode, res.stdout.decode(errors="replace")[-1200:]

    print(f"Compiling {len(jobs)} brotli+woff2 TUs with --jobs 4...", flush=True)
    objs: list[Path] = []
    failed = 0
    with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
        for name, obj, rc, err in pool.map(run_one, jobs):
            if rc == 0:
                objs.append(obj)
                print(f"OK   {name}", flush=True)
            else:
                failed += 1
                print(f"FAIL {name}:\n{err}", flush=True)

    if failed:
        raise SystemExit(f"brotli+woff2 build failed: {failed}/{len(jobs)}")

    lib = OUT / "libwoff2.lib"
    rsp = OBJ_DIR / "archive_woff2.rsp"
    rsp.write_text(
        "\n".join('"' + str(a) + '"' for a in ["/NOLOGO", "/MACHINE:PPCBE", "/OUT:" + str(lib), *sorted(objs)]),
        encoding="utf-8",
    )
    res = subprocess.run([str(XDK / "bin/win32/lib.exe"), "@" + str(rsp)], cwd=ROOT, env=ENV, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    print(f"archive-libwoff2: {res.returncode}", flush=True)
    if res.returncode != 0:
        print(res.stdout.decode(errors="replace"), flush=True)
        raise SystemExit(res.returncode)
    print(f"ARCHIVED: {lib} ({lib.stat().st_size} bytes, {len(objs)} objs)", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
