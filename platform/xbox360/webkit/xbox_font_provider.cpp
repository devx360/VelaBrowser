#include "config.h"

#include "CairoUtilities.h"
#include "Font.h"
#include "FontCache.h"
#include "FontCreationContext.h"
#include "FontCustomPlatformData.h"
#include "FontDescription.h"
#include "FontPlatformData.h"
#include "SharedBuffer.h"
#include "SystemFontDatabase.h"
#include "WebKitFontFamilyNames.h"
#include <cairo-ft.h>
#include <cairo.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_TRUETYPE_TABLES_H
#include <woff2/decode.h>
#include <zlib.h>
#include <wtf/NeverDestroyed.h>
#include <wtf/Vector.h>
#include <wtf/text/AtomString.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

typedef void (*xc_webcore_log_fn)(const char*);

namespace {

struct XboxSystemFont {
    const char* name;
    FT_Face ftFace;
    cairo_font_face_t* cairoFace;
    unsigned char* bytes;
    unsigned size;
};

constexpr int kSysFontPrimary = 0; // Noto Sans (or DejaVu fallback)
constexpr int kSysFontDejaVu  = 1; // DejaVu Sans (Arabic/Hebrew/Math/Symbols)
constexpr int kSysFontCjk     = 2; // DroidSansFallback (Japanese/Chinese/Korean/Asian)
constexpr int kSysFontEmoji   = 3; // Noto Emoji (Full Unicode Emoji)
constexpr int kMaxSystemFonts = 4;

FT_Library g_ftLibrary = nullptr;
FT_Face g_defaultFtFace = nullptr;
cairo_font_face_t* g_defaultCairoFace = nullptr;
XboxSystemFont g_sysFonts[kMaxSystemFonts] = { };
unsigned g_customFontsLoaded = 0;
int g_customFontDiag = 0;
cairo_user_data_key_t kXboxCustomFontKey;

bool loadSystemFontFromFile(int slotIdx, const char* name, const char* path)
{
    if (slotIdx < 0 || slotIdx >= kMaxSystemFonts || !g_ftLibrary || !path)
        return false;
    std::FILE* f = std::fopen(path, "rb");
    if (!f)
        return false;
    std::fseek(f, 0, SEEK_END);
    long sz = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (sz <= 1024 || sz > 16L * 1024L * 1024L) {
        std::fclose(f);
        return false;
    }
    auto* buf = static_cast<unsigned char*>(std::malloc(static_cast<size_t>(sz)));
    if (!buf) {
        std::fclose(f);
        return false;
    }
    size_t got = std::fread(buf, 1, static_cast<size_t>(sz), f);
    std::fclose(f);
    if (got != static_cast<size_t>(sz)) {
        std::free(buf);
        return false;
    }
    FT_Face face = nullptr;
    if (FT_New_Memory_Face(g_ftLibrary, buf, static_cast<FT_Long>(got), 0, &face) != 0 || !face) {
        std::free(buf);
        return false;
    }
    cairo_font_face_t* cface = cairo_ft_font_face_create_for_ft_face(face, 0);
    if (!cface) {
        FT_Done_Face(face);
        std::free(buf);
        return false;
    }
    g_sysFonts[slotIdx] = { name, face, cface, buf, static_cast<unsigned>(got) };
    return true;
}

uint32_t decodeFirstCodePoint(WTF::StringView sv)
{
    if (sv.isEmpty())
        return 0;
    if (sv.is8Bit())
        return sv[0];
    uint16_t c0 = sv[0];
    if (c0 >= 0xD800 && c0 <= 0xDBFF && sv.length() >= 2) {
        uint16_t c1 = sv[1];
        if (c1 >= 0xDC00 && c1 <= 0xDFFF)
            return 0x10000u + ((static_cast<uint32_t>(c0 - 0xD800u) << 10) | static_cast<uint32_t>(c1 - 0xDC00u));
    }
    return c0;
}

bool isEmojiCodePoint(uint32_t cp)
{
    return (cp >= 0x1F000u && cp <= 0x1FAFFu)
        || (cp >= 0x2600u && cp <= 0x27BFu)
        || (cp >= 0x2300u && cp <= 0x23FFu)
        || (cp >= 0x2B00u && cp <= 0x2BFFu)
        || cp == 0x203Cu || cp == 0x2049u || cp == 0x2122u || cp == 0x2139u
        || cp == 0x3030u || cp == 0x303Du || cp == 0x3297u || cp == 0x3299u;
}

struct XboxCustomFontBlob {
    FT_Face ftFace;
    unsigned char* bytes;
};

void destroyXboxCustomFontBlob(void* ptr)
{
    auto* blob = static_cast<XboxCustomFontBlob*>(ptr);
    if (!blob)
        return;
    if (blob->ftFace)
        FT_Done_Face(blob->ftFace);
    if (blob->bytes)
        std::free(blob->bytes);
    delete blob;
}

uint16_t readBE16(const uint8_t* p) { return (uint16_t)(((uint16_t)p[0] << 8) | p[1]); }
uint32_t readBE32(const uint8_t* p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }
void writeBE16(uint8_t* p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)(v & 0xFF); }
void writeBE32(uint8_t* p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)(v & 0xFF); }

