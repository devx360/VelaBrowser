#include "config.h"

#include <atomic>
#include "AXObjectCache.h"
#include "AccessibilityObject.h"
#include "BlobData.h"
#include "BlobPart.h"
#include "BlobRegistry.h"
#include "BlobRegistryImpl.h"
#include "CachedResource.h"
#include "FormData.h"
#include "NativeImage.h"
#include "PolicyContainer.h"
#include <cairo.h>
#include <zlib.h>
#include "../network/xbox_https_client.h"
#include "../gpu/xbox_d3d9_webgl.h"
#include "CertificateInfo.h"
#include "Cookie.h"
#include "CryptoAlgorithmAESCBC.h"
#include "CryptoAlgorithmAESCFB.h"
#include "CryptoAlgorithmAESCTR.h"
#include "CryptoAlgorithmAESGCM.h"
#include "CryptoAlgorithmAESKW.h"
#include "CryptoAlgorithmAesCbcCfbParams.h"
#include "CryptoAlgorithmECDH.h"
#include "CryptoAlgorithmECDSA.h"
#include "CryptoAlgorithmHKDF.h"
#include "CryptoAlgorithmHMAC.h"
#include "CryptoAlgorithmPBKDF2.h"
#include "CryptoAlgorithmPbkdf2Params.h"
#include "CryptoAlgorithmRSASSA_PKCS1_v1_5.h"
#include "CryptoAlgorithmRSA_OAEP.h"
#include "CryptoAlgorithmRSA_PSS.h"
#include "CryptoAlgorithmRsaOaepParams.h"
#include "CryptoAlgorithmRsaPssParams.h"
#include "CryptoAlgorithmRegistry.h"
#include "CryptoAlgorithmSHA1.h"
#include "CryptoAlgorithmSHA256.h"
#include "CryptoAlgorithmSHA384.h"
#include "CryptoAlgorithmSHA512.h"
#include "CryptoKeyAES.h"
#include "CryptoKeyRaw.h"
#include <openssl/evp.h>
#include <cstdio>
#include "CryptoKeyEC.h"
#include "CryptoKeyPair.h"
#include "CryptoKeyRSA.h"
#include "CryptoKeyRSAComponents.h"
#include "DataTransfer.h"
#include "DataURLDecoder.h"
#include "DestinationColorSpace.h"
#include "DocumentFragment.h"
#include "DragController.h"
#include "DragData.h"
#include "DragImage.h"
#include "Editor.h"
#include "Element.h"
#include "FloatRect.h"
#include "FontCache.h"
#include "FontCreationContext.h"
#include "FontCustomPlatformData.h"
#include "FontDescription.h"
#include "FontPlatformData.h"
#include "GraphicsContext.h"
#include "GraphicsLayer.h"
#include "Hyphenation.h"
#include "Image.h"
#include "ImageUtilities.h"
#include "JsonWebKey.h"
#include "KeyedCoding.h"
#include "LoaderStrategy.h"
#include "MIMETypeRegistry.h"
#include "NetworkStateNotifier.h"
#include "NetworkStorageSession.h"
#include "Pasteboard.h"
#include "PlatformKeyboardEvent.h"
#include "PlatformScreen.h"
#include "PlatformStrategies.h"
#include "PublicSuffixStore.h"
#include "RenderTheme.h"
#include "RenderView.h"
#include "ResourceError.h"
#include "ResourceHandle.h"
#include "ResourceHandleInternal.h"
#include "ResourceRequest.h"
#include "ResourceResponse.h"
#include "ScalableImageDecoder.h"
#include "ScrollbarTheme.h"
#include "ShareableBitmap.h"
#include "SharedBuffer.h"
#include "SharedMemory.h"
#include "SimpleRange.h"
#include "SubresourceLoader.h"
#include "SynchronousLoaderClient.h"
#include "Theme.h"
#include "Widget.h"
#include <pal/crypto/CryptoDigest.h>
#include <pal/system/Sound.h>
#include <pal/text/KillRing.h>
#include <wtf/FileSystem.h>
#include <wtf/NeverDestroyed.h>
#include <wtf/Persistence/PersistentCoders.h>
#include <wtf/Threading.h>
#include <wtf/text/MakeString.h>
#include <wtf/text/StringBuilder.h>
#include "../network/xbox_cookie_jar.h"
#include <functional>

namespace std {
inline namespace __xbox20 {
namespace placeholders {
const decltype(_1) _1 {};
}
}
}

namespace WTF {

FcPattern* DefaultRefDerefTraits<FcPattern>::refIfNotNull(FcPattern* ptr)
{
    return ptr;
}

void DefaultRefDerefTraits<FcPattern>::derefIfNotNull(FcPattern*)
{
}

namespace Persistence {
template<>
struct Coder<WebCore::CertificateInfo> {
    static void encodeForPersistence(Encoder&, const WebCore::CertificateInfo&);
    static std::optional<WebCore::CertificateInfo> decodeForPersistence(Decoder&);
};
void Coder<WebCore::CertificateInfo>::encodeForPersistence(Encoder&, const WebCore::CertificateInfo&)
{
}
std::optional<WebCore::CertificateInfo> Coder<WebCore::CertificateInfo>::decodeForPersistence(Decoder&)
{
    return WebCore::CertificateInfo();
}
} // namespace Persistence

void Thread::changePriority(int)
{
}

namespace FileSystemImpl {

String pathFileName(const String& path)
{
    auto pos = path.reverseFind('/');
    auto bpos = path.reverseFind('\\');
    size_t idx = notFound;
    if (pos != notFound && bpos != notFound)
        idx = std::max(pos, bpos);
    else if (pos != notFound)
        idx = pos;
    else
        idx = bpos;
    return idx == notFound ? path : path.substring(idx + 1);
}

std::optional<FileType> fileType(const String& path)
{
    if (path.isEmpty()) return std::nullopt;
    FILE* f = std::fopen(path.utf8().data(), "rb");
    if (!f) return std::nullopt;
    std::fclose(f);
    return FileType::Regular;
}
std::optional<FileType> fileTypeFollowingSymlinks(const String& path) { return fileType(path); }
bool moveFile(const String& oldPath, const String& newPath)
{
    if (oldPath.isEmpty() || newPath.isEmpty()) return false;
    return std::rename(oldPath.utf8().data(), newPath.utf8().data()) == 0;
}
extern "C" unsigned xc_fs_list_dir(const char* dir_path, void (*cb)(const char* name, void* ctx), void* ctx);

Vector<String> listDirectory(const String& path)
{
    Vector<String> out;
    if (path.isEmpty()) return out;
    xc_fs_list_dir(path.utf8().data(), [](const char* name, void* ctx) {
        static_cast<Vector<String>*>(ctx)->append(String::fromUTF8(name));
    }, &out);
    return out;
}
bool fileIDsAreEqual(std::optional<PlatformFileID> a, std::optional<PlatformFileID> b) { return a && b && *a == *b; }
bool isHiddenFile(const String&) { return false; }
std::optional<uint64_t> fileSize(const String& path)
{
    if (path.isEmpty()) return std::nullopt;
    FILE* f = std::fopen(path.utf8().data(), "rb");
    if (!f) return std::nullopt;
    std::fseek(f, 0, SEEK_END);
    long sz = std::ftell(f);
    std::fclose(f);
    if (sz < 0) return std::nullopt;
    return static_cast<uint64_t>(sz);
}
std::optional<WallTime> fileCreationTime(const String&) { return std::nullopt; }
bool hardLinkOrCopyFile(const String& srcPath, const String& dstPath)
{
    if (srcPath.isEmpty() || dstPath.isEmpty()) return false;
    FILE* in = std::fopen(srcPath.utf8().data(), "rb");
    if (!in) return false;
    FILE* out = std::fopen(dstPath.utf8().data(), "wb");
    if (!out) { std::fclose(in); return false; }
    unsigned char buf[4096];
    size_t n = 0;
    while ((n = std::fread(buf, 1, sizeof(buf), in)) > 0) {
        if (std::fwrite(buf, 1, n, out) != n) { std::fclose(in); std::fclose(out); return false; }
    }
    std::fclose(in);
    std::fclose(out);
    return true;
}

String pathByAppendingComponents(StringView path, std::span<const StringView> components)
{
    StringBuilder builder;
    builder.append(path);
    for (auto component : components) {
        if (!builder.isEmpty() && builder[builder.length() - 1] != '\\' && builder[builder.length() - 1] != '/')
            builder.append('\\');
        builder.append(component);
    }
    return builder.toString();
}

} // namespace FileSystemImpl
} // namespace WTF

namespace PAL {

void systemBeep() {}

void KillRing::append(const String&) {}
void KillRing::prepend(const String&) {}
String KillRing::yank() { return { }; }
void KillRing::startNewSequence() {}
void KillRing::setToYankedState() {}

namespace Crypto {

struct CryptoDigestContext {
    EVP_MD_CTX* mdCtx { nullptr };
    const EVP_MD* md { nullptr };
    ~CryptoDigestContext()
    {
        if (mdCtx)
            EVP_MD_CTX_free(mdCtx);
    }
};

CryptoDigest::CryptoDigest()
    : m_context(std::make_unique<CryptoDigestContext>())
{
}

CryptoDigest::~CryptoDigest() = default;

std::unique_ptr<CryptoDigest> CryptoDigest::create(Algorithm algorithm)
{
    const EVP_MD* md = nullptr;
    switch (algorithm) {
    case Algorithm::SHA_1: md = EVP_sha1(); break;
    case Algorithm::DEPRECATED_SHA_224: md = EVP_sha224(); break;
    case Algorithm::SHA_256: md = EVP_sha256(); break;
    case Algorithm::SHA_384: md = EVP_sha384(); break;
    case Algorithm::SHA_512: md = EVP_sha512(); break;
    }
    if (!md)
        return nullptr;
    auto digest = std::unique_ptr<CryptoDigest>(new CryptoDigest());
    digest->m_context->md = md;
    digest->m_context->mdCtx = EVP_MD_CTX_new();
    if (!digest->m_context->mdCtx || !EVP_DigestInit_ex(digest->m_context->mdCtx, md, nullptr))
        return nullptr;
    return digest;
}

void CryptoDigest::addBytes(std::span<const uint8_t> input)
{
    if (m_context && m_context->mdCtx && !input.empty())
        EVP_DigestUpdate(m_context->mdCtx, input.data(), input.size());
}

Vector<uint8_t> CryptoDigest::computeHash()
{
    if (!m_context || !m_context->mdCtx)
        return { };
    EVP_MD_CTX* tmp = EVP_MD_CTX_new();
    if (!tmp)
        return { };
    unsigned char out[EVP_MAX_MD_SIZE];
    unsigned outLen = 0;
    bool ok = (EVP_MD_CTX_copy_ex(tmp, m_context->mdCtx) == 1) &&
              (EVP_DigestFinal_ex(tmp, out, &outLen) == 1);
    EVP_MD_CTX_free(tmp);
    if (!ok)
        return { };
    return Vector<uint8_t>(std::span<const uint8_t>(out, outLen));
}

} // namespace Crypto
} // namespace PAL

