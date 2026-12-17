"""Archive compiled WebCore objects and link Stage 4 WebCoreStaticHtmlTest.xex with XDK."""
from __future__ import annotations

from collections import Counter
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess

ROOT = Path(__file__).resolve().parents[2]
WC_OUT = ROOT / "out/webcore-build"
GFX_OUT = ROOT / "out/graphics-build"
JSC_OUT = ROOT / "out/jsc-evaluation-device"
OUT = ROOT / "out/webcore-static-html"
XDK = Path(os.environ.get("XEDK", r"C:/Program Files (x86)/Microsoft Xbox 360 SDK"))

ENV = os.environ.copy()
ENV["INCLUDE"] = str(XDK / "include/xbox")
ENV["LIB"] = str(XDK / "lib/xbox")


def digest(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def run(name: str, args: list, fatal: bool = True) -> int:
    cmd = list(map(str, args))
    log = OUT / (name + ".log")
    with log.open("wb") as f:
        res = subprocess.run(cmd, cwd=ROOT, env=ENV, stdout=f, stderr=subprocess.STDOUT)
    print(f"{name}: {res.returncode}", flush=True)
    if res.returncode != 0 and fatal:
        text = log.read_text(encoding="utf-8", errors="replace")
        unresolved = re.findall(r"unresolved external symbol (.+?) referenced", text)
        if unresolved:
            uniq = Counter(unresolved)
            print(f"=== Total unresolved external symbols: {len(uniq)} unique ({len(unresolved)} refs) ===")
            for sym, cnt in uniq.most_common(40):
                print(f"  {cnt:3}x  {sym[:110]}")
            (OUT / "unresolved-summary.txt").write_text(
                "\n".join(f"{cnt:4}x  {sym}" for sym, cnt in uniq.most_common()) + "\n", encoding="utf-8")
        else:
            print(text[-8000:], flush=True)
        raise SystemExit(res.returncode)
    return res.returncode


def main() -> int:
    OUT.mkdir(parents=True, exist_ok=True)

    # Collect all compiled PPCBE WebCore .obj files, avoiding duplicates already bundled in UnifiedSource-*.cpp
    all_objs = sorted(p for p in (WC_OUT / "obj").glob("wc__*.obj") if p.stat().st_size > 0)
    bundled_derived = set()
    for us in (WC_OUT / "derived/unified-sources").glob("UnifiedSource-root-*.cpp"):
        for m in re.findall(r'#include\s+"([^"]+\.cpp)"', us.read_text(encoding="utf-8", errors="replace")):
            bundled_derived.add("wc__derived__" + m.replace("/", "__").replace("\\", "__").replace(".", "_") + ".obj")
    wc_objs = [
        p for p in all_objs
        if not p.name.startswith("wc__html__parser__")
        and p.name not in bundled_derived
        and not (p.name.startswith("wc__derived__") and p.name.endswith("Builtins_cpp.obj"))
    ]
    print(f"Archiving {len(wc_objs)} WebCore .obj files into 4 chunked .lib archives...", flush=True)

    chunks = 4
    chunk_size = (len(wc_objs) + chunks - 1) // chunks
    wc_libs = []
    for i in range(chunks):
        part = wc_objs[i * chunk_size : (i + 1) * chunk_size]
        if not part:
            continue
        lib = OUT / f"webcore_{i}.lib"
        rsp = OUT / f"archive_webcore_{i}.rsp"
        rsp.write_text("\n".join('"' + str(a) + '"' for a in ["/NOLOGO", "/MACHINE:PPCBE", "/OUT:" + str(lib), *part]), encoding="utf-8")
        run(f"archive-webcore-{i}", [XDK / "bin/win32/lib.exe", "@" + str(rsp)])
        wc_libs.append(lib)

    # Compile native XDK main + runtime bridges
    native_sources = [
        ROOT / "tests/webcore_static_html_main.cpp",
        *(ROOT / "platform/xbox360/runtime" / (n + ".cpp") for n in
          ("thread_api", "vm_api", "c99_api", "locale_api", "process_api", "atomic8")),
        ROOT / "platform/xbox360/crypto/entropy_bridge.cpp",
        ROOT / "platform/xbox360/webkit/xbox_xml_bridge.c",
    ]
    natives = []
    for src in native_sources:
        obj = OUT / (src.stem + ".obj")
        run("native-" + src.stem, [
            XDK / "bin/win32/cl.exe", "/nologo", "/c", "/O2", "/MT", "/GS-", "/GR-", "/W4",
            "/D_XBOX", "/DNDEBUG", "/D_CRT_SECURE_NO_WARNINGS",
            "/I" + str(ROOT / "platform/xbox360/runtime"),
            "/I" + str(ROOT / "platform/xbox360/webkit"),
            "/Fo" + str(obj), src,
        ])
        natives.append(obj)

    exe = OUT / "WebCoreStaticHtmlTest.exe"
    xex = OUT / "WebCoreStaticHtmlTest.xex"
    xex.unlink(missing_ok=True)

    link_args = [
        "/NOLOGO", "/XEX:NO", "/SUBSYSTEM:XBOX", "/MACHINE:PPCBE",
        "/BASE:0x82000000", "/FIXED", "/STACK:2097152,2097152", "/ALIGN:4096",
        "/OPT:REF", "/OPT:ICF",
        "/OUT:" + str(exe),
        "/MAP:" + str(OUT / "WebCoreStaticHtmlTest.map"),
        *natives,
        *wc_libs,
        WC_OUT / "pal.lib",
        WC_OUT / "harfbuzz.lib",
        WC_OUT / "sqlite3.lib",
        GFX_OUT / "cairo.lib",
        GFX_OUT / "pixman.lib",
        GFX_OUT / "freetype.lib",
        GFX_OUT / "zlib.lib",
        JSC_OUT / "jsc.lib",
        JSC_OUT / "wtf.lib",
        JSC_OUT / "icu.lib",
        JSC_OUT / "support.lib",
        "d3d9.lib", "d3dx9.lib", "xgraphics.lib", "xapilib.lib", "xmcore.lib", "xboxkrnl.lib", "xnet.lib",
    ]
    rsp = OUT / "link.rsp"
    rsp.write_text("\n".join('"' + str(a) + '"' for a in link_args), encoding="utf-8")
    run("link", [XDK / "bin/win32/link.exe", "@" + str(rsp)])
    run("imports", [XDK / "bin/win32/dumpbin.exe", "/imports", exe])
    if "xbdm" in (OUT / "imports.log").read_text(errors="replace").lower():
        raise SystemExit("Retail target must not import XBDM.")

    pe = exe.read_bytes()
    off = struct.unpack_from("<I", pe, 60)[0]
    if pe[off:off + 4] != b"PE\0\0" or struct.unpack_from("<H", pe, off + 4)[0] != 0x1f2:
        raise SystemExit("Linker output is not PPCBE PE.")

    run("imagexex", [XDK / "bin/win32/imagexex.exe",
        "/config:" + str(ROOT / "platform/xbox360/shell.xex.xml"),
        "/out:" + str(xex), exe])
    if xex.read_bytes()[:4] != b"XEX2":
        raise SystemExit("Invalid XEX2 output.")

    shutil.copy2(ROOT / "resources/icu/icudt74b.dat", OUT / "icudt74b.dat")
    shutil.copy2(ROOT / "resources/fonts/DejaVuSans.ttf", OUT / "DejaVuSans.ttf")
    print(f"BUILT (not device tested): {xex} ({xex.stat().st_size} bytes, sha256={digest(xex)[:16]}...)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
