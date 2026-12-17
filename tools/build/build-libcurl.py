"""Build libcurl 8.11.1 (BoringSSL + nghttp2 + brotli + zlib + Xbox 360 XNet) for PPC32BE."""
from __future__ import annotations

import concurrent.futures
import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[2]
CURL_SRC = ROOT / "out/graphics-src/depth/curl-8.11.1"
OUT = ROOT / "out/graphics-build"
OBJ_DIR = OUT / "curl-obj"
CFG_DIR = OUT / "include/curl-cfg"

XDK = Path(os.environ.get("XEDK", r"C:/Program Files (x86)/Microsoft Xbox 360 SDK"))
CLANG = Path(os.environ.get("XC_TOOLCHAIN", str(ROOT / "toolchain/build-msvc-clean/bin"))) / "clang.exe"
CLANG_INC = CLANG.parent.parent / "lib/clang/20/include"

ENV = os.environ.copy()
ENV["INCLUDE"] = str(XDK / "include/xbox")
ENV["LIB"] = str(XDK / "lib/xbox")


def write_compat_headers() -> None:
    CFG_DIR.mkdir(parents=True, exist_ok=True)
    for sub in ("sys", "netinet", "arpa"):
        (CFG_DIR / sub).mkdir(parents=True, exist_ok=True)

    (CFG_DIR / "curl_config.h").write_text(
        "#pragma once\n"
        "#define OS \"xbox360-ppc32be\"\n"
        "#define CURL_OS \"xbox360-ppc32be\"\n"
        "#define WORDS_BIGENDIAN 1\n"
        "#define SIZEOF_INT 4\n"
        "#define SIZEOF_LONG 4\n"
        "#define SIZEOF_LONG_LONG 8\n"
        "#define SIZEOF_OFF_T 8\n"
        "#define SIZEOF_SIZE_T 4\n"
        "#define SIZEOF_TIME_T 8\n"
        "#define SIZEOF_CURL_OFF_T 8\n"
        "#define SIZEOF_CURL_SOCKET_T 4\n"
        "#define HAVE_STDINT_H 1\n"
        "#define HAVE_STDLIB_H 1\n"
        "#define HAVE_STRING_H 1\n"
        "#define HAVE_INTTYPES_H 1\n"
        "#define HAVE_STDBOOL_H 1\n"
        "#define HAVE_ERRNO_H 1\n"
        "#define HAVE_FCNTL_H 1\n"
        "#define HAVE_SYS_TYPES_H 1\n"
        "#define HAVE_SYS_STAT_H 1\n"
        "#define HAVE_SYS_SOCKET_H 1\n"
        "#define HAVE_SYS_TIME_H 1\n"
        "#define HAVE_SYS_SELECT_H 1\n"
        "#define HAVE_NETINET_IN_H 1\n"
        "#define HAVE_NETINET_TCP_H 1\n"
        "#define HAVE_ARPA_INET_H 1\n"
        "#define HAVE_NETDB_H 1\n"
        "#define HAVE_UNISTD_H 1\n"
        "#define HAVE_SOCKET 1\n"
        "#define HAVE_SELECT 1\n"
        "#define HAVE_RECV 1\n"
        "#define HAVE_SEND 1\n"
        "#define HAVE_CLOSESOCKET 1\n"
        "#define HAVE_GETTIMEOFDAY 1\n"
        "#define HAVE_GETHOSTBYNAME 1\n"
        "#define HAVE_STRTOLL 1\n"
        "#define HAVE_STRICMP 1\n"
        "#define HAVE_STRUCT_TIMEVAL 1\n"
        "#define HAVE_LONGLONG 1\n"
        "#define HAVE_SOCKADDR_IN6_SIN6_SCOPE_ID 0\n"
        "#define USE_OPENSSL 1\n"
        "#define OPENSSL_IS_BORINGSSL 1\n"
        "#define USE_NGHTTP2 1\n"
        "#define HAVE_LIBZ 1\n"
        "#define HAVE_BROTLI 1\n"
        "#define HTTP_ONLY 1\n"
        "#define CURL_DISABLE_IPV6 1\n"
        "#define CURL_DISABLE_NETRC 1\n"
        "#define CURL_DISABLE_ALTSVC 1\n"
        "#define CURL_DISABLE_HSTS 1\n"
        "#define CURL_DISABLE_NTLM 1\n"
        "#define CURL_DISABLE_DIGEST_AUTH 1\n"
        "#define CURL_DISABLE_CRYPTO_AUTH 1\n"
        "#define CURL_DISABLE_GETOPTIONS 1\n"
        "#define CURL_DISABLE_VERBOSE_STRINGS 0\n"
        "#define CURL_DISABLE_SOCKETPAIR 1\n"
        "#define USE_SYNC_DNS 1\n"
        "#define CURL_STATICLIB 1\n"
        "#define BUILDING_LIBCURL 1\n"
        "#define NGHTTP2_STATICLIB 1\n"
        "#define ssize_t long\n",
        encoding="utf-8",
    )

    (CFG_DIR / "sys/time.h").write_text(
        "#pragma once\n"
        "#include <time.h>\n"
        "#include \"xbox360_timeval.h\"\n"
        "int xc_curl_gettimeofday(struct timeval*, void*);\n"
        "#define gettimeofday(tv, tz) xc_curl_gettimeofday((tv), (tz))\n",
        encoding="utf-8",
    )

    (CFG_DIR / "sys/select.h").write_text(
        "#pragma once\n"
        "#include <sys/time.h>\n"
        "typedef struct { unsigned int fd_count; int fd_array[64]; } fd_set;\n"
        "#define FD_SETSIZE 64\n"
        "#define FD_ZERO(s) ((s)->fd_count = 0)\n"
        "#define FD_SET(fd, s) do { if ((s)->fd_count < 64) { int _i, _dup = 0; for (_i=0; _i<(int)(s)->fd_count; ++_i) if ((s)->fd_array[_i]==(fd)) _dup=1; if (!_dup) (s)->fd_array[(s)->fd_count++] = (fd); } } while(0)\n"
        "#define FD_CLR(fd, s) do { int _i; for (_i=0; _i<(int)(s)->fd_count; ++_i) if ((s)->fd_array[_i]==(fd)) { (s)->fd_array[_i]=(s)->fd_array[--(s)->fd_count]; break; } } while(0)\n"
        "static inline int xc_fd_isset(int fd, const fd_set* s) { unsigned i; for (i=0; i<s->fd_count && i<64; ++i) if (s->fd_array[i]==fd) return 1; return 0; }\n"
        "#define FD_ISSET(fd, s) xc_fd_isset((fd), (s))\n"
        "int xc_curl_select(int, fd_set*, fd_set*, fd_set*, struct timeval*);\n"
        "#define select(n, r, w, e, t) xc_curl_select((n), (r), (w), (e), (t))\n",
        encoding="utf-8",
    )

    (CFG_DIR / "sys/socket.h").write_text(
        "#pragma once\n"
        "#include <stdint.h>\n"
        "#include <stddef.h>\n"
        "#include <sys/select.h>\n"
        "typedef int socklen_t;\n"
        "typedef unsigned short sa_family_t;\n"
        "#define AF_UNSPEC 0\n"
        "#define AF_INET 2\n"
        "#define PF_INET AF_INET\n"
        "#define SOCK_STREAM 1\n"
        "#define SOCK_DGRAM 2\n"
        "#define IPPROTO_IP 0\n"
        "#define IPPROTO_TCP 6\n"
        "#define IPPROTO_UDP 17\n"
        "#define SOL_SOCKET 0xffff\n"
        "#define SO_REUSEADDR 0x0004\n"
        "#define SO_KEEPALIVE 0x0008\n"
        "#define SO_SNDBUF 0x1001\n"
        "#define SO_RCVBUF 0x1002\n"
        "#define SO_ERROR 0x1007\n"
        "#define SO_TYPE 0x1008\n"
        "#define SO_RCVTIMEO 0x1006\n"
        "#define SO_SNDTIMEO 0x1005\n"
        "#define TCP_NODELAY 0x0001\n"
        "#define MSG_PEEK 0x2\n"
        "#define MSG_NOSIGNAL 0\n"
        "#define SHUT_RD 0\n"
        "#define SHUT_WR 1\n"
        "#define SHUT_RDWR 2\n"
        "struct sockaddr { unsigned short sa_family; char sa_data[14]; };\n"
        "struct sockaddr_storage { unsigned short ss_family; char __pad[126]; };\n"
        "int xc_curl_socket(int, int, int);\n"
        "int xc_curl_connect(int, const void*, int);\n"
        "int xc_curl_bind(int, const void*, int);\n"
        "int xc_curl_send(int, const void*, int, int);\n"
        "int xc_curl_recv(int, void*, int, int);\n"
        "int xc_curl_sendto(int, const void*, int, int, const void*, int);\n"
        "int xc_curl_recvfrom(int, void*, int, int, void*, int*);\n"
        "int xc_curl_close(int);\n"
        "int xc_curl_shutdown(int, int);\n"
        "int xc_curl_setsockopt(int, int, int, const void*, int);\n"
        "int xc_curl_getsockopt(int, int, int, void*, int*);\n"
        "int xc_curl_getsockname(int, void*, int*);\n"
        "int xc_curl_getpeername(int, void*, int*);\n"
        "int xc_curl_set_nonblock(int, int);\n"
        "int xc_curl_sock_errno(void);\n"
        "void xc_curl_sock_set_errno(int);\n"
        "#define socket(d, t, p) xc_curl_socket((d), (t), (p))\n"
        "#define connect(s, a, l) xc_curl_connect((s), (a), (int)(l))\n"
        "#define bind(s, a, l) xc_curl_bind((s), (a), (int)(l))\n"
        "#define send(s, b, l, f) xc_curl_send((s), (b), (int)(l), (f))\n"
        "#define recv(s, b, l, f) xc_curl_recv((s), (b), (int)(l), (f))\n"
        "#define sendto(s, b, l, f, a, al) xc_curl_sendto((s), (b), (int)(l), (f), (a), (int)(al))\n"
        "#define recvfrom(s, b, l, f, a, al) xc_curl_recvfrom((s), (b), (int)(l), (f), (a), (int*)(al))\n"
        "#define closesocket(s) xc_curl_close((s))\n"
        "#define shutdown(s, h) xc_curl_shutdown((s), (h))\n"
        "#define setsockopt(s, lv, op, v, l) xc_curl_setsockopt((s), (lv), (op), (v), (int)(l))\n"
        "#define getsockopt(s, lv, op, v, l) xc_curl_getsockopt((s), (lv), (op), (v), (int*)(l))\n"
        "#define getsockname(s, a, l) xc_curl_getsockname((s), (a), (int*)(l))\n"
        "#define getpeername(s, a, l) xc_curl_getpeername((s), (a), (int*)(l))\n",
        encoding="utf-8",
    )

    (CFG_DIR / "netinet/in.h").write_text(
        "#pragma once\n"
        "#include <sys/socket.h>\n"
        "typedef uint32_t in_addr_t;\n"
        "typedef uint16_t in_port_t;\n"
        "struct in_addr { uint32_t s_addr; };\n"
        "struct sockaddr_in { unsigned short sin_family; uint16_t sin_port; struct in_addr sin_addr; char sin_zero[8]; };\n"
        "#define INADDR_ANY ((uint32_t)0x00000000)\n"
        "#define INADDR_NONE ((uint32_t)0xffffffff)\n"
        "#define INET_ADDRSTRLEN 16\n"
        "static inline uint16_t htons(uint16_t x) { return x; }\n"
        "static inline uint16_t ntohs(uint16_t x) { return x; }\n"
        "static inline uint32_t htonl(uint32_t x) { return x; }\n"
        "static inline uint32_t ntohl(uint32_t x) { return x; }\n",
        encoding="utf-8",
    )

    (CFG_DIR / "netinet/tcp.h").write_text("#pragma once\n#include <netinet/in.h>\n", encoding="utf-8")

    (CFG_DIR / "arpa/inet.h").write_text(
        "#pragma once\n"
        "#include <netinet/in.h>\n"
        "#include <stdio.h>\n"
        "static inline uint32_t inet_addr(const char* cp) {\n"
        "  unsigned a,b,c,d; if (!cp || sscanf(cp, \"%u.%u.%u.%u\", &a,&b,&c,&d)!=4 || a>255||b>255||c>255||d>255) return INADDR_NONE;\n"
        "  return (a<<24)|(b<<16)|(c<<8)|d;\n"
        "}\n"
        "static inline int inet_pton(int af, const char* src, void* dst) {\n"
        "  if (af != AF_INET || !src || !dst) return 0;\n"
        "  uint32_t v = inet_addr(src); if (v == INADDR_NONE && !(src[0]=='2'&&src[1]=='5'&&src[2]=='5')) return 0;\n"
        "  *(uint32_t*)dst = v; return 1;\n"
        "}\n"
        "static inline const char* inet_ntop(int af, const void* src, char* dst, socklen_t sz) {\n"
        "  if (af != AF_INET || !src || !dst || sz < 16) return 0;\n"
        "  const uint8_t* b = (const uint8_t*)src;\n"
        "  _snprintf(dst, (size_t)sz - 1, \"%u.%u.%u.%u\", b[0], b[1], b[2], b[3]); dst[sz-1]=0; return dst;\n"
        "}\n",
        encoding="utf-8",
    )

    (CFG_DIR / "netdb.h").write_text(
        "#pragma once\n"
        "#include <netinet/in.h>\n"
        "struct hostent { char* h_name; char** h_aliases; int h_addrtype; int h_length; char** h_addr_list; };\n"
        "#define h_addr h_addr_list[0]\n"
        "struct hostent* xc_curl_gethostbyname(const char*);\n"
        "#define gethostbyname(h) xc_curl_gethostbyname((h))\n",
        encoding="utf-8",
    )

    (CFG_DIR / "crtdefs.h").write_text(
        "#pragma once\n"
        "#include <stddef.h>\n"
        "#include <stdarg.h>\n"
        "#ifndef _SIZE_T_DEFINED\n#define _SIZE_T_DEFINED 1\n#endif\n"
        "#ifndef _PTRDIFF_T_DEFINED\n#define _PTRDIFF_T_DEFINED 1\n#endif\n"
        "#ifndef _WCHAR_T_DEFINED\n#define _WCHAR_T_DEFINED 1\n#endif\n"
        "#ifndef _VA_LIST_DEFINED\n#define _VA_LIST_DEFINED 1\n#endif\n"
        "#ifndef _WIN32\n#define _WIN32 1\n#define _XC_TEMP_WIN32_CRTDEFS 1\n#endif\n"
        "#include_next <crtdefs.h>\n"
        "#include <vadefs.h>\n"
        "#undef _crt_va_start\n#define _crt_va_start(ap, v) __builtin_va_start(ap, v)\n"
        "#undef _crt_va_arg\n#define _crt_va_arg(ap, t) __builtin_va_arg(ap, t)\n"
        "#undef _crt_va_end\n#define _crt_va_end(ap) __builtin_va_end(ap)\n"
        "#ifdef _XC_TEMP_WIN32_CRTDEFS\n#undef _WIN32\n#undef _XC_TEMP_WIN32_CRTDEFS\n#endif\n",
        encoding="utf-8",
    )

    for hdr in ("sys/types.h", "sys/stat.h", "time.h", "fcntl.h", "io.h", "errno.h", "signal.h", "ctype.h", "limits.h", "assert.h", "stdlib.h", "stdio.h", "string.h", "math.h"):
        tag = hdr.replace("/", "_").replace(".", "_").upper()
        need_nostdc = hdr in ("sys/stat.h", "fcntl.h", "io.h", "string.h")
        extra_pre = f"#ifdef __STDC__\n#undef __STDC__\n#define _XC_TEMP_STDC_{tag} 1\n#endif\n" if need_nostdc else ""
        extra_post = f"#ifdef _XC_TEMP_STDC_{tag}\n#define __STDC__ 1\n#undef _XC_TEMP_STDC_{tag}\n#endif\n" if need_nostdc else ""
        inc_line = f"#include \"{(XDK / 'include/xbox/stdlib.h').as_posix()}\"\n" if hdr == "stdlib.h" else f"#include_next <{hdr}>\n"
        (CFG_DIR / hdr).write_text(
            "#pragma once\n"
            f"#ifndef _WIN32\n#define _WIN32 1\n#define _XC_TEMP_WIN32_{tag} 1\n#endif\n"
            f"{extra_pre}"
            f"{inc_line}"
            f"{extra_post}"
            f"#ifdef _XC_TEMP_WIN32_{tag}\n#undef _WIN32\n#undef _XC_TEMP_WIN32_{tag}\n#endif\n",
            encoding="utf-8",
        )

    (CFG_DIR / "unistd.h").write_text(
        "#pragma once\n"
        "#include <stddef.h>\n"
        "#include <io.h>\n"
        "void xc_curl_sleep_ms(unsigned);\n"
        "static inline unsigned sleep(unsigned s) { xc_curl_sleep_ms(s * 1000u); return 0; }\n"
        "static inline int usleep(unsigned u) { xc_curl_sleep_ms((u + 999u) / 1000u); return 0; }\n",
        encoding="utf-8",
    )


