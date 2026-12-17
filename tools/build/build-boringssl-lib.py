"""Compile BoringSSL Xbox 360 bridges + xbox_https_client.c and archive boringssl.lib."""
from __future__ import annotations

import json
import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[2]
BASE = ROOT / "out/boringssl-full"
OUT = BASE / "lib-build"
STAGE = ROOT / "third_party/boringssl"
XDK = Path(os.environ.get("XEDK", r"C:/Program Files (x86)/Microsoft Xbox 360 SDK"))

ENV = os.environ.copy()
ENV["INCLUDE"] = str(XDK / "include/xbox")
ENV["LIB"] = str(XDK / "lib/xbox")


def run(name: str, cmd: list) -> None:
    res = subprocess.run(list(map(str, cmd)), cwd=ROOT, env=ENV, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    (OUT / (name + ".log")).write_bytes(res.stdout)
    print(f"{name}: {res.returncode}", flush=True)
    if res.returncode != 0:
        print(res.stdout.decode(errors="replace")[-6000:], flush=True)
        raise SystemExit(res.returncode)


def remap_path(s: str) -> str:
    import re
    out = re.sub(r"C:[\\/]Users[\\/][^\\/]+[\\/]Desktop[\\/]XenoWebKit[\\/]xenowebkit", lambda _: str(ROOT), s, flags=re.IGNORECASE)
    out = re.sub(r"C:[\\/]Users[\\/][^\\/]+[\\/]Desktop[\\/]Chromium360[\\/]xenochromium", lambda _: str(ROOT), out, flags=re.IGNORECASE)
    out = re.sub(r"D:[\\/]xenochromium-toolchain", lambda _: str(ROOT / "toolchain"), out, flags=re.IGNORECASE)
    return out


def main() -> int:
    OUT.mkdir(parents=True, exist_ok=True)
    report = json.loads((BASE / "compile-audit-libcxx.json").read_text(encoding="utf-8"))
    excluded = {"crypto/bio/connect.c", "crypto/bio/fd.c", "crypto/bio/socket_helper.c"}
    bssl_objs = [Path(remap_path(c["object"])) for c in report["checks"] if c["exit"] == 0 and c["source"] not in excluded]
    print(f"Collected {len(bssl_objs)} BoringSSL PPC32BE objects.", flush=True)

    base_cmd = next(c["command"] for c in report["checks"] if c["source"] == "crypto/mem.c")
    clang_prefix = [remap_path(a) for a in base_cmd[: base_cmd.index("-c")]]

    # Compile pure-C BoringSSL Xbox 360 bridges + Stage 6 HTTPS client with Clang PPC32BE
    c_bridges = [
        ("bio_fd_controls", ROOT / "platform/xbox360/crypto/bio_fd_controls.c", []),
        ("boringssl_threads", ROOT / "platform/xbox360/crypto/boringssl_threads.c", []),
        ("xbox_cookie_jar", ROOT / "platform/xbox360/network/xbox_cookie_jar.c", [
            "-I" + str(ROOT / "platform/xbox360/network"),
        ]),
        ("xbox_ws_h2", ROOT / "platform/xbox360/network/xbox_ws_h2.c", [
            "-I" + str(ROOT / "out/graphics-build/include/curl-cfg"),
            "-I" + str(ROOT / "out/graphics-src/depth/curl-8.11.1/include"),
            "-I" + str(ROOT / "platform/xbox360/network"),
            "-DCURL_STATICLIB=1",
        ]),
        ("xbox_h2_client", ROOT / "platform/xbox360/network/xbox_h2_client.c", [
            "-I" + str(ROOT / "platform/xbox360/runtime/c_headers"),
            "-I" + str(ROOT / "platform/xbox360/network"),
            "-I" + str(ROOT / "out/graphics-src/nghttp2-1.64.0/lib/includes"),
            "-I" + str(ROOT / "out/graphics-build/include"),
            "-DNGHTTP2_STATICLIB=1", "-Dssize_t=long",
        ]),
        ("xbox_https_client", ROOT / "platform/xbox360/network/xbox_https_client.c", [
            "-I" + str(ROOT / "out/graphics-build/include/curl-cfg"),
            "-I" + str(ROOT / "out/graphics-src/zlib-1.3.1"),
            "-I" + str(ROOT / "out/graphics-src/depth/curl-8.11.1/include"),
            "-I" + str(ROOT / "platform/xbox360/network"),
            "-I" + str(ROOT / "platform/xbox360/crypto"),
            "-DCURL_STATICLIB=1",
        ]),
    ]
    bridge_objs = []
    for name, src, extra in c_bridges:
        obj = OUT / (name + ".obj")
        run("clang-" + name, [*clang_prefix, *extra, "-c", src, "-o", obj])
        bridge_objs.append(obj)

    # Compile XDK native bridges (socket_bridge, thread_bridge, xnet_sync_socket)
    xdk_bridges = [
        ("socket_bridge", ROOT / "platform/xbox360/crypto/socket_bridge.cpp"),
        ("thread_bridge", ROOT / "platform/xbox360/crypto/thread_bridge.cpp"),
        ("xnet_sync_socket", ROOT / "platform/xbox360/network/xnet_sync_socket.cpp"),
    ]
    for name, src in xdk_bridges:
        obj = OUT / (name + ".obj")
        run("xdk-" + name, [
            XDK / "bin/win32/cl.exe", "/nologo", "/c", "/O2", "/MT", "/GS-", "/GR-",
            "/D_XBOX", "/DNDEBUG", "/D_CRT_SECURE_NO_WARNINGS",
            "/I" + str(ROOT / "platform/xbox360/crypto"),
            "/I" + str(ROOT / "platform/xbox360/network"),
            "/Fo" + str(obj), src,
        ])
        bridge_objs.append(obj)

    lib_path = BASE / "boringssl.lib"
    rsp = OUT / "archive_boringssl.rsp"
    all_objs = [*bssl_objs, *bridge_objs]
    rsp.write_text("\n".join('"' + str(a) + '"' for a in ["/NOLOGO", "/MACHINE:PPCBE", "/OUT:" + str(lib_path), *all_objs]), encoding="utf-8")
    run("archive-boringssl", [XDK / "bin/win32/lib.exe", "@" + str(rsp)])
    print(f"ARCHIVED: {lib_path} ({lib_path.stat().st_size} bytes)", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