// Decode WOFF1 ('wOFF') container to SFNT (TTF/OTF) using zlib uncompress
bool decodeWoff1ToSfnt(const uint8_t* src, size_t srcLen, Vector<uint8_t>& out)
{
    if (srcLen < 44)
        return false;
    uint32_t flavor = readBE32(src + 4);
    uint16_t numTables = readBE16(src + 12);
    uint32_t totalSfntSize = readBE32(src + 16);
    if (numTables == 0 || numTables > 256 || totalSfntSize < 12 || totalSfntSize > 16u * 1024u * 1024u)
        return false;
    if (44u + (size_t)numTables * 20u > srcLen)
        return false;

    out.resize(totalSfntSize);
    std::memset(out.mutableSpan().data(), 0, totalSfntSize);

    uint16_t searchRange = 1, entrySelector = 0;
    while ((uint32_t)searchRange * 2u <= numTables) { searchRange *= 2; ++entrySelector; }
    searchRange *= 16;
    uint16_t rangeShift = (uint16_t)(numTables * 16 - searchRange);
    uint8_t* dst = out.mutableSpan().data();
    writeBE32(dst + 0, flavor);
    writeBE16(dst + 4, numTables);
    writeBE16(dst + 6, searchRange);
    writeBE16(dst + 8, entrySelector);
    writeBE16(dst + 10, rangeShift);

    size_t sfntOffset = 12u + (size_t)numTables * 16u;
    if (sfntOffset > totalSfntSize)
        return false;

    for (uint16_t i = 0; i < numTables; ++i) {
        const uint8_t* entry = src + 44u + (size_t)i * 20u;
        uint32_t tag = readBE32(entry + 0);
        uint32_t offset = readBE32(entry + 4);
        uint32_t compLen = readBE32(entry + 8);
        uint32_t origLen = readBE32(entry + 12);
        uint32_t origChecksum = readBE32(entry + 16);
        if (offset > srcLen || compLen > srcLen - offset)
            return false;
        if (origLen > totalSfntSize - sfntOffset)
            return false;

        uint8_t* dir = dst + 12u + (size_t)i * 16u;
        writeBE32(dir + 0, tag);
        writeBE32(dir + 4, origChecksum);
        writeBE32(dir + 8, (uint32_t)sfntOffset);
        writeBE32(dir + 12, origLen);

        if (compLen < origLen) {
            uLongf destLen = origLen;
            if (uncompress(dst + sfntOffset, &destLen, src + offset, compLen) != Z_OK || destLen != origLen)
                return false;
        } else if (compLen == origLen) {
            std::memcpy(dst + sfntOffset, src + offset, origLen);
        } else {
            return false;
        }
        sfntOffset = (sfntOffset + origLen + 3u) & ~3u;
    }
    return true;
}

