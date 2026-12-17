"""Generate WebCore JS builtins and DOM IDL bindings (JS*.h/.cpp) into out/webcore-build/derived/."""
from __future__ import annotations

import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
WPE = ROOT / "third_party/wpewebkit/Source"
WC = WPE / "WebCore"
JSC = WPE / "JavaScriptCore"
OUT = ROOT / "out/webcore-build/derived"


def find_tool(name: str, fallback: str) -> str:
    return shutil.which(name) or (fallback if Path(fallback).is_file() else "")


PERL = find_tool("perl", r"C:\Strawberry\perl\bin\perl.exe")
CLANG = str(Path(os.environ.get("XC_TOOLCHAIN", str(ROOT / "toolchain/build-msvc-clean/bin"))) / "clang.exe")

ENV = os.environ.copy()
ENV["PATH"] = os.pathsep.join([str(Path(PERL).parent), str(Path(CLANG).parent), ENV.get("PATH", "")])
ENV["CC"] = CLANG

_active_enables = (ROOT / "out/webcore-build/active-enable-defines.txt").read_text(encoding="utf-8").split() if (ROOT / "out/webcore-build/active-enable-defines.txt").is_file() else []
FEATURE_DEFINES_JS = " ".join([
    "LANGUAGE_JAVASCRIPT",
    *(f"{d}=1" for d in _active_enables),
    "USE_CAIRO=1", "USE_FREETYPE=1", "USE_HARFBUZZ=1", "USE_OPENSSL=1",
])


def extract_all(cm: str, var_names: tuple[str, ...], suffix: str) -> list[str]:
    seen: set[str] = set()
    items: list[str] = []
    for var_name in var_names:
        for m in re.finditer(r"(?:set|list\s*\(\s*APPEND)\s*\(?\s*" + re.escape(var_name) + r"\s+(.*?)\)", cm, re.S):
            for tok in m.group(1).split():
                tok = tok.replace("${WEBCORE_DIR}/", "")
                if tok.endswith(suffix) and "$" not in tok and tok not in seen:
                    seen.add(tok)
                    items.append(tok)
    return items


def main() -> int:
    OUT.mkdir(parents=True, exist_ok=True)
    cm = (WC / "CMakeLists.txt").read_text(encoding="utf-8", errors="ignore")

    # 1. WebCore JS Builtins
    builtins = [WC / p.replace("${WEBCORE_DIR}/", "") for p in extract_all(cm, ("WebCore_BUILTINS_SOURCES",), ".js")]
    gen_builtins = JSC / "Scripts/generate-js-builtins.py"
    print(f"Generating WebCore JS builtins ({len(builtins)} .js files)...", flush=True)
    for b in builtins:
        subprocess.run([sys.executable, str(gen_builtins), "--framework", "WebCore",
                        "--output-directory", str(OUT), str(b)], cwd=OUT, env=ENV, check=True)
    subprocess.run([sys.executable, str(gen_builtins), "--wrappers-only", "--framework", "WebCore",
                    "--output-directory", str(OUT), *[str(b) for b in builtins]], cwd=OUT, env=ENV, check=True)
    print("OK   [WebCoreJSBuiltins]", flush=True)

    # 2. WebCore IDL Bindings (skip disabled WebGPU & test-only IDLs)
    skip_prefixes = ("testing/",)
    idl_files = [f for f in extract_all(cm, ("WebCore_NON_SVG_IDL_FILES", "WebCore_SVG_IDL_FILES", "WebCore_IDL_FILES"), ".idl")
                 if not f.startswith(skip_prefixes)]
    supp_files = [f for f in extract_all(cm, ("WebCore_SUPPLEMENTAL_IDL_FILES",), ".idl")
                  if not f.startswith(skip_prefixes)]

    def resolve_idl(rel: str) -> str:
        rel = rel.replace("${WEBCORE_DIR}/", "")
        p = WC / rel
        if p.is_file():
            return p.as_posix()
        p2 = OUT / Path(rel).name
        return p2.as_posix()

    abs_idls = [resolve_idl(f) for f in idl_files]
    abs_supp = [resolve_idl(f) for f in supp_files]
    all_idls = abs_idls + abs_supp

    idl_list = OUT / "idl_files_WebCoreBindings.tmp"
    pp_list = OUT / "pp_idl_files_WebCoreBindings.tmp"
    inc_list = OUT / "included_idl_files_WebCoreBindings.tmp"
    idl_list.write_text("\n".join(all_idls) + "\n", encoding="utf-8")
    pp_list.write_text("\n".join(all_idls) + "\n", encoding="utf-8")
    inc_list.write_text("\n".join(all_idls) + "\n", encoding="utf-8")

    # Note: --defines is passed as a single string argument
    cmd = [
        PERL, str(WC / "bindings/scripts/generate-bindings-all.pl"),
        "--defines", FEATURE_DEFINES_JS,
        "--generator", "JS",
        "--outputDir", str(OUT),
        "--idlFilesList", str(idl_list),
        "--idlFileNamesList", str(inc_list),
        "--ppIDLFilesList", str(pp_list),
        "--idlAttributesFile", str(WC / "bindings/scripts/IDLAttributes.json"),
        "--supplementalDependencyFile", str(OUT / "supplemental_dependency.tmp"),
        "--ignoreStandaloneConstructorAttributes",
        "--numOfJobs", str(min(4, os.cpu_count() or 2)),
    ]
    pp_extra = [
        "--isoSubspacesHeaderFile", str(OUT / "DOMIsoSubspaces.h"),
        "--clientISOSubspacesHeaderFile", str(OUT / "DOMClientIsoSubspaces.h"),
        "--constructorsHeaderFile", str(OUT / "DOMConstructors.h"),
        "--windowConstructorsFile", str(OUT / "DOMWindowConstructors.idl"),
        "--workerGlobalScopeConstructorsFile", str(OUT / "WorkerGlobalScopeConstructors.idl"),
        "--shadowRealmGlobalScopeConstructorsFile", str(OUT / "ShadowRealmGlobalScopeConstructors.idl"),
        "--dedicatedWorkerGlobalScopeConstructorsFile", str(OUT / "DedicatedWorkerGlobalScopeConstructors.idl"),
        "--serviceWorkerGlobalScopeConstructorsFile", str(OUT / "ServiceWorkerGlobalScopeConstructors.idl"),
        "--sharedWorkerGlobalScopeConstructorsFile", str(OUT / "SharedWorkerGlobalScopeConstructors.idl"),
        "--workletGlobalScopeConstructorsFile", str(OUT / "WorkletGlobalScopeConstructors.idl"),
        "--paintWorkletGlobalScopeConstructorsFile", str(OUT / "PaintWorkletGlobalScopeConstructors.idl"),
        "--audioWorkletGlobalScopeConstructorsFile", str(OUT / "AudioWorkletGlobalScopeConstructors.idl"),
    ]
    for item in pp_extra:
        cmd.extend(["--ppExtraArgs", item])
    print(f"Generating WebCore IDL bindings ({len(all_idls)} IDLs)...", flush=True)
    res = subprocess.run(cmd, cwd=WC, env=ENV, capture_output=True, text=True)
    if res.returncode != 0:
        print("FAIL [WebCoreBindings] exit=", res.returncode)
        print(res.stdout[-4000:])
        print(res.stderr[-4000:])
        return res.returncode

    js_cpp = list(OUT.glob("JS*.cpp"))
    js_h = list(OUT.glob("JS*.h"))
    print(f"OK   [WebCoreBindings] generated {len(js_cpp)} JS*.cpp and {len(js_h)} JS*.h files", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
