"""Build FAAD2 2.11.1 (AAC), libopus 1.5.2 (Opus), and nestegg (WebM/Matroska) for Xbox 360 PPC32BE."""
from __future__ import annotations

import concurrent.futures
import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[2]
CODECS = ROOT / "out/graphics-src/codecs"
OUT = ROOT / "out/graphics-build"
OBJ_DIR = OUT / "audiocodecs-obj"

XDK = Path(os.environ.get("XEDK", r"C:/Program Files (x86)/Microsoft Xbox 360 SDK"))
CLANG = Path(os.environ.get("XC_TOOLCHAIN", str(ROOT / "toolchain/build-msvc-clean/bin"))) / "clang.exe"
CLANG_INC = CLANG.parent.parent / "lib/clang/20/include"

ENV = os.environ.copy()
ENV["INCLUDE"] = str(XDK / "include/xbox")
ENV["LIB"] = str(XDK / "lib/xbox")


def parse_mk_sources(mk_path: Path, var_names: list[str]) -> list[str]:
    text = mk_path.read_text(encoding="utf-8")
    out: list[str] = []
    active = False
    for raw in text.splitlines():
        line = raw.strip()
        if "=" in line and not line.startswith("#"):
            lhs, rhs = line.split("=", 1)
            lhs = lhs.strip()
            active = lhs in var_names
            if active:
                for tok in rhs.replace("\\", "").split():
                    if tok.endswith(".c"):
                        out.append(tok)
                if not line.endswith("\\"):
                    active = False
        elif active:
            for tok in line.replace("\\", "").split():
                if tok.endswith(".c"):
                    out.append(tok)
            if not line.endswith("\\"):
                active = False
    return out