cairo_scaled_font_t* createScaledFontForFace(cairo_font_face_t* face, float size, bool syntheticOblique)
{
    if (!face)
        return nullptr;
    cairo_matrix_t fontMatrix;
    cairo_matrix_init_scale(&fontMatrix, size > 0.f ? size : 16.f, size > 0.f ? size : 16.f);
    if (syntheticOblique) {
        cairo_matrix_t shear;
        cairo_matrix_init(&shear, 1.0, 0.0, -0.25, 1.0, 0.0, 0.0);
        cairo_matrix_multiply(&fontMatrix, &shear, &fontMatrix);
    }
    cairo_matrix_t ctm;
    cairo_matrix_init_identity(&ctm);
    cairo_font_options_t* options = cairo_font_options_create();
    cairo_font_options_set_antialias(options, CAIRO_ANTIALIAS_GRAY);
    cairo_font_options_set_hint_style(options, CAIRO_HINT_STYLE_SLIGHT);
    cairo_scaled_font_t* scaled = cairo_scaled_font_create(face, &fontMatrix, &ctm, options);
    cairo_font_options_destroy(options);
    return scaled;
}

} // namespace

extern "C" unsigned xc_xbox_custom_font_count(void)
{
    return g_customFontsLoaded;
}

extern "C" int xc_xbox_custom_font_diag(void)
{
    return g_customFontDiag;
}

extern "C" cairo_font_face_t* xc_xbox_default_cairo_font_face(void)
{
    return g_defaultCairoFace;
}

extern "C" int xc_xbox_font_fallback_verify(void)
{
    int mask = 0;
    // Bit 0: Primary (Noto Sans / DejaVu) has Turkish 'ğ' (U+011F)
    if (g_sysFonts[kSysFontPrimary].ftFace && FT_Get_Char_Index(g_sysFonts[kSysFontPrimary].ftFace, 0x011Fu) != 0)
        mask |= 1;
    // Bit 1: DejaVu has Arabic 'م' (U+0645)
    if (g_sysFonts[kSysFontDejaVu].ftFace && FT_Get_Char_Index(g_sysFonts[kSysFontDejaVu].ftFace, 0x0645u) != 0)
        mask |= 2;
    // Bit 2: CJK fallback has Japanese '例' (U+4F8B) and 'あ' (U+3042)
    if (g_sysFonts[kSysFontCjk].ftFace
        && FT_Get_Char_Index(g_sysFonts[kSysFontCjk].ftFace, 0x4F8Bu) != 0
        && FT_Get_Char_Index(g_sysFonts[kSysFontCjk].ftFace, 0x3042u) != 0)
        mask |= 4;
    // Bit 3: Emoji fallback has '🔥' (U+1F525) and '😂' (U+1F602)
    if (g_sysFonts[kSysFontEmoji].ftFace
        && FT_Get_Char_Index(g_sysFonts[kSysFontEmoji].ftFace, 0x1F525u) != 0
        && FT_Get_Char_Index(g_sysFonts[kSysFontEmoji].ftFace, 0x1F602u) != 0)
        mask |= 8;
    return mask;
}

