"""Build ngtcp2 1.9.1 (RFC 9000 QUIC + BoringSSL) and nghttp3 1.6.0 (RFC 9114 HTTP/3 + QPACK) for Xbox 360 PPC32BE."""
from __future__ import annotations

import concurrent.futures
import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[2]
DEPTH = ROOT / "out/graphics-src/depth"
NGTCP2 = DEPTH / "ngtcp2-1.9.1"
NGHTTP3 = DEPTH / "nghttp3-1.6.0"
OUT = ROOT / "out/graphics-build"
OBJ_DIR = OUT / "http3-obj"
CFG_DIR = OUT / "include/http3-cfg"

XDK = Path(os.environ.get("XEDK", r"C:/Program Files (x86)/Microsoft Xbox 360 SDK"))
CLANG = Path(os.environ.get("XC_TOOLCHAIN", str(ROOT / "toolchain/build-msvc-clean/bin"))) / "clang.exe"
CLANG_INC = CLANG.parent.parent / "lib/clang/20/include"

ENV = os.environ.copy()
ENV["INCLUDE"] = str(XDK / "include/xbox")
ENV["LIB"] = str(XDK / "lib/xbox")


def main() -> int:
    OBJ_DIR.mkdir(parents=True, exist_ok=True)
    (CFG_DIR / "ngtcp2").mkdir(parents=True, exist_ok=True)
    (CFG_DIR / "nghttp3").mkdir(parents=True, exist_ok=True)

    # Generate version.h for ngtcp2 and nghttp3
    v2 = (NGTCP2 / "lib/includes/ngtcp2/version.h.in").read_text(encoding="utf-8")
    v2 = v2.replace("@PACKAGE_VERSION@", "1.9.1").replace("@PACKAGE_VERSION_NUM@", "0x010901")
    (CFG_DIR / "ngtcp2/version.h").write_text(v2, encoding="utf-8")

    v3 = (NGHTTP3 / "lib/includes/nghttp3/version.h.in").read_text(encoding="utf-8")
    v3 = v3.replace("@PACKAGE_VERSION@", "1.6.0").replace("@PACKAGE_VERSION_NUM@", "0x010600")
    (CFG_DIR / "nghttp3/version.h").write_text(v3, encoding="utf-8")

    (CFG_DIR / "config.h").write_text(
        "#pragma once\n"
        "#define WORDS_BIGENDIAN 1\n"
        "#define HAVE_STDINT_H 1\n"
        "#define HAVE_STDLIB_H 1\n"
        "#define HAVE_STRING_H 1\n"
        "#define HAVE_INTTYPES_H 1\n"
        "#define SIZEOF_INT_P 4\n",
        encoding="utf-8",
    )

    # Minimal winsock2/ws2tcpip/arpa/inet/unistd/intrin compat for PPC32BE
    (CFG_DIR / "arpa").mkdir(parents=True, exist_ok=True)
    (CFG_DIR / "arpa/inet.h").write_text(
        "#pragma once\n#include <stdint.h>\n"
        "static inline uint16_t htons(uint16_t x){return x;}\n"
        "static inline uint16_t ntohs(uint16_t x){return x;}\n"
        "static inline uint32_t htonl(uint32_t x){return x;}\n"
        "static inline uint32_t ntohl(uint32_t x){return x;}\n",
        encoding="utf-8",
    )
    (CFG_DIR / "unistd.h").write_text("#pragma once\n", encoding="utf-8")
    (CFG_DIR / "intrin.h").write_text("#pragma once\n", encoding="utf-8")
    (CFG_DIR / "winsock2.h").write_text(
        "#pragma once\n"
        "#include <stdint.h>\n"
        "typedef unsigned short sa_family_t;\n"
        "typedef int socklen_t;\n"
        "struct sockaddr { uint16_t sa_family; char sa_data[14]; };\n"
        "struct sockaddr_storage { uint16_t ss_family; char __pad[126]; };\n"
        "struct in_addr { uint32_t s_addr; };\n"
        "struct sockaddr_in { uint16_t sin_family; uint16_t sin_port; struct in_addr sin_addr; char sin_zero[8]; };\n"
        "struct in6_addr { uint8_t s6_addr[16]; };\n"
        "struct sockaddr_in6 { uint16_t sin6_family; uint16_t sin6_port; uint32_t sin6_flowinfo; struct in6_addr sin6_addr; uint32_t sin6_scope_id; };\n"
        "#define AF_INET 2\n"
        "#define AF_INET6 23\n"
        "#include \"arpa/inet.h\"\n",
        encoding="utf-8",
    )
    (CFG_DIR / "ws2tcpip.h").write_text('#pragma once\n#include "winsock2.h"\n', encoding="utf-8")

    # Staged openssl/base.h for PPC32BE (same as build-webcore.py)
    bssl_orig = ROOT / "third_party/boringssl/include/openssl/base.h"
    bssl_inc = CFG_DIR / "openssl"
    bssl_inc.mkdir(parents=True, exist_ok=True)
    (bssl_inc / "base.h").write_text(
        bssl_orig.read_text(encoding="utf-8").replace('#error "Unknown target CPU"', '#define OPENSSL_32_BIT\n#define OPENSSL_PPC32BE'),
        encoding="utf-8",
    )

    common = [
        str(CLANG),
        "--config=" + str(ROOT / "tools/build/xbox360-clang.cfg"),
        "-O2", "-std=c11", "-ffreestanding", "-nostdinc", "-fms-extensions",
        "-Wno-everything",
        "-I" + str(CFG_DIR),
        "-I" + str(ROOT / "third_party/boringssl/include"),
        "-I" + str(ROOT / "platform/xbox360/runtime/c_headers"),
        "-isystem", str(CLANG_INC),
        "-isystem", str(XDK / "include/xbox"),
        "-D_WIN32", "-D_XBOX", "-DNDEBUG",
        "-DWORDS_BIGENDIAN=1",
        "-DHAVE_CONFIG_H=1",
        "-Dssize_t=long",
        "-DNGTCP2_STATICLIB=1",
        "-DNGHTTP3_STATICLIB=1",
        "-include", str(ROOT / "platform/xbox360/runtime/c99_api.h"),
    ]

    jobs: list[tuple[str, Path, list[str]]] = []

    t2_flags = [
        *common,
        "-DBUILDING_NGTCP2=1",
        "-I" + str(NGTCP2 / "lib/includes"),
        "-I" + str(NGTCP2 / "lib"),
        "-I" + str(NGTCP2 / "crypto/includes"),
        "-I" + str(NGTCP2 / "crypto"),
    ]
    for c in sorted((NGTCP2 / "lib").glob("*.c")):
        jobs.append((f"ngtcp2__{c.stem}", c, t2_flags))
    for c in [NGTCP2 / "crypto/shared.c", NGTCP2 / "crypto/boringssl/boringssl.c"]:
        if c.is_file():
            jobs.append((f"ngtcp2_crypto__{c.stem}", c, t2_flags))

    h3_flags = [
        *common,
        "-DBUILDING_NGHTTP3=1",
        "-I" + str(NGHTTP3 / "lib/includes"),
        "-I" + str(NGHTTP3 / "lib"),
        "-I" + str(NGHTTP3 / "lib/sfparse"),
    ]
    for c in sorted((NGHTTP3 / "lib").glob("*.c")):
        jobs.append((f"nghttp3__{c.stem}", c, h3_flags))
    for c in sorted((NGHTTP3 / "lib/sfparse").glob("*.c")):
        jobs.append((f"nghttp3_sf__{c.stem}", c, h3_flags))

    def compile_one(item: tuple[str, Path, list[str]]) -> tuple[str, int, Path, str]:
        tag, src, flags = item
        obj = OBJ_DIR / (tag + ".obj")
        if obj.is_file() and obj.stat().st_size > 0 and obj.read_bytes()[:2] == b"\xf2\x01":
            return tag, 0, obj, ""
        res = subprocess.run([*flags, "-c", str(src), "-o", str(obj)], cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        return tag, res.returncode, obj, res.stdout.decode(errors="replace")[-1400:]

    print(f"Compiling {len(jobs)} ngtcp2 + nghttp3 C files for PPC32BE with --jobs 4...", flush=True)
    objs: list[Path] = []
    failed = 0
    with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
        for tag, rc, obj, err in pool.map(compile_one, jobs):
            if rc == 0 and obj.is_file() and obj.read_bytes()[:2] == b"\xf2\x01":
                objs.append(obj)
            else:
                failed += 1
                print(f"FAIL {tag}:\n{err}", flush=True)

    print(f"HTTP/3 (ngtcp2+nghttp3) summary: {len(objs)}/{len(jobs)} OK (failed={failed})", flush=True)
    if failed:
        raise SystemExit(1)

    lib = OUT / "libhttp3.lib"
    rsp = OBJ_DIR / "archive.rsp"
    rsp.write_text("\n".join('"' + str(a) + '"' for a in ["/NOLOGO", "/MACHINE:PPCBE", "/OUT:" + str(lib), *sorted(objs)]), encoding="utf-8")
    res = subprocess.run([str(XDK / "bin/win32/lib.exe"), "@" + str(rsp)], cwd=ROOT, env=ENV, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    print(f"archive-libhttp3: {res.returncode}", flush=True)
    if res.returncode != 0:
        print(res.stdout.decode(errors="replace"), flush=True)
        raise SystemExit(res.returncode)
    print(f"ARCHIVED: {lib} ({lib.stat().st_size} bytes, {len(objs)} objs)", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
