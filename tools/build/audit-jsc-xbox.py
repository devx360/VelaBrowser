"""Historical upstream-only JSC assumption audit; NOT the current project gate.

This is intentionally read-only with respect to WebKit.  It does not configure or
build JavaScriptCore and it does not claim Xbox compatibility.  The report records
which upstream assumptions are already suitable and which ones require an explicit
Xbox platform implementation before a target build is meaningful.
"""
from pathlib import Path
import argparse
import hashlib
import json
import shutil

ROOT = Path(__file__).resolve().parents[2]


def read(path: Path) -> str:
    if not path.is_file():
        raise FileNotFoundError(path)
    return path.read_text(encoding="utf-8", errors="replace")


def sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def has_all(text: str, *needles: str) -> bool:
    return all(needle in text for needle in needles)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, default=ROOT / "third_party/wpewebkit")
    parser.add_argument("--out", type=Path, default=ROOT / "out/jsc-xbox-audit/report.json")
    args = parser.parse_args()
    source = args.source.resolve()

    files = {
        "options_common": source / "Source/cmake/OptionsCommon.cmake",
        "features": source / "Source/cmake/WebKitFeatures.cmake",
        "jsc_only": source / "Source/cmake/OptionsJSCOnly.cmake",
        "wtf_platform": source / "Source/WTF/wtf/PlatformJSCOnly.cmake",
        "platform_os": source / "Source/WTF/wtf/PlatformOS.h",
        "platform_cpu": source / "Source/WTF/wtf/PlatformCPU.h",
        "stack_bounds": source / "Source/WTF/wtf/StackBounds.cpp",
        "thread_specific": source / "Source/WTF/wtf/ThreadSpecific.h",
        "runloop": source / "Source/WTF/wtf/generic/RunLoopGeneric.cpp",
        "jsc_cmake": source / "Source/JavaScriptCore/CMakeLists.txt",
        "jsc_platform": source / "Source/JavaScriptCore/PlatformJSCOnly.cmake",
        "bplatform": source / "Source/bmalloc/bmalloc/BPlatform.h",
        "vmallocate": source / "Source/bmalloc/bmalloc/VMAllocate.h",
    }
    missing = [str(path) for path in files.values() if not path.is_file()]
    if missing:
        raise SystemExit("Missing WPE source files:\n" + "\n".join(missing))

    text = {name: read(path) for name, path in files.items()}
    findings = []

    def finding(identifier: str, status: str, summary: str, evidence: list[str], action: str = ""):
        findings.append({
            "id": identifier,
            "status": status,
            "summary": summary,
            "evidence": evidence,
            "action": action,
        })

    finding(
        "cpp23",
        "ready" if "set(CMAKE_CXX_STANDARD 23)" in text["options_common"] else "blocker",
        "JSCOnly requires the C++23 frontend already used by the WPE runtime profile.",
        ["Source/cmake/OptionsCommon.cmake: CMAKE_CXX_STANDARD 23"],
        "Keep the separate libc++20/WPE runtime profile; do not merge it into the BoringSSL libc++10 profile.",
    )

    jsc_ready = has_all(
        text["jsc_only"],
        "ENABLE_STATIC_JSC",
        'set(DEFAULT_EVENT_LOOP_TYPE "Generic")',
        "find_package(ICU 70.1 REQUIRED COMPONENTS data i18n uc)",
    )
    finding(
        "jsc-only-shape",
        "ready" if jsc_ready else "blocker",
        "Upstream JSCOnly exposes static JSC, Generic event loop and ICU >= 70.1.",
        [
            "Source/cmake/OptionsJSCOnly.cmake: ENABLE_STATIC_JSC",
            "Source/cmake/OptionsJSCOnly.cmake: DEFAULT_EVENT_LOOP_TYPE Generic",
            "Source/cmake/OptionsJSCOnly.cmake: ICU 70.1 data/i18n/uc",
        ],
    )

    feature_ready = has_all(
        text["features"],
        "WEBKIT_OPTION_CONFLICT(ENABLE_JIT ENABLE_C_LOOP)",
        "WEBKIT_OPTION_CONFLICT(ENABLE_SAMPLING_PROFILER ENABLE_C_LOOP)",
        "WEBKIT_OPTION_CONFLICT(ENABLE_WEBASSEMBLY ENABLE_C_LOOP)",
    )
    finding(
        "cloop-contract",
        "ready" if feature_ready else "blocker",
        "CLoop must be paired with JIT=OFF, sampling profiler=OFF and WebAssembly=OFF.",
        ["Source/cmake/WebKitFeatures.cmake: explicit option conflicts"],
        "Use the checked-in jsc-xbox-cache.cmake so this combination is reproducible.",
    )

    cpu_overlay = ROOT / "patches/webkit/ppc32-cpu.patch"
    finding(
        "ppc32-cpu",
        "ready" if cpu_overlay.is_file() else "blocker",
        "PPC32 big-endian detection and strict-alignment handling have an existing overlay patch.",
        [str(cpu_overlay.relative_to(ROOT)) if cpu_overlay.is_file() else "missing patches/webkit/ppc32-cpu.patch"],
        "Retain the overlay; do not edit the imported WPE source in place.",
    )

    has_xbox_os = "WTF_OS_XBOX" in text["platform_os"] or "WTF_OS_XBOX360" in text["platform_os"]
    windows_from_win32 = has_all(text["platform_os"], "defined(WIN32) || defined(_WIN32)", "#define WTF_OS_WINDOWS 1")
    finding(
        "wtf-os-identity",
        "ready" if has_xbox_os else "blocker",
        "WTF has no Xbox OS identity; the current target macro model falls into OS(WINDOWS).",
        [
            "Source/WTF/wtf/PlatformOS.h: no XBOX/XBOX360 OS definition",
            "Source/WTF/wtf/PlatformOS.h: _WIN32 => WTF_OS_WINDOWS" if windows_from_win32 else "_WIN32 mapping changed upstream",
            "tools/build/audit-webkit-prerequisites.py currently passes -D_WIN32 -D_XBOX",
        ],
        "Add an overlay/platform definition that distinguishes Xbox 360 before selecting OS-specific WTF sources.",
    )

    windows_sources = [
        source / "Source/WTF/wtf/win/CPUTimeWin.cpp",
        source / "Source/WTF/wtf/win/ThreadingWin.cpp",
        source / "Source/WTF/wtf/win/OSAllocatorWin.cpp",
    ]
    missing_windows = [str(p.relative_to(source)) for p in windows_sources if not p.is_file()]
    platform_split = has_all(text["wtf_platform"], "if (WIN32)", "posix/OSAllocatorPOSIX.cpp", "posix/ThreadingPOSIX.cpp")
    finding(
        "wtf-cmake-platform-selection",
        "blocker" if platform_split else "review",
        "JSCOnly selects either desktop Windows or POSIX WTF sources; neither is an Xbox 360 backend.",
        [
            "Source/WTF/wtf/PlatformJSCOnly.cmake: WIN32 branch vs POSIX branch",
            "Missing from this WPE source package: " + ", ".join(missing_windows) if missing_windows else "Desktop Windows files are present but still require XDK API validation",
        ],
        "Create an explicit Xbox360 CMake branch and Xbox WTF source set; do not pretend POSIX or desktop Win32 is the console port.",
    )

    host_extractors = has_all(
        text["jsc_cmake"],
        "WEBKIT_EXECUTABLE_DECLARE(LLIntSettingsExtractor)",
        "WEBKIT_EXECUTABLE_DECLARE(LLIntOffsetsExtractor)",
        "$<TARGET_FILE:LLIntSettingsExtractor>",
        "$<TARGET_FILE:LLIntOffsetsExtractor>",
    )
    finding(
        "llint-host-tools",
        "blocker" if host_extractors else "review",
        "LLInt derived-source generation executes helper binaries during the build, so a straight target-only cross build cannot work.",
        [
            "Source/JavaScriptCore/CMakeLists.txt: LLIntSettingsExtractor",
            "Source/JavaScriptCore/CMakeLists.txt: LLIntOffsetsExtractor",
            "generate_settings_extractor.rb / generate_offset_extractor.rb execute $<TARGET_FILE:...>",
        ],
        "Build generator/extractor tools for the Windows host (or pre-generate verified outputs), then compile generated JSC sources for PPC32 Xbox.",
    )

    finding(
        "stack-bounds",
        "blocker",
        "JSC GC needs trustworthy stack bounds; upstream has Darwin/POSIX/desktop-Windows implementations but no Xbox implementation.",
        [
            "Source/WTF/wtf/StackBounds.cpp: OS(WINDOWS) uses GetCurrentThreadStackLimits",
            "Source/WTF/wtf/StackBounds.cpp: fallback is #error for unsupported platforms",
        ],
        "Implement and device-test StackBounds for the main thread and xc_rt-created worker threads before GC execution is accepted.",
    )

    tls_path = has_all(text["thread_specific"], "USE(PTHREADS)", "OS(WINDOWS)", "Thread::SpecificStorage")
    finding(
        "wtf-tls",
        "blocker" if tls_path else "review",
        "WTF ThreadSpecific has pthread and desktop-Windows paths, while the existing Xbox TLS bridge is not wired into WTF.",
        [
            "Source/WTF/wtf/ThreadSpecific.h: USE(PTHREADS) / OS(WINDOWS) only",
            "platform/xbox360/runtime/thread_api.cpp: existing opaque TLS bridge is runtime-tested",
        ],
        "Bridge WTF ThreadSpecific/Thread::SpecificStorage semantics to the tested Xbox runtime, including destructor cleanup for foreign threads.",
    )

    bmalloc_windows = has_all(text["bplatform"], "defined(WIN32) || defined(_WIN32)", "#define BOS_WINDOWS 1")
    vm_windows = has_all(text["vmallocate"], "VirtualAlloc", "VirtualFree", "VirtualQuery", "GetSystemInfo")
    finding(
        "virtual-memory",
        "blocker" if bmalloc_windows and vm_windows else "review",
        "bmalloc interprets _WIN32 as Windows and its VM layer assumes desktop-style VirtualAlloc/VirtualQuery behavior.",
        [
            "Source/bmalloc/bmalloc/BPlatform.h: _WIN32 => BOS_WINDOWS",
            "Source/bmalloc/bmalloc/VMAllocate.h: VirtualAlloc/VirtualFree/VirtualQuery/GetSystemInfo path",
        ],
        "Define the Xbox VM contract explicitly and prove reserve/commit/decommit/page-size behavior on-device. JIT executable mappings are deferred while CLoop is used.",
    )

    finding(
        "icu",
        "blocker",
        "Upstream JSC requires ICU. Current port compilation/data status is in docs/PROJECT_STATUS.md; this upstream-only audit does not inspect it.",
        ["Source/cmake/OptionsJSCOnly.cmake: find_package(ICU 70.1 REQUIRED COMPONENTS data i18n uc)"],
        "Pin ICU, separate host data generation from PPC32 target compilation, and validate big-endian Unicode data before linking JSC.",
    )

    host_tools = {name: shutil.which(name) for name in ("cmake", "python3", "ruby")}
    hashes = {str(path.relative_to(source)): sha256(path) for path in files.values()}
    blockers = [f["id"] for f in findings if f["status"] == "blocker"]
    report = {
        "source": str(source),
        "scope": "Historical upstream-only assumption audit, not current port blockers. Read docs/PROJECT_STATUS.md.",
        "sourceHashes": hashes,
        "hostTools": host_tools,
        "findings": findings,
        "blockers": blockers,
        "recommendedNextSlice": ["Read docs/PROJECT_STATUS.md: the full evaluation XEX is built; device execution is pending."],
    }
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")

    for item in findings:
        print(f"{item['status'].upper():7} {item['id']}: {item['summary']}")
    print(f"Report: {args.out}")
    print(f"Blockers: {len(blockers)}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
