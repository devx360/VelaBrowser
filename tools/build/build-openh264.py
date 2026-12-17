"""Build Cisco OpenH264 2.4.1 (real H.264 video decoder, pure C++ portable) for Xbox 360 PPC32BE."""
from __future__ import annotations

import concurrent.futures
import json
import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[2]
H264_DIR = ROOT / "out/graphics-src/codecs/openh264-2.4.1"
OUT = ROOT / "out/graphics-build"
OBJ_DIR = OUT / "openh264-obj"

XDK = Path(os.environ.get("XEDK", r"C:/Program Files (x86)/Microsoft Xbox 360 SDK"))
ENV = os.environ.copy()
ENV["INCLUDE"] = str(XDK / "include/xbox")
ENV["LIB"] = str(XDK / "lib/xbox")


def main() -> int:
    OBJ_DIR.mkdir(parents=True, exist_ok=True)
    # Reuse Clang C++ PPC32BE base flags from cloop.command.json (gives full libcxx + XDK headers)
    cmd = json.loads((ROOT / "out/jsc-smoke-device/logs/cloop.command.json").read_text(encoding="utf-8"))
    base = cmd[:cmd.index("-c")]

    # Generate minimal OpenH264 version header + Xbox 360 windows.h shim
    ver_dir = OUT / "include/openh264-cfg"
    ver_dir.mkdir(parents=True, exist_ok=True)
    (ver_dir / "version_gen.h").write_text(
        "#pragma once\n#define VERSION_NUMBER \"2.4.1\"\n",
        encoding="utf-8",
    )
    (ver_dir / "sys").mkdir(parents=True, exist_ok=True)
    (ver_dir / "sys/time.h").write_text(
        "#pragma once\n"
        "#include <stdint.h>\n"
        "struct timeval { long tv_sec; long tv_usec; };\n"
        "static inline int gettimeofday(struct timeval* tv, void*) { if(tv) { tv->tv_sec = 0; tv->tv_usec = 0; } return 0; }\n",
        encoding="utf-8",
    )
    (ver_dir / "windows.h").write_text(
        "#pragma once\n"
        "#include <stdint.h>\n"
        "#include <stddef.h>\n"
        "#include <stdlib.h>\n"
        "#include <string.h>\n"
        "typedef unsigned long DWORD;\n"
        "typedef int BOOL;\n"
        "typedef void* HANDLE;\n"
        "typedef void* LPVOID;\n"
        "typedef long LONG;\n"
        "typedef unsigned short WORD;\n"
        "typedef union _LARGE_INTEGER { int64_t QuadPart; } LARGE_INTEGER;\n"
        "typedef DWORD (__stdcall *LPTHREAD_START_ROUTINE)(LPVOID);\n"
        "typedef struct { int dummy; } CRITICAL_SECTION;\n"
        "typedef struct { WORD wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds; } SYSTEMTIME;\n"
        "typedef struct _SYSTEM_INFO { DWORD dwNumberOfProcessors; } SYSTEM_INFO;\n"
        "#define WINAPI __stdcall\n"
        "#define INFINITE 0xFFFFFFFFu\n"
        "#define WAIT_OBJECT_0 0u\n"
        "#define WAIT_TIMEOUT 258u\n"
        "#define TRUE 1\n"
        "#define FALSE 0\n"
        "static inline void GetLocalTime(SYSTEMTIME* st) { if(st) memset(st, 0, sizeof(*st)); }\n"
        "static inline void GetSystemInfo(SYSTEM_INFO* si) { if(si) si->dwNumberOfProcessors = 1; }\n"
        "static inline void OutputDebugStringA(const char*) {}\n"
        "static inline void Sleep(DWORD) {}\n"
        "static inline BOOL QueryPerformanceFrequency(LARGE_INTEGER* f) { if(f) f->QuadPart = 1000000; return 1; }\n"
        "static inline BOOL QueryPerformanceCounter(LARGE_INTEGER* c) { if(c) c->QuadPart = 0; return 1; }\n"
        "static inline HANDLE CreateEvent(void*, BOOL, BOOL, const char*) { return (HANDLE)1; }\n"
        "static inline BOOL ResetEvent(HANDLE) { return 1; }\n"
        "static inline BOOL SetEvent(HANDLE) { return 1; }\n"
        "static inline DWORD WaitForSingleObject(HANDLE, DWORD) { return WAIT_OBJECT_0; }\n"
        "static inline BOOL CloseHandle(HANDLE) { return 1; }\n"
        "static inline HANDLE CreateSemaphore(void*, LONG, LONG, const char*) { return (HANDLE)1; }\n"
        "static inline BOOL ReleaseSemaphore(HANDLE, LONG, LONG*) { return 1; }\n"
        "static inline void InitializeCriticalSection(CRITICAL_SECTION* cs) { if(cs) cs->dummy = 0; }\n"
        "static inline void DeleteCriticalSection(CRITICAL_SECTION*) {}\n"
        "static inline void EnterCriticalSection(CRITICAL_SECTION*) {}\n"
        "static inline void LeaveCriticalSection(CRITICAL_SECTION*) {}\n",
        encoding="utf-8",
    )

    # Put OpenH264 include dirs FIRST (before JSC headers) so cpu.h resolves to OpenH264's cpu.h
    flags = [
        base[0],
        "-I" + str(ver_dir),
        "-I" + str(H264_DIR / "codec/api/wels"),
        "-I" + str(H264_DIR / "codec/common/inc"),
        "-I" + str(H264_DIR / "codec/decoder/core/inc"),
        "-I" + str(H264_DIR / "codec/decoder/plus/inc"),
        "-I" + str(H264_DIR / "codec/processing/interface"),
        *base[1:],
        "-Wno-everything",
        "-UX86_ASM",
        "-UHAVE_AVX2",
        "-U__APPLE__",
        "-D_XBOX",
        "-DNDEBUG",
        "-DWORDS_BIGENDIAN=1",
        "-include", str(ROOT / "platform/xbox360/runtime/c99_api.h"),
    ]

    skip_names = {
        "WelsThreadLib.cpp",
    }
    srcs: list[Path] = []
    for sub in ("codec/common/src", "codec/decoder/core/src", "codec/decoder/plus/src"):
        for p in sorted((H264_DIR / sub).glob("*.cpp")):
            if p.name in skip_names:
                continue
            srcs.append(p)

    # Add our clean single-threaded Xbox 360 WelsThreadLib shim (no Win32/pthread deps)
    shim = OBJ_DIR / "xbox_wels_thread_shim.cpp"
    shim.write_text(
        '#include "WelsThreadLib.h"\n'
        '#include <cstdlib>\n'
        '#include <cstring>\n'
        'extern "C" {\n'
        'WELS_THREAD_ERROR_CODE WelsMutexInit(WELS_MUTEX* m) { if(m) memset(m, 0, sizeof(*m)); return WELS_THREAD_ERROR_OK; }\n'
        'WELS_THREAD_ERROR_CODE WelsMutexLock(WELS_MUTEX*) { return WELS_THREAD_ERROR_OK; }\n'
        'WELS_THREAD_ERROR_CODE WelsMutexUnlock(WELS_MUTEX*) { return WELS_THREAD_ERROR_OK; }\n'
        'WELS_THREAD_ERROR_CODE WelsMutexDestroy(WELS_MUTEX*) { return WELS_THREAD_ERROR_OK; }\n'
        'WELS_THREAD_ERROR_CODE WelsEventOpen(WELS_EVENT* e, const char*) { if(e) *e = 0; return WELS_THREAD_ERROR_OK; }\n'
        'WELS_THREAD_ERROR_CODE WelsEventClose(WELS_EVENT*, const char*) { return WELS_THREAD_ERROR_OK; }\n'
        'WELS_THREAD_ERROR_CODE WelsEventSignal(WELS_EVENT*, WELS_MUTEX*, int*) { return WELS_THREAD_ERROR_OK; }\n'
        'WELS_THREAD_ERROR_CODE WelsEventWait(WELS_EVENT*, WELS_MUTEX*, int&) { return WELS_THREAD_ERROR_OK; }\n'
        'WELS_THREAD_ERROR_CODE WelsEventWaitWithTimeOut(WELS_EVENT*, uint32_t, WELS_MUTEX*) { return WELS_THREAD_ERROR_OK; }\n'
        'WELS_THREAD_ERROR_CODE WelsMultipleEventsWaitSingleBlocking(uint32_t, WELS_EVENT*, WELS_EVENT*, WELS_MUTEX*) { return WELS_THREAD_ERROR_OK; }\n'
        'WELS_THREAD_ERROR_CODE WelsThreadCreate(WELS_THREAD_HANDLE*, LPWELS_THREAD_ROUTINE, void*, WELS_THREAD_ATTR) { return WELS_THREAD_ERROR_GENERAL; }\n'
        'WELS_THREAD_ERROR_CODE WelsThreadSetName(const char*) { return WELS_THREAD_ERROR_OK; }\n'
        'WELS_THREAD_ERROR_CODE WelsThreadJoin(WELS_THREAD_HANDLE) { return WELS_THREAD_ERROR_OK; }\n'
        'WELS_THREAD_HANDLE WelsThreadSelf() { return 0; }\n'
        'WELS_THREAD_ERROR_CODE WelsQueryLogicalProcessInfo(WelsLogicalProcessInfo* p) { if(p) p->ProcessorCount = 1; return WELS_THREAD_ERROR_OK; }\n'
        'void WelsSleep(uint32_t) {}\n'
        '}\n',
        encoding="utf-8",
    )
    srcs.append(shim)

    def compile_one(src: Path) -> tuple[str, int, Path, str]:
        obj = OBJ_DIR / (src.stem + ".obj")
        if obj.is_file() and obj.stat().st_size > 0 and obj.read_bytes()[:2] == b"\xf2\x01":
            return src.name, 0, obj, ""
        res = subprocess.run([*flags, "-c", str(src), "-o", str(obj)], cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        return src.name, res.returncode, obj, res.stdout.decode(errors="replace")[-1400:]

    print(f"Compiling {len(srcs)} OpenH264 2.4.1 C++ files for PPC32BE with --jobs 4...", flush=True)
    objs: list[Path] = []
    failed = 0
    with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
        for name, rc, obj, err in pool.map(compile_one, srcs):
            if rc == 0 and obj.is_file() and obj.read_bytes()[:2] == b"\xf2\x01":
                objs.append(obj)
                print(f"OK   {name}", flush=True)
            else:
                failed += 1
                print(f"FAIL {name}:\n{err}", flush=True)

    print(f"OpenH264 summary: {len(objs)}/{len(srcs)} OK (failed={failed})", flush=True)
    if failed:
        raise SystemExit(1)

    lib = OUT / "libopenh264.lib"
    rsp = OBJ_DIR / "archive.rsp"
    rsp.write_text("\n".join('"' + str(a) + '"' for a in ["/NOLOGO", "/MACHINE:PPCBE", "/OUT:" + str(lib), *sorted(objs)]), encoding="utf-8")
    res = subprocess.run([str(XDK / "bin/win32/lib.exe"), "@" + str(rsp)], cwd=ROOT, env=ENV, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    print(f"archive-libopenh264: {res.returncode}", flush=True)
    if res.returncode != 0:
        print(res.stdout.decode(errors="replace"), flush=True)
        raise SystemExit(res.returncode)
    print(f"ARCHIVED: {lib} ({lib.stat().st_size} bytes, {len(objs)} objs)", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