def main() -> int:
    OBJ_DIR.mkdir(parents=True, exist_ok=True)
    write_compat_headers()

    lib_dir = CURL_SRC / "lib"
    # Collect all libcurl C sources, skipping unused backends (vssh, vquic, non-OpenSSL vtls, win32-only)
    skip_dirs = {"vssh"}
    skip_files = {
        "amigaos.c", "curl_gssapi.c", "curl_krb5.c", "curl_ntlm_core.c", "curl_ntlm_wb.c",
        "curl_sspi.c", "curl_threads.c", "ftp.c", "ftplistparser.c", "gopher.c",
        "imap.c", "krb5.c", "ldap.c", "macos.c", "mqtt.c", "openldap.c", "pingpong.c",
        "pop3.c", "rtsp.c", "smb.c", "smtp.c", "socks_gssapi.c", "socks_sspi.c",
        "system_win32.c", "telnet.c", "tftp.c", "version_win32.c",
        "bearssl.c", "gtls.c", "mbedtls.c", "mbedtls_threadlock.c", "rustls.c",
        "schannel.c", "schannel_verify.c", "sectransp.c", "wolfssl.c",
        "cleartext.c", "cram.c", "digest.c", "digest_sspi.c", "gsasl.c",
        "krb5_gssapi.c", "krb5_sspi.c", "ntlm.c", "ntlm_sspi.c", "oauth2.c",
        "spnego_gssapi.c", "spnego_sspi.c", "nonblock.c",
        "curl_msh3.c", "curl_ngtcp2.c", "curl_osslq.c", "curl_quiche.c", "vquic-tls.c",
    }
    sources = []
    for p in sorted(lib_dir.rglob("*.c")):
        rel = p.relative_to(lib_dir)
        if rel.parts[0] in skip_dirs or p.name in skip_files:
            continue
        sources.append(p)

    cflags = [
        str(CLANG),
        "--config=" + str(ROOT / "tools/build/xbox360-clang.cfg"),
        "-O2", "-std=gnu11", "-ffreestanding", "-nostdinc",
        "-fno-exceptions", "-fms-extensions", "-fms-compatibility",
        "-Wno-everything",
        "-DHAVE_CONFIG_H=1",
        "-DBUILDING_LIBCURL=1",
        "-DCURL_STATICLIB=1",
        "-D_XBOX=1",
        "-DOPENSSL_XBOX360=1",
        "-D__GNUC__=4",
        "-D__STDC__=1",
        "-U_WIN32", "-UWIN32", "-U_MSC_VER",
        "-D__XBOX360__=1",
        "-Dsnprintf=_snprintf",
        "-Dvsnprintf=_vsnprintf",
        "-Dstrcasecmp=_stricmp",
        "-Dstrncasecmp=_strnicmp",
        "-Dstrdup=_strdup",
        "-Dcurlx_nonblock=xc_curl_set_nonblock",
        "-I" + str(CFG_DIR),
        "-I" + str(ROOT / "platform/xbox360/runtime/c_headers"),
        "-I" + str(ROOT / "platform/xbox360/crypto"),
        "-I" + str(CURL_SRC / "include"),
        "-I" + str(CURL_SRC / "lib"),
        "-I" + str(ROOT / "third_party/boringssl/include"),
        "-I" + str(ROOT / "out/graphics-src/nghttp2-1.64.0/lib/includes"),
        "-I" + str(OUT / "include"),
        "-I" + str(ROOT / "out/graphics-src/zlib-1.3.1"),
        "-I" + str(ROOT / "out/graphics-src/brotli-1.1.0/c/include"),
        "-isystem", str(CLANG_INC),
        "-isystem", str(XDK / "include/xbox"),
    ]

    def compile_one(src: Path) -> tuple[str, int, str]:
        rel = src.relative_to(lib_dir).as_posix()
        obj = OBJ_DIR / (rel.replace("/", "__").replace(".", "_") + ".obj")
        if obj.is_file() and obj.stat().st_size > 2 and obj.read_bytes()[:2] == b"\xf2\x01" and obj.stat().st_mtime >= src.stat().st_mtime:
            return rel, 0, ""
        cmd = [*cflags, "-c", str(src), "-o", str(obj)]
        r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
        return rel, r.returncode, r.stdout

    print(f"Compiling {len(sources)} libcurl 8.11.1 PPC32BE C files with --jobs 2...", flush=True)
    ok_cnt = 0
    objs = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=2) as ex:
        for rel, rc, out in ex.map(compile_one, sources):
            if rc == 0:
                ok_cnt += 1
                objs.append(OBJ_DIR / (rel.replace("/", "__").replace(".", "_") + ".obj"))
            else:
                print(f"FAIL {rel}", flush=True)
                for l in out.splitlines()[:8]:
                    print("    ", l, flush=True)

    print(f"libcurl C summary: {ok_cnt}/{len(sources)} OK", flush=True)
    if ok_cnt != len(sources):
        return 1

    # Compile XDK native XNet socket backend for libcurl
    xnet_obj = OBJ_DIR / "xbox_curl_xnet.obj"
    r = subprocess.run([
        str(XDK / "bin/win32/cl.exe"), "/nologo", "/c", "/O2", "/MT", "/GS-", "/GR-",
        "/D_XBOX", "/DNDEBUG", "/D_CRT_SECURE_NO_WARNINGS",
        "/I" + str(ROOT / "platform/xbox360/network"),
        "/Fo" + str(xnet_obj),
        str(ROOT / "platform/xbox360/network/xbox_curl_xnet.cpp"),
    ], env=ENV, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
    if r.returncode != 0:
        print("FAIL xbox_curl_xnet.cpp\n" + r.stdout, flush=True)
        return 1
    objs.append(xnet_obj)

    lib_path = OUT / "libcurl.lib"
    rsp = OBJ_DIR / "archive_curl.rsp"
    rsp.write_text("\n".join('"' + str(a) + '"' for a in ["/NOLOGO", "/MACHINE:PPCBE", "/OUT:" + str(lib_path), *objs]), encoding="utf-8")
    r2 = subprocess.run([str(XDK / "bin/win32/lib.exe"), "@" + str(rsp)], env=ENV)
    if r2.returncode != 0:
        return r2.returncode
    print(f"BUILT: {lib_path} ({lib_path.stat().st_size} bytes, {len(objs)} objs)", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