extern "C" int xc_xbox_font_provider_init(const void* ttf_bytes, unsigned ttf_size, xc_webcore_log_fn log)
{
    if (g_defaultCairoFace)
        return 1;
    if (!ttf_bytes || ttf_size == 0)
        return 0;
    if (FT_Init_FreeType(&g_ftLibrary) != 0)
        return 0;

    // Slot 1: Boot-loaded DejaVuSans.ttf (always available for Arabic/Hebrew/Math/Symbols & ultimate fallback)
    auto* djCopy = static_cast<unsigned char*>(std::malloc(ttf_size));
    if (!djCopy)
        return 0;
    std::memcpy(djCopy, ttf_bytes, ttf_size);
    FT_Face djFace = nullptr;
    if (FT_New_Memory_Face(g_ftLibrary, djCopy, static_cast<FT_Long>(ttf_size), 0, &djFace) != 0 || !djFace) {
        std::free(djCopy);
        return 0;
    }
    cairo_font_face_t* djCairo = cairo_ft_font_face_create_for_ft_face(djFace, 0);
    if (!djCairo) {
        FT_Done_Face(djFace);
        std::free(djCopy);
        return 0;
    }
    g_sysFonts[kSysFontDejaVu] = { "DejaVu Sans", djFace, djCairo, djCopy, ttf_size };

    // Slot 0: Modern Noto Sans (preferred primary UI & web sans-serif font)
    bool hasNoto = loadSystemFontFromFile(kSysFontPrimary, "Noto Sans", "game:\\fonts\\NotoSans-Regular.ttf");
    if (hasNoto) {
        g_defaultFtFace = g_sysFonts[kSysFontPrimary].ftFace;
        g_defaultCairoFace = g_sysFonts[kSysFontPrimary].cairoFace;
    } else {
        g_sysFonts[kSysFontPrimary] = g_sysFonts[kSysFontDejaVu];
        g_defaultFtFace = djFace;
        g_defaultCairoFace = djCairo;
    }

    // Slot 2: CJK & Asian fallback (Japanese / Chinese / Korean / Thai / Devanagari)
    bool hasCjk = loadSystemFontFromFile(kSysFontCjk, "Droid Sans Fallback", "game:\\fonts\\DroidSansFallback.ttf");
    // Slot 3: Full Unicode Emoji vector font
    bool hasEmoji = loadSystemFontFromFile(kSysFontEmoji, "Noto Emoji", "game:\\fonts\\NotoEmoji-Regular.ttf");

    if (log) {
        char m[192];
        ::_snprintf(m, sizeof(m) - 1, "xbox-font-provider init pass=1 primary=%s cjk=%d emoji=%d mask=0x%x\r\n",
            hasNoto ? "NotoSans" : "DejaVuSans", hasCjk ? 1 : 0, hasEmoji ? 1 : 0, xc_xbox_font_fallback_verify());
        m[sizeof(m) - 1] = 0;
        log(m);
    }
    return g_defaultCairoFace ? 1 : 0;
}

