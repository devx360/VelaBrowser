"""Compile Xbox 360 PPC32BE Baseline Loop JIT + hooked LLIntSlowPaths + RWX OSAllocator and update jsc_clean.lib/support.lib."""
from __future__ import annotations

import json
import os
from pathlib import Path
import re
import subprocess

ROOT = Path(__file__).resolve().parents[2]
WPE = ROOT / "third_party/wpewebkit"
JSC = WPE / "Source/JavaScriptCore"
JSC_VM = ROOT / "out/jsc-vm"
DERIVED = ROOT / "out/jsc-smoke-device/derived"
OBJ_DIR = JSC_VM / "obj"
OUT_JIT = ROOT / "out/ppc32-jit"
XDK = Path(os.environ.get("XEDK", r"C:/Program Files (x86)/Microsoft Xbox 360 SDK"))

ENV = os.environ.copy()
ENV["INCLUDE"] = str(XDK / "include/xbox")
ENV["LIB"] = str(XDK / "lib/xbox")


def run(name: str, cmd: list) -> None:
    res = subprocess.run(list(map(str, cmd)), cwd=ROOT, env=ENV, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    text = res.stdout.decode(errors="replace")
    print(f"{name}: {res.returncode}", flush=True)
    if res.returncode != 0:
        print(text[-6000:], flush=True)
        raise SystemExit(res.returncode)


def stage_llint_slowpaths_hook() -> Path:
    src = JSC / "llint/LLIntSlowPaths.cpp"
    orig = src.read_text(encoding="utf-8")
    anchor = (
        "#else // ENABLE(JIT)\n"
        "    UNUSED_PARAM(pc);\n"
        "    codeBlock->dontJITAnytimeSoon();\n"
        "    LLINT_RETURN_TWO(0, 0);\n"
        "#endif // ENABLE(JIT)"
    )
    if orig.count(anchor) != 1:
        raise RuntimeError(f"Expected 1 loop_osr #else anchor in LLIntSlowPaths.cpp, found {orig.count(anchor)}")

    hook = (
        "#elif OS(XBOX360)\n"
        "    uint32_t nextPcOffset = xc_ppc32_jit_try_loop_osr(callFrame, pc);\n"
        "    uint32_t opSize = static_cast<uint32_t>(pc->size());\n"
        "    if (nextPcOffset >= opSize && nextPcOffset > 0) {\n"
        "        *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(callFrame) + 24) = nextPcOffset - opSize;\n"
        "        const_cast<BaselineExecutionCounter&>(codeBlock->llintExecuteCounter()).setNewThreshold(32, codeBlock);\n"
        "        LLINT_RETURN_TWO(0, 0);\n"
        "    }\n"
        "    codeBlock->dontJITAnytimeSoon();\n"
        "    LLINT_RETURN_TWO(0, 0);\n"
        "#else // ENABLE(JIT)\n"
        "    UNUSED_PARAM(pc);\n"
        "    codeBlock->dontJITAnytimeSoon();\n"
        "    LLINT_RETURN_TWO(0, 0);\n"
        "#endif // ENABLE(JIT)"
    )
    edited = 'extern "C" uint32_t xc_ppc32_jit_try_loop_osr(void* callFrame, const void* pc);\n' + orig.replace(anchor, hook, 1)
    staged = OUT_JIT / "xbox-LLIntSlowPaths.cpp"
    if not staged.exists() or staged.read_text(encoding="utf-8") != edited:
        staged.write_text(edited, encoding="utf-8")
    return staged


def update_lib(lib_path: Path, remove_substr: str, add_objs: list[Path]) -> None:
    members = subprocess.check_output(
        [str(XDK / "bin/win32/lib.exe"), "/NOLOGO", "/LIST", str(lib_path)],
        cwd=ROOT, env=ENV, text=True, errors="replace",
    ).splitlines()
    hits = [m.strip() for m in members if remove_substr.lower() in m.lower()]
    tmp = OUT_JIT / (lib_path.stem + "_tmp.lib")
    cur = lib_path
    if hits:
        removes = [f"/REMOVE:{h}" for h in hits]
        run(f"strip-{lib_path.stem}-{remove_substr}", [XDK / "bin/win32/lib.exe", "/NOLOGO", f"/OUT:{tmp}", lib_path, *removes])
        cur = tmp
    run(f"add-{lib_path.stem}", [XDK / "bin/win32/lib.exe", "/NOLOGO", f"/OUT:{lib_path}", cur, *add_objs])
    tmp.unlink(missing_ok=True)


def remap_path(s: str) -> str:
    pairs = [
        (r"C:\Users\dev\Desktop\XenoWebKit\xenowebkit", str(ROOT)),
        (r"C:/Users/dev/Desktop/XenoWebKit/xenowebkit", ROOT.as_posix()),
        (r"D:\xenochromium-toolchain", str(ROOT / "toolchain")),
        (r"D:/xenochromium-toolchain", (ROOT / "toolchain").as_posix()),
    ]
    out = s
    for old, new in pairs:
        out = re.sub(re.escape(old), lambda _: new, out, flags=re.IGNORECASE)
    return out


def main() -> int:
    OUT_JIT.mkdir(parents=True, exist_ok=True)
    OBJ_DIR.mkdir(parents=True, exist_ok=True)

    # Reuse exact JSC Clang flags from out/jsc-smoke-device/logs
    candidates = [ROOT / ("out/jsc-smoke-device/logs/" + n + ".command.json") for n in ("cloop", "offsets")]
    candidates = [p for p in candidates if p.is_file()]
    cmd_json = max(candidates, key=lambda p: p.stat().st_mtime_ns)
    flags = [remap_path(a) for a in json.loads(cmd_json.read_text(encoding="utf-8"))]
    flags = flags[:flags.index("-c")]

    # Build augmented VFS that adds our LLIntSlowPaths.cpp OSR hook on top of jsc-headers-vfs.json
    base_vfs = json.loads(remap_path((JSC_VM / "jsc-headers-vfs.json").read_text(encoding="utf-8")))
    staged_llint = stage_llint_slowpaths_hook()
    base_vfs["roots"].append({
        "type": "file",
        "name": (JSC / "llint/LLIntSlowPaths.cpp").as_posix(),
        "external-contents": staged_llint.as_posix(),
        "use-external-name": False,
    })
    jit_vfs = OUT_JIT / "ppc32-jit-vfs.json"
    jit_vfs.write_text(json.dumps(base_vfs, indent=2), encoding="utf-8")

    # Add JSC include paths + VFS + -O2
    extra = [
        "-O2",
        "-ivfsoverlay", str(jit_vfs),
        "-I" + str(ROOT / "platform/xbox360/jit"),
        "-I" + str(ROOT / "platform/xbox360/runtime"),
        "-I" + str(DERIVED),
        "-I" + str(DERIVED / "include"),
        "-I" + str(DERIVED / "include/JavaScriptCore"),
        "-I" + str(JSC),
        "-I" + str(JSC / "llint"),
        "-I" + str(JSC / "runtime"),
        "-I" + str(JSC / "bytecode"),
        "-I" + str(JSC / "interpreter"),
        "-I" + str(JSC / "jit"),
        "-I" + str(JSC / "heap"),
        "-I" + str(JSC / "assembler"),
        "-Wno-everything",
    ]
    # Remove any old -O0 from base flags
    clean_flags = [f for f in flags if f not in ("-O0", "-O1")]

    jit_obj = OBJ_DIR / "Xbox__ppc32_jit.obj"
    llint_obj = OBJ_DIR / "unified-sources__UnifiedSource-llint-1.obj"
    osalloc_obj = OBJ_DIR / "Xbox__os_allocator_xbox360.obj"

    run("clang-xbox_ppc32_jit", [
        *clean_flags, *extra,
        "-c", ROOT / "platform/xbox360/jit/xbox_ppc32_jit.cpp",
        "-o", jit_obj,
    ])
    run("clang-UnifiedSource-llint-1", [
        *clean_flags, *extra,
        "-c", DERIVED / "unified-sources/UnifiedSource-llint-1.cpp",
        "-o", llint_obj,
    ])
    run("clang-os_allocator_xbox360", [
        *clean_flags, *extra,
        "-c", ROOT / "platform/xbox360/webkit/os_allocator_xbox360.cpp",
        "-o", osalloc_obj,
    ])

    jsc_clean = ROOT / "out/webcore-dom-jsc/jsc_clean.lib"
    support_lib = ROOT / "out/jsc-evaluation-device/support.lib"

    # Update jsc_clean.lib: replace UnifiedSource-llint-1.obj & Xbox__ppc32_jit.obj
    update_lib(jsc_clean, "UnifiedSource-llint-1.obj", [llint_obj])
    update_lib(jsc_clean, "Xbox__ppc32_jit.obj", [jit_obj])
    update_lib(support_lib, "Xbox__os_allocator_xbox360.obj", [osalloc_obj])

    print("PPC32BE JIT integrated into jsc_clean.lib and support.lib!", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