def main() -> int:
    OBJ_DIR.mkdir(parents=True, exist_ok=True)

    # Common base flags for PPC32BE pure C
    common = [
        str(CLANG),
        "--config=" + str(ROOT / "tools/build/xbox360-clang.cfg"),
        "-O2", "-std=c11", "-ffreestanding", "-nostdinc", "-fms-extensions",
        "-Wno-everything",
        "-I" + str(ROOT / "platform/xbox360/runtime/c_headers"),
        "-isystem", str(CLANG_INC),
        "-isystem", str(XDK / "include/xbox"),
        "-D_WIN32", "-D_XBOX", "-DNDEBUG", "-DWORDS_BIGENDIAN=1",
        "-include", str(ROOT / "platform/xbox360/runtime/c99_api.h"),
    ]

    jobs: list[tuple[str, Path, list[str]]] = []

    # 1. FAAD2 2.11.1 (AAC-LC / HE-AAC)
    faad_dir = CODECS / "faad2-2.11.1"
    faad_cfg_dir = OUT / "include/faad2-cfg"
    faad_cfg_dir.mkdir(parents=True, exist_ok=True)
    (faad_cfg_dir / "config.h").write_text(
        "#pragma once\n"
        "#define PACKAGE_VERSION \"2.11.1\"\n"
        "#define WORDS_BIGENDIAN 1\n"
        "#define STDC_HEADERS 1\n"
        "#define HAVE_STDINT_H 1\n"
        "#define HAVE_INTTYPES_H 1\n"
        "#define HAVE_STDLIB_H 1\n"
        "#define HAVE_STRING_H 1\n"
        "#define HAVE_MEMORY_H 1\n"
        "#define HAVE_MATH_H 1\n"
        "#define HAVE_LRINTF 1\n"
        "#define HAVE_MEMCPY 1\n"
        "#define LC_ONLY_DECODER 0\n",
        encoding="utf-8",
    )
    (faad_dir / "config.h").write_text((faad_cfg_dir / "config.h").read_text(encoding="utf-8"), encoding="utf-8")
    faad_flags = [
        *common,
        "-DHAVE_CONFIG_H=1",
        "-I" + str(faad_cfg_dir),
        "-I" + str(faad_dir / "include"),
        "-I" + str(faad_dir / "libfaad"),
        "-I" + str(faad_dir / "libfaad/codebook"),
    ]
    for c in sorted((faad_dir / "libfaad").glob("*.c")):
        if c.name == "drm_dec.c":
            continue
        jobs.append((f"faad2__{c.stem}", c, faad_flags))

    # 2. libopus 1.5.2 (RFC 6716 Opus)
    opus_dir = CODECS / "opus-1.5.2"
    opus_srcs = (
        parse_mk_sources(opus_dir / "opus_sources.mk", ["OPUS_SOURCES", "OPUS_SOURCES_FLOAT"])
        + parse_mk_sources(opus_dir / "celt_sources.mk", ["CELT_SOURCES"])
        + parse_mk_sources(opus_dir / "silk_sources.mk", ["SILK_SOURCES", "SILK_SOURCES_FLOAT"])
    )
    opus_flags = [
        *common,
        "-DOPUS_BUILD=1",
        "-DUSE_ALLOCA=0",
        "-DNONTHREADSAFE_PSEUDOSTACK=1",
        "-DHAVE_LRINT=1",
        "-DHAVE_LRINTF=1",
        "-Drestrict=__restrict",
        "-I" + str(opus_dir / "include"),
        "-I" + str(opus_dir / "celt"),
        "-I" + str(opus_dir / "silk"),
        "-I" + str(opus_dir / "silk/float"),
        "-I" + str(opus_dir / "src"),
    ]
    for rel in opus_srcs:
        p = opus_dir / rel
        if p.is_file():
            jobs.append((f"opus__{rel.replace('/', '__')[:-2]}", p, opus_flags))

    # 3. nestegg (WebM / Matroska demuxer)
    ne_dir = CODECS / "nestegg-master"
    ne_flags = [
        *common,
        "-I" + str(ne_dir / "include"),
        "-I" + str(ne_dir / "halloc"),
        "-I" + str(ne_dir / "src"),
    ]
    for c in [ne_dir / "src/nestegg.c", ne_dir / "halloc/src/halloc.c"]:
        if c.is_file():
            jobs.append((f"nestegg__{c.stem}", c, ne_flags))

    def compile_one(item: tuple[str, Path, list[str]]) -> tuple[str, int, Path, str]:
        tag, src, flags = item
        obj = OBJ_DIR / (tag + ".obj")
        if obj.is_file() and obj.stat().st_size > 0 and obj.read_bytes()[:2] == b"\xf2\x01":
            return tag, 0, obj, ""
        res = subprocess.run([*flags, "-c", str(src), "-o", str(obj)], cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        return tag, res.returncode, obj, res.stdout.decode(errors="replace")[-1200:]

    print(f"Compiling {len(jobs)} audio/demuxer C files (FAAD2 + libopus + nestegg) with --jobs 4...", flush=True)
    objs: list[Path] = []
    failed = 0
    with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
        for tag, rc, obj, err in pool.map(compile_one, jobs):
            if rc == 0 and obj.is_file() and obj.read_bytes()[:2] == b"\xf2\x01":
                objs.append(obj)
            else:
                failed += 1
                print(f"FAIL {tag}:\n{err}", flush=True)

    print(f"Audio/demuxer summary: {len(objs)}/{len(jobs)} OK (failed={failed})", flush=True)
    if failed:
        raise SystemExit(1)

    lib = OUT / "libaudiocodecs.lib"
    rsp = OBJ_DIR / "archive.rsp"
    rsp.write_text("\n".join('"' + str(a) + '"' for a in ["/NOLOGO", "/MACHINE:PPCBE", "/OUT:" + str(lib), *sorted(objs)]), encoding="utf-8")
    res = subprocess.run([str(XDK / "bin/win32/lib.exe"), "@" + str(rsp)], cwd=ROOT, env=ENV, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    print(f"archive-libaudiocodecs: {res.returncode}", flush=True)
    if res.returncode != 0:
        print(res.stdout.decode(errors="replace"), flush=True)
        raise SystemExit(res.returncode)
    print(f"ARCHIVED: {lib} ({lib.stat().st_size} bytes, {len(objs)} objs)", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
