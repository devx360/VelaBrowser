"""Compile libxml2 2.13.5 core XML/SAX2/SVG parser for Xbox 360 PPC32BE."""
from __future__ import annotations

import concurrent.futures
import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[2]
XML_DIR = ROOT / "out/graphics-src/libxml2-2.13.5"
OUT = ROOT / "out/graphics-build"
OBJ_DIR = OUT / "libxml2-obj"
CFG_DIR = OUT / "include/libxml2"

XDK = Path(os.environ.get("XEDK", r"C:/Program Files (x86)/Microsoft Xbox 360 SDK"))
CLANG = Path(os.environ.get("XC_TOOLCHAIN", str(ROOT / "toolchain/build-msvc-clean/bin"))) / "clang.exe"
CLANG_INC = CLANG.parent.parent / "lib/clang/20/include"

ENV = os.environ.copy()
ENV["INCLUDE"] = str(XDK / "include/xbox")
ENV["LIB"] = str(XDK / "lib/xbox")

CORE_SRCS = [
    "buf.c",
    "chvalid.c",
    "dict.c",
    "encoding.c",
    "entities.c",
    "error.c",
    "globals.c",
    "hash.c",
    "list.c",
    "parser.c",
    "parserInternals.c",
    "SAX2.c",
    "threads.c",
    "tree.c",
    "uri.c",
    "valid.c",
    "xmlIO.c",
    "xmlmemory.c",
    "xmlregexp.c",
    "xmlsave.c",
    "xmlstring.c",
    "xmlunicode.c",
    "xpath.c",
    "HTMLparser.c",
    "HTMLtree.c",
]

CONFIG_H = """\
#pragma once
#define HAVE_STDINT_H 1
#define HAVE_STDLIB_H 1
#define HAVE_STRING_H 1
#define HAVE_SYS_STAT_H 1
#define HAVE_FCNTL_H 1
#define HAVE_DECL_GETENTROPY 0
#define XML_THREAD_LOCAL
#define LIBXML_STATIC 1
#define SEND_ARG2_CAST
#define GETHOSTBYNAME_ARG_CAST
#define PACKAGE_VERSION "2.13.5"
"""


WINDOWS_H = """\
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
typedef unsigned long DWORD;
typedef int BOOL;
typedef unsigned int UINT;
typedef unsigned short WCHAR;
typedef const WCHAR* LPCWSTR;
typedef WCHAR* LPWSTR;
typedef const char* LPCSTR;
typedef char* LPSTR;
typedef void* HANDLE;
typedef long NTSTATUS;
typedef unsigned char UCHAR;
typedef UCHAR* PUCHAR;
typedef unsigned long ULONG;
#define CP_UTF8 65001
#define MB_ERR_INVALID_CHARS 0x00000008
#define BCRYPT_USE_SYSTEM_PREFERRED_RNG 0x00000002
static inline int MultiByteToWideChar(UINT cp, DWORD fl, LPCSTR src, int slen, LPWSTR dst, int dlen) {
    (void)cp; (void)fl;
    if (!src) return 0;
    int n = 0;
    while ((slen < 0 ? src[n] != 0 : n < slen)) {
        if (dst && n < dlen) dst[n] = (WCHAR)(unsigned char)src[n];
        ++n;
    }
    if (slen < 0) { if (dst && n < dlen) dst[n] = 0; ++n; }
    return n;
}
static inline int WideCharToMultiByte(UINT cp, DWORD fl, LPCWSTR src, int slen, LPSTR dst, int dlen, LPCSTR dc, BOOL* ud) {
    (void)cp; (void)fl; (void)dc; (void)ud;
    if (!src) return 0;
    int n = 0;
    while ((slen < 0 ? src[n] != 0 : n < slen)) {
        if (dst && n < dlen) dst[n] = (char)(src[n] & 0x7F);
        ++n;
    }
    if (slen < 0) { if (dst && n < dlen) dst[n] = 0; ++n; }
    return n;
}
static inline DWORD GetFileAttributesW(LPCWSTR p) { (void)p; return (DWORD)-1; }
static inline DWORD GetFileAttributesA(LPCSTR p) { (void)p; return (DWORD)-1; }
#define INVALID_FILE_ATTRIBUTES ((DWORD)-1)
#define FILE_ATTRIBUTE_DIRECTORY 0x10
"""

