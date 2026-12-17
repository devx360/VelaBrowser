"""Run upstream WPE WebKit 2.54.0 WebCore derived-source generators for Xbox 360."""
from __future__ import annotations

import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
WPE = ROOT / "third_party/wpewebkit/Source"
WC = WPE / "WebCore"
JSC = WPE / "JavaScriptCore"
WTF = WPE / "WTF"
OUT = ROOT / "out/webcore-build/derived"


def find_tool(name: str, fallback: str) -> str:
    found = shutil.which(name)
    if found:
        return found
    if Path(fallback).is_file():
        return fallback
    raise SystemExit(f"Missing required host tool '{name}' (checked PATH and {fallback})")


PERL = find_tool("perl", r"C:\Strawberry\perl\bin\perl.exe")
RUBY = find_tool("ruby", r"C:\Ruby34-x64\bin\ruby.exe")
GPERF = find_tool("gperf", r"C:\Program Files (x86)\GnuWin32\bin\gperf.exe")
CLANG = str(Path(os.environ.get("XC_TOOLCHAIN", str(ROOT / "toolchain/build-msvc-clean/bin"))) / "clang.exe")

ENV = os.environ.copy()
ENV["PATH"] = os.pathsep.join([
    str(Path(PERL).parent),
    str(Path(RUBY).parent),
    str(Path(GPERF).parent),
    str(Path(CLANG).parent),
    ENV.get("PATH", ""),
])
# WebCore Perl preprocessor.pm uses CC for C-preprocessing .in/.css/.idl files.
ENV["CC"] = CLANG

# Minimal Stage 4 Xbox 360 feature defines (no video/WebGL/WebRTC/GStreamer/Skia/Linux)
FEATURE_DEFINES = " ".join([
    "ENABLE_C_LOOP=1",
    "ENABLE_JIT=0",
    "ENABLE_WEBASSEMBLY=0",
    "ENABLE_VIDEO=0",
    "ENABLE_WEB_AUDIO=0",
    "ENABLE_MEDIA_SOURCE=0",
    "ENABLE_ENCRYPTED_MEDIA=0",
    "ENABLE_WEBGL=0",
    "ENABLE_WEBGPU=0",
    "ENABLE_WEBXR=0",
    "ENABLE_WEB_RTC=0",
    "ENABLE_MEDIA_STREAM=0",
    "ENABLE_MATHML=0",
    "ENABLE_XSLT=0",
    "ENABLE_INDEXED_DATABASE=0",
    "ENABLE_SERVICE_WORKER=0",
    "ENABLE_CONTENT_EXTENSIONS=0",
    "ENABLE_INSPECTOR_UI=0",
    "ENABLE_GAMEPAD=0",
    "USE_CAIRO=1",
    "USE_FREETYPE=1",
    "USE_HARFBUZZ=1",
    "USE_SKIA=0",
    "USE_OPENSSL=1",
])


def run(name: str, cmd: list, cwd: Path | None = None) -> None:
    argv = [str(a) for a in cmd]
    res = subprocess.run(argv, cwd=cwd or OUT, env=ENV, capture_output=True, text=True)
    if res.returncode != 0:
        print(f"FAIL [{name}] exit={res.returncode}")
        print("CMD:", " ".join(argv))
        print(res.stdout[-4000:])
        print(res.stderr[-4000:])
        raise SystemExit(res.returncode)
    print(f"OK   [{name}]", flush=True)


