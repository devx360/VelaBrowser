"""Compile HarfBuzz 10.1.0 (amalgamated + ICU) and WebCore PAL for Xbox 360 PPC32BE."""
from __future__ import annotations

import argparse
import concurrent.futures
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[2]
WPE = ROOT / "third_party/wpewebkit/Source"
PAL_DIR = WPE / "WebCore/PAL"
HB_DIR = ROOT / "out/graphics-src/harfbuzz-10.1.0"
FT_DIR = ROOT / "out/graphics-src/freetype-2.13.3"
GFX_BUILD = ROOT / "out/graphics-build"
ICU_INC = ROOT / "out/icu74-source/icu/source/common"
OUT = ROOT / "out/webcore-build"
XDK = Path(os.environ.get("XEDK", r"C:/Program Files (x86)/Microsoft Xbox 360 SDK"))

PAL_CORE_SOURCES = [
    "FileSizeFormatter.cpp",
    "Logging.cpp",
    "PALTZoneImpls.cpp",
    "SessionID.cpp",
    "ThreadGlobalData.cpp",
    "system/ClockGeneric.cpp",
    "system/SleepDisabler.cpp",
    "system/SystemSleepListener.cpp",
    "text/EncodingTables.cpp",
    "text/TextCodec.cpp",
    "text/TextCodecCJK.cpp",
    "text/TextCodecICU.cpp",
    "text/TextCodecLatin1.cpp",
    "text/TextCodecReplacement.cpp",
    "text/TextCodecSingleByte.cpp",
    "text/TextCodecUTF16.cpp",
    "text/TextCodecUTF8.cpp",
    "text/TextCodecUserDefined.cpp",
    "text/TextEncoding.cpp",
    "text/TextEncodingDetectorICU.cpp",
    "text/TextEncodingRegistry.cpp",
]


def load_base_cxx_flags() -> list[str]:
    cmd = json.loads((ROOT / "out/jsc-smoke-device/logs/cloop.command.json").read_text(encoding="utf-8"))
    flags = cmd[:cmd.index("-c")]
    # Use -O2 for HarfBuzz/PAL? Keep exact -O0/flags from JSC VM for PAL ABI consistency; HarfBuzz can override -O2.
    return flags + [
        "-Wno-everything",
        "-DHAVE_STD_FILESYSTEM=0",
        "-DHAVE_STD_EXPERIMENTAL_FILESYSTEM=0",
        "-include", str(ROOT / "platform/xbox360/runtime/c99_api.h"),
    ]


def stage_pal_headers() -> Path:
    inc_root = OUT / "include/pal"
    if (inc_root / "ExportMacros.h").is_file():
        return OUT / "include"
    for h in (PAL_DIR / "pal").rglob("*.h"):
        rel = h.relative_to(PAL_DIR / "pal")
        dst = inc_root / rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(h, dst)
    return OUT / "include"


def compile_one(comp: str, src: Path, rel_name: str, cmd: list[str]) -> dict:
    stem = comp + "__" + rel_name.replace("/", "__").replace(".", "_")
    obj = OUT / "obj" / (stem + ".obj")
    log = OUT / "logs" / (stem + ".log")
    cmd_file = OUT / "logs" / (stem + ".cmd.json")
    full_cmd = [*cmd, "-c", str(src), "-o", str(obj)]

    if (obj.is_file() and cmd_file.is_file()
            and json.loads(cmd_file.read_text(encoding="utf-8")) == full_cmd
            and obj.stat().st_mtime_ns >= src.stat().st_mtime_ns
            and obj.read_bytes()[:2] == b"\xf2\x01"):
        return {"comp": comp, "source": rel_name, "object": str(obj), "exit": 0, "cached": True,
                "sha256": hashlib.sha256(obj.read_bytes()).hexdigest()}

    cmd_file.write_text(json.dumps(full_cmd, indent=2), encoding="utf-8")
    obj.unlink(missing_ok=True)
    with log.open("wb") as f:
        res = subprocess.run(full_cmd, cwd=ROOT, stdout=f, stderr=subprocess.STDOUT)
    if res.returncode == 0 and obj.read_bytes()[:2] != b"\xf2\x01":
        raise RuntimeError(f"Not PPCBE COFF: {obj}")
    rec = {"comp": comp, "source": rel_name, "object": str(obj), "exit": res.returncode, "cached": False}
    if res.returncode == 0:
        rec["sha256"] = hashlib.sha256(obj.read_bytes()).hexdigest()
    else:
        diag = log.read_text(encoding="utf-8", errors="replace")
        rec["errors"] = [l for l in diag.splitlines() if "error:" in l][:5]
    return rec