BCRYPT_H = """\
#pragma once
#include <windows.h>
#define BCRYPT_SUCCESS(Status) (((NTSTATUS)(Status)) >= 0)
extern int RAND_bytes(unsigned char* buf, size_t len);
static inline NTSTATUS BCryptGenRandom(void* alg, PUCHAR buf, ULONG len, ULONG flags) {
    (void)alg; (void)flags;
    return RAND_bytes((unsigned char*)buf, (size_t)len) == 1 ? 0 : -1;
}
"""

DIRECT_H = """\
#pragma once
static inline char* _getcwd(char* b, int n) { (void)b; (void)n; return 0; }
"""


def main() -> int:
    OBJ_DIR.mkdir(parents=True, exist_ok=True)
    CFG_DIR.mkdir(parents=True, exist_ok=True)
    (CFG_DIR / "config.h").write_text(CONFIG_H, encoding="utf-8")
    (CFG_DIR / "windows.h").write_text(WINDOWS_H, encoding="utf-8")
    (CFG_DIR / "bcrypt.h").write_text(BCRYPT_H, encoding="utf-8")
    (CFG_DIR / "direct.h").write_text(DIRECT_H, encoding="utf-8")

    base_flags = [
        str(CLANG),
        "--config=" + str(ROOT / "tools/build/xbox360-clang.cfg"),
        "-O2", "-std=c11", "-ffreestanding", "-nostdinc", "-fms-extensions",
        "-Wno-everything",
        "-I" + str(CFG_DIR),
        "-I" + str(ROOT / "platform/xbox360/runtime/c_headers"),
        "-isystem", str(CLANG_INC),
        "-isystem", str(XDK / "include/xbox"),
        "-D_WIN32", "-D_XBOX", "-DNDEBUG",
        "-DLIBXML_STATIC=1",
        "-DHAVE_CONFIG_H=1",
        "-I" + str(ROOT / "out/icu74-source/icu/source/common"),
        "-I" + str(XML_DIR / "include"),
        "-I" + str(XML_DIR),
    ]

    srcs = [XML_DIR / name for name in CORE_SRCS]

    def compile_one(src: Path) -> tuple[str, int, Path, str]:
        obj = OBJ_DIR / (src.stem + ".obj")
        if obj.is_file() and obj.stat().st_size > 0 and obj.read_bytes()[:2] == b"\xf2\x01":
            return src.name, 0, obj, ""
        res = subprocess.run([*base_flags, "-c", str(src), "-o", str(obj)], cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        return src.name, res.returncode, obj, res.stdout.decode(errors="replace")[-1200:]

    print(f"Compiling {len(srcs)} libxml2 2.13.5 C files with --jobs 4...", flush=True)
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
        raise SystemExit(f"libxml2 build failed: {failed}/{len(srcs)}")

    lib = OUT / "libxml2.lib"
    rsp = OBJ_DIR / "archive_libxml2.rsp"
    rsp.write_text("\n".join('"' + str(a) + '"' for a in ["/NOLOGO", "/MACHINE:PPCBE", "/OUT:" + str(lib), *sorted(objs)]), encoding="utf-8")
    res = subprocess.run([str(XDK / "bin/win32/lib.exe"), "@" + str(rsp)], cwd=ROOT, env=ENV, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    print(f"archive-libxml2: {res.returncode}", flush=True)
    if res.returncode != 0:
        print(res.stdout.decode(errors="replace"), flush=True)
        raise SystemExit(res.returncode)
    print(f"ARCHIVED: {lib} ({lib.stat().st_size} bytes, {len(objs)} objs)", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