def main() -> int:
    OUT.mkdir(parents=True, exist_ok=True)

    # 1. HTML entity table
    run("HTMLEntityTable", [
        sys.executable, WC / "html/parser/create-html-entity-table",
        "-o", OUT / "HTMLEntityTable.cpp", WC / "html/parser/HTMLEntityNames.in",
    ])

    # 2. HTTP header names
    run("HTTPHeaderNames", [
        sys.executable, WC / "platform/network/create-http-header-name-table",
        WC / "platform/network/HTTPHeaderNames.in", GPERF,
    ])

    # 3. ColorData hash table
    run("ColorData", [
        PERL, WC / "make-hash-tools.pl", OUT, WC / "platform/ColorData.gperf", GPERF,
    ])

    # 4. CSSProperties.json + process-css-properties.py
    shutil.copy2(WC / "css/CSSProperties.json", OUT / "CSSProperties.json")
    run("CSSProperties", [
        sys.executable, WC / "css/scripts/process-css-properties.py",
        "--defines", FEATURE_DEFINES,
        "--gperf-executable", GPERF,
    ])

    # 5. CSSValueKeywords.in (+ SVGCSSValueKeywords.in) + process-css-values.py
    combined_kw = (WC / "css/CSSValueKeywords.in").read_text(encoding="utf-8") + "\n" + (WC / "css/SVGCSSValueKeywords.in").read_text(encoding="utf-8")
    (OUT / "CSSValueKeywords.in").write_text(combined_kw, encoding="utf-8")
    run("CSSValueKeywords", [
        sys.executable, WC / "css/scripts/process-css-values.py",
        "--defines", FEATURE_DEFINES,
        "--gperf-executable", GPERF,
    ])

    # 6. CSSPseudoSelectors.json + process-css-pseudo-selectors.py
    shutil.copy2(WC / "css/CSSPseudoSelectors.json", OUT / "CSSPseudoSelectors.json")
    run("CSSPseudoSelectors", [
        sys.executable, WC / "css/scripts/process-css-pseudo-selectors.py",
        "--defines", FEATURE_DEFINES,
        "--gperf-executable", GPERF,
    ])

    # 7. UserAgentStyleSheets (complete upstream list from WebCore/CMakeLists.txt)
    ua_sheets = [
        WC / "css/counterStyles.css",
        WC / "css/fullscreen.css",
        WC / "css/horizontalFormControls.css",
        WC / "css/html.css",
        WC / "css/htmlSwitchControl.css",
        WC / "css/mathml.css",
        WC / "css/mathmlCoreExtras.css",
        WC / "css/mathmlCoreMathvariant.css",
        WC / "css/mathmlFontSizeMath.css",
        WC / "css/mathmlLegacyFontSizeMath.css",
        WC / "css/popover.css",
        WC / "css/quirks.css",
        WC / "css/svg.css",
        WC / "css/viewTransitions.css",
        WC / "html/shadow/attachmentElementShadow.css",
        WC / "html/shadow/detailsElementShadow.css",
        WC / "html/shadow/imageOverlay.css",
        WC / "html/shadow/meterElementShadow.css",
    ]
    ua_sheets = [p for p in ua_sheets if p.is_file()]
    run("UserAgentStyleSheets", [
        PERL, WC / "css/make-css-file-arrays.pl",
        "--defines", FEATURE_DEFINES,
        OUT / "UserAgentStyleSheets.h",
        OUT / "UserAgentStyleSheetsData.cpp",
        *ua_sheets,
    ])

    # 8. Settings.h / Settings.cpp (Ruby)
    unified_prefs = WTF / "Scripts/Preferences/UnifiedWebPreferences.yaml"
    settings_templates = [
        WC / "Scripts/SettingsTemplates/Settings.h.erb",
        WC / "Scripts/SettingsTemplates/Settings.cpp.erb",
        WC / "Scripts/SettingsTemplates/InternalSettingsGenerated.h.erb",
        WC / "Scripts/SettingsTemplates/InternalSettingsGenerated.cpp.erb",
        WC / "Scripts/SettingsTemplates/InternalSettingsGenerated.idl.erb",
    ]
    cmd = [RUBY, WC / "Scripts/GenerateSettings.rb", "--outputDir", OUT]
    for t in settings_templates:
        cmd.extend(["--template", t])
    cmd.extend([unified_prefs, WC / "page/Settings.yaml"])
    run("Settings", cmd)

    # 9. DOMJITAbstractHeapRepository.h (Ruby)
    run("DOMJITAbstractHeap", [
        RUBY, WC / "domjit/generate-abstract-heap.rb",
        WC / "domjit/DOMJITAbstractHeapRepository.yaml",
        OUT / "DOMJITAbstractHeapRepository.h",
    ])

    # 10. ProcessSyncData & LogMessages
    run("DocumentSyncData", [
        sys.executable, WC / "Scripts/generate-process-sync-data.py",
        "Document", WC / "page/DocumentSyncData.in", OUT,
    ])
    run("FrameTreeSyncData", [
        sys.executable, WC / "Scripts/generate-process-sync-data.py",
        "FrameTree", WC / "page/FrameTreeSyncData.in", OUT,
    ])
    run("WebCoreLogDefinitions", [
        sys.executable, WC / "Scripts/generate-log-declarations.py",
        WC / "platform/LogMessages.in",
        OUT / "WebCoreLogDefinitions.h",
        OUT / "WebCoreVirtualLogClientDeclarations.h",
    ])

    # 11. Font family names, Event names & factories
    run("WebKitFontFamilyNames", [
        PERL, WC / "dom/make_names.pl", "--outputDir", OUT,
        "--fonts", WC / "css/WebKitFontFamilyNames.in",
    ])
    run("EventNames", [
        sys.executable, WC / "dom/make-event-names.py",
        "--event-names", WC / "dom/EventNames.json",
    ])
    run("EventFactory", [
        PERL, WC / "dom/make_event_factory.pl",
        "--input", WC / "dom/EventInterfaces.in", "--outputDir", OUT,
    ])
    run("EventTargetFactory", [
        PERL, WC / "dom/make_event_factory.pl",
        "--input", WC / "dom/EventTargetFactory.in", "--outputDir", OUT,
    ])

    # 12. DOM Names (HTML, MathML, SVG, XLink, XMLNS, XML, NodeName enum)
    run("HTMLNames", [
        PERL, WC / "dom/make_names.pl", "--outputDir", OUT,
        "--attrs", WC / "html/HTMLAttributeNames.in",
        "--elements", WC / "html/HTMLTagNames.in",
        "--factory", "--wrapperFactory",
    ])
    run("MathMLNames", [
        PERL, WC / "dom/make_names.pl", "--outputDir", OUT,
        "--attrs", WC / "mathml/mathattrs.in",
        "--elements", WC / "mathml/mathtags.in",
        "--factory", "--wrapperFactory",
    ])
    run("SVGNames", [
        PERL, WC / "dom/make_names.pl", "--outputDir", OUT,
        "--attrs", WC / "svg/svgattrs.in",
        "--elements", WC / "svg/svgtags.in",
        "--factory", "--wrapperFactory",
    ])
    for ns, attrs in (
        ("XLink", WC / "svg/xlinkattrs.in"),
        ("XMLNS", WC / "xml/xmlnsattrs.in"),
        ("XML", WC / "xml/xmlattrs.in"),
    ):
        run(ns + "Names", [
            PERL, WC / "dom/make_names.pl", "--outputDir", OUT, "--attrs", attrs,
        ])
    for enum_name in ("NodeName", "TagName", "Namespace"):
        run(enum_name + "Enum", [
            PERL, WC / "dom/make_names.pl", "--outputDir", OUT,
            "--enum", enum_name,
            "--elements", WC / "html/HTMLTagNames.in",
            "--elements", WC / "svg/svgtags.in",
            "--elements", WC / "mathml/mathtags.in",
            "--attrs", WC / "html/HTMLAttributeNames.in",
            "--attrs", WC / "mathml/mathattrs.in",
            "--attrs", WC / "svg/svgattrs.in",
            "--attrs", WC / "svg/xlinkattrs.in",
            "--attrs", WC / "xml/xmlattrs.in",
            "--attrs", WC / "xml/xmlnsattrs.in",
        ])

    generated = list(OUT.glob("*"))
    print(f"\nSUCCESS: Generated {len(generated)} WebCore derived files in {OUT}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
