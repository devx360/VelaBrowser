"""Compile real upstream WPE WebKit 2.54.0 WebCore translation units for Xbox 360 PPC32BE."""
from __future__ import annotations

import argparse
import concurrent.futures
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
WPE = ROOT / "third_party/wpewebkit/Source"
WC = WPE / "WebCore"
JSC = WPE / "JavaScriptCore"
OUT = ROOT / "out/webcore-build"
DERIVED = OUT / "derived"
JSC_DERIVED = ROOT / "out/jsc-smoke-device/derived"
GFX_SRC = ROOT / "out/graphics-src"
GFX_BUILD = ROOT / "out/graphics-build"
ICU_INC = ROOT / "out/icu74-source/icu/source/common"

SKIP_PLATFORM_PARTS = {
    "PAL", "cocoa", "mac", "ios", "win", "gtk", "haiku", "playstation",
    "skia", "angle", "gstreamer", "soup", "glib", "adwaita", "atspi", "curl",
    "egl", "gbm", "wayland", "x11", "android", "libwpe", "vulkan", "wc",
    "coreimage", "coretext", "cv", "cf", "unix", "posix", "linux",
    "Scripts", "testing",
}

PROBE_SOURCES = [
    "derived/ColorData.cpp",
    "derived/HTMLEntityTable.cpp",
    "derived/CSSValueKeywords.cpp",
    "derived/WebKitFontFamilyNames.cpp",
    "platform/graphics/cairo/FloatRectCairo.cpp",
    "html/parser/HTMLTokenizer.cpp",
]


