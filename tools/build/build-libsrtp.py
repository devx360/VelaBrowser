"""Build official upstream Cisco libsrtp 2.6.0 static library (libsrtp2.lib) for Xbox 360 PPC32BE (-O2)."""
from __future__ import annotations

import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "out/graphics-src/depth/libsrtp-2.6.0"
OUT = ROOT / "out/graphics-build"
OBJ = OUT / "obj-libsrtp"
INC = OUT / "include/libsrtp-cfg"
XDK = Path(os.environ.get("XEDK", r"C:/Program Files (x86)/Microsoft Xbox 360 SDK"))
CLANG = ROOT / "toolchain/build-msvc-clean/bin/clang.exe"
CLANG_INC = CLANG.parent.parent / "lib/clang/20/include"

SOURCES = [
    "srtp/srtp.c",
    "crypto/cipher/aes.c",
    "crypto/cipher/aes_icm.c",
    "crypto/cipher/cipher.c",
    "crypto/cipher/cipher_test_cases.c",
    "crypto/cipher/null_cipher.c",
    "crypto/hash/auth.c",
    "crypto/hash/auth_test_cases.c",
    "crypto/hash/hmac.c",
    "crypto/hash/null_auth.c",
    "crypto/hash/sha1.c",
    "crypto/kernel/alloc.c",
    "crypto/kernel/crypto_kernel.c",
    "crypto/kernel/err.c",
    "crypto/kernel/key.c",
    "crypto/math/datatypes.c",
    "crypto/replay/rdb.c",
    "crypto/replay/rdbx.c",
]

CONFIG_H = """\
#pragma once
#define HAVE_STDINT_H 1
#define HAVE_INTTYPES_H 1
#define HAVE_STDLIB_H 1
#define HAVE_STRING_H 1
#define HAVE_INT8_T 1
#define HAVE_UINT8_T 1
#define HAVE_INT16_T 1
#define HAVE_UINT16_T 1
#define HAVE_INT32_T 1
#define HAVE_UINT32_T 1
#define HAVE_UINT64_T 1
#define SIZEOF_UNSIGNED_LONG 4
#define SIZEOF_UNSIGNED_LONG_LONG 8
#define WORDS_BIGENDIAN 1
#define HAVE_NETINET_IN_H 1
#define PACKAGE_VERSION "2.6.0"
#define PACKAGE_STRING "libsrtp2 2.6.0"
"""


def main() -> int:
    OBJ.mkdir(parents=True, exist_ok=True)
    INC.mkdir(parents=True, exist_ok=True)
    (INC / "netinet").mkdir(parents=True, exist_ok=True)
    (INC / "netinet/in.h").write_text(
        "#pragma once\n#include <stdint.h>\n"
        "static inline uint16_t htons(uint16_t x){return x;}\n"
        "static inline uint16_t ntohs(uint16_t x){return x;}\n"
        "static inline uint32_t htonl(uint32_t x){return x;}\n"
        "static inline uint32_t ntohl(uint32_t x){return x;}\n",
        encoding="utf-8",
    )
    (INC / "config.h").write_text(CONFIG_H, encoding="utf-8")

    cflags = [
        str(CLANG),
        "--config=" + str(ROOT / "tools/build/xbox360-clang.cfg"),
        "-x", "c", "-std=gnu11", "-O2",
        "-ffreestanding", "-nostdinc",
        "-isystem", str(CLANG_INC),
        "-isystem", str(XDK / "include/xbox"),
        "-I" + str(ROOT / "platform/xbox360/runtime/c_headers"),
        "-I" + str(ROOT / "platform/xbox360/runtime"),
        "-I" + str(INC),
        "-I" + str(SRC / "include"),
        "-I" + str(SRC / "crypto/include"),
        "-D_WIN32", "-D_XBOX", "-DNDEBUG", "-DHAVE_CONFIG_H",
        "-DWORDS_BIGENDIAN=1", "-DCPU_RISC=1", "-Dinline=static inline",
        "-fms-extensions", "-fshort-wchar",
        "-fno-function-sections", "-fno-data-sections",
        "-include", str(ROOT / "platform/xbox360/runtime/c99_api.h"),
        "-Wno-everything",
    ]

    objs = []
    for rel in SOURCES:
        src = SRC / rel
        obj = OBJ / (rel.replace("/", "__").replace(".", "_") + ".obj")
        r = subprocess.run([*cflags, "-c", str(src), "-o", str(obj)], cwd=ROOT, capture_output=True, text=True, errors="replace")
        if r.returncode != 0:
            print(f"FAIL {rel}:\n{r.stderr[:2000]}")
            return r.returncode
        objs.append(obj)

    lib = OUT / "libsrtp2.lib"
    rsp = OUT / "libsrtp2.rsp"
    rsp.write_text("\n".join('"' + str(a) + '"' for a in ["/NOLOGO", "/MACHINE:PPCBE", "/OUT:" + str(lib), *objs]), encoding="utf-8")
    r = subprocess.run([str(XDK / "bin/win32/lib.exe"), "@" + str(rsp)], cwd=ROOT, capture_output=True, text=True)
    if r.returncode != 0:
        print("lib.exe failed:", r.stdout, r.stderr)
        return r.returncode
    print(f"BUILT libsrtp2.lib ({len(objs)} objs, {lib.stat().st_size} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
