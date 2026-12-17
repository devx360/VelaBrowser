"""Build Google libvpx 1.14.1 (real VP9 video decoder, pure C generic) for Xbox 360 PPC32BE."""
from __future__ import annotations

import concurrent.futures
import os
from pathlib import Path
import re
import subprocess

ROOT = Path(__file__).resolve().parents[2]
VPX_DIR = ROOT / "out/graphics-src/codecs/libvpx-1.14.1"
OUT = ROOT / "out/graphics-build"
OBJ_DIR = OUT / "libvpx-obj"
CFG_DIR = OUT / "include/libvpx-cfg"

XDK = Path(os.environ.get("XEDK", r"C:/Program Files (x86)/Microsoft Xbox 360 SDK"))
CLANG = Path(os.environ.get("XC_TOOLCHAIN", str(ROOT / "toolchain/build-msvc-clean/bin"))) / "clang.exe"
CLANG_INC = CLANG.parent.parent / "lib/clang/20/include"

ENV = os.environ.copy()
ENV["INCLUDE"] = str(XDK / "include/xbox")
ENV["LIB"] = str(XDK / "lib/xbox")


def gen_rtcd_header(pl_path: Path, hdr_path: Path, guard: str, extra_inc: str, init_fn: str) -> None:
    text = pl_path.read_text(encoding="utf-8", errors="replace")
    # Extract forward_decls heredoc
    m_fwd = re.search(r"print <<EOF\s*\n(.*?)\nEOF", text, re.S)
    fwd = m_fwd.group(1) if m_fwd else ""
    lines = [
        f"#ifndef {guard}",
        f"#define {guard}",
        "#ifdef RTCD_C",
        "#define RTCD_EXTERN",
        "#else",
        "#define RTCD_EXTERN extern",
        "#endif",
        extra_inc,
        fwd,
        "#ifdef __cplusplus",
        'extern "C" {',
        "#endif",
    ]
    seen: set[str] = set()
    # Match add_proto qw/ret name/, "args"; (handle simple single & multi-line)
    for m in re.finditer(r'add_proto\s+qw/([^/]+?)\s+(\w+)/\s*,\s*"([^"]*)"', text):
        ret, name, args = m.group(1).strip(), m.group(2).strip(), m.group(3).strip()
        if name in seen:
            continue
        seen.add(name)
        lines.append(f"{ret} {name}_c({args});")
        lines.append(f"#define {name} {name}_c")
    # Also handle interpolated $var in vpx_dsp_rtcd_defs.pl if any standard ones exist
    lines += [
        f"static inline void {init_fn}(void) {{}}",
        "#ifdef __cplusplus",
        "}",
        "#endif",
        "#endif",
    ]
    hdr_path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def main() -> int:
    OBJ_DIR.mkdir(parents=True, exist_ok=True)
    CFG_DIR.mkdir(parents=True, exist_ok=True)

    (CFG_DIR / "vpx_config.h").write_text(
        "#ifndef VPX_CONFIG_H\n#define VPX_CONFIG_H\n"
        "#define ARCH_ARM 0\n#define ARCH_MIPS 0\n#define ARCH_X86 0\n#define ARCH_X86_64 0\n"
        "#define ARCH_PPC 1\n#define ARCH_LOONGARCH 0\n"
        "#define HAVE_NEON 0\n#define HAVE_SSE2 0\n#define HAVE_AVX2 0\n#define HAVE_VSX 0\n"
        "#define HAVE_VPX_PORTS 1\n#define HAVE_PTHREAD_H 0\n#define HAVE_UNISTD_H 0\n"
        "#define CONFIG_DEPENDENCY_TRACKING 0\n#define CONFIG_EXTERNAL_BUILD 0\n"
        "#define CONFIG_INSTALL_DOCS 0\n#define CONFIG_INSTALL_BINS 0\n#define CONFIG_INSTALL_LIBS 0\n#define CONFIG_INSTALL_SRCS 0\n"
        "#define CONFIG_DEBUG 0\n#define CONFIG_GPROF 0\n#define CONFIG_GCOV 0\n#define CONFIG_RVCT 0\n"
        "#define CONFIG_GCC 1\n#define CONFIG_MSVS 0\n#define CONFIG_PIC 0\n"
        "#define CONFIG_BIG_ENDIAN 1\n#define CONFIG_CODEC_SRCS 0\n#define CONFIG_DEBUG_LIBS 0\n"
        "#define CONFIG_DEQUANT_TOKENS 0\n#define CONFIG_DC_RECON 0\n#define CONFIG_RUNTIME_CPU_DETECT 0\n"
        "#define CONFIG_POSTPROC 0\n#define CONFIG_VP9_POSTPROC 0\n#define CONFIG_MULTITHREAD 0\n"
        "#define CONFIG_INTERNAL_STATS 0\n#define CONFIG_VP8_ENCODER 0\n#define CONFIG_VP8_DECODER 0\n"
        "#define CONFIG_VP9_ENCODER 0\n#define CONFIG_VP9_DECODER 1\n"
        "#define CONFIG_VP8 0\n#define CONFIG_VP9 1\n#define CONFIG_ENCODERS 0\n#define CONFIG_DECODERS 1\n"
        "#define CONFIG_STATIC_MSVCRT 0\n#define CONFIG_SPATIAL_RESAMPLING 0\n#define CONFIG_REALTIME_ONLY 0\n"
        "#define CONFIG_ONTHEFLY_BITPACKING 0\n#define CONFIG_ERROR_CONCEALMENT 0\n#define CONFIG_SHARED 0\n"
        "#define CONFIG_STATIC 1\n#define CONFIG_SMALL 1\n#define CONFIG_POSTPROC_VISUALIZER 0\n"
        "#define CONFIG_OS_SUPPORT 1\n#define CONFIG_UNIT_TESTS 0\n#define CONFIG_WEBM_IO 0\n"
        "#define CONFIG_LIBYUV 0\n#define CONFIG_DECODE_PERF_TESTS 0\n#define CONFIG_ENCODE_PERF_TESTS 0\n"
        "#define CONFIG_MULTI_RES_ENCODING 0\n#define CONFIG_TEMPORAL_DENOISING 0\n"
        "#define CONFIG_VP9_TEMPORAL_DENOISING 0\n#define CONFIG_CONSISTENT_RECODE 0\n"
        "#define CONFIG_COEFFICIENT_RANGE_CHECKING 0\n#define CONFIG_VP9_HIGHBITDEPTH 0\n"
        "#define CONFIG_BETTER_HW_COMPATIBILITY 0\n#define CONFIG_EXPERIMENTAL 0\n"
        "#define CONFIG_SIZE_LIMIT 0\n#define CONFIG_ALWAYS_ADJUST_BPM 0\n"
        "#define CONFIG_BITSTREAM_DEBUG 0\n#define CONFIG_MISMATCH_DEBUG 0\n#define CONFIG_FP_MB_STATS 0\n"
        "#define CONFIG_EMULATE_HARDWARE 0\n#define CONFIG_NON_GREEDY_MV 0\n#define CONFIG_RATE_CTRL 0\n"
        "#define CONFIG_COLLECT_COMPONENT_TIMING 0\n"
        "#define INLINE inline\n#define RESTRICT __restrict\n"
        "#endif\n",
        encoding="utf-8",
    )
    (CFG_DIR / "vpx_version.h").write_text(
        "#define VERSION_MAJOR 1\n#define VERSION_MINOR 14\n#define VERSION_PATCH 1\n"
        '#define VERSION_EXTRA ""\n#define VERSION_PACKED ((1<<16)|(14<<8)|1)\n'
        '#define VERSION_STRING_NOSP "v1.14.1"\n#define VERSION_STRING " v1.14.1"\n',
        encoding="utf-8",
    )
    (CFG_DIR / "vpx_config.c").write_text(
        '#include "vpx/vpx_codec.h"\nstatic const char* const cfg = "--target=generic-gnu --enable-vp9-decoder";\n'
        'const char *vpx_codec_build_config(void) { return cfg; }\n',
        encoding="utf-8",
    )

    gen_rtcd_header(VPX_DIR / "vpx_dsp/vpx_dsp_rtcd_defs.pl", CFG_DIR / "vpx_dsp_rtcd.h", "VPX_DSP_RTCD_H_", "", "vpx_dsp_rtcd")
    gen_rtcd_header(VPX_DIR / "vpx_scale/vpx_scale_rtcd.pl", CFG_DIR / "vpx_scale_rtcd.h", "VPX_SCALE_RTCD_H_", "", "vpx_scale_rtcd")
    gen_rtcd_header(VPX_DIR / "vp9/common/vp9_rtcd_defs.pl", CFG_DIR / "vp9_rtcd.h", "VP9_RTCD_H_", "", "vp9_rtcd")

    # Select VP9 decoder + common + vpx_dsp (decoder parts) + vpx_scale + vpx_util + vpx_mem + vpx/src
    skip_stems = {
        "vpx_encoder", "vp9_cx_iface", "sad", "variance", "avg", "fwd_txfm", "quantize", "ssim", "psnr",
        "sum_squares", "subtract", "add_noise", "deblock", "skin_detection", "vpx_dsp_rtcd", "vpx_scale_rtcd",
        "vp9_rtcd", "vp9_postproc", "vp9_mfqe", "vp9_textblit", "vp9_systemdependent",
    }
    srcs: list[Path] = [CFG_DIR / "vpx_config.c"]
    for rel_dir in ("vpx/src", "vpx_mem", "vpx_util", "vpx_scale/generic", "vpx_dsp", "vp9", "vp9/common", "vp9/decoder"):
        d = VPX_DIR / rel_dir
        if not d.is_dir():
            continue
        for c in sorted(d.glob("*.c")):
            if c.stem in skip_stems or c.stem.endswith("_sse2") or c.stem.endswith("_avx2") or c.stem.endswith("_neon"):
                continue
            if rel_dir == "vp9" and c.stem not in ("vp9_dx_iface", "vp9_iface_common"):
                continue
            if rel_dir == "vpx/src" and c.stem in ("vpx_encoder",):
                continue
            srcs.append(c)

    flags = [
        str(CLANG),
        "--config=" + str(ROOT / "tools/build/xbox360-clang.cfg"),
        "-O2", "-std=c11", "-ffreestanding", "-nostdinc", "-fms-extensions",
        "-Wno-everything",
        "-I" + str(CFG_DIR),
        "-I" + str(OUT / "include/openh264-cfg"),
        "-I" + str(VPX_DIR),
        "-I" + str(ROOT / "platform/xbox360/runtime/c_headers"),
        "-isystem", str(CLANG_INC),
        "-isystem", str(XDK / "include/xbox"),
        "-D_WIN32", "-D_XBOX", "-DNDEBUG",
        "-include", str(ROOT / "platform/xbox360/runtime/c99_api.h"),
    ]

    def compile_one(src: Path) -> tuple[str, int, Path, str]:
        tag = src.relative_to(VPX_DIR).as_posix().replace("/", "__")[:-2] if VPX_DIR in src.parents else src.stem
        obj = OBJ_DIR / (tag + ".obj")
        if obj.is_file() and obj.stat().st_size > 0 and obj.read_bytes()[:2] == b"\xf2\x01":
            return tag, 0, obj, ""
        res = subprocess.run([*flags, "-c", str(src), "-o", str(obj)], cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        return tag, res.returncode, obj, res.stdout.decode(errors="replace")[-1200:]

    print(f"Compiling {len(srcs)} libvpx 1.14.1 VP9 C files for PPC32BE with --jobs 4...", flush=True)
    objs: list[Path] = []
    failed = 0
    with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
        for tag, rc, obj, err in pool.map(compile_one, srcs):
            if rc == 0 and obj.is_file() and obj.read_bytes()[:2] == b"\xf2\x01":
                objs.append(obj)
            else:
                failed += 1
                print(f"FAIL {tag}:\n{err}", flush=True)

    print(f"libvpx VP9 summary: {len(objs)}/{len(srcs)} OK (failed={failed})", flush=True)
    if failed:
        raise SystemExit(1)

    lib = OUT / "libvpx.lib"
    rsp = OBJ_DIR / "archive.rsp"
    rsp.write_text("\n".join('"' + str(a) + '"' for a in ["/NOLOGO", "/MACHINE:PPCBE", "/OUT:" + str(lib), *sorted(objs)]), encoding="utf-8")
    res = subprocess.run([str(XDK / "bin/win32/lib.exe"), "@" + str(rsp)], cwd=ROOT, env=ENV, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    print(f"archive-libvpx: {res.returncode}", flush=True)
    if res.returncode != 0:
        print(res.stdout.decode(errors="replace"), flush=True)
        raise SystemExit(res.returncode)
    print(f"ARCHIVED: {lib} ({lib.stat().st_size} bytes, {len(objs)} objs)", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
