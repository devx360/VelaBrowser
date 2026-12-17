"""Compile zlib 1.3.1, FreeType 2.13.3, Pixman 0.44.2, and Cairo 1.18.2 (image + ft) for Xbox 360 PPC32BE."""
from __future__ import annotations

import argparse
import concurrent.futures
import hashlib
import json
import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "out/graphics-src"
OUT = ROOT / "out/graphics-build"
GEN_INC = OUT / "include"
XDK = Path(os.environ.get("XEDK", r"C:/Program Files (x86)/Microsoft Xbox 360 SDK"))
CLANG = Path(os.environ.get("XC_TOOLCHAIN", str(ROOT / "toolchain/build-msvc-clean/bin"))) / "clang.exe"
CLANG_INC = CLANG.parent.parent / "lib/clang/20/include"

ZLIB_DIR = SRC / "zlib-1.3.1"
FT_DIR = SRC / "freetype-2.13.3"
PIXMAN_DIR = SRC / "pixman-0.44.2"
CAIRO_DIR = SRC / "cairo-1.18.2"

ZLIB_SOURCES = [
    "adler32.c", "compress.c", "crc32.c", "deflate.c", "infback.c",
    "inffast.c", "inflate.c", "inftrees.c", "trees.c", "uncompr.c", "zutil.c",
]

FREETYPE_SOURCES = [
    "src/base/ftsystem.c", "src/base/ftinit.c", "src/base/ftdebug.c",
    "src/base/ftbase.c", "src/base/ftbbox.c", "src/base/ftbitmap.c",
    "src/base/ftglyph.c", "src/base/ftmm.c", "src/base/ftstroke.c",
    "src/base/ftsynth.c", "src/base/fttype1.c",
    "src/truetype/truetype.c",
    "src/sfnt/sfnt.c",
    "src/smooth/smooth.c",
    "src/raster/raster.c",
    "src/autofit/autofit.c",
    "src/cff/cff.c",
    "src/pshinter/pshinter.c",
    "src/psnames/psnames.c",
    "src/psaux/psaux.c",
    "src/gzip/ftgzip.c",
]

PIXMAN_SOURCES = [
    "pixman/pixman.c",
    "pixman/pixman-access.c",
    "pixman/pixman-access-accessors.c",
    "pixman/pixman-arm.c",
    "pixman/pixman-bits-image.c",
    "pixman/pixman-combine32.c",
    "pixman/pixman-combine-float.c",
    "pixman/pixman-conical-gradient.c",
    "pixman/pixman-edge.c",
    "pixman/pixman-edge-accessors.c",
    "pixman/pixman-fast-path.c",
    "pixman/pixman-filter.c",
    "pixman/pixman-glyph.c",
    "pixman/pixman-general.c",
    "pixman/pixman-gradient-walker.c",
    "pixman/pixman-image.c",
    "pixman/pixman-implementation.c",
    "pixman/pixman-linear-gradient.c",
    "pixman/pixman-matrix.c",
    "pixman/pixman-mips.c",
    "pixman/pixman-noop.c",
    "pixman/pixman-ppc.c",
    "pixman/pixman-vmx.c",
    "pixman/pixman-radial-gradient.c",
    "pixman/pixman-region16.c",
    "pixman/pixman-region32.c",
    "pixman/pixman-riscv.c",
    "pixman/pixman-solid-fill.c",
    "pixman/pixman-timer.c",
    "pixman/pixman-trap.c",
    "pixman/pixman-utils.c",
    "pixman/pixman-x86.c",
]