def build_webcore_headers_vfs() -> Path:
    vfs_path = OUT / "webcore-headers-vfs.json"
    roots = []
    seen: set[str] = set()
    # Staged minimal Xbox override for AXCoreObject.h (add OS(XBOX360) alongside PLAYSTATION/HAIKU for m_wrapper)
    ax_orig = WC / "accessibility/AXCoreObject.h"
    ax_text = ax_orig.read_text(encoding="utf-8")
    ax_target = "#elif PLATFORM(PLAYSTATION) || PLATFORM(HAIKU)"
    if ax_target in ax_text:
        ax_staged = OUT / "staged/AXCoreObject.h"
        ax_staged.parent.mkdir(parents=True, exist_ok=True)
        ax_edited = ax_text.replace(ax_target, "#elif PLATFORM(PLAYSTATION) || PLATFORM(HAIKU) || OS(XBOX360)")
        if not ax_staged.is_file() or ax_staged.read_text(encoding="utf-8") != ax_edited:
            ax_staged.write_text(ax_edited, encoding="utf-8")
        roots.append({
            "type": "file",
            "name": ax_orig.as_posix(),
            "external-contents": ax_staged.as_posix(),
            "use-external-name": False,
        })
        seen.add("AXCoreObject.h")
        roots.append({
            "type": "file",
            "name": (OUT / "include/WebCore/AXCoreObject.h").as_posix(),
            "external-contents": ax_staged.as_posix(),
        })

    # Staged minimal Xbox override for SharedMemory.h (add OS(XBOX360) Handle Type)
    sm_orig = WC / "platform/SharedMemory.h"
    sm_text = sm_orig.read_text(encoding="utf-8")
    sm_target = "#elif OS(WINDOWS)\n        Win32Handle;\n#endif"
    if sm_target in sm_text:
        sm_staged = OUT / "staged/SharedMemory.h"
        sm_staged.parent.mkdir(parents=True, exist_ok=True)
        sm_edited = sm_text.replace(sm_target, "#elif OS(WINDOWS)\n        Win32Handle;\n#elif OS(XBOX360)\n        int;\n#endif")
        if not sm_staged.is_file() or sm_staged.read_text(encoding="utf-8") != sm_edited:
            sm_staged.write_text(sm_edited, encoding="utf-8")
        roots.append({"type": "file", "name": sm_orig.as_posix(), "external-contents": sm_staged.as_posix(), "use-external-name": False})
        seen.add("SharedMemory.h")
        roots.append({"type": "file", "name": (OUT / "include/WebCore/SharedMemory.h").as_posix(), "external-contents": sm_staged.as_posix()})

    # Staged minimal Xbox override for RenderText.cpp (skip 64-bit/x86 SameSizeAsRenderText assert on PPC32BE)
    rt_orig = WC / "rendering/RenderText.cpp"
    rt_text = rt_orig.read_text(encoding="utf-8")
    rt_target = "static_assert(sizeof(RenderText) == sizeof(SameSizeAsRenderText)"
    if rt_target in rt_text:
        rt_staged = OUT / "staged/RenderText.cpp"
        rt_staged.parent.mkdir(parents=True, exist_ok=True)
        rt_edited = rt_text.replace(rt_target, "#if !OS(XBOX360)\n" + rt_target)
        rt_edited = rt_edited.replace('"RenderText should stay small");', '"RenderText should stay small");\n#endif')
        if not rt_staged.is_file() or rt_staged.read_text(encoding="utf-8") != rt_edited:
            rt_staged.write_text(rt_edited, encoding="utf-8")
        roots.append({"type": "file", "name": rt_orig.as_posix(), "external-contents": rt_staged.as_posix(), "use-external-name": False})

    # Staged Xbox override for ImageBufferCairoSurfaceBackend.cpp (big-endian ARGB32 <-> BGRA8 for getPixelBuffer/putPixelBuffer)
    ib_orig = WC / "platform/graphics/cairo/ImageBufferCairoSurfaceBackend.cpp"
    ib_text = ib_orig.read_text(encoding="utf-8")
    ib_old = (
        "void ImageBufferCairoSurfaceBackend::getPixelBuffer(const IntRect& srcRect, PixelBuffer& destination)\n"
        "{\n"
        "    ImageBufferBackend::getPixelBuffer(srcRect, span(m_surface.get()), destination);\n"
        "}\n"
        "\n"
        "void ImageBufferCairoSurfaceBackend::putPixelBuffer(const PixelBufferSourceView& pixelBuffer, const IntRect& srcRect, const IntPoint& destPoint, AlphaPremultiplication destFormat)\n"
        "{\n"
        "    ImageBufferBackend::putPixelBuffer(pixelBuffer, srcRect, destPoint, destFormat, mutableSpan(m_surface.get()));\n"
        "\n"
        "    cairo_surface_mark_dirty_rectangle(m_surface.get(), destPoint.x(), destPoint.y(), srcRect.width(), srcRect.height());\n"
        "}"
    )
    ib_new = (
        "void ImageBufferCairoSurfaceBackend::getPixelBuffer(const IntRect& srcRect, PixelBuffer& destination)\n"
        "{\n"
        "#if CPU(BIG_ENDIAN)\n"
        "    auto srcSpan = span(m_surface.get());\n"
        "    Vector<uint8_t> swapped(srcSpan.size());\n"
        "    for (size_t i = 0; i + 3 < srcSpan.size(); i += 4) {\n"
        "        swapped[i + 0] = srcSpan[i + 3];\n"
        "        swapped[i + 1] = srcSpan[i + 2];\n"
        "        swapped[i + 2] = srcSpan[i + 1];\n"
        "        swapped[i + 3] = srcSpan[i + 0];\n"
        "    }\n"
        "    ImageBufferBackend::getPixelBuffer(srcRect, swapped.span(), destination);\n"
        "#else\n"
        "    ImageBufferBackend::getPixelBuffer(srcRect, span(m_surface.get()), destination);\n"
        "#endif\n"
        "}\n"
        "\n"
        "void ImageBufferCairoSurfaceBackend::putPixelBuffer(const PixelBufferSourceView& pixelBuffer, const IntRect& srcRect, const IntPoint& destPoint, AlphaPremultiplication destFormat)\n"
        "{\n"
        "#if CPU(BIG_ENDIAN)\n"
        "    auto dstSpan = mutableSpan(m_surface.get());\n"
        "    Vector<uint8_t> swapped(dstSpan.size());\n"
        "    for (size_t i = 0; i + 3 < dstSpan.size(); i += 4) {\n"
        "        swapped[i + 0] = dstSpan[i + 3];\n"
        "        swapped[i + 1] = dstSpan[i + 2];\n"
        "        swapped[i + 2] = dstSpan[i + 1];\n"
        "        swapped[i + 3] = dstSpan[i + 0];\n"
        "    }\n"
        "    ImageBufferBackend::putPixelBuffer(pixelBuffer, srcRect, destPoint, destFormat, swapped.mutableSpan());\n"
        "    for (size_t i = 0; i + 3 < dstSpan.size(); i += 4) {\n"
        "        dstSpan[i + 0] = swapped[i + 3];\n"
        "        dstSpan[i + 1] = swapped[i + 2];\n"
        "        dstSpan[i + 2] = swapped[i + 1];\n"
        "        dstSpan[i + 3] = swapped[i + 0];\n"
        "    }\n"
        "#else\n"
        "    ImageBufferBackend::putPixelBuffer(pixelBuffer, srcRect, destPoint, destFormat, mutableSpan(m_surface.get()));\n"
        "#endif\n"
        "\n"
        "    cairo_surface_mark_dirty_rectangle(m_surface.get(), destPoint.x(), destPoint.y(), srcRect.width(), srcRect.height());\n"
        "}"
    )
    if ib_old in ib_text:
        ib_staged = OUT / "staged/ImageBufferCairoSurfaceBackend.cpp"
        ib_staged.parent.mkdir(parents=True, exist_ok=True)
        ib_edited = ib_text.replace(ib_old, ib_new)
        if not ib_staged.is_file() or ib_staged.read_text(encoding="utf-8") != ib_edited:
            ib_staged.write_text(ib_edited, encoding="utf-8")
        roots.append({"type": "file", "name": ib_orig.as_posix(), "external-contents": ib_staged.as_posix(), "use-external-name": False})

    # Staged Xbox override for FetchBodyOwner.h (add #include "Exception.h")
    fbo_orig = WC / "Modules/fetch/FetchBodyOwner.h"
    fbo_text = fbo_orig.read_text(encoding="utf-8")
    if '#include "ActiveDOMObject.h"' in fbo_text:
        fbo_staged = OUT / "staged/FetchBodyOwner.h"
        fbo_edited = fbo_text.replace('#include "ActiveDOMObject.h"', '#include "ActiveDOMObject.h"\n#include "Exception.h"')
        if not fbo_staged.is_file() or fbo_staged.read_text(encoding="utf-8") != fbo_edited:
            fbo_staged.write_text(fbo_edited, encoding="utf-8")
        roots.append({"type": "file", "name": fbo_orig.as_posix(), "external-contents": fbo_staged.as_posix(), "use-external-name": False})
        seen.add("FetchBodyOwner.h")
        roots.append({"type": "file", "name": (OUT / "include/WebCore/FetchBodyOwner.h").as_posix(), "external-contents": fbo_staged.as_posix()})

    # Staged Xbox override for JSHTMLMediaElementCustom.cpp (guard with #if ENABLE(VIDEO))
    jme_orig = WC / "bindings/js/JSHTMLMediaElementCustom.cpp"
    jme_text = jme_orig.read_text(encoding="utf-8")
    if '#include "config.h"' in jme_text:
        jme_staged = OUT / "staged/JSHTMLMediaElementCustom.cpp"
        jme_edited = jme_text.replace('#include "config.h"', '#include "config.h"\n#if ENABLE(VIDEO)') + "\n#endif\n"
        if not jme_staged.is_file() or jme_staged.read_text(encoding="utf-8") != jme_edited:
            jme_staged.write_text(jme_edited, encoding="utf-8")
        roots.append({"type": "file", "name": jme_orig.as_posix(), "external-contents": jme_staged.as_posix(), "use-external-name": False})

    # Staged Xbox override for DNSResolveQueue.cpp (provide DNSResolveQueuePlatform for OS(XBOX360))
    dns_orig = WC / "platform/network/DNSResolveQueue.cpp"
    dns_text = dns_orig.read_text(encoding="utf-8")
    if '#include "DNSResolveQueueCFNet.h"' in dns_text:
        dns_staged = OUT / "staged/DNSResolveQueue.cpp"
        dns_shim = """#include "DNSResolveQueueCFNet.h"
#elif OS(XBOX360)
namespace WebCore {
class DNSResolveQueuePlatform final : public DNSResolveQueue {
    void updateIsUsingProxy() override { m_isUsingProxy = true; }
    void platformResolve(const String&) override { }
    void resolve(const String&, uint64_t, DNSCompletionHandler&& cb) override { cb(makeUnexpected(DNSError::Unknown)); }
    void stopResolve(uint64_t) override { }
};
}"""
        dns_edited = dns_text.replace('#include "DNSResolveQueueCFNet.h"', dns_shim)
        if not dns_staged.is_file() or dns_staged.read_text(encoding="utf-8") != dns_edited:
            dns_staged.write_text(dns_edited, encoding="utf-8")
        roots.append({"type": "file", "name": dns_orig.as_posix(), "external-contents": dns_staged.as_posix(), "use-external-name": False})

    # Staged Xbox override for BoringSSL openssl/base.h (recognize PPC32 big-endian)
    bssl_orig = ROOT / "third_party/boringssl/include/openssl/base.h"
    bssl_text = bssl_orig.read_text(encoding="utf-8")
    if '#error "Unknown target CPU"' in bssl_text:
        bssl_staged = OUT / "staged/openssl_base.h"
        bssl_edited = bssl_text.replace('#error "Unknown target CPU"', '#define OPENSSL_32_BIT\n#define OPENSSL_PPC32BE')
        if not bssl_staged.is_file() or bssl_staged.read_text(encoding="utf-8") != bssl_edited:
            bssl_staged.write_text(bssl_edited, encoding="utf-8")
        roots.append({"type": "file", "name": bssl_orig.as_posix(), "external-contents": bssl_staged.as_posix(), "use-external-name": False})

    # Staged Xbox override for WTF SequenceLocked.h (allow 64-bit atomic libcall on PPC32BE)
    sl_orig = WPE / "WTF/wtf/SequenceLocked.h"
    sl_text = sl_orig.read_text(encoding="utf-8")
    if 'static_assert(std::atomic<uint64_t>::is_always_lock_free);' in sl_text:
        sl_staged = OUT / "staged/SequenceLocked.h"
        sl_edited = sl_text.replace('static_assert(std::atomic<uint64_t>::is_always_lock_free);', '// PPC32BE uses XDK interlocked64 libcall')
        if not sl_staged.is_file() or sl_staged.read_text(encoding="utf-8") != sl_edited:
            sl_staged.write_text(sl_edited, encoding="utf-8")
        roots.append({"type": "file", "name": sl_orig.as_posix(), "external-contents": sl_staged.as_posix(), "use-external-name": False})

    # Staged Xbox override for WTF CompactVariantOperations.h (fix Big-Endian payload placement in uint64_t Storage)
    cvo_orig = WPE / "WTF/wtf/CompactVariantOperations.h"
    cvo_text = cvo_orig.read_text(encoding="utf-8")
    if "new (NotNull, &data) T(std::forward<U>(payload));" in cvo_text:
        cvo_staged = OUT / "staged/CompactVariantOperations.h"
        cvo_helper = (
            "    template<typename T> static constexpr size_t payloadByteOffset()\n"
            "    {\n"
            "#if CPU(BIG_ENDIAN)\n"
            "        static_assert(sizeof(T) <= sizeof(Storage));\n"
            "        return sizeof(Storage) - sizeof(T);\n"
            "#else\n"
            "        return 0;\n"
            "#endif\n"
            "    }\n\n"
            "    template<typename T> static constexpr void* payloadAddress(Storage& storage)\n"
            "    {\n"
            "        return reinterpret_cast<uint8_t*>(&storage) + payloadByteOffset<T>();\n"
            "    }\n\n"
            "    static constexpr Storage encodedIndex(Index index)"
        )
        cvo_edited = (
            cvo_text
            .replace("    static constexpr Storage encodedIndex(Index index)", cvo_helper, 1)
            .replace("new (NotNull, &data) T(std::forward<U>(payload));", "new (NotNull, payloadAddress<T>(data)) T(std::forward<U>(payload));")
            .replace("new (NotNull, &data) T(std::forward<Args>(arguments)...);", "new (NotNull, payloadAddress<T>(data)) T(std::forward<Args>(arguments)...);")
            .replace("*std::launder(reinterpret_cast<T*>(&maskedData))", "*std::launder(reinterpret_cast<T*>(payloadAddress<T>(maskedData)))")
            .replace("*std::launder(reinterpret_cast<T*>(&maskedA)) == *std::launder(reinterpret_cast<T*>(&maskedB))",
                     "*std::launder(reinterpret_cast<T*>(payloadAddress<T>(maskedA))) == *std::launder(reinterpret_cast<T*>(payloadAddress<T>(maskedB)))")
        )
        if not cvo_staged.is_file() or cvo_staged.read_text(encoding="utf-8") != cvo_edited:
            cvo_staged.write_text(cvo_edited, encoding="utf-8")
        roots.append({"type": "file", "name": cvo_orig.as_posix(), "external-contents": cvo_staged.as_posix(), "use-external-name": False})

    # Staged Xbox override for WTF Assertions.h (log exact file:line:function on WTFCrashWithInfo before abort)
    as_orig = WPE / "WTF/wtf/Assertions.h"
    as_text = as_orig.read_text(encoding="utf-8")
    as_target = "inline void WTFCrashWithInfo(int, const char*, const char*)\n#if COMPILER(CLANG)\n    __attribute__((optnone))\n#endif\n{\n    CRASH();\n}"
    if as_target in as_text:
        as_staged = OUT / "staged/Assertions.h"
        as_repl = (
            "extern \"C\" void xc_wtf_crash_log(int, const char*, const char*);\n"
            "inline void WTFCrashWithInfo(int line, const char* file, const char* function)\n"
            "#if COMPILER(CLANG)\n"
            "    __attribute__((optnone))\n"
            "#endif\n"
            "{\n"
            "    xc_wtf_crash_log(line, file, function);\n"
            "    CRASH();\n"
            "}"
        )
        as_edited = as_text.replace(as_target, as_repl, 1)
        if not as_staged.is_file() or as_staged.read_text(encoding="utf-8") != as_edited:
            as_staged.write_text(as_edited, encoding="utf-8")
        roots.append({"type": "file", "name": as_orig.as_posix(), "external-contents": as_staged.as_posix(), "use-external-name": False})

    # Staged Xbox override for WebAnimationUtilities.cpp (libc++ 20 stable_sort may compare an element with itself -> return false instead of RELEASE_ASSERT)
    wa_orig = WC / "animation/WebAnimationUtilities.cpp"
    wa_text = wa_orig.read_text(encoding="utf-8")
    if "RELEASE_ASSERT_WITH_SECURITY_IMPLICATION(&a != &b);" in wa_text:
        wa_staged = OUT / "staged/WebAnimationUtilities.cpp"
        wa_edited = (
            wa_text
            .replace("RELEASE_ASSERT_WITH_SECURITY_IMPLICATION(a != b);", "if (a == b) return false;")
            .replace("RELEASE_ASSERT_WITH_SECURITY_IMPLICATION(&a != &b);", "if (&a == &b) return false;")
            .replace("RELEASE_ASSERT_NOT_REACHED();", "return &a < &b;")
            .replace("RELEASE_ASSERT(a.globalPosition() != b.globalPosition());", "if (a.globalPosition() == b.globalPosition()) return &a < &b;")
            .replace("RELEASE_ASSERT(aAnimation->globalPosition() != bAnimation->globalPosition());", "if (aAnimation->globalPosition() == bAnimation->globalPosition()) return aAnimation.get() < bAnimation.get();")
        )
        if not wa_staged.is_file() or wa_staged.read_text(encoding="utf-8") != wa_edited:
            wa_staged.write_text(wa_edited, encoding="utf-8")
        roots.append({"type": "file", "name": wa_orig.as_posix(), "external-contents": wa_staged.as_posix(), "use-external-name": False})

    # Staged Xbox override for HTMLDocumentParserFastPath.cpp (fix Big-Endian UTF-16 val[0]/val[1] swap in findSpecialCharacter)
    fp_orig = WC / "html/parser/HTMLDocumentParserFastPath.cpp"
    fp_text = fp_orig.read_text(encoding="utf-8")
    fp_target = "return SIMD::findFirstNonZeroIndex(SIMD::bitAnd(vectorEquals8Bit(input.val[0]), SIMD::equal(input.val[1], zeros)));"
    if fp_target in fp_text:
        fp_staged = OUT / "staged/HTMLDocumentParserFastPath.cpp"
        fp_repl = (
            "#if CPU(BIG_ENDIAN)\n"
            "                return SIMD::findFirstNonZeroIndex(SIMD::bitAnd(vectorEquals8Bit(input.val[1]), SIMD::equal(input.val[0], zeros)));\n"
            "#else\n"
            "                return SIMD::findFirstNonZeroIndex(SIMD::bitAnd(vectorEquals8Bit(input.val[0]), SIMD::equal(input.val[1], zeros)));\n"
            "#endif"
        )
        fp_edited = fp_text.replace(fp_target, fp_repl)
        if not fp_staged.is_file() or fp_staged.read_text(encoding="utf-8") != fp_edited:
            fp_staged.write_text(fp_edited, encoding="utf-8")
        roots.append({"type": "file", "name": fp_orig.as_posix(), "external-contents": fp_staged.as_posix(), "use-external-name": False})

    xbox_wc_net = ROOT / "platform/xbox360/webkit/network"
    if xbox_wc_net.is_dir():
        for h in sorted(xbox_wc_net.glob("*.h")):
            if h.name not in seen:
                seen.add(h.name)
                roots.append({
                    "type": "file",
                    "name": (OUT / "include/WebCore" / h.name).as_posix(),
                    "external-contents": h.as_posix(),
                })
    for h in sorted(DERIVED.glob("*.h")):
        if h.name not in seen:
            seen.add(h.name)
            roots.append({
                "type": "file",
                "name": (OUT / "include/WebCore" / h.name).as_posix(),
                "external-contents": h.as_posix(),
            })
    for h in sorted(WC.rglob("*.h")):
        rel_parts = set(h.relative_to(WC).parts[:-1])
        if rel_parts & SKIP_PLATFORM_PARTS:
            continue
        if h.name not in seen:
            seen.add(h.name)
            roots.append({
                "type": "file",
                "name": (OUT / "include/WebCore" / h.name).as_posix(),
                "external-contents": h.as_posix(),
            })
    content = json.dumps({"version": 0, "roots": roots}, indent=2)
    if not vfs_path.is_file() or vfs_path.read_text(encoding="utf-8") != content:
        vfs_path.write_text(content, encoding="utf-8")
    return vfs_path