def archive_lib(name: str, objs: list[Path]) -> Path:
    lib = OUT / (name + ".lib")
    rsp = OUT / (name + ".rsp")
    rsp.write_text("\n".join('"' + str(a) + '"' for a in ["/NOLOGO", "/MACHINE:PPCBE", "/OUT:" + str(lib), *objs]), encoding="utf-8")
    res = subprocess.run([str(XDK / "bin/win32/lib.exe"), "@" + str(rsp)], cwd=ROOT, capture_output=True, text=True)
    if res.returncode != 0:
        print(res.stdout, res.stderr)
        raise SystemExit(res.returncode)
    return lib


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--jobs", type=int, default=4)
    ap.add_argument("--only", choices=["harfbuzz", "pal"])
    args = ap.parse_args()

    for d in ("obj", "logs", "include"):
        (OUT / d).mkdir(parents=True, exist_ok=True)

    base = load_base_cxx_flags()
    pal_inc = stage_pal_headers()
    summary = {}
    any_fail = False

    if not args.only or args.only == "harfbuzz":
        hb_compat = OUT / "hb-compat"
        hb_compat.mkdir(parents=True, exist_ok=True)
        (hb_compat / "windows.h").write_text("#pragma once\ntypedef void* HANDLE;\n", encoding="utf-8")
        (hb_compat / "winapifamily.h").write_text("#pragma once\n#define WINAPI_PARTITION_DESKTOP 1\n#define WINAPI_FAMILY_PARTITION(x) 0\n", encoding="utf-8")
        hb_flags = [
            *base, "-O2",
            "-I" + str(hb_compat),
            "-I" + str(HB_DIR / "src"),
            "-I" + str(GFX_BUILD / "include/freetype"),
            "-I" + str(FT_DIR / "include"),
            "-I" + str(ICU_INC),
            "-DHAVE_FREETYPE=1",
            "-DHAVE_ICU=1",
            "-DHB_NO_MT=1",
            "-DHB_NO_MMAP=1",
            "-DHB_NO_PRAGMA_GCC_DIAGNOSTIC_ERROR",
        ]
        hb_skip = {"hb-coretext-font.cc", "hb-coretext-shape.cc", "hb-directwrite.cc",
                   "hb-gdi.cc", "hb-glib.cc", "hb-graphite2.cc", "hb-uniscribe.cc",
                   "hb-wasm-api.cc", "hb-wasm-shape.cc"}
        hb_sources = []
        for line in (HB_DIR / "src/harfbuzz.cc").read_text(encoding="utf-8").splitlines():
            line = line.strip()
            if line.startswith('#include "') and line.endswith('"'):
                rel = line[len('#include "'):-1]
                if rel not in hb_skip:
                    hb_sources.append((rel, HB_DIR / "src" / rel))
        hb_sources.append(("hb-icu.cc", HB_DIR / "src/hb-icu.cc"))
        print(f"=== Building harfbuzz ({len(hb_sources)} C++ files) ===", flush=True)
        recs = []
        with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, args.jobs)) as pool:
            futs = [pool.submit(compile_one, "harfbuzz", src, name, hb_flags) for name, src in hb_sources]
            for f in concurrent.futures.as_completed(futs):
                r = f.result()
                recs.append(r)
                if r["exit"] != 0:
                    any_fail = True
                    print(f"  FAIL harfbuzz/{r['source']}:", flush=True)
                    for e in r.get("errors", []):
                        print("   ", e, flush=True)
        passed = sum(1 for r in recs if r["exit"] == 0)
        print(f"  harfbuzz: {passed}/{len(recs)} OK", flush=True)
        summary["harfbuzz"] = {"total": len(recs), "passed": passed, "checks": recs}
        if passed == len(recs):
            lib = archive_lib("harfbuzz", [Path(r["object"]) for r in sorted(recs, key=lambda x: x["source"])])
            summary["harfbuzz"]["lib"] = str(lib)
            print(f"  archived -> {lib.name} ({lib.stat().st_size} bytes)", flush=True)

    if not args.only or args.only == "pal":
        pal_flags = [
            *base,
            "-DBUILDING_PAL__",
            "-DSTATICALLY_LINKED_WITH_PAL=1",
            "-DPAL_EXPORT=",
            "-I" + str(pal_inc),
            "-I" + str(PAL_DIR),
            "-I" + str(PAL_DIR / "pal"),
            "-I" + str(PAL_DIR / "pal/crypto"),
            "-I" + str(PAL_DIR / "pal/system"),
            "-I" + str(PAL_DIR / "pal/text"),
            "-I" + str(ICU_INC),
        ]
        print(f"=== Building PAL ({len(PAL_CORE_SOURCES)} C++ files) ===", flush=True)
        recs = []
        with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, args.jobs)) as pool:
            futs = [pool.submit(compile_one, "pal", PAL_DIR / "pal" / rel, rel, pal_flags) for rel in PAL_CORE_SOURCES]
            for f in concurrent.futures.as_completed(futs):
                r = f.result()
                recs.append(r)
                if r["exit"] != 0:
                    any_fail = True
                    print(f"  FAIL pal/{r['source']}:", flush=True)
                    for e in r.get("errors", []):
                        print("   ", e, flush=True)
        passed = sum(1 for r in recs if r["exit"] == 0)
        print(f"  pal: {passed}/{len(recs)} OK", flush=True)
        summary["pal"] = {"total": len(recs), "passed": passed, "checks": recs}
        if passed == len(recs):
            lib = archive_lib("pal", [Path(r["object"]) for r in sorted(recs, key=lambda x: x["source"])])
            summary["pal"]["lib"] = str(lib)
            print(f"  archived -> {lib.name} ({lib.stat().st_size} bytes)", flush=True)

    (OUT / "harfbuzz-pal-report.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    return 1 if any_fail else 0


if __name__ == "__main__":
    raise SystemExit(main())