namespace WebCore {

// --- SystemFontDatabase ---
SystemFontDatabase& SystemFontDatabase::singleton()
{
    static NeverDestroyed<SystemFontDatabase> database = SystemFontDatabase();
    return database.get();
}

auto SystemFontDatabase::platformSystemFontShorthandInfo(FontShorthand) -> SystemFontShorthandInfo
{
    return { WebKitFontFamilyNames::standardFamily, 16, normalWeightValue() };
}

void SystemFontDatabase::platformInvalidate()
{
}

// --- FontCache platform hooks ---
void FontCache::platformInit()
{
}

ASCIILiteral FontCache::platformAlternateFamilyName(const String&)
{
    return { };
}

std::unique_ptr<FontPlatformData> FontCache::createFontPlatformData(
    const FontDescription& fontDescription, const AtomString& family, const FontCreationContext&, OptionSet<FontLookupOptions>)
{
    if (!g_defaultCairoFace)
        return nullptr;
    cairo_font_face_t* face = g_defaultCairoFace;
    if (equalLettersIgnoringASCIICase(family, "noto emoji"_s) || equalLettersIgnoringASCIICase(family, "emoji"_s)
        || equalLettersIgnoringASCIICase(family, "apple color emoji"_s) || equalLettersIgnoringASCIICase(family, "segoe ui emoji"_s)) {
        if (g_sysFonts[kSysFontEmoji].cairoFace)
            face = g_sysFonts[kSysFontEmoji].cairoFace;
    } else if (equalLettersIgnoringASCIICase(family, "droid sans fallback"_s)) {
        if (g_sysFonts[kSysFontCjk].cairoFace)
            face = g_sysFonts[kSysFontCjk].cairoFace;
    } else if (equalLettersIgnoringASCIICase(family, "dejavu sans"_s)) {
        if (g_sysFonts[kSysFontDejaVu].cairoFace)
            face = g_sysFonts[kSysFontDejaVu].cairoFace;
    }
    float size = fontDescription.computedSize();
    bool bold = fontDescription.weight() >= boldWeightValue();
    bool oblique = static_cast<bool>(fontDescription.fontStyleSlope());
    return makeUnique<FontPlatformData>(face, RefPtr<FcPattern>(), size, false, bold, oblique, fontDescription.orientation());
}

RefPtr<Font> FontCache::systemFallbackForCharacterCluster(
    const FontDescription& description, const Font&, IsForPlatformFont, PreferColoredFont preferColored, StringView characters)
{
    uint32_t cp = decodeFirstCodePoint(characters);
    cairo_font_face_t* matched = nullptr;
    if (cp != 0) {
        if ((preferColored == PreferColoredFont::Yes || isEmojiCodePoint(cp))
            && g_sysFonts[kSysFontEmoji].ftFace && FT_Get_Char_Index(g_sysFonts[kSysFontEmoji].ftFace, cp) != 0) {
            matched = g_sysFonts[kSysFontEmoji].cairoFace;
        }
        if (!matched) {
            static constexpr int kOrder[kMaxSystemFonts] = { kSysFontPrimary, kSysFontDejaVu, kSysFontCjk, kSysFontEmoji };
            for (int idx : kOrder) {
                if (g_sysFonts[idx].ftFace && g_sysFonts[idx].cairoFace && FT_Get_Char_Index(g_sysFonts[idx].ftFace, cp) != 0) {
                    matched = g_sysFonts[idx].cairoFace;
                    break;
                }
            }
        }
    }
    if (!matched)
        matched = g_defaultCairoFace;
    if (!matched)
        return nullptr;
    float size = description.computedSize();
    bool bold = description.weight() >= boldWeightValue();
    bool oblique = static_cast<bool>(description.fontStyleSlope());
    FontPlatformData pdata(matched, RefPtr<FcPattern>(), size, false, bold, oblique, description.orientation());
    return fontForPlatformData(pdata);
}

Vector<String> FontCache::systemFontFamilies()
{
    return { "Noto Sans"_s, "DejaVu Sans"_s, "Droid Sans Fallback"_s, "Noto Emoji"_s, "sans-serif"_s, "serif"_s, "monospace"_s, "emoji"_s };
}

bool FontCache::isSystemFontForbiddenForEditing(const String&)
{
    return false;
}

Ref<Font> FontCache::lastResortFallbackFont(const FontDescription& fontDescription)
{
    if (auto font = fontForFamily(fontDescription, AtomString("DejaVu Sans"_s)))
        return font.releaseNonNull();
    auto platformData = createFontPlatformData(fontDescription, AtomString("DejaVu Sans"_s), { }, { });
    return fontForPlatformData(*platformData);
}

void FontCache::platformPurgeInactiveFontData()
{
}

void FontCache::platformInvalidate()
{
}

// --- FontPlatformData FreeType+Cairo (Fontconfig-free) ---
FontPlatformData::FontPlatformData(
    cairo_font_face_t* fontFace, RefPtr<FcPattern>&& pattern, float size, bool fixedWidth,
    bool syntheticBold, bool syntheticOblique, FontOrientation orientation, const FontCustomPlatformData* customPlatformData)
    : FontPlatformData(size, syntheticBold, syntheticOblique, orientation, FontWidthVariant::RegularWidth, TextRenderingMode::Auto, customPlatformData)
{
    m_pattern = WTF::move(pattern);
    m_fixedWidth = fixedWidth;
    if (fontFace) {
        cairo_scaled_font_t* scaled = createScaledFontForFace(fontFace, size, syntheticOblique);
        m_scaledFont = adoptRef(scaled);
    }
}

FontPlatformData FontPlatformData::cloneWithOrientation(const FontPlatformData& source, FontOrientation orientation)
{
    cairo_font_face_t* face = source.m_scaledFont ? cairo_scaled_font_get_font_face(source.m_scaledFont.get()) : g_defaultCairoFace;
    return FontPlatformData(face, RefPtr<FcPattern>(source.m_pattern), source.size(), source.m_fixedWidth, source.syntheticBold(), source.syntheticOblique(), orientation);
}

FontPlatformData FontPlatformData::cloneWithSize(const FontPlatformData& source, float size)
{
    cairo_font_face_t* face = source.m_scaledFont ? cairo_scaled_font_get_font_face(source.m_scaledFont.get()) : g_defaultCairoFace;
    return FontPlatformData(face, RefPtr<FcPattern>(source.m_pattern), size, source.m_fixedWidth, source.syntheticBold(), source.syntheticOblique(), source.orientation());
}

// updateSizeWithFontSizeAdjust is provided by upstream FontPlatformData.cpp in UnifiedSource-platform-30.cpp

bool FontPlatformData::platformIsEqual(const FontPlatformData& other) const
{
    return m_scaledFont == other.m_scaledFont && size() == other.size();
}

unsigned FontPlatformData::hash() const
{
    return PtrHash<cairo_scaled_font_t*>::hash(m_scaledFont.get());
}

String FontPlatformData::familyName() const
{
    return "DejaVu Sans"_s;
}

bool FontPlatformData::hasCompatibleCharmap() const
{
    return m_scaledFont != nullptr;
}

RefPtr<SharedBuffer> FontPlatformData::openTypeTable(uint32_t table) const
{
    if (!m_scaledFont)
        return nullptr;
    CairoFtFaceLocker locker(m_scaledFont.get());
    FT_Face face = locker.ftFace();
    if (!face)
        return nullptr;
    FT_ULong length = 0;
    if (FT_Load_Sfnt_Table(face, table, 0, nullptr, &length) != 0 || !length)
        return nullptr;
    Vector<uint8_t> buffer(length);
    if (FT_Load_Sfnt_Table(face, table, 0, buffer.mutableSpan().data(), &length) != 0)
        return nullptr;
    return SharedBuffer::create(WTF::move(buffer));
}

// --- FontCustomPlatformData (@font-face TTF / OTF / WOFF1 / WOFF2) ---
FontCustomPlatformData::FontCustomPlatformData(FT_Face ftFace, FontPlatformData::CreationData&& data)
    : m_fontFace(adoptRef(cairo_ft_font_face_create_for_ft_face(ftFace, 0)))
    , creationData(WTF::move(data))
    , m_renderingResourceIdentifier(RenderingResourceIdentifier::generate())
{
}

FontCustomPlatformData::~FontCustomPlatformData() = default;

RefPtr<FontCustomPlatformData> FontCustomPlatformData::create(SharedBuffer& buffer, const String& itemInCollection)
{
    g_customFontDiag = 10;
    if (!g_ftLibrary || buffer.size() < 12) {
        g_customFontDiag = 11;
        return nullptr;
    }

    auto contiguous = buffer.makeContiguous();
    auto span = contiguous->span();
    const uint8_t* raw = span.data();
    size_t rawLen = span.size();
    uint32_t sig = readBE32(raw);

    unsigned char* sfntBytes = nullptr;
    size_t sfntLen = 0;

    if (sig == 0x774F4632u) {
        // WOFF2 ('wOF2') -> decode via libwoff2 + brotli
        size_t finalSize = woff2::ComputeWOFF2FinalSize(raw, rawLen);
        if (finalSize == 0 || finalSize > 16u * 1024u * 1024u) {
            g_customFontDiag = 21;
            return nullptr;
        }
        std::string decoded(finalSize, '\0');
        woff2::WOFF2StringOut out(&decoded);
        if (!woff2::ConvertWOFF2ToTTF(raw, rawLen, &out) || out.Size() < 12) {
            g_customFontDiag = 22;
            return nullptr;
        }
        sfntLen = out.Size();
        sfntBytes = static_cast<unsigned char*>(std::malloc(sfntLen));
        if (!sfntBytes)
            return nullptr;
        std::memcpy(sfntBytes, decoded.data(), sfntLen);
    } else if (sig == 0x774F4646u) {
        // WOFF1 ('wOFF') -> decode via zlib
        Vector<uint8_t> decoded;
        if (!decodeWoff1ToSfnt(raw, rawLen, decoded) || decoded.size() < 12) {
            g_customFontDiag = 31;
            return nullptr;
        }
        sfntLen = decoded.size();
        sfntBytes = static_cast<unsigned char*>(std::malloc(sfntLen));
        if (!sfntBytes)
            return nullptr;
        std::memcpy(sfntBytes, decoded.span().data(), sfntLen);
    } else {
        // Raw TTF / OTF / TTC
        sfntLen = rawLen;
        sfntBytes = static_cast<unsigned char*>(std::malloc(sfntLen));
        if (!sfntBytes)
            return nullptr;
        std::memcpy(sfntBytes, raw, sfntLen);
    }

    FT_Face ftFace = nullptr;
    if (FT_New_Memory_Face(g_ftLibrary, sfntBytes, static_cast<FT_Long>(sfntLen), 0, &ftFace) != 0 || !ftFace) {
        g_customFontDiag = 41;
        std::free(sfntBytes);
        return nullptr;
    }

    FontPlatformData::CreationData creationData { Ref<SharedBuffer>(buffer), itemInCollection };
    auto custom = adoptRef(new FontCustomPlatformData(ftFace, WTF::move(creationData)));
    if (!custom->m_fontFace) {
        g_customFontDiag = 42;
        FT_Done_Face(ftFace);
        std::free(sfntBytes);
        return nullptr;
    }

    auto* blob = new XboxCustomFontBlob { ftFace, sfntBytes };
    if (cairo_font_face_set_user_data(custom->m_fontFace.get(), &kXboxCustomFontKey, blob, destroyXboxCustomFontBlob) != CAIRO_STATUS_SUCCESS) {
        g_customFontDiag = 43;
        destroyXboxCustomFontBlob(blob);
        return nullptr;
    }

    ++g_customFontsLoaded;
    g_customFontDiag = 99;
    return custom;
}

RefPtr<FontCustomPlatformData> FontCustomPlatformData::createMemorySafe(SharedBuffer& buffer, const String& itemInCollection)
{
    return create(buffer, itemInCollection);
}

bool FontCustomPlatformData::supportsFormat(const String& format)
{
    return format.isEmpty()
        || equalLettersIgnoringASCIICase(format, "truetype"_s)
        || equalLettersIgnoringASCIICase(format, "opentype"_s)
        || equalLettersIgnoringASCIICase(format, "woff"_s)
        || equalLettersIgnoringASCIICase(format, "woff2"_s)
        || equalLettersIgnoringASCIICase(format, "truetype-aat"_s);
}

bool FontCustomPlatformData::supportsTechnology(const FontTechnology&)
{
    return true;
}

FontPlatformData FontCustomPlatformData::fontPlatformData(const FontDescription& desc, const FontCreationContext&)
{
    cairo_font_face_t* face = m_fontFace ? m_fontFace.get() : g_defaultCairoFace;
    bool bold = desc.weight() >= boldWeightValue();
    bool oblique = static_cast<bool>(desc.fontStyleSlope());
    return FontPlatformData(face, RefPtr<FcPattern>(), desc.computedSize(), false, bold, oblique, desc.orientation(), this);
}

} // namespace WebCore