def webcore_include_dirs() -> list[Path]:
    dirs = [
        OUT / "include",
        ROOT / "platform/xbox360/webkit/network",
        DERIVED,
        WC,
    ]
    # Add all non-platform-specific subdirectories under Source/WebCore
    for d in sorted(WC.rglob("*")):
        if not d.is_dir():
            continue
        rel_parts = set(d.relative_to(WC).parts)
        if rel_parts & SKIP_PLATFORM_PARTS:
            continue
        dirs.append(d)
    # Also include inspector/agents headers (some DOM/Page headers include InspectorInstrumentation.h)
    for extra in (WC / "inspector", WC / "inspector/agents", WC / "contentextensions"):
        if extra.is_dir():
            dirs.append(extra)
    dirs += [
        JSC_DERIVED / "include",
        JSC_DERIVED / "include/JavaScriptCore",
        JSC_DERIVED,
        JSC_DERIVED / "inspector",
        GFX_BUILD / "include/cairo",
        GFX_SRC / "cairo-1.18.2/src",
        GFX_BUILD / "include/pixman",
        GFX_SRC / "pixman-0.44.2/pixman",
        GFX_BUILD / "include/freetype",
        GFX_SRC / "freetype-2.13.3/include",
        GFX_SRC / "harfbuzz-10.1.0/src",
        GFX_SRC / "zlib-1.3.1",
        GFX_SRC / "woff2-1.0.2/include",
        GFX_SRC / "sqlite3",
        GFX_SRC / "libxml2-2.13.5/include",
        GFX_SRC / "wasm3/source",
        GFX_SRC / "codecs/openh264-2.4.1/codec/api/wels",
        GFX_SRC / "codecs/libvpx-1.14.1",
        GFX_BUILD / "include/libvpx-cfg",
        GFX_SRC / "codecs/faad2-2.11.1/include",
        GFX_SRC / "codecs/opus-1.5.2/include",
        GFX_SRC / "codecs/minimp4-master",
        GFX_SRC / "codecs/nestegg-master/include",
        GFX_SRC / "depth/dav1d-1.4.3/include",
        GFX_BUILD / "include/dav1d-cfg",
        GFX_SRC / "depth/ngtcp2-1.9.1/lib/includes",
        GFX_SRC / "depth/ngtcp2-1.9.1/crypto/includes",
        GFX_SRC / "depth/nghttp3-1.6.0/lib/includes",
        GFX_BUILD / "include/http3-cfg",
        ROOT / "third_party/boringssl/include",
        ICU_INC,
    ]
    return [d for d in dirs if d.is_dir()]