CAIRO_SOURCES = [
    "src/cairo-analysis-surface.c",
    "src/cairo-arc.c",
    "src/cairo-array.c",
    "src/cairo-atomic.c",
    "src/cairo-base64-stream.c",
    "src/cairo-base85-stream.c",
    "src/cairo-bentley-ottmann-rectangular.c",
    "src/cairo-bentley-ottmann-rectilinear.c",
    "src/cairo-bentley-ottmann.c",
    "src/cairo-botor-scan-converter.c",
    "src/cairo-boxes-intersect.c",
    "src/cairo-boxes.c",
    "src/cairo-cache.c",
    "src/cairo-clip-boxes.c",
    "src/cairo-clip-polygon.c",
    "src/cairo-clip-region.c",
    "src/cairo-clip-surface.c",
    "src/cairo-clip-tor-scan-converter.c",
    "src/cairo-clip.c",
    "src/cairo-color.c",
    "src/cairo-composite-rectangles.c",
    "src/cairo-compositor.c",
    "src/cairo-contour.c",
    "src/cairo-damage.c",
    "src/cairo-debug.c",
    "src/cairo-default-context.c",
    "src/cairo-device.c",
    "src/cairo-error.c",
    "src/cairo-fallback-compositor.c",
    "src/cairo-fixed.c",
    "src/cairo-font-face-twin-data.c",
    "src/cairo-font-face-twin.c",
    "src/cairo-font-face.c",
    "src/cairo-font-options.c",
    "src/cairo-freed-pool.c",
    "src/cairo-freelist.c",
    "src/cairo-gstate.c",
    "src/cairo-hash.c",
    "src/cairo-hull.c",
    "src/cairo-image-compositor.c",
    "src/cairo-image-info.c",
    "src/cairo-image-source.c",
    "src/cairo-image-surface.c",
    "src/cairo-line.c",
    "src/cairo-lzw.c",
    "src/cairo-mask-compositor.c",
    "src/cairo-matrix.c",
    "src/cairo-mempool.c",
    "src/cairo-mesh-pattern-rasterizer.c",
    "src/cairo-misc.c",
    "src/cairo-mono-scan-converter.c",
    "src/cairo-mutex.c",
    "src/cairo-no-compositor.c",
    "src/cairo-observer.c",
    "src/cairo-output-stream.c",
    "src/cairo-paginated-surface.c",
    "src/cairo-path-bounds.c",
    "src/cairo-path-fill.c",
    "src/cairo-path-fixed.c",
    "src/cairo-path-in-fill.c",
    "src/cairo-path-stroke-boxes.c",
    "src/cairo-path-stroke-polygon.c",
    "src/cairo-path-stroke-traps.c",
    "src/cairo-path-stroke-tristrip.c",
    "src/cairo-path-stroke.c",
    "src/cairo-path.c",
    "src/cairo-pattern.c",
    "src/cairo-pen.c",
    "src/cairo-polygon-intersect.c",
    "src/cairo-polygon-reduce.c",
    "src/cairo-polygon.c",
    "src/cairo-raster-source-pattern.c",
    "src/cairo-recording-surface.c",
    "src/cairo-rectangle.c",
    "src/cairo-rectangular-scan-converter.c",
    "src/cairo-region.c",
    "src/cairo-rtree.c",
    "src/cairo-scaled-font.c",
    "src/cairo-shape-mask-compositor.c",
    "src/cairo-slope.c",
    "src/cairo-spans-compositor.c",
    "src/cairo-spans.c",
    "src/cairo-spline.c",
    "src/cairo-stroke-dash.c",
    "src/cairo-stroke-style.c",
    "src/cairo-surface-clipper.c",
    "src/cairo-surface-fallback.c",
    "src/cairo-surface-observer.c",
    "src/cairo-surface-offset.c",
    "src/cairo-surface-snapshot.c",
    "src/cairo-surface-subsurface.c",
    "src/cairo-surface-wrapper.c",
    "src/cairo-surface.c",
    "src/cairo-time.c",
    "src/cairo-tor-scan-converter.c",
    "src/cairo-tor22-scan-converter.c",
    "src/cairo-toy-font-face.c",
    "src/cairo-traps-compositor.c",
    "src/cairo-traps.c",
    "src/cairo-tristrip.c",
    "src/cairo-unicode.c",
    "src/cairo-user-font.c",
    "src/cairo-version.c",
    "src/cairo-wideint.c",
    "src/cairo.c",
    "src/cairo-ft-font.c",
    "src/cairo-tag-attributes.c",
    "src/cairo-tag-stack.c",
    "src/cairo-deflate-stream.c",
]


