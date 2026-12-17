"""Build official upstream sctplab/usrsctp static library (usrsctp.lib) for Xbox 360 PPC32BE (-O2)."""
from __future__ import annotations

import concurrent.futures
import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "out/graphics-src/depth/usrsctp-master/usrsctplib"
OUT = ROOT / "out/graphics-build"
OBJ = OUT / "obj-usrsctp"
INC = OUT / "include/usrsctp-cfg"
XDK = Path(os.environ.get("XEDK", r"C:/Program Files (x86)/Microsoft Xbox 360 SDK"))
CLANG = ROOT / "toolchain/build-msvc-clean/bin/clang.exe"
CLANG_INC = CLANG.parent.parent / "lib/clang/20/include"

SOURCES = [
    "netinet/sctp_asconf.c",
    "netinet/sctp_auth.c",
    "netinet/sctp_bsd_addr.c",
    "netinet/sctp_callout.c",
    "netinet/sctp_cc_functions.c",
    "netinet/sctp_crc32.c",
    "netinet/sctp_indata.c",
    "netinet/sctp_input.c",
    "netinet/sctp_output.c",
    "netinet/sctp_pcb.c",
    "netinet/sctp_peeloff.c",
    "netinet/sctp_sha1.c",
    "netinet/sctp_ss_functions.c",
    "netinet/sctp_sysctl.c",
    "netinet/sctp_timer.c",
    "netinet/sctp_userspace.c",
    "netinet/sctp_usrreq.c",
    "netinet/sctputil.c",
    "user_environment.c",
    "user_mbuf.c",
    "user_recv_thread.c",
    "user_socket.c",
]


def main() -> int:
    OBJ.mkdir(parents=True, exist_ok=True)
    INC.mkdir(parents=True, exist_ok=True)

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
        "-I" + str(SRC),
        "-D_WIN32", "-D_XBOX", "-DNDEBUG",
        "-D__Userspace__", "-DSCTP_SIMPLE_ALLOCATOR", "-DSCTP_PROCESS_LEVEL_LOCKS",
        "-DSCTP_USE_OPENSSL_SHA1=0", "-DBYTE_ORDER=4321", "-DBIG_ENDIAN=4321", "-DLITTLE_ENDIAN=1234",
        "-fms-extensions", "-fshort-wchar",
        "-fno-function-sections", "-fno-data-sections",
        "-include", str(ROOT / "platform/xbox360/runtime/c99_api.h"),
        "-Wno-everything",
    ]

    def compile_one(rel: str):
        src = SRC / rel
        obj = OBJ / (rel.replace("/", "__").replace(".", "_") + ".obj")
        r = subprocess.run([*cflags, "-c", str(src), "-o", str(obj)], cwd=ROOT, capture_output=True, text=True, errors="replace")
        return (rel, obj, r.returncode, r.stderr[:800] if r.returncode != 0 else "")

    objs = []
    fails = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=2) as pool:
        for rel, obj, rc, err in pool.map(compile_one, SOURCES):
            if rc == 0:
                objs.append(obj)
            else:
                fails.append((rel, err))
                print(f"FAIL {rel}:\n{err[:400]}", flush=True)

    print(f"usrsctp compile: {len(objs)}/{len(SOURCES)} OK, {len(fails)} fail", flush=True)
    if fails:
        return 1

    lib = OUT / "usrsctp.lib"
    rsp = OUT / "usrsctp.rsp"
    rsp.write_text("\n".join('"' + str(a) + '"' for a in ["/NOLOGO", "/MACHINE:PPCBE", "/OUT:" + str(lib), *objs]), encoding="utf-8")
    r = subprocess.run([str(XDK / "bin/win32/lib.exe"), "@" + str(rsp)], cwd=ROOT, capture_output=True, text=True)
    if r.returncode != 0:
        print("lib.exe failed:", r.stdout, r.stderr)
        return r.returncode
    print(f"BUILT usrsctp.lib ({len(objs)} objs, {lib.stat().st_size} bytes)", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