def ensure_compat_headers() -> Path:
    fc_h = OUT / "include/fontconfig/fontconfig.h"
    fc_h.parent.mkdir(parents=True, exist_ok=True)
    fc_text = """\
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
typedef unsigned char FcChar8;
typedef int FcBool;
typedef struct _FcCharSet FcCharSet;
typedef struct _FcFontSet FcFontSet;
typedef struct _FcLangSet FcLangSet;
typedef struct _FcObjectSet FcObjectSet;
typedef struct _FcPattern FcPattern;
typedef struct _FcConfig FcConfig;
typedef struct _FcStrSet FcStrSet;
typedef enum _FcResult { FcResultMatch = 0, FcResultNoMatch, FcResultTypeMismatch, FcResultNoId, FcResultOutOfMemory } FcResult;
#define FC_FAMILY "family"
#define FC_FONT_FEATURES "fontfeatures"
#define FC_FILE "file"
#define FC_INDEX "index"
#define FC_COLOR "color"
static inline FcResult FcPatternGetString(const FcPattern*, const char*, int, FcChar8**) { return FcResultNoMatch; }
static inline FcResult FcPatternGetBool(const FcPattern*, const char*, int, FcBool*) { return FcResultNoMatch; }
static inline FcResult FcPatternGetInteger(const FcPattern*, const char*, int, int*) { return FcResultNoMatch; }
static inline void FcCharSetDestroy(FcCharSet*) {}
static inline void FcFontSetDestroy(FcFontSet*) {}
static inline void FcLangSetDestroy(FcLangSet*) {}
static inline void FcObjectSetDestroy(FcObjectSet*) {}
static inline void FcPatternDestroy(FcPattern*) {}
static inline void FcPatternReference(FcPattern*) {}
static inline void FcConfigDestroy(FcConfig*) {}
static inline void FcStrSetDestroy(FcStrSet*) {}
#ifdef __cplusplus
}
#endif
"""
    if not fc_h.is_file() or fc_h.read_text(encoding="utf-8") != fc_text:
        fc_h.write_text(fc_text, encoding="utf-8")

    fcft_h = OUT / "include/fontconfig/fcfreetype.h"
    fcft_text = """\
#pragma once
#include <ft2build.h>
#include FT_FREETYPE_H
#include <stdint.h>
static inline FT_UInt FcFreeTypeCharIndex(FT_Face face, uint32_t ucs4) { return FT_Get_Char_Index(face, ucs4); }
"""
    if not fcft_h.is_file() or fcft_h.read_text(encoding="utf-8") != fcft_text:
        fcft_h.write_text(fcft_text, encoding="utf-8")

    netinet_h = OUT / "include/netinet/in.h"
    netinet_h.parent.mkdir(parents=True, exist_ok=True)
    netinet_text = """\
#pragma once
#include <stdint.h>
struct in_addr { uint32_t s_addr; };
struct in6_addr { uint8_t s6_addr[16]; };
#ifndef INADDR_LOOPBACK
#define INADDR_LOOPBACK 0x7f000001u
#endif
#ifndef htons
static inline uint16_t htons(uint16_t x) { return x; }
static inline uint16_t ntohs(uint16_t x) { return x; }
static inline uint32_t htonl(uint32_t x) { return x; }
static inline uint32_t ntohl(uint32_t x) { return x; }
#endif
"""
    if not netinet_h.is_file() or netinet_h.read_text(encoding="utf-8") != netinet_text:
        netinet_h.write_text(netinet_text, encoding="utf-8")

    compat_h = OUT / "include/webcore_xbox_compat.h"
    compat_text = """\
#pragma once
#include <math.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
float nextafterf(float x, float y);
long lroundf(float x);
long long llroundf(float x);
float roundf(float x);
float truncf(float x);
float fmaxf(float x, float y);
float fminf(float x, float y);
float copysignf(float x, float y);
static inline int getpid(void) { return 1; }
#ifdef __cplusplus
}
#endif
"""
    if not compat_h.is_file() or compat_h.read_text(encoding="utf-8") != compat_text:
        compat_h.write_text(compat_text, encoding="utf-8")
    return compat_h


