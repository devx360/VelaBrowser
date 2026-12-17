"""Build VideoLAN dav1d 1.4.3 (real AV1 video decoder, 8-bit pure C) for Xbox 360 PPC32BE."""
from __future__ import annotations

import concurrent.futures
import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[2]
DAV1D = ROOT / "out/graphics-src/depth/dav1d-1.4.3"
OUT = ROOT / "out/graphics-build"
OBJ_DIR = OUT / "dav1d-obj"
CFG_DIR = OUT / "include/dav1d-cfg"

XDK = Path(os.environ.get("XEDK", r"C:/Program Files (x86)/Microsoft Xbox 360 SDK"))
CLANG = Path(os.environ.get("XC_TOOLCHAIN", str(ROOT / "toolchain/build-msvc-clean/bin"))) / "clang.exe"
CLANG_INC = CLANG.parent.parent / "lib/clang/20/include"

ENV = os.environ.copy()
ENV["INCLUDE"] = str(XDK / "include/xbox")
ENV["LIB"] = str(XDK / "lib/xbox")


def main() -> int:
    OBJ_DIR.mkdir(parents=True, exist_ok=True)
    CFG_DIR.mkdir(parents=True, exist_ok=True)
    (CFG_DIR / "dav1d").mkdir(parents=True, exist_ok=True)

    (CFG_DIR / "config.h").write_text(
        "#pragma once\n"
        "#define ARCH_AARCH64 0\n"
        "#define ARCH_ARM 0\n"
        "#define ARCH_LOONGARCH 0\n"
        "#define ARCH_LOONGARCH32 0\n"
        "#define ARCH_LOONGARCH64 0\n"
        "#define ARCH_PPC64LE 0\n"
        "#define ARCH_RISCV 0\n"
        "#define ARCH_RV32 0\n"
        "#define ARCH_RV64 0\n"
        "#define ARCH_X86 0\n"
        "#define ARCH_X86_32 0\n"
        "#define ARCH_X86_64 0\n"
        "#define CONFIG_16BPC 0\n"
        "#define CONFIG_8BPC 1\n"
        "#define CONFIG_LOG 0\n"
        "#define CONFIG_MACOS_KPERF 0\n"
        "#define ENDIANNESS_BIG 1\n"
        "#define HAVE_ALIGNED_ALLOC 0\n"
        "#define HAVE_ASM 0\n"
        "#define HAVE_C11_GENERIC 1\n"
        "#define HAVE_CLOCK_GETTIME 0\n"
        "#define HAVE_DLSYM 0\n"
        "#define HAVE_ELF_AUX_INFO 0\n"
        "#define HAVE_GETAUXVAL 0\n"
        "#define HAVE_IO_H 0\n"
        "#define HAVE_MEMALIGN 0\n"
        "#define HAVE_POSIX_MEMALIGN 0\n"
        "#define HAVE_PTHREAD_GETAFFINITY_NP 0\n"
        "#define HAVE_PTHREAD_NP_H 0\n"
        "#define HAVE_PTHREAD_SETAFFINITY_NP 0\n"
        "#define HAVE_PTHREAD_SETNAME_NP 0\n"
        "#define HAVE_PTHREAD_SET_NAME_NP 0\n"
        "#define HAVE_STDATOMIC_H 1\n"
        "#define HAVE_UNISTD_H 0\n"
        "#define HAVE_WIN32_THREAD 0\n"
        "#define TRIM_DSP_FUNCTIONS 1\n"
        "#define _POSIX_C_SOURCE 200112L\n",
        encoding="utf-8",
    )
    (CFG_DIR / "vcs_version.h").write_text('#define DAV1D_VERSION "1.4.3"\n', encoding="utf-8")
    ver_in = (DAV1D / "include/dav1d/version.h.in").read_text(encoding="utf-8")
    ver_out = (ver_in.replace("@DAV1D_API_VERSION_MAJOR@", "7")
                     .replace("@DAV1D_API_VERSION_MINOR@", "0")
                     .replace("@DAV1D_API_VERSION_PATCH@", "0"))
    (CFG_DIR / "dav1d/version.h").write_text(ver_out, encoding="utf-8")
    (CFG_DIR / "version.h").write_text(ver_out, encoding="utf-8")

    # Minimal Windows SRWLOCK/CONDITION_VARIABLE/INIT_ONCE shim for single-threaded Xbox 360 dav1d
    (CFG_DIR / "pthread_np.h").write_text("#pragma once\n", encoding="utf-8")
    (CFG_DIR / "windows.h").write_text(
        "#pragma once\n"
        "#include <stdint.h>\n"
        "#include <stddef.h>\n"
        "#include <stdlib.h>\n"
        "#include <string.h>\n"
        "typedef void* HANDLE;\n"
        "typedef unsigned long DWORD;\n"
        "typedef int BOOL;\n"
        "typedef struct { int v; } SRWLOCK;\n"
        "typedef struct { int v; } CONDITION_VARIABLE;\n"
        "typedef struct { int v; } INIT_ONCE;\n"
        "typedef struct { DWORD dwNumberOfProcessors; } SYSTEM_INFO;\n"
        "#define SRWLOCK_INIT { 0 }\n"
        "#define INIT_ONCE_STATIC_INIT { 0 }\n"
        "#define INFINITE 0xFFFFFFFFu\n"
        "#define WINAPI_FAMILY_PARTITION(x) 0\n"
        "#define WINAPI_PARTITION_DESKTOP 1\n"
        "static inline void InitializeSRWLock(SRWLOCK* l) { if(l) l->v = 0; }\n"
        "static inline void AcquireSRWLockExclusive(SRWLOCK* l) { (void)l; }\n"
        "static inline void ReleaseSRWLockExclusive(SRWLOCK* l) { (void)l; }\n"
        "static inline void InitializeConditionVariable(CONDITION_VARIABLE* c) { if(c) c->v = 0; }\n"
        "static inline void WakeConditionVariable(CONDITION_VARIABLE* c) { (void)c; }\n"
        "static inline void WakeAllConditionVariable(CONDITION_VARIABLE* c) { (void)c; }\n"
        "static inline BOOL SleepConditionVariableSRW(CONDITION_VARIABLE* c, SRWLOCK* l, DWORD ms, DWORD fl) { (void)c;(void)l;(void)ms;(void)fl; return 1; }\n"
        "static inline void GetNativeSystemInfo(SYSTEM_INFO* si) { if(si) si->dwNumberOfProcessors = 1; }\n"
        "static inline void GetSystemInfo(SYSTEM_INFO* si) { if(si) si->dwNumberOfProcessors = 1; }\n"
        "static inline int GetProcessAffinityMask(HANDLE h, uintptr_t* p, uintptr_t* s) { (void)h; if(p)*p=1; if(s)*s=1; return 1; }\n"
        "static inline HANDLE GetCurrentProcess(void) { return (HANDLE)1; }\n",
        encoding="utf-8",
    )
    shim_c = OBJ_DIR / "xbox_dav1d_thread.c"
    shim_c.write_text(
        '#include "thread.h"\n'
        'void dav1d_init_thread(void) {}\n'
        'void (dav1d_set_thread_name)(const wchar_t *name) { (void)name; }\n'
        'int dav1d_pthread_create(pthread_t *t, const pthread_attr_t *a, void *(*f)(void*), void *arg) { (void)t;(void)a;(void)f;(void)arg; return -1; }\n'
        'int dav1d_pthread_join(pthread_t *t, void **r) { (void)t;(void)r; return 0; }\n'
        'int dav1d_pthread_once(pthread_once_t *o, void (*fn)(void)) { if(o && !o->v) { o->v = 1; fn(); } return 0; }\n',
        encoding="utf-8",
    )

    base_flags = [
        str(CLANG),
        "--config=" + str(ROOT / "tools/build/xbox360-clang.cfg"),
        "-O2", "-std=c11", "-ffreestanding", "-nostdinc", "-fms-extensions",
        "-Wno-everything",
        "-I" + str(CFG_DIR),
        "-I" + str(DAV1D / "include"),
        "-I" + str(DAV1D / "src"),
        "-I" + str(DAV1D),
        "-I" + str(ROOT / "platform/xbox360/runtime/c_headers"),
        "-isystem", str(CLANG_INC),
        "-isystem", str(XDK / "include/xbox"),
        "-D_WIN32", "-D_XBOX", "-DNDEBUG",
        "-U_MSC_VER",
        "-include", str(ROOT / "platform/xbox360/runtime/c99_api.h"),
    ]

    jobs: list[tuple[str, Path, list[str]]] = [("xbox_dav1d_thread", shim_c, base_flags)]
    for c in sorted((DAV1D / "src").glob("*.c")):
        if c.name.endswith("_tmpl.c"):
            jobs.append((c.stem + "_8", c, [*base_flags, "-DBITDEPTH=8"]))
        else:
            jobs.append((c.stem, c, base_flags))

    def compile_one(item: tuple[str, Path, list[str]]) -> tuple[str, int, Path, str]:
        tag, src, flags = item
        obj = OBJ_DIR / (tag + ".obj")
        if obj.is_file() and obj.stat().st_size > 0 and obj.read_bytes()[:2] == b"\xf2\x01":
            return tag, 0, obj, ""
        res = subprocess.run([*flags, "-c", str(src), "-o", str(obj)], cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        return tag, res.returncode, obj, res.stdout.decode(errors="replace")[-1400:]

    print(f"Compiling {len(jobs)} dav1d 1.4.3 AV1 C files for PPC32BE with --jobs 4...", flush=True)
    objs: list[Path] = []
    failed = 0
    with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
        for tag, rc, obj, err in pool.map(compile_one, jobs):
            if rc == 0 and obj.is_file() and obj.read_bytes()[:2] == b"\xf2\x01":
                objs.append(obj)
            else:
                failed += 1
                print(f"FAIL {tag}:\n{err}", flush=True)

    print(f"dav1d summary: {len(objs)}/{len(jobs)} OK (failed={failed})", flush=True)
    if failed:
        raise SystemExit(1)

    lib = OUT / "libdav1d.lib"
    rsp = OBJ_DIR / "archive.rsp"
    rsp.write_text("\n".join('"' + str(a) + '"' for a in ["/NOLOGO", "/MACHINE:PPCBE", "/OUT:" + str(lib), *sorted(objs)]), encoding="utf-8")
    res = subprocess.run([str(XDK / "bin/win32/lib.exe"), "@" + str(rsp)], cwd=ROOT, env=ENV, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    print(f"archive-libdav1d: {res.returncode}", flush=True)
    if res.returncode != 0:
        print(res.stdout.decode(errors="replace"), flush=True)
        raise SystemExit(res.returncode)
    print(f"ARCHIVED: {lib} ({lib.stat().st_size} bytes, {len(objs)} objs)", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