namespace WebCore {

// --- Themes ---
class RenderThemeXbox360 final : public RenderTheme {
public:
    RenderThemeXbox360() = default;
};

RenderTheme& RenderTheme::singleton()
{
    static NeverDestroyed<RenderThemeXbox360> theme;
    return theme.get();
}

class ThemeXbox360 final : public Theme {
public:
    ThemeXbox360() = default;
};

Theme& Theme::singleton()
{
    static NeverDestroyed<ThemeXbox360> theme;
    return theme.get();
}

ScrollbarTheme& ScrollbarTheme::nativeTheme()
{
    static NeverDestroyed<ScrollbarTheme> theme;
    return theme.get();
}

// --- Screen metrics (Xbox 360 1280x720 32bpp sRGB) ---
FloatRect screenRect(Widget*) { return FloatRect(0, 0, 1280, 720); }
FloatRect screenAvailableRect(Widget*) { return FloatRect(0, 0, 1280, 720); }
int screenDepth(Widget*) { return 32; }
int screenDepthPerComponent(Widget*) { return 8; }
bool screenIsMonochrome(Widget*) { return false; }
bool screenSupportsExtendedColor(Widget*) { return false; }
bool screenHasInvertedColors() { return false; }
DestinationColorSpace screenColorSpace(Widget*) { return DestinationColorSpace::SRGB(); }

// --- Font extras ---
void FontPlatformData::updateSize(float)
{
}

FcPattern* FontPlatformData::fcPattern() const
{
    return m_pattern.get();
}

bool FontPlatformData::isFixedPitch() const
{
    return m_fixedWidth;
}

Vector<FontPlatformData::FontVariationAxis> FontPlatformData::variationAxes(ShouldLocalizeAxisNames) const
{
    return { };
}

Vector<FontSelectionCapabilities> FontCache::getFontSelectionCapabilitiesInFamily(const AtomString&, AllowUserInstalledFonts)
{
    return { };
}

// FontCustomPlatformData is implemented in xbox_font_provider.cpp (TTF/OTF/WOFF1/WOFF2)

// --- Accessibility platform hooks ---
void AXObjectCache::attachWrapper(AccessibilityObject&) {}
void AXObjectCache::postPlatformNotification(AccessibilityObject&, AXNotification) {}
void AXObjectCache::nodeTextChangePlatformNotification(AccessibilityObject*, AXTextChange, unsigned, const String&) {}
void AXObjectCache::frameLoadingEventPlatformNotification(RenderView*, AXLoadingEvent) {}
void AXObjectCache::platformHandleFocusedUIElementChanged(AccessibilityObject*, AccessibilityObject*) {}
void AXObjectCache::platformPerformDeferredCacheUpdate() {}
void AXObjectCache::handleScrolledToAnchor(const Node&) {}

// --- Pasteboard / Drag / Editor / Keyboard ---
Pasteboard::Pasteboard(std::unique_ptr<PasteboardContext>&& context)
    : m_context(WTF::move(context))
{
}

std::unique_ptr<Pasteboard> Pasteboard::createForCopyAndPaste(std::unique_ptr<PasteboardContext>&& context)
{
    return makeUnique<Pasteboard>(WTF::move(context));
}

std::unique_ptr<Pasteboard> Pasteboard::createForDragAndDrop(std::unique_ptr<PasteboardContext>&& context)
{
    return makeUnique<Pasteboard>(WTF::move(context));
}

std::unique_ptr<Pasteboard> Pasteboard::create(const DragData&)
{
    return makeUnique<Pasteboard>(nullptr);
}

bool Pasteboard::hasData()
{
    char tmp[8];
    return xc_clipboard_get(tmp, sizeof(tmp)) > 0;
}
Vector<String> Pasteboard::typesSafeForBindings(const String&)
{
    return hasData() ? Vector<String> { "text/plain"_s } : Vector<String> { };
}
Vector<String> Pasteboard::typesForLegacyUnsafeBindings() { return typesSafeForBindings(emptyString()); }
String Pasteboard::readOrigin() { return { }; }
String Pasteboard::readString(const String&)
{
    char buf[2048];
    unsigned n = xc_clipboard_get(buf, sizeof(buf));
    return n ? String::fromUTF8(std::span<const char>(buf, n)) : emptyString();
}
String Pasteboard::readStringInCustomData(const String& type) { return readString(type); }
void Pasteboard::writeString(const String&, const String& data)
{
    xc_clipboard_set(data.utf8().data());
}
void Pasteboard::clear() { xc_clipboard_set(""); }
void Pasteboard::clear(const String&) { xc_clipboard_set(""); }
void Pasteboard::read(PasteboardPlainText& text, PlainTextURLReadingPolicy, std::optional<size_t>)
{
    text.text = readString("text/plain"_s);
}
void Pasteboard::read(PasteboardWebContentReader&, WebContentReadingPolicy, std::optional<size_t>) {}
void Pasteboard::read(PasteboardFileReader&, std::optional<size_t>) {}
void Pasteboard::write(const Color&) {}
void Pasteboard::write(const PasteboardURL& url) { xc_clipboard_set(url.url.string().utf8().data()); }
void Pasteboard::writeTrustworthyWebURLsPboardType(const PasteboardURL& url) { write(url); }
void Pasteboard::write(const PasteboardImage&) {}
void Pasteboard::write(const PasteboardBuffer&) {}
void Pasteboard::write(const PasteboardWebContent&) {}
void Pasteboard::writeCustomData(const Vector<PasteboardCustomData>&) {}
Pasteboard::FileContentState Pasteboard::fileContentState() { return FileContentState::NoFileOrImageData; }
bool Pasteboard::canSmartReplace() { return false; }
void Pasteboard::writeMarkup(const String& markup) { xc_clipboard_set(markup.utf8().data()); }
void Pasteboard::writePlainText(const String& text, SmartReplaceOption) { xc_clipboard_set(text.utf8().data()); }
void Pasteboard::setDragImage(DragImage, const IntPoint&) {}

class JSDOMGlobalObject;
class OffscreenCanvas;
JSC::JSValue toJS(JSC::JSGlobalObject*, JSDOMGlobalObject*, OffscreenCanvas&)
{
    return JSC::jsNull();
}

bool DragData::containsURL(FilenameConversionPolicy) const { return false; }
bool DragData::containsPlainText() const { return false; }
bool DragData::containsCompatibleContent(DraggingPurpose) const { return false; }
String DragData::asURL(FilenameConversionPolicy, String*) const { return { }; }
String DragData::asPlainText() const { return { }; }
Vector<String> DragData::asFilenames() const { return { }; }
Color DragData::asColor() const { return Color::transparentBlack; }
bool DragData::canSmartReplace() const { return false; }
bool DragData::containsColor() const { return false; }
bool DragData::containsFiles() const { return false; }
unsigned DragData::numberOfFiles() const { return 0; }
bool DragData::shouldMatchStyleOnDrop() const { return false; }

const int DragController::MaxOriginalImageArea = 1500 * 1500;
const int DragController::DragIconRightInset = 7;
const int DragController::DragIconBottomInset = 3;
const float DragController::DragImageAlpha = 0.75f;

bool DragController::isCopyKeyDown(const DragData&) { return false; }
std::optional<DragOperation> DragController::dragOperation(const DragData&) { return std::nullopt; }
const IntSize& DragController::maxDragImageSize()
{
    static const IntSize maxSize(400, 400);
    return maxSize;
}
void DragController::cleanupAfterSystemDrag() {}
void DragController::declareAndWriteDragImage(DataTransfer&, Element&, const URL&, const String&) {}

void Editor::writeImageToPasteboard(Pasteboard&, Element&, const URL&, const String&) {}
void Editor::writeSelectionToPasteboard(Pasteboard&) {}
void Editor::platformCopyFont() {}
void Editor::platformPasteFont() {}
void Editor::pasteWithPasteboard(Pasteboard*, OptionSet<PasteOption>) {}
RefPtr<DocumentFragment> Editor::webContentFromPasteboard(Pasteboard&, const SimpleRange&, bool, bool&) { return nullptr; }

OptionSet<PlatformEventModifier> PlatformKeyboardEvent::currentStateOfModifierKeys() { return { }; }
void PlatformKeyboardEvent::disambiguateKeyDownEvent(PlatformEventType, bool) {}

// --- Network / MIME / PublicSuffix ---
String MIMETypeRegistry::mimeTypeForExtension(StringView ext)
{
    if (equalLettersIgnoringASCIICase(ext, "html"_s) || equalLettersIgnoringASCIICase(ext, "htm"_s)) return "text/html"_s;
    if (equalLettersIgnoringASCIICase(ext, "css"_s)) return "text/css"_s;
    if (equalLettersIgnoringASCIICase(ext, "js"_s) || equalLettersIgnoringASCIICase(ext, "mjs"_s)) return "text/javascript"_s;
    if (equalLettersIgnoringASCIICase(ext, "json"_s)) return "application/json"_s;
    if (equalLettersIgnoringASCIICase(ext, "xml"_s) || equalLettersIgnoringASCIICase(ext, "xhtml"_s)) return "application/xml"_s;
    if (equalLettersIgnoringASCIICase(ext, "svg"_s)) return "image/svg+xml"_s;
    if (equalLettersIgnoringASCIICase(ext, "txt"_s)) return "text/plain"_s;
    if (equalLettersIgnoringASCIICase(ext, "png"_s)) return "image/png"_s;
    if (equalLettersIgnoringASCIICase(ext, "jpg"_s) || equalLettersIgnoringASCIICase(ext, "jpeg"_s)) return "image/jpeg"_s;
    if (equalLettersIgnoringASCIICase(ext, "webp"_s)) return "image/webp"_s;
    if (equalLettersIgnoringASCIICase(ext, "gif"_s)) return "image/gif"_s;
    if (equalLettersIgnoringASCIICase(ext, "bmp"_s)) return "image/bmp"_s;
    if (equalLettersIgnoringASCIICase(ext, "ico"_s)) return "image/x-icon"_s;
    if (equalLettersIgnoringASCIICase(ext, "woff2"_s)) return "font/woff2"_s;
    if (equalLettersIgnoringASCIICase(ext, "woff"_s)) return "font/woff"_s;
    if (equalLettersIgnoringASCIICase(ext, "ttf"_s)) return "font/ttf"_s;
    if (equalLettersIgnoringASCIICase(ext, "otf"_s)) return "font/otf"_s;
    if (equalLettersIgnoringASCIICase(ext, "mp3"_s)) return "audio/mpeg"_s;
    if (equalLettersIgnoringASCIICase(ext, "wav"_s)) return "audio/wav"_s;
    if (equalLettersIgnoringASCIICase(ext, "ogg"_s)) return "audio/ogg"_s;
    if (equalLettersIgnoringASCIICase(ext, "mp4"_s)) return "video/mp4"_s;
    if (equalLettersIgnoringASCIICase(ext, "webm"_s)) return "video/webm"_s;
    if (equalLettersIgnoringASCIICase(ext, "mpg"_s) || equalLettersIgnoringASCIICase(ext, "mpeg"_s)) return "video/mpeg"_s;
    if (equalLettersIgnoringASCIICase(ext, "wasm"_s)) return "application/wasm"_s;
    if (equalLettersIgnoringASCIICase(ext, "pdf"_s)) return "application/pdf"_s;
    return { };
}

String MIMETypeRegistry::preferredExtensionForMIMEType(const String& mimeType)
{
    if (equalLettersIgnoringASCIICase(mimeType, "text/html"_s)) return "html"_s;
    if (equalLettersIgnoringASCIICase(mimeType, "text/css"_s)) return "css"_s;
    if (equalLettersIgnoringASCIICase(mimeType, "text/javascript"_s) || equalLettersIgnoringASCIICase(mimeType, "application/javascript"_s)) return "js"_s;
    if (equalLettersIgnoringASCIICase(mimeType, "application/json"_s)) return "json"_s;
    if (equalLettersIgnoringASCIICase(mimeType, "image/png"_s)) return "png"_s;
    if (equalLettersIgnoringASCIICase(mimeType, "image/jpeg"_s)) return "jpg"_s;
    if (equalLettersIgnoringASCIICase(mimeType, "image/webp"_s)) return "webp"_s;
    if (equalLettersIgnoringASCIICase(mimeType, "image/svg+xml"_s)) return "svg"_s;
    return { };
}

Vector<String> MIMETypeRegistry::extensionsForMIMEType(const String&) { return { }; }
bool MIMETypeRegistry::isApplicationPluginMIMEType(const String&) { return false; }

bool PublicSuffixStore::platformIsPublicSuffix(StringView) const { return false; }
String PublicSuffixStore::platformTopPrivatelyControlledDomain(StringView domain) const { return domain.toString(); }

void NetworkStateNotifier::updateStateWithoutNotifying() { m_isOnLine = true; }
void NetworkStateNotifier::startObserving() { m_isOnLine = true; }

NetworkStorageSession::NetworkStorageSession(PAL::SessionID sessionID, NetworkingContext* context)
    : m_sessionID(sessionID)
    , m_context(context)
{
}

NetworkStorageSession::~NetworkStorageSession() = default;

std::pair<String, bool> NetworkStorageSession::cookiesForDOM(const URL&, const SameSiteInfo&, const URL& url, std::optional<FrameIdentifier>, std::optional<PageIdentifier>, IncludeSecureCookies, ApplyTrackingPrevention, ShouldRelaxThirdPartyCookieBlocking, IsKnownCrossSiteTracker) const
{
    char buf[2048];
    unsigned n = xc_cookie_jar_get(url.string().utf8().data(), 1, buf, sizeof(buf));
    return { n ? String::fromUTF8(std::span<const char>(buf, n)) : emptyString(), false };
}

void NetworkStorageSession::setCookiesFromDOM(const URL&, const SameSiteInfo&, const URL& url, std::optional<FrameIdentifier>, std::optional<PageIdentifier>, ApplyTrackingPrevention, RequiresScriptTrackingPrivacy, const String& cookieString, ShouldRelaxThirdPartyCookieBlocking, IsKnownCrossSiteTracker) const
{
    CString u8 = url.string().utf8();
    CString c8 = cookieString.utf8();
    xc_cookie_jar_set(u8.data(), c8.data(), 1);
    xc_https_inject_dom_cookie(u8.data(), c8.data());
}

std::pair<String, bool> NetworkStorageSession::cookieRequestHeaderFieldValue(const URL&, const SameSiteInfo&, const URL& url, std::optional<FrameIdentifier>, std::optional<PageIdentifier>, IncludeSecureCookies, ApplyTrackingPrevention, ShouldRelaxThirdPartyCookieBlocking, IsKnownCrossSiteTracker) const
{
    char buf[2048];
    unsigned n = xc_cookie_jar_get(url.string().utf8().data(), 0, buf, sizeof(buf));
    return { n ? String::fromUTF8(std::span<const char>(buf, n)) : emptyString(), false };
}

bool NetworkStorageSession::getRawCookies(const URL&, const SameSiteInfo&, const URL&, std::optional<FrameIdentifier>, std::optional<PageIdentifier>, ApplyTrackingPrevention, ShouldRelaxThirdPartyCookieBlocking, Vector<Cookie>&) const
{
    return false;
}

void NetworkStorageSession::setCookie(const Cookie& cookie)
{
    StringBuilder sb;
    sb.append(cookie.name, '=', cookie.value);
    if (!cookie.domain.isEmpty())
        sb.append("; Domain="_s, cookie.domain);
    if (!cookie.path.isEmpty())
        sb.append("; Path="_s, cookie.path);
    if (cookie.secure)
        sb.append("; Secure"_s);
    if (cookie.httpOnly)
        sb.append("; HttpOnly"_s);
    String urlStr = makeString(cookie.secure ? "https://"_s : "http://"_s, cookie.domain.isEmpty() ? "localhost"_s : cookie.domain, cookie.path.isEmpty() ? "/"_s : cookie.path);
    xc_cookie_jar_set(urlStr.utf8().data(), sb.toString().utf8().data(), 0);
}

void NetworkStorageSession::deleteCookie(const URL& url, const URL&, const String& cookieName, CompletionHandler<void()>&& completionHandler) const
{
    xc_cookie_jar_delete(url.string().utf8().data(), cookieName.utf8().data());
    completionHandler();
}

void NetworkStorageSession::deleteCookiesForHostnames(std::span<const String> hostnames, IncludeHttpOnlyCookies, ScriptWrittenCookiesOnly, CompletionHandler<void()>&& completionHandler)
{
    for (const auto& h : hostnames)
        xc_cookie_jar_delete_host(h.utf8().data());
    completionHandler();
}

ResourceHandleInternal::~ResourceHandleInternal() = default;

ResourceHandle::~ResourceHandle() = default;
bool ResourceHandle::start() { return false; }
void ResourceHandle::cancel() {}
void ResourceHandle::platformSetDefersLoading(bool) {}
void ResourceHandle::platformLoadResourceSynchronously(NetworkingContext*, const ResourceRequest&, StoredCredentialsPolicy, SecurityOrigin*, ResourceError&, ResourceResponse&, Vector<uint8_t>&) {}
void ResourceHandle::receivedCredential(const AuthenticationChallenge&, const Credential&) {}
void ResourceHandle::receivedRequestToContinueWithoutCredential(const AuthenticationChallenge&) {}
void ResourceHandle::receivedCancellation(const AuthenticationChallenge&) {}
void ResourceHandle::receivedRequestToPerformDefaultHandling(const AuthenticationChallenge&) {}
void ResourceHandle::receivedChallengeRejection(const AuthenticationChallenge&) {}

ResourceError SynchronousLoaderClient::platformBadResponseError()
{
    return ResourceError();
}

void SynchronousLoaderClient::didReceiveAuthenticationChallenge(ResourceHandle*, const AuthenticationChallenge&) {}

static void appendPngChunk(Vector<uint8_t>& out, const char type[4], const uint8_t* data, uint32_t len)
{
    uint8_t hdr[8] = {
        (uint8_t)(len >> 24), (uint8_t)(len >> 16), (uint8_t)(len >> 8), (uint8_t)len,
        (uint8_t)type[0], (uint8_t)type[1], (uint8_t)type[2], (uint8_t)type[3]
    };
    out.append(std::span<const uint8_t>(hdr, 8));
    if (len && data)
        out.append(std::span<const uint8_t>(data, len));
    uLong crc = crc32(0L, Z_NULL, 0);
    crc = crc32(crc, hdr + 4, 4);
    if (len && data)
        crc = crc32(crc, data, len);
    uint8_t cbytes[4] = { (uint8_t)(crc >> 24), (uint8_t)(crc >> 16), (uint8_t)(crc >> 8), (uint8_t)crc };
    out.append(std::span<const uint8_t>(cbytes, 4));
}

Vector<uint8_t> platformEncodeData(const NativeImage& image, const String&, std::optional<double>)
{
    cairo_surface_t* surf = image.platformImage().get();
    if (!surf || cairo_surface_get_type(surf) != CAIRO_SURFACE_TYPE_IMAGE)
        return { };
    cairo_surface_flush(surf);
    cairo_format_t fmt = cairo_image_surface_get_format(surf);
    if (fmt != CAIRO_FORMAT_ARGB32 && fmt != CAIRO_FORMAT_RGB24)
        return { };
    int w = cairo_image_surface_get_width(surf);
    int h = cairo_image_surface_get_height(surf);
    int stride = cairo_image_surface_get_stride(surf);
    const uint8_t* src = cairo_image_surface_get_data(surf);
    if (w <= 0 || h <= 0 || !src)
        return { };

    Vector<uint8_t> raw;
    raw.reserveInitialCapacity(static_cast<size_t>(h) * (1u + static_cast<size_t>(w) * 4u));
    const bool isRgb24 = (fmt == CAIRO_FORMAT_RGB24);
    for (int y = 0; y < h; ++y) {
        raw.append(0); // filter type None
        const uint32_t* row = reinterpret_cast<const uint32_t*>(src + y * stride);
        for (int x = 0; x < w; ++x) {
            uint32_t px = row[x]; // PPC32BE Cairo ARGB32 (premultiplied) or RGB24
            uint8_t a = isRgb24 ? 255u : (uint8_t)((px >> 24) & 0xFFu);
            uint8_t r = (uint8_t)((px >> 16) & 0xFFu);
            uint8_t g = (uint8_t)((px >> 8) & 0xFFu);
            uint8_t b = (uint8_t)(px & 0xFFu);
            if (!isRgb24 && a > 0 && a < 255) {
                r = (uint8_t)std::min(255u, ((unsigned)r * 255u) / a);
                g = (uint8_t)std::min(255u, ((unsigned)g * 255u) / a);
                b = (uint8_t)std::min(255u, ((unsigned)b * 255u) / a);
            }
            raw.append(r); raw.append(g); raw.append(b); raw.append(a);
        }
    }
    uLongf compCap = compressBound(static_cast<uLong>(raw.size()));
    Vector<uint8_t> comp(compCap);
    if (compress2(comp.mutableSpan().data(), &compCap, raw.span().data(), static_cast<uLong>(raw.size()), Z_DEFAULT_COMPRESSION) != Z_OK)
        return { };
    comp.shrink(static_cast<size_t>(compCap));

    Vector<uint8_t> png;
    static const uint8_t kSig[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
    png.append(std::span<const uint8_t>(kSig, 8));
    uint8_t ihdr[13] = {
        (uint8_t)(w >> 24), (uint8_t)(w >> 16), (uint8_t)(w >> 8), (uint8_t)w,
        (uint8_t)(h >> 24), (uint8_t)(h >> 16), (uint8_t)(h >> 8), (uint8_t)h,
        8, 6, 0, 0, 0
    };
    appendPngChunk(png, "IHDR", ihdr, 13);
    appendPngChunk(png, "IDAT", comp.span().data(), static_cast<uint32_t>(comp.size()));
    appendPngChunk(png, "IEND", nullptr, 0);
    return png;
}

// --- SharedMemory / ShareableBitmap / GraphicsLayer / ImageDecoder ---
SharedMemory::~SharedMemory() = default;
RefPtr<SharedMemory> SharedMemory::allocate(size_t) { return nullptr; }
RefPtr<SharedMemory> SharedMemory::map(Handle&&, Protection, CopyOnWrite) { return nullptr; }
auto SharedMemory::createHandle(Protection) -> std::optional<Handle> { return std::nullopt; }

std::optional<DestinationColorSpace> ShareableBitmapConfiguration::validateColorSpace(std::optional<DestinationColorSpace> cs)
{
    return cs.value_or(DestinationColorSpace::SRGB());
}
CheckedUint32 ShareableBitmapConfiguration::calculateBitsPerComponent(const DestinationColorSpace&) { return 8; }
CheckedUint32 ShareableBitmapConfiguration::calculateBytesPerPixel(const DestinationColorSpace&) { return 4; }
CheckedUint32 ShareableBitmapConfiguration::calculateBytesPerRow(const IntSize& size, const DestinationColorSpace&) { return CheckedUint32(size.width()) * 4; }

RefPtr<Image> ShareableBitmap::createImage() { return nullptr; }
std::unique_ptr<GraphicsContext> ShareableBitmap::createGraphicsContext() { return nullptr; }

Ref<GraphicsLayer> GraphicsLayer::create(GraphicsLayerFactory*, GraphicsLayerClient&, Type)
{
    RELEASE_ASSERT_NOT_REACHED();
}

// ScalableImageDecoder::create is implemented in xbox_image_decoder.cpp (PNG/JPEG/GIF/BMP via stb_image)

// --- KeyedCoding / Hyphenation ---
std::unique_ptr<KeyedEncoder> KeyedEncoder::encoder() { return nullptr; }
std::unique_ptr<KeyedDecoder> KeyedDecoder::decoder(std::span<const uint8_t>) { return nullptr; }
bool canHyphenate(const AtomString&) { return false; }
size_t lastHyphenLocation(StringView, size_t, const AtomString&) { return 0; }

// --- WebCrypto platform hooks wired to real BoringSSL (EVP_MD / EVP_CIPHER) ---
void CryptoAlgorithmRegistry::platformRegisterAlgorithms()
{
    registerAlgorithm<CryptoAlgorithmSHA1>();
    registerAlgorithm<CryptoAlgorithmSHA256>();
    registerAlgorithm<CryptoAlgorithmSHA384>();
    registerAlgorithm<CryptoAlgorithmSHA512>();
    registerAlgorithm<CryptoAlgorithmAESCBC>();
    registerAlgorithm<CryptoAlgorithmAESCTR>();
    registerAlgorithm<CryptoAlgorithmAESGCM>();
    registerAlgorithm<CryptoAlgorithmAESKW>();
    registerAlgorithm<CryptoAlgorithmHMAC>();
    registerAlgorithm<CryptoAlgorithmPBKDF2>();
    registerAlgorithm<CryptoAlgorithmHKDF>();
    registerAlgorithm<CryptoAlgorithmRSASSA_PKCS1_v1_5>();
    registerAlgorithm<CryptoAlgorithmRSA_PSS>();
    registerAlgorithm<CryptoAlgorithmRSA_OAEP>();
    registerAlgorithm<CryptoAlgorithmECDSA>();
    registerAlgorithm<CryptoAlgorithmECDH>();
}
std::optional<Vector<uint8_t>> defaultWebCryptoMasterKey() { return std::nullopt; }

static const EVP_CIPHER* aesCbcCipherForKeyLen(size_t len)
{
    if (len == 16) return EVP_aes_128_cbc();
    if (len == 24) return EVP_aes_192_cbc();
    if (len == 32) return EVP_aes_256_cbc();
    return nullptr;
}

ExceptionOr<Vector<uint8_t>> CryptoAlgorithmAESCBC::platformEncrypt(const CryptoAlgorithmAesCbcCfbParams& params, const CryptoKeyAES& key, const Vector<uint8_t>& plainText, Padding padding)
{
    const EVP_CIPHER* cipher = aesCbcCipherForKeyLen(key.key().size());
    if (!cipher || params.ivVector().size() != 16)
        return Exception { ExceptionCode::OperationError };
    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    if (!ctx)
        return Exception { ExceptionCode::OperationError };
    Vector<uint8_t> out(plainText.size() + 32);
    int outLen1 = 0, outLen2 = 0;
    bool ok = EVP_EncryptInit_ex(ctx, cipher, nullptr, key.key().span().data(), params.ivVector().span().data()) == 1
        && EVP_CIPHER_CTX_set_padding(ctx, padding == Padding::Yes ? 1 : 0) == 1
        && (plainText.isEmpty() || EVP_EncryptUpdate(ctx, out.mutableSpan().data(), &outLen1, plainText.span().data(), static_cast<int>(plainText.size())) == 1)
        && EVP_EncryptFinal_ex(ctx, out.mutableSpan().data() + outLen1, &outLen2) == 1;
    EVP_CIPHER_CTX_free(ctx);
    if (!ok)
        return Exception { ExceptionCode::OperationError };
    out.shrink(static_cast<size_t>(outLen1 + outLen2));
    return out;
}

ExceptionOr<Vector<uint8_t>> CryptoAlgorithmAESCBC::platformDecrypt(const CryptoAlgorithmAesCbcCfbParams& params, const CryptoKeyAES& key, const Vector<uint8_t>& cipherText, Padding padding)
{
    const EVP_CIPHER* cipher = aesCbcCipherForKeyLen(key.key().size());
    if (!cipher || params.ivVector().size() != 16)
        return Exception { ExceptionCode::OperationError };
    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    if (!ctx)
        return Exception { ExceptionCode::OperationError };
    Vector<uint8_t> out(cipherText.size() + 32);
    int outLen1 = 0, outLen2 = 0;
    bool ok = EVP_DecryptInit_ex(ctx, cipher, nullptr, key.key().span().data(), params.ivVector().span().data()) == 1
        && EVP_CIPHER_CTX_set_padding(ctx, padding == Padding::Yes ? 1 : 0) == 1
        && (cipherText.isEmpty() || EVP_DecryptUpdate(ctx, out.mutableSpan().data(), &outLen1, cipherText.span().data(), static_cast<int>(cipherText.size())) == 1)
        && EVP_DecryptFinal_ex(ctx, out.mutableSpan().data() + outLen1, &outLen2) == 1;
    EVP_CIPHER_CTX_free(ctx);
    if (!ok)
        return Exception { ExceptionCode::OperationError };
    out.shrink(static_cast<size_t>(outLen1 + outLen2));
    return out;
}
ExceptionOr<Vector<uint8_t>> CryptoAlgorithmAESCFB::platformEncrypt(const CryptoAlgorithmAesCbcCfbParams&, const CryptoKeyAES&, const Vector<uint8_t>&)
{
    return Exception { ExceptionCode::NotSupportedError };
}
ExceptionOr<Vector<uint8_t>> CryptoAlgorithmAESCFB::platformDecrypt(const CryptoAlgorithmAesCbcCfbParams&, const CryptoKeyAES&, const Vector<uint8_t>&)
{
    return Exception { ExceptionCode::NotSupportedError };
}

// CryptoKeyRSA::* and CryptoAlgorithmRSA*::* are provided by upstream WebCore crypto/openssl/*OpenSSL.cpp

ExceptionOr<Vector<uint8_t>> CryptoAlgorithmPBKDF2::platformDeriveBits(const CryptoAlgorithmPbkdf2Params& params, const CryptoKeyRaw& key, size_t length)
{
    if (!length || (length % 8))
        return Exception { ExceptionCode::OperationError };
    const EVP_MD* md = nullptr;
    switch (params.hashIdentifier) {
    case CryptoAlgorithmIdentifier::SHA_1: md = EVP_sha1(); break;
    case CryptoAlgorithmIdentifier::SHA_256: md = EVP_sha256(); break;
    case CryptoAlgorithmIdentifier::SHA_384: md = EVP_sha384(); break;
    case CryptoAlgorithmIdentifier::SHA_512: md = EVP_sha512(); break;
    default: return Exception { ExceptionCode::NotSupportedError };
    }
    Vector<uint8_t> out(length / 8);
    int ok = PKCS5_PBKDF2_HMAC(
        reinterpret_cast<const char*>(key.key().span().data()), static_cast<int>(key.key().size()),
        params.saltVector().span().data(), static_cast<int>(params.saltVector().size()),
        static_cast<int>(params.iterations), md, static_cast<int>(out.size()), out.mutableSpan().data());
    if (ok != 1)
        return Exception { ExceptionCode::OperationError };
    return out;
}

// Optional live HTTP/HTTPS subresource fetcher registered by Stage 6/7/8 browser bridge
typedef int (*xc_subresource_fetch_fn)(
    const char* url,
    unsigned char** out_body,
    unsigned* out_len,
    unsigned* out_status,
    char* out_mime,
    unsigned mime_cap);
typedef void (*xc_subresource_free_fn)(unsigned char* body);

static xc_subresource_fetch_fn g_subresource_fetch = nullptr;
static xc_subresource_free_fn g_subresource_free = nullptr;

extern "C" void xc_set_subresource_fetcher(xc_subresource_fetch_fn fetch_fn, xc_subresource_free_fn free_fn)
{
    g_subresource_fetch = fetch_fn;
    g_subresource_free = free_fn;
}

// --- Xbox 360 single-process BlobRegistry (URL.createObjectURL + blob: fetch) ---
class XboxBlobRegistry final : public BlobRegistry {
public:
    void registerInternalFileBlobURL(const URL& url, Ref<BlobDataFileReference>&& ref, const String&, const String& contentType) override
    {
        trackUrl(url);
        m_impl.registerInternalFileBlobURL(url, WTF::move(ref), contentType);
    }
    void registerInternalBlobURL(const URL& url, Vector<BlobPart>&& parts, const String& contentType) override
    {
        trackUrl(url);
        m_impl.registerInternalBlobURL(url, WTF::move(parts), contentType);
    }
    void registerBlobURL(const URL& url, const URL& srcURL, const PolicyContainer& policy, const std::optional<SecurityOriginData>& topOrigin) override
    {
        trackUrl(url);
        m_impl.registerBlobURL(url, srcURL, policy, topOrigin);
    }
    void registerInternalBlobURLOptionallyFileBacked(const URL& url, const URL& srcURL, RefPtr<BlobDataFileReference>&& ref, const String& contentType) override
    {
        trackUrl(url);
        m_impl.registerInternalBlobURLOptionallyFileBacked(url, srcURL, WTF::move(ref), contentType, { });
    }
    void registerInternalBlobURLForSlice(const URL& url, const URL& srcURL, long long start, long long end, const String& contentType) override
    {
        trackUrl(url);
        m_impl.registerInternalBlobURLForSlice(url, srcURL, start, end, contentType);
    }
    void unregisterBlobURL(const URL& url, const std::optional<SecurityOriginData>& topOrigin) override
    {
        m_impl.unregisterBlobURL(url, topOrigin);
    }
    void registerBlobURLHandle(const URL& url, const std::optional<SecurityOriginData>& topOrigin) override
    {
        m_impl.registerBlobURLHandle(url, topOrigin);
    }
    void unregisterBlobURLHandle(const URL& url, const std::optional<SecurityOriginData>& topOrigin) override
    {
        m_impl.unregisterBlobURLHandle(url, topOrigin);
    }
    String blobType(const URL& url) override { return m_impl.blobType(url); }
    unsigned long long blobSize(const URL& url) override { return m_impl.blobSize(url); }
    void writeBlobsToTemporaryFilesForIndexedDB(const Vector<String>& urls, CompletionHandler<void(Vector<String>&&)>&& completion) override
    {
        m_impl.writeBlobsToTemporaryFilesForIndexedDB(urls, WTF::move(completion));
    }
    BlobRegistryImpl* blobRegistryImpl() override { return &m_impl; }

    void clearAllBlobs()
    {
        for (const auto& u : m_trackedUrls)
            m_impl.unregisterBlobURL(u, std::nullopt);
        m_trackedUrls.clear();
    }

private:
    void trackUrl(const URL& url)
    {
        if (m_trackedUrls.size() >= 256) {
            m_impl.unregisterBlobURL(m_trackedUrls.first(), std::nullopt);
            m_trackedUrls.removeAt(0);
        }
        m_trackedUrls.append(url);
    }
    BlobRegistryImpl m_impl;
    Vector<URL> m_trackedUrls;
};

static XboxBlobRegistry& xboxBlobRegistrySingleton()
{
    static NeverDestroyed<XboxBlobRegistry> reg;
    return reg.get();
}

extern "C" void xc_xbox_blob_registry_clear(void)
{
    xboxBlobRegistrySingleton().clearAllBlobs();
}

static bool readBlobUrlBytes(const URL& url, Vector<uint8_t>& outBytes, String& outMime)
{
    BlobData* bd = xboxBlobRegistrySingleton().blobRegistryImpl()->blobDataFromURL(url);
    if (!bd)
        return false;
    outMime = bd->contentType().isEmpty() ? "application/octet-stream"_s : bd->contentType();
    for (const auto& item : bd->items()) {
        item.switchOn(
            [&](const DataSegment& seg) {
                auto span = seg.span();
                size_t off = static_cast<size_t>(std::min<long long>(item.offset(), static_cast<long long>(span.size())));
                size_t len = static_cast<size_t>(std::min<long long>(item.length(), static_cast<long long>(span.size() - off)));
                if (len > 0)
                    outBytes.append(span.subspan(off, len));
            },
            [&](const BlobDataFileReference&) { }
        );
    }
    return true;
}

static void applyRawResponseHeaders(ResourceResponse& resp, const char* rawHeaders)
{
    if (!rawHeaders || !rawHeaders[0])
        return;
    const char* p = rawHeaders;
    while (*p) {
        const char* nl = std::strchr(p, '\n');
        size_t len = nl ? static_cast<size_t>(nl - p) : std::strlen(p);
        while (len > 0 && (p[len - 1] == '\r' || p[len - 1] == '\n'))
            --len;
        const char* colon = static_cast<const char*>(std::memchr(p, ':', len));
        if (colon && colon > p) {
            String name = String::fromUTF8(std::span<const char>(p, static_cast<size_t>(colon - p))).trim(isASCIIWhitespace);
            const char* v = colon + 1;
            size_t vlen = len - static_cast<size_t>(v - p);
            String val = String::fromUTF8(std::span<const char>(v, vlen)).trim(isASCIIWhitespace);
            if (!name.isEmpty())
                resp.setHTTPHeaderField(name, val);
        }
        if (!nl) break;
        p = nl + 1;
    }
}

extern "C" const volatile int* xc_nav_cancel_ptr(void);
extern "C" void xc_diag_log(const char* line);
extern "C" unsigned xc_xnet_now_ms(void);

static std::atomic<int> g_active_subresources { 0 };
extern "C" int xc_subresource_active_count(void)
{
    return g_active_subresources.load(std::memory_order_relaxed);
}

struct SubresCacheEntry {
    String url;
    String mime;
    String rawHeaders;
    int status = 200;
    Vector<uint8_t> bytes;
};
static Vector<SubresCacheEntry>* g_subresCache = nullptr;
static size_t g_subresCacheBytes = 0;

static bool isBlockedTelemetryUrl(const char* url)
{
    if (!url) return true;
    return std::strstr(url, "doubleclick.net") != nullptr ||
           std::strstr(url, "googlesyndication.com") != nullptr ||
           std::strstr(url, "google-analytics.com") != nullptr ||
           std::strstr(url, "googletagmanager.com") != nullptr ||
           std::strstr(url, "pagead2.") != nullptr ||
           std::strstr(url, "/generate_204") != nullptr ||
           std::strstr(url, "/gen_204") != nullptr ||
           std::strstr(url, "play.google.com/log") != nullptr ||
           std::strstr(url, "/log_event") != nullptr ||
           std::strstr(url, "/_private/browser/errors") != nullptr ||
           std::strstr(url, "collector.github.com") != nullptr ||
           std::strstr(url, "error-tracking.reddit.com") != nullptr ||
           std::strstr(url, "w3-reporting.reddit.com") != nullptr ||
           std::strstr(url, "/svc/shreddit/events") != nullptr ||
           std::strstr(url, "/sentry-") != nullptr;
}

extern "C" int xc_vela_shields_is_enabled(void);
extern "C" int xc_vela_shields_check_url(const char* url);

static bool should_block_subresource_url(const char* url)
{
    if (!xc_vela_shields_is_enabled()) return false;
    if (xc_vela_shields_check_url(url)) return true;
    return isBlockedTelemetryUrl(url);
}

struct PendingAsyncSubres {
    RefPtr<SubresourceLoader> loader;
    URL url;
    CString urlUtf8;
    bool isGet { true };
    unsigned gen { 0 };
};

static std::atomic<unsigned> g_xbox_net_gen { 1 };
static int g_offline_bench_mode = 0;

/* FATX-safe HTTP Disk Cache (game:\cache\c_<16hex>.vch, up to 128 MB / 256 files) */
struct DiskCacheIndexEntry {
    uint64_t hash { 0 };
    uint32_t bytes { 0 };
};
static Vector<DiskCacheIndexEntry>* g_diskCacheIndex = nullptr;
static size_t g_diskCacheTotalBytes = 0;
static bool g_diskCacheDirReady = false;

static uint64_t fnv1a64(const char* s)
{
    uint64_t h = 14695981039346656037ull;
    if (!s) return h;
    while (*s) {
        h ^= static_cast<unsigned char>(*s++);
        h *= 1099511628211ull;
    }
    return h;
}

extern "C" int xc_rt_mkdir(const char* path);

static void diskCacheEnsureDir()
{
    if (g_diskCacheDirReady) return;
    xc_rt_mkdir("game:\\cache");
    g_diskCacheDirReady = true;
}

static void diskCachePathForHash(uint64_t h, char* out, size_t cap)
{
    ::_snprintf(out, cap - 1, "game:\\cache\\c_%08x%08x.vch",
        static_cast<unsigned>((h >> 32) & 0xffffffffu),
        static_cast<unsigned>(h & 0xffffffffu));
    out[cap - 1] = 0;
}

static void diskCachePut(const char* url, int status, const String& mimeStr, const char* rawHeaders, const Vector<uint8_t>& bytes)
{
    /* Skip tiny <4 KB resources on USB/FATX disk cache to avoid slow flash I/O thrashing */
    if (g_offline_bench_mode || !url || !*url || status != 200 || bytes.size() < 4096u || bytes.size() > 2u * 1024u * 1024u)
        return;
    diskCacheEnsureDir();
    uint64_t h = fnv1a64(url);
    char path[96];
    diskCachePathForHash(h, path, sizeof(path));

    CString mUtf8 = mimeStr.utf8();
    uint32_t mLen = static_cast<uint32_t>(mUtf8.length());
    uint32_t hLen = rawHeaders ? static_cast<uint32_t>(std::strlen(rawHeaders)) : 0u;
    if (hLen > 16384u) hLen = 16384u;
    uint32_t bLen = static_cast<uint32_t>(bytes.size());

    if (!g_diskCacheIndex)
        g_diskCacheIndex = new Vector<DiskCacheIndexEntry>();
    while (g_diskCacheIndex->size() >= 256 || (g_diskCacheTotalBytes + bLen > 128u * 1024u * 1024u && !g_diskCacheIndex->isEmpty())) {
        char oldPath[96];
        diskCachePathForHash(g_diskCacheIndex->first().hash, oldPath, sizeof(oldPath));
        std::remove(oldPath);
        if (g_diskCacheTotalBytes >= g_diskCacheIndex->first().bytes)
            g_diskCacheTotalBytes -= g_diskCacheIndex->first().bytes;
        else
            g_diskCacheTotalBytes = 0;
        g_diskCacheIndex->removeAt(0);
    }

    FILE* fp = std::fopen(path, "wb");
    if (!fp) return;
    static const char kMagic[4] = { 'V', 'C', 'H', '1' };
    uint32_t hdr[4] = { static_cast<uint32_t>(status), mLen, hLen, bLen };
    bool ok = (std::fwrite(kMagic, 1, 4, fp) == 4)
        && (std::fwrite(hdr, sizeof(uint32_t), 4, fp) == 4)
        && (mLen == 0 || std::fwrite(mUtf8.data(), 1, mLen, fp) == mLen)
        && (hLen == 0 || std::fwrite(rawHeaders, 1, hLen, fp) == hLen)
        && (std::fwrite(bytes.span().data(), 1, bLen, fp) == bLen);
    std::fclose(fp);
    if (!ok) {
        std::remove(path);
        return;
    }
    bool found = false;
    for (auto& e : *g_diskCacheIndex) {
        if (e.hash == h) {
            if (g_diskCacheTotalBytes >= e.bytes) g_diskCacheTotalBytes -= e.bytes;
            e.bytes = bLen;
            g_diskCacheTotalBytes += bLen;
            found = true;
            break;
        }
    }
    if (!found) {
        g_diskCacheIndex->append({ h, bLen });
        g_diskCacheTotalBytes += bLen;
    }
}

static bool diskCacheGet(const char* url, int& outStatus, String& outMime, String& outHeaders, Vector<uint8_t>& outBytes)
{
    if (g_offline_bench_mode || !url || !*url)
        return false;
    char path[96];
    diskCachePathForHash(fnv1a64(url), path, sizeof(path));
    FILE* fp = std::fopen(path, "rb");
    if (!fp) return false;
    char magic[4] = { 0 };
    uint32_t hdr[4] = { 0, 0, 0, 0 };
    if (std::fread(magic, 1, 4, fp) != 4 || std::memcmp(magic, "VCH1", 4) != 0 ||
        std::fread(hdr, sizeof(uint32_t), 4, fp) != 4) {
        std::fclose(fp);
        return false;
    }
    uint32_t status = hdr[0], mLen = hdr[1], hLen = hdr[2], bLen = hdr[3];
    if (mLen > 256u || hLen > 16384u || bLen == 0 || bLen > 2u * 1024u * 1024u) {
        std::fclose(fp);
        return false;
    }
    Vector<char> mBuf(mLen + 1);
    Vector<char> hBuf(hLen + 1);
    mBuf[mLen] = 0;
    hBuf[hLen] = 0;
    Vector<uint8_t> bBuf(bLen);
    bool ok = (mLen == 0 || std::fread(mBuf.mutableSpan().data(), 1, mLen, fp) == mLen)
        && (hLen == 0 || std::fread(hBuf.mutableSpan().data(), 1, hLen, fp) == hLen)
        && (std::fread(bBuf.mutableSpan().data(), 1, bLen, fp) == bLen);
    std::fclose(fp);
    if (!ok) return false;
    outStatus = static_cast<int>(status);
    outMime = mLen ? String::fromUTF8(mBuf.span().data()) : "application/octet-stream"_s;
    outHeaders = hLen ? String::fromUTF8(hBuf.span().data()) : String();
    outBytes = WTF::move(bBuf);
    return true;
}

extern "C" void xc_disk_cache_clear(void)
{
    if (g_diskCacheIndex) {
        for (const auto& e : *g_diskCacheIndex) {
            char path[96];
            diskCachePathForHash(e.hash, path, sizeof(path));
            std::remove(path);
        }
        g_diskCacheIndex->clear();
        g_diskCacheIndex->shrinkToFit();
    }
    g_diskCacheTotalBytes = 0;
}

extern "C" void xc_disk_cache_put_html(const char* url, const char* html, unsigned len, const char* content_type)
{
    if (!url || !html || len == 0 || len > 2u * 1024u * 1024u) return;
    Vector<uint8_t> b;
    b.append(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(html), len));
    diskCachePut(url, 200, content_type && content_type[0] ? String::fromUTF8(content_type) : "text/html"_s, "", b);
}

extern "C" int xc_disk_cache_verify(void)
{
    static const char kUrl[] = "https://diskcache.vela.local/test.js";
    int prevOff = g_offline_bench_mode;
    g_offline_bench_mode = 0;
    Vector<uint8_t> inB(4096);
    std::memset(inB.mutableSpan().data(), 'V', inB.size());
    diskCachePut(kUrl, 200, "application/javascript"_s, "Cache-Control: max-age=3600\r\n", inB);
    int st = 0;
    String mime, hdrs;
    Vector<uint8_t> outB;
    bool hit = diskCacheGet(kUrl, st, mime, hdrs, outB);
    char path[96];
    diskCachePathForHash(fnv1a64(kUrl), path, sizeof(path));
    std::remove(path);
    g_offline_bench_mode = prevOff;
    return (hit && st == 200 && outB.size() == inB.size() &&
            std::memcmp(outB.span().data(), inB.span().data(), inB.size()) == 0) ? 1 : 0;
}

extern "C" void xc_xbox_net_set_offline(int offline) { g_offline_bench_mode = offline ? 1 : 0; }
extern "C" int xc_xbox_net_is_offline(void) { return g_offline_bench_mode; }
extern "C" void xc_subres_cache_clear(void)
{
    if (g_subresCache) {
        g_subresCache->clear();
        g_subresCache->shrinkToFit();
    }
    g_subresCacheBytes = 0;
}

static void storeSubresCache(const URL& url, int status, const String& mimeStr, const char* rawHeaders, const Vector<uint8_t>& bytes)
{
    if (status != 200 || bytes.isEmpty() || bytes.size() > 2u * 1024u * 1024u)
        return;
    /* Persist to 128 MB HDD/USB disk cache so RAM stays lean across multiple tabs */
    CString u8 = url.string().utf8();
    diskCachePut(u8.data(), status, mimeStr, rawHeaders, bytes);
    if (!g_subresCache)
        g_subresCache = new Vector<SubresCacheEntry>();
    /* Keep hot in-RAM working set at 8 MB / 96 entries for 0ms hits; larger overflow lives on disk */
    while (g_subresCache->size() >= 96 || (g_subresCacheBytes + bytes.size() > 8u * 1024u * 1024u && !g_subresCache->isEmpty())) {
        g_subresCacheBytes -= g_subresCache->first().bytes.size();
        g_subresCache->removeAt(0);
    }
    SubresCacheEntry entry;
    entry.url = url.string();
    entry.mime = mimeStr;
    if (rawHeaders && rawHeaders[0])
        entry.rawHeaders = String::fromUTF8(rawHeaders);
    entry.status = status;
    entry.bytes.append(bytes.span());
    g_subresCacheBytes += entry.bytes.size();
    g_subresCache->append(WTF::move(entry));
}

extern "C" int xc_xbox_net_pump_completed(void)
{
    int delivered = 0;
    void* ud = nullptr;
    int ok = 0;
    XcHttpsResponse hr;
    unsigned elapsedMs = 0;
    while (xc_https_async_poll_done(&ud, &ok, &hr, &elapsedMs)) {
        auto* pending = static_cast<PendingAsyncSubres*>(ud);
        if (!pending) {
            xc_https_response_free(&hr);
            continue;
        }
        RefPtr<SubresourceLoader> loader = WTF::move(pending->loader);
        URL url = WTF::move(pending->url);
        CString urlUtf8 = WTF::move(pending->urlUtf8);
        bool isGet = pending->isGet;
        unsigned jobGen = pending->gen;
        delete pending;

        if (g_active_subresources > 0) --g_active_subresources;

        const volatile int* cancelPtr = xc_nav_cancel_ptr();
        bool cancelledNow = (cancelPtr && *cancelPtr != 0);
        bool stale = (jobGen != g_xbox_net_gen) || cancelledNow;
        {
            char m[320];
            ::_snprintf(m, sizeof(m) - 1, "SUBRES_PAR_DONE ok=%d status=%u bytes=%u ms=%u err=%d stale=%d url=%.145s\r\n",
                ok, hr.http_status, hr.length, elapsedMs, hr.error_code, stale ? 1 : 0, urlUtf8.data());
            m[sizeof(m) - 1] = 0;
            xc_diag_log(m);
        }

        if (stale || !loader || loader->reachedTerminalState()) {
            xc_https_response_free(&hr);
            continue;
        }

        if (!ok && hr.http_status == 0) {
            xc_https_response_free(&hr);
            loader->didFail(ResourceError());
            ++delivered;
            if (delivered >= 4)
                break;
            continue;
        }

        Vector<uint8_t> bytes;
        if (hr.body && hr.length > 0)
            bytes.append(std::span<const uint8_t>(hr.body, hr.length));

        String mimeStr = hr.content_type[0] ? String::fromUTF8(hr.content_type) : "application/octet-stream"_s;
        auto semi = mimeStr.find(';');
        if (semi != notFound)
            mimeStr = mimeStr.left(semi).trim(isASCIIWhitespace);

        int status = static_cast<int>(hr.http_status ? hr.http_status : 200);
        ResourceResponse resp;
        resp.setURL(URL(url));
        resp.setMimeType(String(mimeStr));
        resp.setExpectedContentLength(static_cast<long long>(bytes.size()));
        resp.setHTTPStatusCode(status);
        applyRawResponseHeaders(resp, hr.response_headers);

        if (isGet)
            storeSubresCache(url, status, mimeStr, hr.response_headers, bytes);

        xc_https_response_free(&hr);

        auto size = bytes.size();
        loader->didReceiveResponse(WTF::move(resp), [loader, size, buf = SharedBuffer::create(WTF::move(bytes))]() {
            if (!loader->reachedTerminalState() && size)
                loader->didReceiveBuffer(buf, size, DataPayloadWholeResource);
            if (!loader->reachedTerminalState())
                loader->didFinishLoading({ });
        });
        ++delivered;
        if (delivered >= 4)
            break;
    }
    return delivered;
}

extern "C" void xc_xbox_net_bump_gen(void)
{
    ++g_xbox_net_gen;
}

extern "C" void xc_xbox_net_cancel_all(void)
{
    ++g_xbox_net_gen;
    xc_https_async_cancel_all();
    xc_xbox_net_pump_completed();
}

extern "C" int xc_xbox_net_pending_count(void)
{
    return xc_https_async_active_count();
}

static bool performFullHttpRequest(const ResourceRequest& request, Vector<uint8_t>& outBytes, ResourceResponse& outResp)
{
    const volatile int* cancelPtr = xc_nav_cancel_ptr();
    if (cancelPtr && *cancelPtr)
        return false;

    CString urlUtf8 = request.url().string().utf8();
    if (should_block_subresource_url(urlUtf8.data())) {
        char m[256];
        ::_snprintf(m, sizeof(m) - 1, "SUBRES_BLOCKED url=%.190s\r\n", urlUtf8.data());
        m[sizeof(m) - 1] = 0;
        xc_diag_log(m);
        return false;
    }

    CString methodUtf8 = request.httpMethod().isEmpty() ? CString("GET") : request.httpMethod().utf8();
    bool isGet = (std::strcmp(methodUtf8.data(), "GET") == 0);

    // 0 ms in-memory cache hit for repeated GET subresources (CSS/JS/images/fonts)
    if (isGet && g_subresCache) {
        const String& key = request.url().string();
        for (const auto& e : *g_subresCache) {
            if (e.url == key) {
                outBytes.append(e.bytes.span());
                outResp.setURL(URL(request.url()));
                outResp.setMimeType(String(e.mime));
                outResp.setExpectedContentLength(static_cast<long long>(outBytes.size()));
                outResp.setHTTPStatusCode(e.status);
                applyRawResponseHeaders(outResp, e.rawHeaders.utf8().data());
                char m[256];
                ::_snprintf(m, sizeof(m) - 1, "SUBRES_CACHE_HIT bytes=%u url=%.180s\r\n", (unsigned)outBytes.size(), urlUtf8.data());
                m[sizeof(m) - 1] = 0;
                xc_diag_log(m);
                return true;
            }
        }
    }
    // Disk cache hit (~1-2 ms) when evicted from hot 4 MB RAM cache
    if (isGet) {
        int dStatus = 200;
        String dMime, dHdrs;
        Vector<uint8_t> dBytes;
        if (diskCacheGet(urlUtf8.data(), dStatus, dMime, dHdrs, dBytes)) {
            outBytes.append(dBytes.span());
            outResp.setURL(URL(request.url()));
            outResp.setMimeType(String(dMime));
            outResp.setExpectedContentLength(static_cast<long long>(outBytes.size()));
            outResp.setHTTPStatusCode(dStatus);
            applyRawResponseHeaders(outResp, dHdrs.utf8().data());
            return true;
        }
    }

    StringBuilder hdrs;
    for (const auto& kv : request.httpHeaderFields()) {
        if (equalLettersIgnoringASCIICase(kv.key, "host"_s) ||
            equalLettersIgnoringASCIICase(kv.key, "connection"_s) ||
            equalLettersIgnoringASCIICase(kv.key, "content-length"_s) ||
            equalLettersIgnoringASCIICase(kv.key, "accept-encoding"_s) ||
            equalLettersIgnoringASCIICase(kv.key, "user-agent"_s) ||
            equalLettersIgnoringASCIICase(kv.key, "cookie"_s))
            continue;
        hdrs.append(kv.key, ": "_s, kv.value, "\r\n"_s);
    }
    CString hdrsUtf8 = hdrs.toString().utf8();

    Vector<uint8_t> reqBody;
    if (RefPtr formBody = request.httpBody())
        reqBody = formBody->flatten();

    XcHttpsRequestOptions opts;
    opts.method = methodUtf8.data();
    opts.extra_headers = hdrsUtf8.data();
    opts.body = reqBody.isEmpty() ? nullptr : reqBody.span().data();
    opts.body_len = static_cast<unsigned>(reqBody.size());

    {
        char m[280];
        ::_snprintf(m, sizeof(m) - 1, "SUBRES_START method=%s url=%.200s\r\n", methodUtf8.data(), urlUtf8.data());
        m[sizeof(m) - 1] = 0;
        xc_diag_log(m);
    }
    unsigned t_sub = xc_xnet_now_ms();
    ++g_active_subresources;
    XcHttpsResponse hr;
    int ok = xc_https_request(urlUtf8.data(), &opts, "game:\\cacert.pem", 4, 25000, cancelPtr, nullptr, &hr);
    --g_active_subresources;
    {
        char m[320];
        ::_snprintf(m, sizeof(m) - 1, "SUBRES_DONE ok=%d status=%u bytes=%u ms=%u err=%d cancel=%d url=%.150s\r\n",
            ok, hr.http_status, hr.length, xc_xnet_now_ms() - t_sub, hr.error_code,
            (cancelPtr && *cancelPtr) ? 1 : 0, urlUtf8.data());
        m[sizeof(m) - 1] = 0;
        xc_diag_log(m);
    }
    if ((cancelPtr && *cancelPtr) || (!ok && hr.http_status == 0)) {
        xc_https_response_free(&hr);
        return false;
    }
    if (hr.body && hr.length > 0)
        outBytes.append(std::span<const uint8_t>(hr.body, hr.length));

    String mimeStr = hr.content_type[0] ? String::fromUTF8(hr.content_type) : "application/octet-stream"_s;
    auto semi = mimeStr.find(';');
    if (semi != notFound)
        mimeStr = mimeStr.left(semi).trim(isASCIIWhitespace);

    int status = static_cast<int>(hr.http_status ? hr.http_status : 200);
    outResp.setURL(URL(request.url()));
    outResp.setMimeType(String(mimeStr));
    outResp.setExpectedContentLength(static_cast<long long>(outBytes.size()));
    outResp.setHTTPStatusCode(status);
    applyRawResponseHeaders(outResp, hr.response_headers);

    // Store cacheable GET subresources (<= 2 MB each, <= 12 MB total)
    if (isGet && status == 200 && outBytes.size() > 0 && outBytes.size() <= 2u * 1024u * 1024u) {
        if (!g_subresCache)
            g_subresCache = new Vector<SubresCacheEntry>();
        while (g_subresCache->size() >= 128 || (g_subresCacheBytes + outBytes.size() > 12u * 1024u * 1024u && !g_subresCache->isEmpty())) {
            g_subresCacheBytes -= g_subresCache->first().bytes.size();
            g_subresCache->removeAt(0);
        }
        SubresCacheEntry entry;
        entry.url = request.url().string();
        entry.mime = mimeStr;
        if (hr.response_headers && hr.response_headers[0])
            entry.rawHeaders = String::fromUTF8(hr.response_headers);
        entry.status = status;
        entry.bytes.append(outBytes.span());
        g_subresCacheBytes += entry.bytes.size();
        g_subresCache->append(WTF::move(entry));
    }

    xc_https_response_free(&hr);
    return true;
}

extern "C" int xc_subres_cache_has(const char* url)
{
    if (!url || !*url || !g_subresCache) return 0;
    String key = String::fromUTF8(url);
    for (const auto& e : *g_subresCache) {
        if (e.url == key) return 1;
    }
    return 0;
}

extern "C" void xc_subres_cache_seed(
    const char* url,
    int status,
    const char* content_type,
    const char* raw_headers,
    const unsigned char* body,
    unsigned len)
{
    unsigned maxItem = g_offline_bench_mode ? (24u * 1024u * 1024u) : (2u * 1024u * 1024u);
    unsigned maxTot  = g_offline_bench_mode ? (96u * 1024u * 1024u) : (12u * 1024u * 1024u);
    unsigned maxCnt  = g_offline_bench_mode ? 512u : 128u;
    if (!url || !*url || status != 200 || !body || len == 0 || len > maxItem)
        return;
    if (xc_subres_cache_has(url))
        return;
    if (!g_subresCache)
        g_subresCache = new Vector<SubresCacheEntry>();
    while (g_subresCache->size() >= maxCnt || (g_subresCacheBytes + len > maxTot && !g_subresCache->isEmpty())) {
        g_subresCacheBytes -= g_subresCache->first().bytes.size();
        g_subresCache->removeAt(0);
    }
    String mimeStr = (content_type && content_type[0]) ? String::fromUTF8(content_type) : "application/octet-stream"_s;
    auto semi = mimeStr.find(';');
    if (semi != notFound)
        mimeStr = mimeStr.left(semi).trim(isASCIIWhitespace);
    SubresCacheEntry entry;
    entry.url = String::fromUTF8(url);
    entry.mime = mimeStr;
    if (raw_headers && raw_headers[0])
        entry.rawHeaders = String::fromUTF8(raw_headers);
    entry.status = status;
    entry.bytes.append(std::span<const uint8_t>(body, len));
    g_subresCacheBytes += entry.bytes.size();
    g_subresCache->append(WTF::move(entry));
}

// --- Xbox 360 single-process PlatformStrategies + LoaderStrategy ---
class XboxLoaderStrategy final : public LoaderStrategy {
public:
    void loadResource(LocalFrame& frame, CachedResource& resource, ResourceRequest&& request, const ResourceLoaderOptions& options, CompletionHandler<void(RefPtr<SubresourceLoader>&&)>&& completion) override
    {
        if (request.url().protocolIsData()) {
            URL url = request.url();
            auto decoded = DataURLDecoder::decode(url);
            SubresourceLoader::create(frame, resource, WTF::move(request), options,
                [completion = WTF::move(completion), url = WTF::move(url), decoded = WTF::move(decoded)](RefPtr<SubresourceLoader>&& loader) mutable {
                    RefPtr kept = loader;
                    completion(WTF::move(loader));
                    if (kept && !kept->reachedTerminalState()) {
                        if (decoded) {
                            auto size = decoded->data.size();
                            ResourceResponse resp = ResourceResponse::dataURLResponse(url, *decoded);
                            kept->didReceiveResponse(WTF::move(resp), [kept, size, buf = SharedBuffer::create(WTF::move(decoded->data))]() {
                                if (!kept->reachedTerminalState() && size)
                                    kept->didReceiveBuffer(buf, size, DataPayloadWholeResource);
                                if (!kept->reachedTerminalState())
                                    kept->didFinishLoading({ });
                            });
                        } else {
                            kept->didFail(ResourceError());
                        }
                    }
                });
            return;
        }
        if (request.url().protocolIsBlob()) {
            URL url = request.url();
            Vector<uint8_t> bytes;
            String mime;
            bool ok = readBlobUrlBytes(url, bytes, mime);
            SubresourceLoader::create(frame, resource, WTF::move(request), options,
                [completion = WTF::move(completion), url = WTF::move(url), ok, mime = WTF::move(mime), bytes = WTF::move(bytes)](RefPtr<SubresourceLoader>&& loader) mutable {
                    RefPtr kept = loader;
                    completion(WTF::move(loader));
                    if (kept && !kept->reachedTerminalState()) {
                        if (ok) {
                            auto size = bytes.size();
                            ResourceResponse resp;
                            resp.setURL(URL(url));
                            resp.setMimeType(WTF::move(mime));
                            resp.setExpectedContentLength(static_cast<long long>(size));
                            resp.setHTTPStatusCode(200);
                            kept->didReceiveResponse(WTF::move(resp), [kept, size, buf = SharedBuffer::create(WTF::move(bytes))]() {
                                if (!kept->reachedTerminalState() && size)
                                    kept->didReceiveBuffer(buf, size, DataPayloadWholeResource);
                                if (!kept->reachedTerminalState())
                                    kept->didFinishLoading({ });
                            });
                        } else {
                            kept->didFail(ResourceError());
                        }
                    }
                });
            return;
        }
        if (request.url().protocolIsInHTTPFamily()) {
            const volatile int* cancelPtr = xc_nav_cancel_ptr();
            CString urlUtf8 = request.url().string().utf8();
            if ((cancelPtr && *cancelPtr) || should_block_subresource_url(urlUtf8.data())) {
                bool isTelemetry = isBlockedTelemetryUrl(urlUtf8.data());
                if (should_block_subresource_url(urlUtf8.data())) {
                    char m[256];
                    ::_snprintf(m, sizeof(m) - 1, "SUBRES_BLOCKED url=%.190s\r\n", urlUtf8.data());
                    m[sizeof(m) - 1] = 0;
                    xc_diag_log(m);
                }
                URL reqUrlCopy = request.url();
                bool sinkOk = isTelemetry && !(cancelPtr && *cancelPtr);
                SubresourceLoader::create(frame, resource, WTF::move(request), options,
                    [completion = WTF::move(completion), reqUrlCopy = WTF::move(reqUrlCopy), sinkOk](RefPtr<SubresourceLoader>&& loader) mutable {
                        RefPtr kept = loader;
                        completion(WTF::move(loader));
                        if (kept && !kept->reachedTerminalState()) {
                            if (sinkOk) {
                                /* Silently acknowledge telemetry beacons; return valid JS/CSS MIME for blocked module scripts so sites never throw MIME TypeError! */
                                String pathStr = reqUrlCopy.path().toString();
                                bool isJs = pathStr.endsWithIgnoringASCIICase(".js"_s) || pathStr.endsWithIgnoringASCIICase(".mjs"_s);
                                bool isCss = pathStr.endsWithIgnoringASCIICase(".css"_s);
                                ResourceResponse resp;
                                resp.setURL(URL(reqUrlCopy));
                                resp.setMimeType(isJs ? "application/javascript"_s : (isCss ? "text/css"_s : "text/plain"_s));
                                resp.setExpectedContentLength(0);
                                resp.setHTTPStatusCode((isJs || isCss) ? 200 : 204);
                                resp.setHTTPHeaderField("Access-Control-Allow-Origin"_s, "*"_s);
                                kept->didReceiveResponse(WTF::move(resp), [kept]() {
                                    if (!kept->reachedTerminalState())
                                        kept->didFinishLoading({ });
                                });
                            } else {
                                kept->didFail(ResourceError());
                            }
                        }
                    });
                return;
            }

            CString methodUtf8 = request.httpMethod().isEmpty() ? CString("GET") : request.httpMethod().utf8();
            bool isGet = (std::strcmp(methodUtf8.data(), "GET") == 0);

            // 0 ms in-memory cache hit
            if (isGet && g_subresCache) {
                const String& key = request.url().string();
                for (const auto& e : *g_subresCache) {
                    if (e.url == key) {
                        Vector<uint8_t> bytes;
                        bytes.append(e.bytes.span());
                        ResourceResponse resp;
                        resp.setURL(URL(request.url()));
                        resp.setMimeType(String(e.mime));
                        resp.setExpectedContentLength(static_cast<long long>(bytes.size()));
                        resp.setHTTPStatusCode(e.status);
                        applyRawResponseHeaders(resp, e.rawHeaders.utf8().data());
                        char m[256];
                        ::_snprintf(m, sizeof(m) - 1, "SUBRES_CACHE_HIT bytes=%u url=%.180s\r\n", (unsigned)bytes.size(), urlUtf8.data());
                        m[sizeof(m) - 1] = 0;
                        xc_diag_log(m);
                        SubresourceLoader::create(frame, resource, WTF::move(request), options,
                            [completion = WTF::move(completion), resp = WTF::move(resp), bytes = WTF::move(bytes)](RefPtr<SubresourceLoader>&& loader) mutable {
                                RefPtr kept = loader;
                                completion(WTF::move(loader));
                                if (kept && !kept->reachedTerminalState()) {
                                    auto size = bytes.size();
                                    kept->didReceiveResponse(WTF::move(resp), [kept, size, buf = SharedBuffer::create(WTF::move(bytes))]() {
                                        if (!kept->reachedTerminalState() && size)
                                            kept->didReceiveBuffer(buf, size, DataPayloadWholeResource);
                                        if (!kept->reachedTerminalState())
                                            kept->didFinishLoading({ });
                                    });
                                }
                            });
                        return;
                    }
                }
            }

            // Disk cache hit for async GET subresources (keeps 512 MB RAM free across many tabs!)
            if (isGet && !g_offline_bench_mode) {
                int dStatus = 200;
                String dMime, dHdrs;
                Vector<uint8_t> dBytes;
                if (diskCacheGet(urlUtf8.data(), dStatus, dMime, dHdrs, dBytes)) {
                    ResourceResponse resp;
                    resp.setURL(URL(request.url()));
                    resp.setMimeType(String(dMime));
                    resp.setExpectedContentLength(static_cast<long long>(dBytes.size()));
                    resp.setHTTPStatusCode(dStatus);
                    applyRawResponseHeaders(resp, dHdrs.utf8().data());
                    SubresourceLoader::create(frame, resource, WTF::move(request), options,
                        [completion = WTF::move(completion), resp = WTF::move(resp), bytes = WTF::move(dBytes)](RefPtr<SubresourceLoader>&& loader) mutable {
                            RefPtr kept = loader;
                            completion(WTF::move(loader));
                            if (kept && !kept->reachedTerminalState()) {
                                auto size = bytes.size();
                                kept->didReceiveResponse(WTF::move(resp), [kept, size, buf = SharedBuffer::create(WTF::move(bytes))]() {
                                    if (!kept->reachedTerminalState() && size)
                                        kept->didReceiveBuffer(buf, size, DataPayloadWholeResource);
                                    if (!kept->reachedTerminalState())
                                        kept->didFinishLoading({ });
                                });
                            }
                        });
                    return;
                }
            }

            // In offline benchmark mode, fail uncached external requests in 0ms (never touch XNet)
            if (g_offline_bench_mode) {
                char m[256];
                ::_snprintf(m, sizeof(m) - 1, "BENCH_MISS url=%.190s\r\n", urlUtf8.data());
                m[sizeof(m) - 1] = 0;
                xc_diag_log(m);
                SubresourceLoader::create(frame, resource, WTF::move(request), options,
                    [completion = WTF::move(completion)](RefPtr<SubresourceLoader>&& loader) mutable {
                        RefPtr kept = loader;
                        completion(WTF::move(loader));
                        if (kept && !kept->reachedTerminalState())
                            kept->didFail(ResourceError());
                    });
                return;
            }

            // Submit to Core 2 always-on 6-way parallel curl_multi engine (non-blocking!)
            StringBuilder hdrs;
            for (const auto& kv : request.httpHeaderFields()) {
                if (equalLettersIgnoringASCIICase(kv.key, "host"_s) ||
                    equalLettersIgnoringASCIICase(kv.key, "connection"_s) ||
                    equalLettersIgnoringASCIICase(kv.key, "content-length"_s) ||
                    equalLettersIgnoringASCIICase(kv.key, "accept-encoding"_s) ||
                    equalLettersIgnoringASCIICase(kv.key, "user-agent"_s) ||
                    equalLettersIgnoringASCIICase(kv.key, "cookie"_s))
                    continue;
                hdrs.append(kv.key, ": "_s, kv.value, "\r\n"_s);
            }
            CString hdrsUtf8 = hdrs.toString().utf8();
            Vector<uint8_t> reqBody;
            if (RefPtr formBody = request.httpBody())
                reqBody = formBody->flatten();
            URL reqUrl = request.url();

            SubresourceLoader::create(frame, resource, WTF::move(request), options,
                [completion = WTF::move(completion), reqUrl = WTF::move(reqUrl), urlUtf8 = WTF::move(urlUtf8),
                 methodUtf8 = WTF::move(methodUtf8), hdrsUtf8 = WTF::move(hdrsUtf8),
                 reqBody = WTF::move(reqBody), isGet](RefPtr<SubresourceLoader>&& loader) mutable {
                    RefPtr kept = loader;
                    completion(WTF::move(loader));
                    if (!kept || kept->reachedTerminalState())
                        return;
                    auto* pending = new PendingAsyncSubres();
                    pending->loader = kept;
                    pending->url = WTF::move(reqUrl);
                    pending->urlUtf8 = urlUtf8;
                    pending->isGet = isGet;
                    pending->gen = g_xbox_net_gen;

                    XcHttpsRequestOptions opts;
                    opts.method = methodUtf8.data();
                    opts.extra_headers = hdrsUtf8.data();
                    opts.body = reqBody.isEmpty() ? nullptr : reqBody.span().data();
                    opts.body_len = static_cast<unsigned>(reqBody.size());

                    ++g_active_subresources;
                    if (!xc_https_async_submit(urlUtf8.data(), &opts, "game:\\cacert.pem", 35000, pending)) {
                        if (g_active_subresources > 0) --g_active_subresources;
                        delete pending;
                        if (!kept->reachedTerminalState())
                            kept->didFail(ResourceError());
                    }
                });
            return;
        }
        completion(nullptr);
    }
    void loadResourceSynchronously(FrameLoader&, ResourceLoaderIdentifier, const ResourceRequest& request, ClientCredentialPolicy, const FetchOptions&, const HTTPHeaderMap&, ResourceError& error, ResourceResponse& response, Vector<uint8_t>& data) override
    {
        if (request.url().protocolIsBlob()) {
            String mime;
            if (readBlobUrlBytes(request.url(), data, mime)) {
                response.setURL(URL(request.url()));
                response.setMimeType(WTF::move(mime));
                response.setExpectedContentLength(static_cast<long long>(data.size()));
                response.setHTTPStatusCode(200);
            } else {
                error = ResourceError();
            }
            return;
        }
        if (request.url().protocolIsInHTTPFamily()) {
            if (!performFullHttpRequest(request, data, response))
                error = ResourceError();
        }
    }
    void pageLoadCompleted(Page&) override {}
    void browsingContextRemoved(LocalFrame&) override {}
    void remove(ResourceLoader*) override {}
    void setDefersLoading(ResourceLoader&, bool) override {}
    void crossOriginRedirectReceived(ResourceLoader*, const URL&) override {}
    void servePendingRequests(ResourceLoadPriority) override {}
    void suspendPendingRequests() override {}
    void resumePendingRequests() override {}
    void startPingLoad(LocalFrame&, ResourceRequest&, const HTTPHeaderMap&, const FetchOptions&, ContentSecurityPolicyImposition, PingLoadCompletionHandler&& completion) override
    {
        if (completion)
            completion(ResourceError(), ResourceResponse());
    }
    void preconnectTo(FrameLoader&, ResourceRequest&&, StoredCredentialsPolicy, ShouldPreconnectAsFirstParty, PreconnectCompletionHandler&& completion) override
    {
        if (completion)
            completion(ResourceError());
    }
    void setCaptureExtraNetworkLoadMetricsEnabled(bool) override {}
    bool isOnLine() const override { return true; }
    void addOnlineStateChangeListener(Function<void(bool)>&&) override {}
    void isResourceLoadFinished(CachedResource&, CompletionHandler<void(bool)>&& callback) override
    {
        callback(true);
    }
    ResourceError cancelledError(const ResourceRequest&) const override { return ResourceError(); }
    ResourceError blockedError(const ResourceRequest&) const override { return ResourceError(); }
    bool isBlockedError(const ResourceError&) const override { return false; }
    ResourceError blockedByContentBlockerError(const ResourceRequest&) const override { return ResourceError(); }
    ResourceError cannotShowURLError(const ResourceRequest&) const override { return ResourceError(); }
    ResourceError interruptedForPolicyChangeError(const ResourceRequest&) const override { return ResourceError(); }
#if ENABLE(CONTENT_FILTERING)
    ResourceError blockedByContentFilterError(const ResourceRequest&) const override { return ResourceError(); }
#endif
    ResourceError cannotShowMIMETypeError(const ResourceResponse&) const override { return ResourceError(); }
    ResourceError fileDoesNotExistError(const ResourceResponse&) const override { return ResourceError(); }
    ResourceError httpsUpgradeRedirectLoopError(const ResourceRequest&) const override { return ResourceError(); }
    ResourceError httpNavigationWithHTTPSOnlyError(const ResourceRequest&) const override { return ResourceError(); }
    bool isHttpNavigationWithHTTPSOnlyError(const ResourceError&) const override { return false; }
    ResourceError pluginWillHandleLoadError(const ResourceResponse&) const override { return ResourceError(); }
};

class XboxPlatformStrategies final : public PlatformStrategies {
private:
    LoaderStrategy* createLoaderStrategy() override
    {
        static NeverDestroyed<XboxLoaderStrategy> strategy;
        return &strategy.get();
    }
    PasteboardStrategy* createPasteboardStrategy() override { return nullptr; }
    MediaStrategy* createMediaStrategy() override { return nullptr; }
    BlobRegistry* createBlobRegistry() override { return &xboxBlobRegistrySingleton(); }
#if ENABLE(DECLARATIVE_WEB_PUSH)
    PushStrategy* createPushStrategy() override { return nullptr; }
#endif
};

} // namespace WebCore

extern "C" void xc_xbox_platform_strategies_init(void)
{
    if (!WebCore::hasPlatformStrategies()) {
        static NeverDestroyed<WebCore::XboxPlatformStrategies> strategies;
        WebCore::setPlatformStrategies(&strategies.get());
    }
}