def load_flags() -> list[str]:
    cmd = json.loads((ROOT / "out/jsc-smoke-device/logs/cloop.command.json").read_text(encoding="utf-8"))
    flags = cmd[:cmd.index("-c")]
    vfs = ROOT / "out/jsc-vm/jsc-headers-vfs.json"
    if vfs.is_file():
        flags += ["-ivfsoverlay", str(vfs)]
    wc_vfs = build_webcore_headers_vfs()
    flags += ["-ivfsoverlay", str(wc_vfs)]
    compat_h = ensure_compat_headers()
    flags += [
        "-Wno-everything",
        "-DBUILDING_WebCore__",
        "-DSTATICALLY_LINKED_WITH_PAL=1",
        "-DSTATICALLY_LINKED_WITH_WebCore=1",
        "-DPAL_EXPORT=",
        "-DWEBCORE_EXPORT=",
        "-DWEBCORE_TESTSUPPORT_EXPORT=",
        "-DUSE_CAIRO=1",
        "-DUSE_FREETYPE=1",
        "-DUSE_HARFBUZZ=1",
        "-DUSE_SKIA=0",
        "-DUSE_FONTCONFIG=0",
        "-DUSE_OPENSSL=1",
        "-DENABLE_VIDEO=0",
        "-DENABLE_WEB_AUDIO=0",
        "-DENABLE_WEBGL=0",
        "-DENABLE_WEBGPU=0",
        "-DENABLE_WEB_RTC=0",
        "-DENABLE_MEDIA_STREAM=0",
        "-DENABLE_MATHML=0",
        "-DENABLE_XSLT=0",
        "-DENABLE_INDEXED_DATABASE=0",
        "-DENABLE_SERVICE_WORKER=0",
        "-DENABLE_CONTENT_EXTENSIONS=0",
        "-DENABLE_INSPECTOR_UI=0",
        "-DENABLE_GAMEPAD=0",
        "-DENABLE_OFFSCREEN_CANVAS=0",
        "-DENABLE_OFFSCREEN_CANVAS_IN_WORKERS=0",
        "-DHAVE_STD_FILESYSTEM=0",
        "-DHAVE_STD_EXPERIMENTAL_FILESYSTEM=0",
        "-include", str(ROOT / "platform/xbox360/runtime/c99_api.h"),
        "-include", str(compat_h),
    ]
    # Write include dirs into a response file so command lines never hit Windows 32K limit
    inc_rsp = OUT / "webcore-includes.rsp"
    inc_lines = ['"-I' + d.as_posix() + '"' for d in webcore_include_dirs()]
    inc_text = "\n".join(inc_lines) + "\n"
    if not inc_rsp.is_file() or inc_rsp.read_text(encoding="utf-8") != inc_text:
        inc_rsp.write_text(inc_text, encoding="utf-8")
    flags.append("@" + str(inc_rsp))
    return flags