def write_if_changed(path: Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    if not path.is_file() or path.read_text(encoding="utf-8") != text:
        path.write_text(text, encoding="utf-8")


def generate_configs() -> None:
    # Pixman headers
    pixman_ver = (PIXMAN_DIR / "pixman/pixman-version.h.in").read_text(encoding="utf-8")
    pixman_ver = (pixman_ver
        .replace("@PIXMAN_VERSION_MAJOR@", "0")
        .replace("@PIXMAN_VERSION_MINOR@", "44")
        .replace("@PIXMAN_VERSION_MICRO@", "2"))
    write_if_changed(GEN_INC / "pixman/pixman-version.h", pixman_ver)
    pixman_cfg = """\
#pragma once
#define PACKAGE "pixman"
#define PACKAGE_VERSION "0.44.2"
#define WORDS_BIGENDIAN 1
#define SIZEOF_LONG 4
#define HAVE_STDINT_H 1
#define HAVE_INTTYPES_H 1
#define HAVE_BUILTIN_CLZ 1
#define PIXMAN_NO_TLS 1
#define USE_VMX 1
"""
    write_if_changed(GEN_INC / "pixman/config.h", pixman_cfg)
    write_if_changed(GEN_INC / "pixman/pixman-config.h", pixman_cfg)

    # FreeType minimal module list (TrueType + CFF + SFNT + smooth AA + raster + autofit)
    write_if_changed(GEN_INC / "freetype/ftmodule.h", """\
FT_USE_MODULE( FT_Driver_ClassRec, tt_driver_class )
FT_USE_MODULE( FT_Driver_ClassRec, cff_driver_class )
FT_USE_MODULE( FT_Module_Class, autofit_module_class )
FT_USE_MODULE( FT_Module_Class, pshinter_module_class )
FT_USE_MODULE( FT_Module_Class, psnames_module_class )
FT_USE_MODULE( FT_Module_Class, psaux_module_class )
FT_USE_MODULE( FT_Module_Class, sfnt_module_class )
FT_USE_MODULE( FT_Renderer_Class, ft_smooth_renderer_class )
FT_USE_MODULE( FT_Renderer_Class, ft_raster1_renderer_class )
""")

    # Cairo features & config (CPU image surface + FreeType without Fontconfig, PPC32BE)
    write_if_changed(GEN_INC / "cairo/cairo-features.h", """\
#ifndef CAIRO_FEATURES_H
#define CAIRO_FEATURES_H

#define CAIRO_HAS_IMAGE_SURFACE 1
#define CAIRO_HAS_RECORDING_SURFACE 1
#define CAIRO_HAS_OBSERVER_SURFACE 1
#define CAIRO_HAS_USER_FONT 1
#define CAIRO_HAS_FT_FONT 1
#define CAIRO_HAS_FC_FONT 0
#define CAIRO_NO_MUTEX 1

#endif
""")
    write_if_changed(GEN_INC / "cairo/config.h", """\
#pragma once
#define WORDS_BIGENDIAN 1
#define FLOAT_WORDS_BIGENDIAN 1
#define SIZEOF_VOID_P 4
#define SIZEOF_INT 4
#define SIZEOF_LONG 4
#define SIZEOF_LONG_LONG 8
#define SIZEOF_SIZE_T 4
#define HAVE_STDINT_H 1
#define HAVE_INTTYPES_H 1
#define HAVE_UINT64_T 1
#define HAVE_C11_ATOMIC_PRIMITIVES 1
#define HAVE_FCNTL_H 0
#define HAVE_UNISTD_H 0
#define HAVE_SYS_STAT_H 0
#define HAVE_ALLOCA_H 0
#define HAVE_SIGNAL_H 0
#define HAVE_SETJMP_H 1
#define HAVE_FENV_H 0
#define HAVE_FT_GET_X11_FONT_FORMAT 0
#define HAVE_FT_GLYPHSLOT_EMBOLDEN 1
#define HAVE_FT_GLYPHSLOT_OBLIQUE 1
#define HAVE_FT_LOAD_SFNT_TABLE 1
#define HAVE_FT_GET_VAR_DESIGN_COORDINATES 1
#define HAVE_FT_DONE_MM_VAR 1
#define HAVE_FT_PALETTE_SELECT 0
#define HAVE_FT_COLR_V1 0
#define HAVE_FT_SVG_DOCUMENT 0
#define CAIRO_HAS_FT_FONT 1
#define CAIRO_HAS_FC_FONT 0
#define CAIRO_NO_MUTEX 1
#define CAIRO_WIN32_STATIC_BUILD 1
#define cairo_public
""")


def base_c_flags() -> list[str]:
    return [
        str(CLANG),
        "--config=" + str(ROOT / "tools/build/xbox360-clang.cfg"),
        "-x", "c", "-std=c11", "-O2",
        "-ffreestanding", "-nostdinc",
        "-isystem", str(CLANG_INC),
        "-isystem", str(XDK / "include/xbox"),
        "-I" + str(ROOT / "platform/xbox360/runtime/c_headers"),
        "-I" + str(ROOT / "platform/xbox360/runtime"),
        "-D_WIN32", "-D_XBOX", "-DNDEBUG",
        "-fms-extensions", "-fshort-wchar",
        "-fno-function-sections", "-fno-data-sections",
        "-include", str(ROOT / "platform/xbox360/runtime/c99_api.h"),
        "-Wno-everything",
    ]


def stage_cairo_misc() -> Path:
    src = CAIRO_DIR / "src/cairo-misc.c"
    text = src.read_text(encoding="utf-8")
    target = "#ifdef _WIN32\n#include <windows.h>\n#include <io.h>"
    if text.count(target) != 1:
        raise RuntimeError("cairo-misc.c _WIN32 tmpfile context changed")
    edited = text.replace(target, "#if defined(_WIN32) && !defined(_XBOX)\n#include <windows.h>\n#include <io.h>")
    target2 = "#ifdef _WIN32\n    return _cairo_win32_tmpfile ();"
    if edited.count(target2) != 1:
        raise RuntimeError("cairo-misc.c _cairo_tmpfile context changed")
    edited = edited.replace(target2, "#if defined(_XBOX)\n    return NULL;\n#elif defined(_WIN32)\n    return _cairo_win32_tmpfile ();")
    staged = OUT / "staged/cairo-misc.c"
    write_if_changed(staged, edited)
    return staged


def compile_tu(comp: str, base_dir: Path, rel: str, extra_flags: list[str]) -> dict:
    if comp == "cairo" and rel == "src/cairo-time.c":
        src = ROOT / "platform/xbox360/graphics/cairo_time_xbox360.c"
    elif comp == "cairo" and rel == "src/cairo-misc.c":
        src = stage_cairo_misc()
    else:
        src = base_dir / rel
    stem = comp + "__" + rel.replace("/", "__").replace(".", "_")
    obj = OUT / "obj" / (stem + ".obj")
    log = OUT / "logs" / (stem + ".log")
    cmd_file = OUT / "logs" / (stem + ".cmd.json")
    cmd = [*base_c_flags(), *extra_flags, "-c", str(src), "-o", str(obj)]
    if comp == "pixman" and rel == "pixman/pixman-vmx.c":
        vmx_flags = ["-std=gnu11" if f == "-std=c11" else f for f in base_c_flags()]
        cmd = [*vmx_flags, "-maltivec", "-fno-vectorize", "-fno-slp-vectorize", *extra_flags, "-c", str(src), "-o", str(obj)]

    if (obj.is_file() and cmd_file.is_file()
            and json.loads(cmd_file.read_text(encoding="utf-8")) == cmd
            and obj.stat().st_mtime_ns >= src.stat().st_mtime_ns
            and obj.read_bytes()[:2] == b"\xf2\x01"):
        return {"comp": comp, "source": rel, "object": str(obj), "exit": 0, "cached": True,
                "sha256": hashlib.sha256(obj.read_bytes()).hexdigest()}

    cmd_file.write_text(json.dumps(cmd, indent=2), encoding="utf-8")
    obj.unlink(missing_ok=True)
    with log.open("wb") as out_f:
        res = subprocess.run(cmd, cwd=ROOT, stdout=out_f, stderr=subprocess.STDOUT)
    if res.returncode == 0 and obj.read_bytes()[:2] != b"\xf2\x01":
        raise RuntimeError(f"Not PPCBE COFF: {obj}")
    rec = {"comp": comp, "source": rel, "object": str(obj), "exit": res.returncode, "cached": False}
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
    ap.add_argument("--only", choices=["zlib", "freetype", "pixman", "cairo"])
    args = ap.parse_args()

    for d in ("obj", "logs", "include"):
        (OUT / d).mkdir(parents=True, exist_ok=True)
    generate_configs()

    jobs = [
        ("zlib", ZLIB_DIR, ZLIB_SOURCES, [
            "-I" + str(ZLIB_DIR),
            "-DSTDC",
        ]),
        ("freetype", FT_DIR, FREETYPE_SOURCES, [
            "-I" + str(GEN_INC / "freetype"),
            "-I" + str(FT_DIR / "include"),
            "-I" + str(ZLIB_DIR),
            "-DFT2_BUILD_LIBRARY",
            "-DFT_CONFIG_MODULES_H=<ftmodule.h>",
            "-DFT_CONFIG_OPTION_SYSTEM_ZLIB",
        ]),
        ("pixman", PIXMAN_DIR, PIXMAN_SOURCES, [
            "-I" + str(GEN_INC / "pixman"),
            "-I" + str(PIXMAN_DIR / "pixman"),
            "-DHAVE_CONFIG_H",
        ]),
        ("cairo", CAIRO_DIR, CAIRO_SOURCES, [
            "-I" + str(GEN_INC / "cairo"),
            "-I" + str(CAIRO_DIR / "src"),
            "-I" + str(GEN_INC / "pixman"),
            "-I" + str(PIXMAN_DIR / "pixman"),
            "-I" + str(GEN_INC / "freetype"),
            "-I" + str(FT_DIR / "include"),
            "-I" + str(ZLIB_DIR),
            "-DHAVE_CONFIG_H",
            "-DCAIRO_COMPILATION",
            "-DCAIRO_NO_MUTEX=1",
        ]),
    ]

    summary = {}
    any_fail = False
    for comp, base_dir, sources, extra_flags in jobs:
        if args.only and args.only != comp:
            continue
        print(f"=== Building {comp} ({len(sources)} C files) ===", flush=True)
        recs = []
        with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, args.jobs)) as pool:
            futs = [pool.submit(compile_tu, comp, base_dir, s, extra_flags) for s in sources]
            for f in concurrent.futures.as_completed(futs):
                r = f.result()
                recs.append(r)
                if r["exit"] != 0:
                    any_fail = True
                    print(f"  FAIL {comp}/{r['source']}:", flush=True)
                    for e in r.get("errors", []):
                        print("   ", e, flush=True)
        passed = sum(1 for r in recs if r["exit"] == 0)
        print(f"  {comp}: {passed}/{len(recs)} OK", flush=True)
        summary[comp] = {"total": len(recs), "passed": passed, "checks": recs}
        if passed == len(recs):
            lib = archive_lib(comp, [Path(r["object"]) for r in sorted(recs, key=lambda x: x["source"])])
            summary[comp]["lib"] = str(lib)
            print(f"  archived -> {lib.name} ({lib.stat().st_size} bytes)", flush=True)

    (OUT / "graphics-compile-report.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    return 1 if any_fail else 0


if __name__ == "__main__":
    raise SystemExit(main())
