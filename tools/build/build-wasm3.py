"""Build wasm3 (real WebAssembly 1.0 C interpreter) for Xbox 360 PPC32BE."""
from __future__ import annotations

import concurrent.futures
import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[2]
SRC_DIR = ROOT / "out/graphics-src/wasm3/source"
OUT = ROOT / "out/graphics-build"
OBJ_DIR = OUT / "wasm3-obj"

XDK = Path(os.environ.get("XEDK", r"C:/Program Files (x86)/Microsoft Xbox 360 SDK"))
CLANG = Path(os.environ.get("XC_TOOLCHAIN", str(ROOT / "toolchain/build-msvc-clean/bin"))) / "clang.exe"
CLANG_INC = CLANG.parent.parent / "lib/clang/20/include"

ENV = os.environ.copy()
ENV["INCLUDE"] = str(XDK / "include/xbox")
ENV["LIB"] = str(XDK / "lib/xbox")

CORE_SRCS = [
    "m3_bind.c",
    "m3_code.c",
    "m3_compile.c",
    "m3_core.c",
    "m3_env.c",
    "m3_exec.c",
    "m3_function.c",
    "m3_info.c",
    "m3_module.c",
    "m3_parse.c",
    "m3_validate.c",
]


def main() -> int:
    OBJ_DIR.mkdir(parents=True, exist_ok=True)
    srcs = [SRC_DIR / s for s in CORE_SRCS]
    base_flags = [
        str(CLANG),
        "--config=" + str(ROOT / "tools/build/xbox360-clang.cfg"),
        "-O2", "-std=c11", "-ffreestanding", "-nostdinc", "-fms-extensions",
        "-Wno-everything",
        "-I" + str(ROOT / "platform/xbox360/runtime/c_headers"),
        "-isystem", str(CLANG_INC),
        "-isystem", str(XDK / "include/xbox"),
        "-D_WIN32", "-D_XBOX", "-DNDEBUG",
        "-DM3_BIG_ENDIAN=1",
        "-DM3_HAS_TAIL_CALL=0",
        "-Dd_m3HasWin32Host=0",
        "-Dd_m3HasPosixHost=0",
        "-Dd_m3HasFloat=1",
        "-Dd_m3HasWASI=0",
        "-Dd_m3LogOutput=0",
        "-include", str(ROOT / "platform/xbox360/runtime/c99_api.h"),
        "-I" + str(SRC_DIR),
    ]

    def compile_one(src: Path) -> tuple[str, int, Path, str]:
        obj = OBJ_DIR / (src.stem + ".obj")
        res = subprocess.run([*base_flags, "-c", str(src), "-o", str(obj)], cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        return src.name, res.returncode, obj, res.stdout.decode(errors="replace")[-1500:]

    print(f"Compiling {len(srcs)} wasm3 C files for PPC32BE with --jobs 4...", flush=True)
    objs: list[Path] = []
    failed = 0
    with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
        for name, rc, obj, err in pool.map(compile_one, srcs):
            if rc == 0 and obj.is_file() and obj.read_bytes()[:2] == b"\xf2\x01":
                objs.append(obj)
                print(f"OK   {name}", flush=True)
            else:
                failed += 1
                print(f"FAIL {name}:\n{err}", flush=True)

    if failed:
        raise SystemExit(f"wasm3 build failed: {failed}/{len(srcs)}")

    lib = OUT / "libwasm3.lib"
    rsp = OBJ_DIR / "archive_wasm3.rsp"
    rsp.write_text("\n".join('"' + str(a) + '"' for a in ["/NOLOGO", "/MACHINE:PPCBE", "/OUT:" + str(lib), *sorted(objs)]), encoding="utf-8")
    res = subprocess.run([str(XDK / "bin/win32/lib.exe"), "@" + str(rsp)], cwd=ROOT, env=ENV, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    print(f"archive-libwasm3: {res.returncode}", flush=True)
    if res.returncode != 0:
        print(res.stdout.decode(errors="replace"), flush=True)
        raise SystemExit(res.returncode)
    print(f"ARCHIVED: {lib} ({lib.stat().st_size} bytes, {len(objs)} objs)", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