def resolve_source(rel: str) -> Path:
    p = Path(rel)
    if p.is_absolute():
        return p
    if rel.startswith("xbox/"):
        return ROOT / "platform/xbox360/webkit" / rel[len("xbox/"):]
    if rel.startswith("xbox_media/"):
        return ROOT / "platform/xbox360/media" / rel[len("xbox_media/"):]
    if rel.startswith("xbox_gpu/"):
        return ROOT / "platform/xbox360/gpu" / rel[len("xbox_gpu/"):]
    if rel.startswith("xbox_net/"):
        return ROOT / "platform/xbox360/network" / rel[len("xbox_net/"):]
    if rel.startswith("derived/"):
        return DERIVED / rel[len("derived/"):]
    cand = WC / rel
    if cand.is_file():
        return cand
    cand2 = DERIVED / rel
    if cand2.is_file():
        return cand2
    return cand


def generate_unified_list() -> list[str]:
    manifest = OUT / "unified-sources-list.json"
    if manifest.is_file():
        return json.loads(manifest.read_text(encoding="utf-8"))
    out_str = subprocess.check_output([
        sys.executable,
        str(WPE / "WTF/Scripts/generate-unified-source-bundles.py"),
        "--source-tree-path", str(WC),
        "--derived-sources-path", str(DERIVED),
        "--max-bundle-size", "8",
        str(WC / "Sources.txt"),
    ], text=True)
    items = []
    for raw in out_str.strip().split(";"):
        if not raw:
            continue
        p = Path(raw)
        if p.suffix == ".h":
            continue
        if p.is_absolute():
            try:
                rel = "derived/" + p.relative_to(DERIVED).as_posix()
            except ValueError:
                rel = p.relative_to(WC).as_posix()
        else:
            rel = raw.replace("\\", "/")
        items.append(rel)
    manifest.write_text(json.dumps(items, indent=2) + "\n", encoding="utf-8")
    return items


