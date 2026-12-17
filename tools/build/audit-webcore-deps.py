"""Audit upstream WPE WebKit 2.54.0 WebCore/PAL dependencies and host codegen tools for Xbox 360."""
from __future__ import annotations

from collections import Counter
import json
from pathlib import Path
import re
import shutil

ROOT = Path(__file__).resolve().parents[2]
WPE = ROOT / "third_party/wpewebkit/Source"
OUT = ROOT / "out/webcore-audit"


def non_comment_entries(path: Path) -> list[str]:
    entries = []
    for raw in path.read_text(encoding="utf-8", errors="ignore").splitlines():
        line = raw.strip()
        if not line or line.startswith("//") or line.startswith("#"):
            continue
        entries.append(line.split()[0])
    return entries


def main() -> int:
    webcore = WPE / "WebCore"
    pal = webcore / "PAL/pal"
    skia_cmake = WPE / "ThirdParty/skia/CMakeLists.txt"

    wc_sources = non_comment_entries(webcore / "Sources.txt")
    wc_cairo = non_comment_entries(webcore / "platform/SourcesCairo.txt")
    wc_wpe = non_comment_entries(webcore / "SourcesWPE.txt")
    pal_sources = non_comment_entries(pal / "Sources.txt")
    idl_files = sorted(p.relative_to(webcore).as_posix() for p in webcore.rglob("*.idl"))

    dir_counts = Counter(e.split("/")[0] if "/" in e else "<root>" for e in wc_sources)
    skia_text = skia_cmake.read_text(encoding="utf-8", errors="ignore")
    skia_cpps = re.findall(r"[A-Za-z0-9_./-]+\.cpp", skia_text)

    host_tools = {}
    for tool in ("python", "perl", "ruby", "gperf", "bison", "flex", "cmake", "ninja", "node"):
        host_tools[tool] = shutil.which(tool)

    report = {
        "scope": "Stage 2 source-based WebCore/PAL/graphics/codegen dependency audit (no target build).",
        "upstream": {
            "webcoreSourcesTotal": len(wc_sources),
            "webcoreTopLevelBreakdown": dict(dir_counts.most_common()),
            "webcoreIdlCount": len(idl_files),
            "webcoreCairoGlueCount": len(wc_cairo),
            "webcoreWpeLinuxGlueCount": len(wc_wpe),
            "palCoreSourcesCount": len(pal_sources),
            "palOpenSSLAvailable": (pal / "crypto/openssl/CryptoDigestOpenSSL.cpp").is_file(),
            "webcoreOpenSSLAvailable": (webcore / "platform/OpenSSL.cmake").is_file(),
            "skiaVendored": skia_cmake.is_file(),
            "skiaCppCount": len(skia_cpps),
            "skiaAcknowledgesNoBigEndian": "I_ACKNOWLEDGE_SKIA_DOES_NOT_SUPPORT_BIG_ENDIAN" in skia_text,
            "skiaHardcodesGaneshGL": ("SK_GANESH" in skia_text and "SK_GL" in skia_text),
        },
        "recommendedGraphicsBackend": {
            "selected": "USE(CAIRO) + Pixman (scalar C, BE-native) + FreeType + HarfBuzz (amalgamated)",
            "rejected": "USE(SKIA) — 869 C++ TUs, hardcodes SK_GANESH/SK_GL, explicitly unsupported on big-endian",
            "pixelFormatMatch": "CAIRO_FORMAT_ARGB32 on PPC32BE == [A][R][G][B] == Xbox 360 D3DFMT_A8R8G8B8 (zero swizzle)",
            "fontconfigReplacement": "Bundled TTF provider via FT_New_Memory_Face (game:\\fonts\\*.ttf); no Linux Fontconfig/expat",
        },
        "hostTools": host_tools,
        "missingCodegenToolsForStage4": [t for t in ("perl", "ruby", "gperf") if not host_tools[t]],
        "thirdPartyInRepo": sorted(p.name for p in (ROOT / "third_party").iterdir()),
    }

    OUT.mkdir(parents=True, exist_ok=True)
    out_file = OUT / "audit.json"
    out_file.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(f"Wrote {out_file}")
    print(f"WebCore Sources.txt: {len(wc_sources)} | IDLs: {len(idl_files)} | PAL: {len(pal_sources)} | Cairo glue: {len(wc_cairo)}")
    print(f"Skia CPPs: {len(skia_cpps)} | NoBigEndianFlag={report['upstream']['skiaAcknowledgesNoBigEndian']} | GaneshGL={report['upstream']['skiaHardcodesGaneshGL']}")
    print("Missing Stage 4 host codegen tools:", report["missingCodegenToolsForStage4"])
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