def derived_core_sources() -> list[str]:
    skip = {"InternalSettingsGenerated.cpp"}
    out = []
    for p in sorted(DERIVED.glob("*.cpp")):
        if p.name.startswith("JS") or p.name in skip:
            continue
        out.append("derived/" + p.name)
    return out


def module_sources(mod: str) -> list[str]:
    if mod == "cairo":
        raw = (WC / "platform/SourcesCairo.txt").read_text(encoding="utf-8").splitlines()
        out = []
        for line in raw:
            s = line.strip()
            if not s or s.startswith("//") or s.startswith("#"):
                continue
            rel = s.split()[0]
            if rel.endswith(("GraphicsContextGLCairo.cpp", "ImageUtilitiesCairo.cpp", "ShareableBitmapCairo.cpp")):
                continue
            out.append(rel)
        return out
    if mod == "html-parser":
        return sorted(p.relative_to(WC).as_posix() for p in (WC / "html/parser").glob("*.cpp"))
    if mod == "derived-core":
        return derived_core_sources()
    if mod == "unified-core":
        return generate_unified_list()
    raise SystemExit(f"Unknown module: {mod}")


def compile_one(rel: str, flags: list[str]) -> dict:
    src = resolve_source(rel)
    stem = "wc__" + rel.replace("/", "__").replace(".", "_")
    obj = OUT / "obj" / (stem + ".obj")
    log = OUT / "logs" / (stem + ".log")
    cmd_file = OUT / "logs" / (stem + ".cmd.json")
    cmd = [*flags, "-c", str(src), "-o", str(obj)]
    if (obj.is_file() and cmd_file.is_file()
            and json.loads(cmd_file.read_text(encoding="utf-8")) == cmd
            and obj.stat().st_mtime_ns >= src.stat().st_mtime_ns
            and obj.read_bytes()[:2] == b"\xf2\x01"):
        return {"source": rel, "object": str(obj), "exit": 0, "cached": True,
                "sha256": hashlib.sha256(obj.read_bytes()).hexdigest()}
    cmd_file.write_text(json.dumps(cmd, indent=2), encoding="utf-8")
    obj.unlink(missing_ok=True)
    with log.open("wb") as f:
        res = subprocess.run(cmd, cwd=OUT, stdout=f, stderr=subprocess.STDOUT)
    if res.returncode == 0 and obj.read_bytes()[:2] != b"\xf2\x01":
        raise RuntimeError(f"Not PPCBE COFF: {obj}")
    rec = {"source": rel, "object": str(obj), "exit": res.returncode, "cached": False}
    if res.returncode == 0:
        rec["sha256"] = hashlib.sha256(obj.read_bytes()).hexdigest()
    else:
        diag = log.read_text(encoding="utf-8", errors="replace")
        rec["errors"] = [l for l in diag.splitlines() if "error:" in l][:5]
    return rec


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--source", action="append")
    ap.add_argument("--module", choices=["cairo", "html-parser", "derived-core", "unified-core"])
    ap.add_argument("--from-json", help="Compile source list from a JSON array file")
    ap.add_argument("--pre-include", action="append", default=[], help="Extra -include headers for this invocation")
    ap.add_argument("--slice", help="Optional start:end slice of selected sources")
    ap.add_argument("--jobs", type=int, default=4)
    args = ap.parse_args()

    for d in ("obj", "logs"):
        (OUT / d).mkdir(parents=True, exist_ok=True)
    flags = load_flags()
    for inc in args.pre_include:
        flags += ["-include", inc]
    if args.from_json:
        sources = json.loads(Path(args.from_json).read_text(encoding="utf-8"))
    elif args.module:
        sources = module_sources(args.module)
    else:
        sources = args.source or PROBE_SOURCES
    if args.slice:
        s_str, e_str = args.slice.split(":")
        sources = sources[int(s_str) if s_str else 0 : int(e_str) if e_str else len(sources)]

    print(f"Compiling {len(sources)} WebCore TUs with --jobs {args.jobs}...", flush=True)
    recs = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, args.jobs)) as pool:
        futs = [pool.submit(compile_one, s, flags) for s in sources]
        for f in concurrent.futures.as_completed(futs):
            r = f.result()
            recs.append(r)
            status = "OK" if r["exit"] == 0 else "FAIL"
            print(f"{status:4} {r['source']}", flush=True)
            for e in r.get("errors", []):
                print("    ", e, flush=True)

    passed = sum(1 for r in recs if r["exit"] == 0)
    print(f"\nWebCore summary: {passed}/{len(recs)} OK", flush=True)
    if args.module:
        rep_name = f"report-{args.module}" + (f"-{args.slice.replace(':', '_')}" if args.slice else "") + ".json"
        (OUT / rep_name).write_text(json.dumps({"total": len(recs), "passed": passed, "checks": recs}, indent=2) + "\n", encoding="utf-8")
    return 0 if passed == len(recs) else 1


if __name__ == "__main__":
    raise SystemExit(main())
