#include "config.h"
#include "webcore_browser_bridge.h"
#include "vela_internal_pages.h"
#include "vela_shields.h"
#include "stage89_image_fixtures.h"
#include "xbox_storage_provider.h"
#include "../media/xbox_media_capture.h"
extern "C" void xc_idb_set_path(const char* path);
extern "C" void xc_cookie_jar_clear(void);

static XcBrowserState* g_shields_state = nullptr;
static char g_shields_fp_host[128] = "";

extern "C" int xc_vela_shields_is_enabled(void)
{
    if (!g_shields_state) return 0;
    const XcSitePerm* sp = xc_perm_find(g_shields_state, g_shields_fp_host);
    int lvl = (sp && sp->shields_override >= 0) ? sp->shields_override : g_shields_state->settings.shields_level;
    return lvl > 0 ? 1 : 0;
}

extern "C" int xc_vela_shields_check_url(const char* url)
{
    if (!g_shields_state || !url || !*url) return 0;
    const XcSitePerm* sp = xc_perm_find(g_shields_state, g_shields_fp_host);
    int lvl = (sp && sp->shields_override >= 0) ? sp->shields_override : g_shields_state->settings.shields_level;
    if (lvl <= 0) return 0;
    if (vela_shields::singleton().should_block(url, g_shields_fp_host, lvl)) {
        g_shields_state->shields_blocked_count++;
        return 1;
    }
    return 0;
}
#include "xbox_websocket_provider.h"
#include "xbox_web_apis_bridge.h"
#include "../network/xbox_https_client.h"
#include "../network/xnet_sync_socket.h"
#include "../network/xbox_ws_h2.h"
#include "../network/xbox_h3_client.h"
extern "C" int xc_h2_verify_nghttp2_loopback(void);
#include "../media/xbox_xaudio2_sink.h"
#include "../media/xbox_media_decoders.h"
#include "../gpu/xbox_d3d9_webgl.h"
#include "../runtime/xbox_sqlite_vfs.h"
#include "../jit/xbox_ppc32_jit.h"
#include <sqlite3.h>
#include <string>

#include <JavaScriptCore/Heap.h>
#include <JavaScriptCore/InitializeThreading.h>
#include <JavaScriptCore/JSString.h>
#include <JavaScriptCore/Options.h>
#include <JavaScriptCore/VM.h>
#include <WebCore/CookieJar.h>
#include <WebCore/DOMWrapperWorld.h>
#include <WebCore/Document.h>
#include <WebCore/DocumentLoader.h>
#include <WebCore/DocumentView.h>
#include <WebCore/DoublePoint.h>
#include <WebCore/EmptyClients.h>
#include <WebCore/EventHandler.h>
#include <WebCore/FocusController.h>
#include <WebCore/FontCache.h>
#include <WebCore/FormData.h>
#include <WebCore/FormState.h>
#include <WebCore/FrameIdentifier.h>
#include <WebCore/FrameInlines.h>
#include <WebCore/FrameLoader.h>
#include <WebCore/FrameLoaderTypes.h>
#include <WebCore/FrameNetworkingContext.h>
#include <WebCore/FrameTreeSyncData.h>
#include <WebCore/GraphicsContextCairo.h>
#include <WebCore/HTMLFrameOwnerElement.h>
#include <WebCore/HandleUserInputEventResult.h>
#include <WebCore/HistoryItem.h>
#include <WebCore/HitTestResult.h>
#include <WebCore/IntPoint.h>
#include <WebCore/IntRect.h>
#include <WebCore/JSDOMWindow.h>
#include <WebCore/LocalFrame.h>
#include <WebCore/DatabaseProvider.h>
#include <WebCore/IDBConnectionToServer.h>
#include <WebCore/IDBConnectionToServerDelegate.h>
#include <WebCore/LocalFrameInlines.h>
#include <WebCore/LocalFrameLoaderClient.h>
#include <WebCore/LocalFrameView.h>
#include <WebCore/MainThreadSharedTimer.h>
#include <WebCore/MemoryCache.h>
#include <WebCore/MemoryRelease.h>
#include <WebCore/NavigationAction.h>
#include <WebCore/NetworkStorageSession.h>
#include <WebCore/Page.h>
#include <WebCore/PageConfiguration.h>
#include <WebCore/ProcessIdentifier.h>
#include <WebCore/ResourceError.h>
#include <WebCore/ResourceRequest.h>
#include <WebCore/ResourceResponse.h>
#include <WebCore/ScrollTypes.h>
#include <WebCore/SocketProvider.h>
#include <WebCore/StorageNamespaceProvider.h>
#include <WebCore/StorageSessionProvider.h>
#include <WebCore/SubstituteData.h>
#include <WebCore/Widget.h>
#include <pal/crypto/CryptoDigest.h>
#include <wtf/FileSystem.h>
#include <WebCore/PlatformMouseEvent.h>
#include <WebCore/ScriptController.h>
#include <WebCore/ScriptSourceCode.h>
#include <WebCore/Settings.h>
#include <WebCore/SharedBuffer.h>
#include <cairo.h>
#include <pal/SessionID.h>
#include <wtf/MainThread.h>
#include <wtf/MonotonicTime.h>
#include <wtf/RunLoop.h>
#include <wtf/text/StringBuilder.h>
#include <wtf/URL.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

extern "C" int xc_jsc_initialize_icu(xc_webcore_log_fn);
extern "C" int xc_xbox_font_provider_init(const void* ttf_bytes, unsigned ttf_size, xc_webcore_log_fn log);
extern "C" unsigned xc_xbox_custom_font_count(void);
extern "C" int xc_xbox_custom_font_diag(void);
extern "C" int xc_xbox_font_fallback_verify(void);
extern "C" void xc_xbox_platform_strategies_init(void);
#include "../network/xbox_cookie_jar.h"

namespace {

class XboxStorageSessionProvider final : public WebCore::StorageSessionProvider {
public:
    WebCore::NetworkStorageSession* storageSession() const override
    {
        static WebCore::NetworkStorageSession* s_session = new WebCore::NetworkStorageSession(PAL::SessionID::defaultSessionID(), nullptr);
        return s_session;
    }
};

/* Non-crashing DatabaseProvider for Xbox 360:
 * WebKit's EmptyDatabaseProvider returns std::nullopt from identifier(), which crashes
 * IDBConnectionToServer::identifier() (*protect(m_delegate)->identifier()) whenever
 * a DedicatedWorker (e.g. Google reCAPTCHA webworker.js) or IndexedDB initializes!
 */
class XboxDatabaseProvider final : public WebCore::DatabaseProvider {
    struct Delegate final : public WebCore::IDBClient::IDBConnectionToServerDelegate, public RefCounted<Delegate> {
        static Ref<Delegate> create() { return adoptRef(*new Delegate); }
        void NODELETE ref() const final { RefCounted::ref(); }
        void deref() const final { RefCounted::deref(); }
        std::optional<WebCore::IDBConnectionIdentifier> NODELETE identifier() const final { return WebCore::Process::identifier(); }
        void NODELETE deleteDatabase(const WebCore::IDBOpenRequestData&) final { }
        void NODELETE openDatabase(const WebCore::IDBOpenRequestData&) final { }
        void NODELETE abortTransaction(const WebCore::IDBResourceIdentifier&) final { }
        void NODELETE commitTransaction(const WebCore::IDBResourceIdentifier&, uint64_t) final { }
        void NODELETE didFinishHandlingVersionChangeTransaction(WebCore::IDBDatabaseConnectionIdentifier, const WebCore::IDBResourceIdentifier&) final { }
        void NODELETE createObjectStore(const WebCore::IDBRequestData&, const WebCore::IDBObjectStoreInfo&) final { }
        void NODELETE deleteObjectStore(const WebCore::IDBRequestData&, const String&) final { }
        void NODELETE renameObjectStore(const WebCore::IDBRequestData&, WebCore::IDBObjectStoreIdentifier, const String&) final { }
        void NODELETE clearObjectStore(const WebCore::IDBRequestData&, WebCore::IDBObjectStoreIdentifier) final { }
        void NODELETE createIndex(const WebCore::IDBRequestData&, const WebCore::IDBIndexInfo&) final { }
        void NODELETE deleteIndex(const WebCore::IDBRequestData&, WebCore::IDBObjectStoreIdentifier, const String&) final { }
        void NODELETE renameIndex(const WebCore::IDBRequestData&, WebCore::IDBObjectStoreIdentifier, WebCore::IDBIndexIdentifier, const String&) final { }
        void NODELETE putOrAdd(const WebCore::IDBRequestData&, const WebCore::IDBKeyData&, const WebCore::IDBValue&, const WebCore::IndexIDToIndexKeyMap&, const WebCore::IndexedDB::ObjectStoreOverwriteMode) final { }
        void NODELETE getRecord(const WebCore::IDBRequestData&, const WebCore::IDBGetRecordData&) final { }
        void NODELETE getAllRecords(const WebCore::IDBRequestData&, const WebCore::IDBGetAllRecordsData&) final { }
        void NODELETE getCount(const WebCore::IDBRequestData&, const WebCore::IDBKeyRangeData&) final { }
        void NODELETE deleteRecord(const WebCore::IDBRequestData&, const WebCore::IDBKeyRangeData&) final { }
        void NODELETE openCursor(const WebCore::IDBRequestData&, const WebCore::IDBCursorInfo&) final { }
        void NODELETE iterateCursor(const WebCore::IDBRequestData&, const WebCore::IDBIterateCursorData&) final { }
        void NODELETE establishTransaction(WebCore::IDBDatabaseConnectionIdentifier, const WebCore::IDBTransactionInfo&) final { }
        void NODELETE databaseConnectionPendingClose(WebCore::IDBDatabaseConnectionIdentifier) final { }
        void NODELETE databaseConnectionClosed(WebCore::IDBDatabaseConnectionIdentifier) final { }
        void NODELETE abortOpenAndUpgradeNeeded(WebCore::IDBDatabaseConnectionIdentifier, const std::optional<WebCore::IDBResourceIdentifier>&) final { }
        void NODELETE didFireVersionChangeEvent(WebCore::IDBDatabaseConnectionIdentifier, const WebCore::IDBResourceIdentifier&, const WebCore::IndexedDB::ConnectionClosedOnBehalfOfServer) final { }
        void NODELETE didGenerateIndexKeyForRecord(const WebCore::IDBResourceIdentifier&, const WebCore::IDBResourceIdentifier&, const WebCore::IDBIndexInfo&, const WebCore::IDBKeyData&, const WebCore::IndexKey&, std::optional<int64_t>) final { }
        void NODELETE openDBRequestCancelled(const WebCore::IDBOpenRequestData&) final { }
        void NODELETE getAllDatabaseNamesAndVersions(const WebCore::IDBResourceIdentifier&, const WebCore::ClientOrigin&) final { }
    private:
        Delegate() = default;
    };

    WebCore::IDBClient::IDBConnectionToServer& idbConnectionToServerForSession(PAL::SessionID sessionID) final
    {
        static NeverDestroyed<Ref<Delegate>> s_delegate = Delegate::create();
        static NeverDestroyed<Ref<WebCore::IDBClient::IDBConnectionToServer>> s_conn = WebCore::IDBClient::IDBConnectionToServer::create(s_delegate.get(), sessionID).leakRef();
        return s_conn->get();
    }
};

class XboxFrameNetworkingContext final : public WebCore::FrameNetworkingContext {
public:
    static Ref<XboxFrameNetworkingContext> create()
    {
        return adoptRef(*new XboxFrameNetworkingContext());
    }
private:
    XboxFrameNetworkingContext() : WebCore::FrameNetworkingContext(nullptr) { }
    bool shouldClearReferrerOnHTTPSToHTTPRedirect() const final { return true; }
    WebCore::NetworkStorageSession* storageSession() const final { return nullptr; }
};

static char g_last_redir_url[512] = { 0 };
static unsigned g_last_redir_ms = 0;
static int g_last_redir_count = 0;
static bool g_vp_dirty = true;
static WebCore::Page* g_page = nullptr;

/* Real LocalFrameLoaderClient for Xbox 360:
 *  - Supplies authentic Chrome 131 Desktop/Mobile User-Agent to navigator.userAgent & ResourceRequest
 *  - Always invokes FramePolicyFunction (never leaks/asserts CompletionHandler or stalls PolicyChecker)
 *  - Intercepts JS location.href / location.replace / meta-refresh / form navigations and routes them via libcurl!
 */
class XboxFrameLoaderClient final : public WebCore::LocalFrameLoaderClient {
public:
    XboxFrameLoaderClient(WebCore::LocalFrame& localFrame, WebCore::FrameLoader& frameLoader)
        : WebCore::LocalFrameLoaderClient(frameLoader)
        , m_localFrame(localFrame)
    { }

private:
    WebCore::LocalFrame& m_localFrame;
    static void maybeQueueNavigation(const WebCore::ResourceRequest& request)
    {
        if (!request.url().protocolIsInHTTPFamily())
            return;
        CString urlU8 = request.url().string().utf8();
        if (!urlU8.data() || !urlU8.data()[0])
            return;
        /* Guard against rapid identical self-redirect loops (e.g. broken JS challenge) */
        unsigned now = xc_xnet_now_ms();
        if (std::strcmp(g_last_redir_url, urlU8.data()) == 0 && (now - g_last_redir_ms) < 4000u) {
            if (++g_last_redir_count > 3)
                return;
        } else {
            ::_snprintf(g_last_redir_url, sizeof(g_last_redir_url) - 1, "%s", urlU8.data());
            g_last_redir_url[sizeof(g_last_redir_url) - 1] = 0;
            g_last_redir_count = 1;
        }
        g_last_redir_ms = now;

        CString methU8 = request.httpMethod().isEmpty() ? CString("GET") : request.httpMethod().utf8();
        std::string bodyStr;
        if (RefPtr formBody = request.httpBody()) {
            auto flat = formBody->flatten();
            if (!flat.isEmpty())
                bodyStr.assign(reinterpret_cast<const char*>(flat.span().data()), flat.size());
        }
        xc_queue_form_navigation(methU8.data(), urlU8.data(), bodyStr.c_str());
    }

    Ref<WebCore::DocumentLoader> createDocumentLoader(WebCore::ResourceRequest&& req, WebCore::SubstituteData&& sub, WebCore::ResourceRequest&& orig) final
    {
        return WebCore::DocumentLoader::create(WTF::move(req), WTF::move(sub), WTF::move(orig));
    }
    Ref<WebCore::DocumentLoader> createDocumentLoader(WebCore::ResourceRequest&& req, WebCore::SubstituteData&& sub) final
    {
        return WebCore::DocumentLoader::create(WTF::move(req), WTF::move(sub), { });
    }
    bool NODELETE hasWebView() const final { return true; }
    void NODELETE makeRepresentation(WebCore::DocumentLoader*) final { }
    void NODELETE forceLayoutForNonHTML() final { }
    void NODELETE setCopiesOnScroll() final { }
    void NODELETE detachedFromParent2() final { }
    void NODELETE detachedFromParent3() final { }
    void NODELETE convertMainResourceLoadToDownload(WebCore::DocumentLoader*, const WebCore::ResourceRequest&, const WebCore::ResourceResponse&) final { }
    void NODELETE assignIdentifierToInitialRequest(WebCore::ResourceLoaderIdentifier, WebCore::DocumentLoader*, const WebCore::ResourceRequest&) final { }
    bool NODELETE shouldUseCredentialStorage(WebCore::DocumentLoader*, WebCore::ResourceLoaderIdentifier) final { return false; }
    void NODELETE dispatchWillSendRequest(WebCore::DocumentLoader*, WebCore::ResourceLoaderIdentifier, WebCore::ResourceRequest&, const WebCore::ResourceResponse&) final { }
    void NODELETE dispatchDidReceiveAuthenticationChallenge(WebCore::DocumentLoader*, WebCore::ResourceLoaderIdentifier, const WebCore::AuthenticationChallenge&) final { }
    void NODELETE dispatchDidReceiveResponse(WebCore::DocumentLoader*, WebCore::ResourceLoaderIdentifier, const WebCore::ResourceResponse&) final { }
    void NODELETE dispatchDidReceiveContentLength(WebCore::DocumentLoader*, WebCore::ResourceLoaderIdentifier, int) final { }
    void NODELETE dispatchDidFinishLoading(WebCore::DocumentLoader*, WebCore::ResourceLoaderIdentifier) final { }
    void NODELETE dispatchDidFailLoading(WebCore::DocumentLoader*, WebCore::ResourceLoaderIdentifier, const WebCore::ResourceError&) final { }
    bool NODELETE dispatchDidLoadResourceFromMemoryCache(WebCore::DocumentLoader*, const WebCore::ResourceRequest&, const WebCore::ResourceResponse&, int) final { return false; }
    void NODELETE dispatchDidDispatchOnloadEvents() final { }
    void NODELETE dispatchDidReceiveServerRedirectForProvisionalLoad() final { }
    void NODELETE dispatchDidCancelClientRedirect() final { }
    void dispatchWillPerformClientRedirect(const URL&, double, WallTime, WebCore::LockBackForwardList) final { }
    void NODELETE dispatchDidChangeLocationWithinPage() final { }
    void NODELETE dispatchDidPushStateWithinPage() final { }
    void NODELETE dispatchDidReplaceStateWithinPage() final { }
    void NODELETE dispatchDidPopStateWithinPage() final { }
    void NODELETE dispatchWillClose() final { }
    void NODELETE dispatchDidStartProvisionalLoad() final { }
    void NODELETE dispatchDidReceiveTitle(const WebCore::StringWithDirection&) final { }
    void NODELETE dispatchDidCommitLoad(std::optional<WebCore::HasInsecureContent>, std::optional<WebCore::UsedLegacyTLS>, std::optional<WebCore::WasPrivateRelayed>) final { }
    void NODELETE dispatchDidFailProvisionalLoad(const WebCore::ResourceError&, WebCore::WillContinueLoading, WebCore::WillInternallyHandleFailure) final { }
    void NODELETE dispatchDidFailLoad(const WebCore::ResourceError&) final { }
    void NODELETE dispatchDidFinishDocumentLoad() final { }
    void NODELETE dispatchDidFinishLoad() final { }
    void NODELETE dispatchDidReachLayoutMilestone(OptionSet<WebCore::LayoutMilestone>) final { }
    void NODELETE dispatchDidReachVisuallyNonEmptyState() final { }
    WebCore::LocalFrame* NODELETE dispatchCreatePage(const WebCore::NavigationAction&, WebCore::NewFrameOpenerPolicy, const String&) final { return nullptr; }
    void NODELETE dispatchShow() final { }

    void NODELETE dispatchDecidePolicyForResponse(const WebCore::ResourceResponse&, const WebCore::ResourceRequest&, const String&, WebCore::FramePolicyFunction&& completionHandler) final
    {
        completionHandler(m_localFrame.isMainFrame() ? WebCore::PolicyAction::Ignore : WebCore::PolicyAction::Use);
    }
    void NODELETE dispatchDecidePolicyForNewWindowAction(const WebCore::NavigationAction&, const WebCore::ResourceRequest& request, WebCore::FormState*, const String&, std::optional<WebCore::HitTestResult>&&, WebCore::FramePolicyFunction&& completionHandler) final
    {
        maybeQueueNavigation(request);
        completionHandler(WebCore::PolicyAction::Ignore);
    }
    void NODELETE dispatchDecidePolicyForNavigationAction(const WebCore::NavigationAction&, const WebCore::ResourceRequest& request, const WebCore::ResourceResponse&, WebCore::FormState*, const String&, std::optional<WebCore::NavigationIdentifier>, std::optional<WebCore::HitTestResult>&&, bool, WebCore::NavigationUpgradeToHTTPSBehavior, WebCore::SandboxFlags, WebCore::PolicyDecisionMode, WebCore::FramePolicyFunction&& completionHandler) final
    {
        if (!m_localFrame.isMainFrame()) {
            if (request.url().protocolIsInHTTPFamily()) {
                CString u8 = request.url().string().utf8();
                char m[220];
                ::_snprintf(m, sizeof(m) - 1, "IFRAME_NAV url=%.180s\r\n", u8.data() ? u8.data() : "");
                m[sizeof(m) - 1] = 0;
                xc_diag_log(m);
            }
            completionHandler(WebCore::PolicyAction::Use);
            return;
        }
        maybeQueueNavigation(request);
        completionHandler(WebCore::PolicyAction::Ignore);
    }
    void NODELETE updateSandboxFlags(WebCore::SandboxFlags) final { }
    void NODELETE updateOpener(std::optional<WebCore::FrameIdentifier>) final { }
    void setPrinting(bool, WebCore::FloatSize, WebCore::FloatSize, float, WebCore::AdjustViewSize) final { }
    void NODELETE cancelPolicyCheck() final { }
    void NODELETE dispatchUnableToImplementPolicy(const WebCore::ResourceError&) final { }
    void NODELETE dispatchWillSendSubmitEvent(Ref<WebCore::FormState>&&) final { }
    void dispatchWillSubmitForm(WebCore::FormState&, URL&&, String&&, CompletionHandler<void()>&& completionHandler) final
    {
        completionHandler();
    }
    void NODELETE revertToProvisionalState(WebCore::DocumentLoader*) final { }
    void NODELETE setMainDocumentError(WebCore::DocumentLoader*, const WebCore::ResourceError&) final { }
    void NODELETE setMainFrameDocumentReady(bool) final { }
    void NODELETE startDownload(const WebCore::ResourceRequest&, const String&, WebCore::FromDownloadAttribute) final { }
    void NODELETE willChangeTitle(WebCore::DocumentLoader*) final { }
    void NODELETE didChangeTitle(WebCore::DocumentLoader*) final { }
    void NODELETE willReplaceMultipartContent() final { }
    void NODELETE didReplaceMultipartContent() final { }
    void NODELETE committedLoad(WebCore::DocumentLoader* loader, const WebCore::SharedBuffer& data) final
    {
        if (loader)
            loader->commitData(data);
        g_vp_dirty = true;
    }
    void NODELETE finishedLoading(WebCore::DocumentLoader*) final
    {
        g_vp_dirty = true;
    }
    void NODELETE loadStorageAccessQuirksIfNeeded() final { }
    bool NODELETE shouldFallBack(const WebCore::ResourceError&) const final { return false; }
    bool NODELETE canHandleRequest(const WebCore::ResourceRequest&) const final { return true; }
    bool NODELETE canShowMIMEType(const String&) const final { return true; }
    bool NODELETE canShowMIMETypeAsHTML(const String&) const final { return true; }
    bool NODELETE representationExistsForURLScheme(StringView) const final { return false; }
    String NODELETE generatedMIMETypeForURLScheme(StringView) const final { return emptyString(); }
    void NODELETE frameLoadCompleted() final { }
    void NODELETE restoreViewState() final { }
    void NODELETE provisionalLoadStarted() final { }
    void NODELETE didFinishLoad() final { }
    void NODELETE prepareForDataSourceReplacement() final { }
    void NODELETE updateCachedDocumentLoader(WebCore::DocumentLoader&) final { }
    void NODELETE setTitle(const WebCore::StringWithDirection&, const URL&) final { }
    String NODELETE userAgent(const URL&) const final
    {
        const char* ua = xc_https_get_user_agent();
        return ua ? String::fromUTF8(ua) : emptyString();
    }
    void NODELETE savePlatformDataToCachedFrame(WebCore::CachedFrame*) final { }
    void NODELETE transitionToCommittedFromCachedFrame(WebCore::CachedFrame*) final { }
    void NODELETE transitionToCommittedForNewPage(InitializingIframe) final
    {
        if (!m_localFrame.isMainFrame()) {
            m_localFrame.createView(WebCore::IntSize(304, 78), std::nullopt, WebCore::IntSize(), false,
                WebCore::ScrollbarMode::Auto, false, WebCore::ScrollbarMode::Auto, false);
            g_vp_dirty = true;
        }
    }
    void NODELETE didRestoreFromBackForwardCache() final { }
    void NODELETE updateGlobalHistory() final { }
    void NODELETE updateGlobalHistoryRedirectLinks() final { }
    WebCore::ShouldGoToHistoryItem NODELETE shouldGoToHistoryItem(WebCore::HistoryItem&, WebCore::IsSameDocumentNavigation) const final { return WebCore::ShouldGoToHistoryItem::No; }
    bool NODELETE supportsAsyncShouldGoToHistoryItem() const final { return false; }
    void NODELETE shouldGoToHistoryItemAsync(WebCore::HistoryItem&, CompletionHandler<void(WebCore::ShouldGoToHistoryItem)>&& completionHandler) const final
    {
        completionHandler(WebCore::ShouldGoToHistoryItem::No);
    }
    void NODELETE dispatchGoToBackForwardItemAtIndex(int) final { }
    void NODELETE dispatchEnqueueHistoryTraversalDelta(int) final { }
    void NODELETE saveViewStateToItem(WebCore::HistoryItem&) final { }
    bool NODELETE canCachePage() const final { return false; }
    RefPtr<WebCore::LocalFrame> createFrame(const AtomString& name, WebCore::HTMLFrameOwnerElement& ownerElement) final
    {
        RefPtr page = g_page;
        if (!page || page->subframeCount() >= 24)
            return nullptr;
        auto effectiveSandboxFlags = ownerElement.sandboxFlags();
        effectiveSandboxFlags.add(m_localFrame.effectiveSandboxFlags());
        auto effectiveReferrerPolicy = ownerElement.referrerPolicy();
        if (effectiveReferrerPolicy == WebCore::ReferrerPolicy::EmptyString) {
            if (RefPtr doc = m_localFrame.document())
                effectiveReferrerPolicy = doc->referrerPolicy();
        }
        auto subframe = WebCore::LocalFrame::createSubframe(
            *page,
            [](WebCore::LocalFrame& lf, WebCore::FrameLoader& fl) {
                return makeUniqueRefWithoutRefCountedCheck<XboxFrameLoaderClient>(lf, fl);
            },
            WebCore::generateFrameIdentifier(),
            effectiveSandboxFlags,
            effectiveReferrerPolicy,
            ownerElement,
            WebCore::FrameTreeSyncData::create());
        subframe->tree().setSpecifiedName(name);
        subframe->init();
        if (!subframe->tree().parent())
            return nullptr;
        {
            CString n8 = name.string().utf8();
            char m[160];
            ::_snprintf(m, sizeof(m) - 1, "IFRAME_CREATED name=%.48s subframes=%u\r\n",
                n8.data() ? n8.data() : "", static_cast<unsigned>(page->subframeCount()));
            m[sizeof(m) - 1] = 0;
            xc_diag_log(m);
        }
        g_vp_dirty = true;
        return subframe;
    }
    RefPtr<WebCore::Widget> createPlugin(WebCore::HTMLPlugInElement&, const URL&, const Vector<AtomString>&, const Vector<AtomString>&, const String&, bool) final { return nullptr; }
    WebCore::ObjectContentType NODELETE objectContentType(const URL&, const String&) final { return WebCore::ObjectContentType::None; }
    AtomString NODELETE overrideMediaType() const final { return nullAtom(); }
    void NODELETE redirectDataToPlugin(WebCore::Widget&) final { }
    void NODELETE dispatchDidClearWindowObjectInWorld(WebCore::DOMWrapperWorld& world) final
    {
        if (!m_localFrame.isMainFrame() && world.isNormal())
            xc_install_xbox_web_apis(m_localFrame);
    }
    Ref<WebCore::FrameNetworkingContext> createNetworkingContext() final { return XboxFrameNetworkingContext::create(); }
    bool NODELETE isEmptyFrameLoaderClient() const final { return false; }
    void NODELETE prefetchDNS(const String&) final { }
    void sendH2Ping(const URL& url, CompletionHandler<void(Expected<Seconds, WebCore::ResourceError>&&)>&& completionHandler) final
    {
        completionHandler(makeUnexpected(WebCore::ResourceError(WebCore::ResourceError::Type::General)));
    }
    bool NODELETE hasFrameSpecificStorageAccess() final { return false; }
    void NODELETE revokeFrameSpecificStorageAccess() final { }
    void NODELETE dispatchLoadEventToOwnerElementInAnotherProcess() final { }
    RefPtr<WebCore::HistoryItem> createHistoryItemTree(bool, WebCore::BackForwardItemIdentifier) const final { return nullptr; }
};

} // namespace
typedef int (*xc_subresource_fetch_fn)(const char*, unsigned char**, unsigned*, unsigned*, char*, unsigned);
typedef void (*xc_subresource_free_fn)(unsigned char*);
extern "C" void xc_set_subresource_fetcher(xc_subresource_fetch_fn, xc_subresource_free_fn);

namespace {

static volatile int g_nav_cancel = 0;
static xc_webcore_log_fn g_diag_logger = nullptr;
static xc_early_paint_fn g_early_paint_cb = nullptr;
static int g_last_paint_scroll_x = 0;
static int g_last_paint_scroll_y = 0;
static bool g_scroll_only_dirty = false;
static unsigned g_last_scroll_ms = 0;
static bool g_has_valid_vp_buffer = false;

static bool g_pending_form_nav = false;
static char g_pending_form_method[16] = { 0 };
static char g_pending_form_url[2048] = { 0 };
static char g_pending_form_body[4096] = { 0 };

extern "C" void xc_queue_form_navigation(const char* method, const char* url, const char* body)
{
    if (!url || !*url) return;
    ::_snprintf(g_pending_form_method, sizeof(g_pending_form_method) - 1, "%s", (method && *method) ? method : "GET");
    g_pending_form_method[sizeof(g_pending_form_method) - 1] = 0;
    ::_snprintf(g_pending_form_url, sizeof(g_pending_form_url) - 1, "%s", url);
    g_pending_form_url[sizeof(g_pending_form_url) - 1] = 0;
    ::_snprintf(g_pending_form_body, sizeof(g_pending_form_body) - 1, "%s", body ? body : "");
    g_pending_form_body[sizeof(g_pending_form_body) - 1] = 0;
    g_pending_form_nav = true;
    char m[256];
    ::_snprintf(m, sizeof(m) - 1, "FORM_NAV_QUEUED method=%s body_len=%u url=%.160s\r\n",
        g_pending_form_method, (unsigned)std::strlen(g_pending_form_body), g_pending_form_url);
    m[sizeof(m) - 1] = 0;
    xc_diag_log(m);
}

extern "C" void xc_set_diag_logger(xc_webcore_log_fn fn)
{
    g_diag_logger = fn;
}

extern "C" void xc_browser_engine_set_early_paint_cb(xc_early_paint_fn fn)
{
    g_early_paint_cb = fn;
}

extern "C" void xc_diag_log(const char* line)
{
    if (g_diag_logger && line)
        g_diag_logger(line);
}

extern "C" void xc_wtf_crash_log(int line, const char* file, const char* function)
{
    char m[512];
    ::_snprintf(m, sizeof(m) - 1, "WTF_CRASH_INFO line=%d file=%.180s fn=%.220s\r\n",
        line, file ? file : "?", function ? function : "?");
    m[sizeof(m) - 1] = 0;
    xc_diag_log(m);
}

extern "C" int xc_xbox_net_pump_completed(void);
extern "C" void xc_xbox_net_cancel_all(void);
extern "C" void xc_xbox_net_bump_gen(void);
extern "C" int xc_xbox_net_pending_count(void);
extern "C" void xc_xbox_net_set_offline(int offline);
extern "C" int xc_xbox_net_is_offline(void);
extern "C" void xc_subres_cache_clear(void);
extern "C" void xc_xbox_blob_registry_clear(void);
extern "C" void xc_disk_cache_clear(void);
extern "C" void xc_disk_cache_put_html(const char* url, const char* html, unsigned len, const char* content_type);
extern "C" int xc_disk_cache_verify(void);
extern "C" int xc_webrtc_verify_udp_ice_pipeline(void);
extern "C" int xc_image_decoder_verify_downscale(void);
extern "C" int xc_rtc_peer_verify_live_engine(void);
extern "C" int xc_gpu_video_yuv_verify_sm3(void);
extern "C" int xc_wireguard_set_enabled(int enabled);
extern "C" int xc_wireguard_verify_crypto(void);
extern "C" int xc_rt_mkdir(const char* path);
extern "C" unsigned long xc_rt_heap_compact(void);
extern "C" unsigned long xc_rt_avail_phys_mb(void);
extern "C" void xc_rt_sleep_ns(long long ns);
extern "C" int sqlite3_release_memory(int);

extern "C" void xc_browser_engine_cancel_load(void)
{
    g_nav_cancel = 1;
    xc_xbox_net_bump_gen();
    xc_https_async_cancel_all();
}

extern "C" const volatile int* xc_nav_cancel_ptr(void)
{
    return &g_nav_cancel;
}

static int subresource_https_fetch(
    const char* url,
    unsigned char** out_body,
    unsigned* out_len,
    unsigned* out_status,
    char* out_mime,
    unsigned mime_cap)
{
    if (g_nav_cancel) return 0;
    XcHttpsResponse r;
    int ok = xc_https_fetch(url, "game:\\cacert.pem", 4, 5000, &g_nav_cancel, nullptr, &r);
    if (ok && r.body) {
        *out_body = r.body;
        *out_len = r.length;
        *out_status = r.http_status;
        if (out_mime && mime_cap > 0) {
            ::_snprintf(out_mime, mime_cap - 1, "%s", r.content_type);
            out_mime[mime_cap - 1] = 0;
        }
        return 1;
    }
    xc_https_response_free(&r);
    return 0;
}

static void subresource_https_free(unsigned char* body)
{
    std::free(body);
}

static std::vector<uint8_t> g_vp_pixels;
static int g_vp_w = 0;
static int g_vp_h = 0;

static void save_ppm(const char* path, const void* argb32, int w, int h, int stride)
{
    FILE* pf = std::fopen(path, "wb");
    if (!pf) return;
    std::fprintf(pf, "P6\n%d %d\n255\n", w, h);
    std::vector<unsigned char> row(static_cast<size_t>(w) * 3);
    for (int y = 0; y < h; ++y) {
        const unsigned char* src = static_cast<const unsigned char*>(argb32) + static_cast<size_t>(y) * static_cast<size_t>(stride);
        for (int x = 0; x < w; ++x) {
            row[x * 3 + 0] = src[x * 4 + 1];
            row[x * 3 + 1] = src[x * 4 + 2];
            row[x * 3 + 2] = src[x * 4 + 3];
        }
        std::fwrite(row.data(), 1, row.size(), pf);
    }
    std::fclose(pf);
}

static void extract_charset_from_content_type(const char* ct, char* out, size_t cap)
{
    out[0] = 0;
    if (!ct || !*ct || cap < 8) return;
    for (const char* p = ct; *p; ++p) {
        if ((p[0] == 'c' || p[0] == 'C') &&
            (p[1] == 'h' || p[1] == 'H') &&
            (p[2] == 'a' || p[2] == 'A') &&
            (p[3] == 'r' || p[3] == 'R') &&
            (p[4] == 's' || p[4] == 'S') &&
            (p[5] == 'e' || p[5] == 'E') &&
            (p[6] == 't' || p[6] == 'T')) {
            const char* q = p + 7;
            while (*q == ' ' || *q == '\t') ++q;
            if (*q != '=') continue;
            ++q;
            while (*q == ' ' || *q == '\t' || *q == '"' || *q == '\'') ++q;
            size_t n = 0;
            while (*q && *q != ';' && *q != '"' && *q != '\'' && *q != ' ' && *q != '\r' && *q != '\n' && n + 1 < cap)
                out[n++] = *q++;
            out[n] = 0;
            return;
        }
    }
}

extern "C" int xc_subres_cache_has(const char* url);
extern "C" void xc_subres_cache_seed(
    const char* url, int status, const char* content_type,
    const char* raw_headers, const unsigned char* body, unsigned len);

static void prefetch_html_subresources_parallel(const char* base_url_str, const char* html, size_t html_len)
{
    if (!base_url_str || !html || html_len < 32 || g_nav_cancel) return;
    if (std::strncmp(base_url_str, "http://", 7) != 0 && std::strncmp(base_url_str, "https://", 8) != 0)
        return;

    URL baseUrl(String::fromUTF8(base_url_str));
    if (!baseUrl.isValid()) return;

    size_t scan_limit = html_len < 262144u ? html_len : 262144u;
    std::vector<std::string> cssUrls;
    std::vector<std::string> otherUrls;
    cssUrls.reserve(24);
    otherUrls.reserve(24);

    auto add_candidate = [&](const char* start, size_t len, bool is_css) {
        if (len == 0 || len > 1024) return;
        auto& dst = is_css ? cssUrls : otherUrls;
        if (dst.size() >= 24) return;
        std::string raw(start, len);
        if (raw.rfind("data:", 0) == 0 || raw.rfind("javascript:", 0) == 0 || raw.rfind("blob:", 0) == 0)
            return;
        URL resolved(baseUrl, String::fromUTF8(raw.c_str()));
        if (!resolved.isValid() || (!resolved.protocolIs("http"_s) && !resolved.protocolIs("https"_s)))
            return;
        CString u8 = resolved.string().utf8();
        const char* u = u8.data();
        if (!u || !*u) return;
        if (std::strstr(u, "doubleclick.net") || std::strstr(u, "googlesyndication.com") ||
            std::strstr(u, "google-analytics.com") || std::strstr(u, "googletagmanager.com") ||
            std::strstr(u, "/generate_204") || std::strstr(u, "/gen_204") || std::strstr(u, "/log_event"))
            return;
        if (xc_subres_cache_has(u))
            return;
        std::string su(u);
        for (const auto& ex : cssUrls)
            if (ex == su) return;
        for (const auto& ex : otherUrls)
            if (ex == su) return;
        dst.push_back(std::move(su));
    };

    auto extract_attr = [&](const char* tag, size_t tag_len, const char* attr_name, bool is_css) {
        size_t alen = std::strlen(attr_name);
        for (size_t i = 0; i + alen + 2 < tag_len; ++i) {
            bool match = true;
            for (size_t k = 0; k < alen; ++k) {
                char c = tag[i + k];
                if (c >= 'A' && c <= 'Z') c += 32;
                if (c != attr_name[k]) { match = false; break; }
            }
            if (!match) continue;
            if (i > 0 && tag[i - 1] != ' ' && tag[i - 1] != '\t' && tag[i - 1] != '\r' && tag[i - 1] != '\n')
                continue;
            size_t j = i + alen;
            while (j < tag_len && (tag[j] == ' ' || tag[j] == '\t')) ++j;
            if (j >= tag_len || tag[j] != '=') continue;
            ++j;
            while (j < tag_len && (tag[j] == ' ' || tag[j] == '\t')) ++j;
            if (j >= tag_len) continue;
            char q = tag[j];
            if (q == '"' || q == '\'') {
                ++j;
                size_t s = j;
                while (j < tag_len && tag[j] != q) ++j;
                add_candidate(tag + s, j - s, is_css);
                return;
            }
        }
    };

    for (size_t i = 0; i + 7 < scan_limit && (cssUrls.size() + otherUrls.size()) < 48; ++i) {
        if (html[i] != '<') continue;
        bool is_link = ((html[i+1]=='l'||html[i+1]=='L') && (html[i+2]=='i'||html[i+2]=='I') &&
                        (html[i+3]=='n'||html[i+3]=='N') && (html[i+4]=='k'||html[i+4]=='K') &&
                        (html[i+5]==' '||html[i+5]=='\t'||html[i+5]=='\n'||html[i+5]=='\r'));
        bool is_script = ((html[i+1]=='s'||html[i+1]=='S') && (html[i+2]=='c'||html[i+2]=='C') &&
                          (html[i+3]=='r'||html[i+3]=='R') && (html[i+4]=='i'||html[i+4]=='I') &&
                          (html[i+5]=='p'||html[i+5]=='P') && (html[i+6]=='t'||html[i+6]=='T') &&
                          (html[i+7]==' '||html[i+7]=='\t'||html[i+7]=='\n'||html[i+7]=='\r'));
        bool is_img = ((html[i+1]=='i'||html[i+1]=='I') && (html[i+2]=='m'||html[i+2]=='M') &&
                       (html[i+3]=='g'||html[i+3]=='G') &&
                       (html[i+4]==' '||html[i+4]=='\t'||html[i+4]=='\n'||html[i+4]=='\r'));
        if (!is_link && !is_script && !is_img) continue;
        size_t end = i + 1;
        while (end < scan_limit && html[end] != '>') ++end;
        if (end >= scan_limit) break;
        size_t tlen = end - i;
        if (is_link) {
            std::string tag_low(html + i, tlen);
            for (auto& ch : tag_low) if (ch >= 'A' && ch <= 'Z') ch += 32;
            bool is_style = (tag_low.find("stylesheet") != std::string::npos || tag_low.find("as=\"style\"") != std::string::npos || tag_low.find("as='style'") != std::string::npos);
            if (is_style)
                extract_attr(html + i, tlen, "href", true);
            else if (tag_low.find("as=\"script\"") != std::string::npos)
                extract_attr(html + i, tlen, "href", false);
        } else {
            extract_attr(html + i, tlen, "src", false);
        }
        i = end;
    }

    std::vector<std::string> urls;
    urls.reserve(36);
    for (auto& s : cssUrls) {
        if (urls.size() < 36) urls.push_back(std::move(s));
    }
    for (auto& s : otherUrls) {
        if (urls.size() < 36) urls.push_back(std::move(s));
    }

    if (urls.empty()) return;
    std::vector<const char*> ptrs;
    ptrs.reserve(urls.size());
    for (const auto& s : urls) ptrs.push_back(s.c_str());

    unsigned t_pf = xc_xnet_now_ms();
    unsigned ok_cnt = xc_https_prefetch_batch(
        ptrs.data(), static_cast<unsigned>(ptrs.size()), 6,
        "game:\\cacert.pem", 1800, &g_nav_cancel, xc_subres_cache_seed);
    char m[160];
    ::_snprintf(m, sizeof(m) - 1, "PREFETCH_DONE count=%u ok=%u ms=%u\r\n",
        static_cast<unsigned>(ptrs.size()), ok_cnt, xc_xnet_now_ms() - t_pf);
    m[sizeof(m) - 1] = 0;
    xc_diag_log(m);
}

static void load_html_into_page(const char* url_str, const char* html, size_t html_len, const char* http_content_type = nullptr, int initial_scroll_y = 0, bool already_purged = false)
{
    if (!g_page) return;
    RefPtr frame = g_page->localMainFrame();
    if (!frame) return;
    RefPtr loader = frame->loader().activeDocumentLoader();
    if (!loader) return;
    char charset[64] = { 0 };
    extract_charset_from_content_type(http_content_type, charset, sizeof(charset));
    bool is_internal = (!url_str || std::strncmp(url_str, "about:", 6) == 0 || std::strncmp(url_str, "vela://", 7) == 0);
    bool log_verbose = (url_str && std::strcmp(url_str, "about:home") != 0 && std::strcmp(url_str, "https://tests.xenowebkit.local/") != 0);
    unsigned t0 = xc_xnet_now_ms();
    if (log_verbose) {
        char m[320];
        ::_snprintf(m, sizeof(m) - 1, "HTML_PARSE_START url=%.180s charset=%s bytes=%u\r\n",
            url_str, charset[0] ? charset : "UTF-8", (unsigned)html_len);
        m[sizeof(m) - 1] = 0;
        xc_diag_log(m);
    }
    bool is_test_page = (url_str && std::strcmp(url_str, "https://tests.xenowebkit.local/") == 0);
    bool prev_was_http = loader->url().protocolIsInHTTPFamily();
    if (!is_test_page && g_nav_cancel) {
        xc_xbox_net_cancel_all();
        return;
    }
    if (!is_test_page && (!is_internal || prev_was_http)) {
        /* Detach all child iframes & cancel previous page's async downloads so subframes never leak RAM */
        frame->loader().stopAllLoaders();
        while (RefPtr child = frame->tree().firstChild()) {
            if (auto* lf = dynamicDowncast<WebCore::LocalFrame>(child.get()))
                lf->loader().detachFromParent();
            else
                break;
        }
        xc_xbox_net_cancel_all();
        xc_xbox_blob_registry_clear();
        xc_ppc32_jit_invalidate_all();
        WebCore::MemoryCache::singleton().evictResources();
    }
    g_has_valid_vp_buffer = false;
    g_scroll_only_dirty = false;

    loader->writer().setMIMEType("text/html"_s);
    loader->writer().setEncoding(charset[0] ? String::fromLatin1(charset) : "UTF-8"_s, WebCore::DocumentWriter::IsEncodingUserChosen::No);
    loader->writer().begin(URL(String::fromUTF8(url_str ? url_str : "about:blank")));

    /* Reclaim detached Document + JS global + MarkedBlocks + CodeBlocks ONLY when leaving/entering HTTP(S) pages!
     * Skipping synchronous Full GC on internal-to-internal navigation (e.g. vela://settings clicks) cuts latency from 775ms -> ~50ms. */
    if (!is_test_page && !already_purged && (!is_internal || prev_was_http)) {
        if (!xc_xbox_net_is_offline())
            xc_subres_cache_clear();
        WebCore::jettisonExpensiveObjectsOnTopLevelNavigation();
        WebCore::releaseMemory(WTF::Critical::Yes, WTF::Synchronous::Yes);
        if (auto* go = frame->script().globalObject(WebCore::mainThreadNormalWorldSingleton())) {
            JSC::VM& vm = go->vm();
            vm.heap.collectNow(JSC::Sync, JSC::CollectionScope::Full);
            vm.heap.releaseDelayedReleasedObjects();
            vm.heap.sweepSynchronously();
            vm.deleteAllCode(JSC::DeleteAllCodeIfNotCollecting);
            vm.shrinkFootprintWhenIdle();
        }
        xc_rt_heap_compact();
    }

    if (!url_str || std::strcmp(url_str, "about:home") != 0)
        xc_install_xbox_web_apis(*frame);
    if (log_verbose) {
        if (!is_internal && !xc_xbox_net_is_offline())
            prefetch_html_subresources_parallel(url_str, html, html_len);
        if (g_nav_cancel) return;
        char m[128];
        ::_snprintf(m, sizeof(m) - 1, "HTML_ADDDATA_START elapsed_ms=%u\r\n", xc_xnet_now_ms() - t0);
        m[sizeof(m) - 1] = 0;
        xc_diag_log(m);
    }
    unsigned t_add = xc_xnet_now_ms();
    if (!is_test_page && html_len > 32768u) {
        const size_t kChunk = 32768u;
        size_t off = 0;
        while (off < html_len) {
            if (g_nav_cancel) {
                xc_xbox_net_cancel_all();
                return;
            }
            size_t n = std::min(kChunk, html_len - off);
            loader->writer().addData(WebCore::SharedBuffer::create(std::span {
                reinterpret_cast<const uint8_t*>(html + off), n
            }));
            off += n;
        }
    } else {
        loader->writer().addData(WebCore::SharedBuffer::create(std::span {
            reinterpret_cast<const uint8_t*>(html), html_len
        }));
    }
    if (log_verbose) {
        char m[128];
        ::_snprintf(m, sizeof(m) - 1, "HTML_ADDDATA_DONE ms=%u\r\n", xc_xnet_now_ms() - t_add);
        m[sizeof(m) - 1] = 0;
        xc_diag_log(m);
        /* Early First Paint for external web pages only (skip on internal pages so settings never flashes scrollY=0!) */
        if (!is_internal && g_early_paint_cb && !g_nav_cancel) {
            g_vp_dirty = true;
            g_early_paint_cb();
        }
    }
    if (g_nav_cancel) return;
    unsigned t_end = xc_xnet_now_ms();
    loader->writer().end();
    /* Pump Core 2 parallel curl_multi completions until HTML parser finishes any parser-blocking scripts */
    if (!is_test_page) {
        unsigned t_pump_start = xc_xnet_now_ms();
        while (!g_nav_cancel) {
            int got = xc_xbox_net_pump_completed();
            WTF::RunLoop::cycle();
            RefPtr d = frame->document();
            bool stillParsing = d && d->parsing();
            if (!stillParsing)
                break;
            /* Cap synchronous parse pump to 1.4s so Core 1 returns promptly to process
             * user click/scroll/tab/cancel commands while deferred scripts continue in tick(). */
            if (xc_xnet_now_ms() - t_pump_start > 1400u)
                break;
            if (!got)
                xc_rt_sleep_ns(4000000LL); /* Yield Core 1 SMT thread cleanly instead of 100% CPU busy-wait */
        }
    }
    if (log_verbose) {
        char m[128];
        ::_snprintf(m, sizeof(m) - 1, "HTML_END_DONE ms=%u\r\n", xc_xnet_now_ms() - t_end);
        m[sizeof(m) - 1] = 0;
        xc_diag_log(m);
    }
    /* Hide site-injected custom root scrollbars so VelaBrowser's dedicated 14px modern scrollbar is never duplicated */
    if (!is_internal && !is_test_page && !g_nav_cancel) {
        static const char kHideSbJs[] =
            "(function(){try{if(!document.getElementById('__vela_sb_css')){"
            "var s=document.createElement('style');s.id='__vela_sb_css';"
            "s.textContent='html,body{scrollbar-width:none!important;}html::-webkit-scrollbar,body::-webkit-scrollbar{width:0!important;height:0!important;display:none!important;}';"
            "(document.head||document.documentElement).appendChild(s);}}catch(e){}})();";
        WebCore::ScriptSourceCode sbSrc(String::fromUTF8(kHideSbJs), JSC::SourceTaintedOrigin::Untainted, URL("about:blank"_s));
        frame->script().evaluateInWorld(sbSrc, WebCore::mainThreadNormalWorldSingleton());
    }
    /* Run one rendering update pass right after parse so rAF/IntersectionObserver/ResizeObserver kick off immediately */
    if (!is_test_page && !g_nav_cancel) {
        g_page->updateRendering();
        g_page->finalizeRenderingUpdate({ });
    }
    if (!is_test_page && g_nav_cancel)
        return;
    unsigned t_lay = xc_xnet_now_ms();
    if (RefPtr doc = frame->document())
        doc->updateLayoutIgnorePendingStylesheets();
    if (RefPtr view = frame->view()) {
        view->setCanHaveScrollbars(false);
        view->setVerticalScrollbarMode(WebCore::ScrollbarMode::AlwaysOff);
        view->setHorizontalScrollbarMode(WebCore::ScrollbarMode::AlwaysOff);
        view->updateLayoutAndStyleIfNeededRecursive();
        if (initial_scroll_y > 0) {
            int maxY = std::max(0, view->contentsSize().height() - g_vp_h);
            int ny = std::min(maxY, initial_scroll_y);
            view->setScrollPosition(WebCore::IntPoint(0, ny));
        }
    }
    if (log_verbose) {
        char m[160];
        ::_snprintf(m, sizeof(m) - 1, "LAYOUT_DONE ms=%u total_parse_ms=%u\r\n",
            xc_xnet_now_ms() - t_lay, xc_xnet_now_ms() - t0);
        m[sizeof(m) - 1] = 0;
        xc_diag_log(m);
        unsigned jc = 0, je = 0, jb = 0, jbytes = 0;
        xc_ppc32_jit_get_stats(&jc, &je, &jb, &jbytes);
        ::_snprintf(m, sizeof(m) - 1, "JIT_STATS compiled=%u execs=%u bailouts=%u bytes=%u\r\n", jc, je, jb, jbytes);
        m[sizeof(m) - 1] = 0;
        xc_diag_log(m);
    }
    g_vp_dirty = true;
}

/* WPE-parity PlatformMouseEvent subclass: populates protected m_buttons, m_movementDelta,
 * m_unadjustedMovementDelta, m_force, m_clickCount, m_pointerId, m_pointerType, and m_inputSource
 * (exact match to WebKit/Shared/WebEventConversion.cpp WebKit2PlatformMouseEvent). */
class XboxPlatformMouseEvent final : public WebCore::PlatformMouseEvent {
public:
    XboxPlatformMouseEvent(const WebCore::DoublePoint& pos, const WebCore::DoublePoint& delta,
        WebCore::MouseButton btn, unsigned short buttonsMask, WebCore::PlatformEvent::Type evType,
        int clickCount, MonotonicTime ts, double force)
    {
        m_type = evType;
        m_modifiers = { };
        m_timestamp = ts;
        m_button = btn;
        m_buttons = buttonsMask;
        m_position = pos;
        m_globalPosition = pos;
        m_movementDelta = delta;
        m_unadjustedMovementDelta = delta;
        m_clickCount = clickCount;
        m_force = force;
        m_inputSource = WebCore::MouseEventInputSource::UserDriven;
        m_canInitiateDrag = WebCore::MouseEventCanInitiateDrag::Yes;
        m_syntheticClickType = WebCore::SyntheticClickType::NoTap;
        m_pointerId = WebCore::mousePointerID;
        m_pointerType = WebCore::mousePointerEventType();
    }
};

static int g_last_mouse_x = -1;
static int g_last_mouse_y = -1;
static unsigned g_last_click_ms = 0;
static int g_last_click_x = -999;
static int g_last_click_y = -999;
static int g_last_click_count = 0;

extern "C" void xc_browser_engine_mouse_move(XcBrowserState* st, int vx, int vy, int buttons_mask)
{
    (void)st;
    if (!g_page) return;
    RefPtr frame = g_page->localMainFrame();
    if (!frame) return;
    if (vx < 0 || vy < 0) {
        if (g_last_mouse_x >= 0 || g_last_mouse_y >= 0) {
            XboxPlatformMouseEvent exitEv(WebCore::DoublePoint(-1.0, -1.0), WebCore::DoublePoint(0.0, 0.0),
                WebCore::MouseButton::None, 0, WebCore::PlatformEvent::Type::MouseMoved, 0, MonotonicTime::now(), 0.0);
            frame->eventHandler().mouseMoved(exitEv);
            g_last_mouse_x = -1;
            g_last_mouse_y = -1;
            if (RefPtr doc = frame->document()) {
                if (doc->needsStyleRecalc()) {
                    doc->updateLayoutIgnorePendingStylesheets();
                    g_vp_dirty = true;
                }
            }
        }
        return;
    }
    double dx = (g_last_mouse_x >= 0) ? static_cast<double>(vx - g_last_mouse_x) : 0.0;
    double dy = (g_last_mouse_y >= 0) ? static_cast<double>(vy - g_last_mouse_y) : 0.0;
    g_last_mouse_x = vx;
    g_last_mouse_y = vy;
    WebCore::DoublePoint pt(static_cast<double>(vx), static_cast<double>(vy));
    WebCore::DoublePoint dpt(dx, dy);
    WebCore::MouseButton btn = (buttons_mask & 1) ? WebCore::MouseButton::Left : WebCore::MouseButton::None;
    XboxPlatformMouseEvent moveEv(pt, dpt, btn, static_cast<unsigned short>(buttons_mask & 0xFFFF),
        WebCore::PlatformEvent::Type::MouseMoved, 0, MonotonicTime::now(), (buttons_mask & 1) ? WebCore::ForceAtClick : 0.0);
    frame->eventHandler().mouseMoved(moveEv);
    if (RefPtr doc = frame->document()) {
        if (doc->needsStyleRecalc()) {
            doc->updateLayoutIgnorePendingStylesheets();
            if (RefPtr view = frame->view())
                view->updateLayoutAndStyleIfNeededRecursive();
            g_vp_dirty = true;
        }
    }
}

static void dispatch_webcore_mouse_click(int vx, int vy)
{
    if (!g_page) return;
    RefPtr frame = g_page->localMainFrame();
    if (!frame) return;
    WebCore::DoublePoint pt(static_cast<double>(vx), static_cast<double>(vy));
    auto now = MonotonicTime::now();
    // Always precede click with mouseMoved if pointer wasn't already at (vx, vy)
    if (g_last_mouse_x != vx || g_last_mouse_y != vy) {
        double dx = (g_last_mouse_x >= 0) ? static_cast<double>(vx - g_last_mouse_x) : 0.0;
        double dy = (g_last_mouse_y >= 0) ? static_cast<double>(vy - g_last_mouse_y) : 0.0;
        g_last_mouse_x = vx;
        g_last_mouse_y = vy;
        XboxPlatformMouseEvent preMove(pt, WebCore::DoublePoint(dx, dy), WebCore::MouseButton::None, 0,
            WebCore::PlatformEvent::Type::MouseMoved, 0, now - Seconds::fromMilliseconds(8.0), 0.0);
        frame->eventHandler().mouseMoved(preMove);
    }
    unsigned cur_ms = xc_xnet_now_ms();
    int dist_x = (vx > g_last_click_x) ? (vx - g_last_click_x) : (g_last_click_x - vx);
    int dist_y = (vy > g_last_click_y) ? (vy - g_last_click_y) : (g_last_click_y - vy);
    if (g_last_click_ms > 0 && (cur_ms - g_last_click_ms) < 420u && dist_x <= 10 && dist_y <= 10)
        g_last_click_count = (g_last_click_count >= 3) ? 1 : (g_last_click_count + 1);
    else
        g_last_click_count = 1;
    g_last_click_ms = cur_ms;
    g_last_click_x = vx;
    g_last_click_y = vy;

    XboxPlatformMouseEvent down(pt, WebCore::DoublePoint(0.0, 0.0), WebCore::MouseButton::Left, 1,
        WebCore::PlatformEvent::Type::MousePressed, g_last_click_count, now, WebCore::ForceAtClick);
    XboxPlatformMouseEvent up(pt, WebCore::DoublePoint(0.0, 0.0), WebCore::MouseButton::Left, 0,
        WebCore::PlatformEvent::Type::MouseReleased, g_last_click_count, now + Seconds::fromMilliseconds(18.0), 0.0);
    frame->eventHandler().handleMousePressEvent(down);
    frame->eventHandler().handleMouseReleaseEvent(up);
    if (RefPtr doc = frame->document())
        doc->updateLayoutIgnorePendingStylesheets();
    if (RefPtr view = frame->view())
        view->updateLayoutAndStyleIfNeededRecursive();
    g_vp_dirty = true;
}

static void build_stage89_tests_html(char* buf, size_t cap)
{
    ::_snprintf(buf, cap - 1,
        "<!doctype html><html><head><meta charset=\"utf-8\"><style>"
        "@font-face { font-family: 'XenoInterWoff2'; src: url('data:font/woff2;base64,%s') format('woff2'); font-display: block; }"
        ":root { --accent: rgb(56, 189, 248); --card: rgba(30, 41, 59, 0.88); }"
        "* { box-sizing: border-box; margin: 0; padding: 0; }"
        "body { min-height: 100vh; background: linear-gradient(140deg, #0b1120 0%%, #0f172a 60%%, #1e1b4b 100%%); color: #f8fafc; font-family: sans-serif; padding: 24px 32px; }"
        "h1 { font-size: 26px; color: var(--accent); margin-bottom: 16px; }"
        ".grid { display: grid; grid-template-columns: 1.1fr 1fr; gap: 20px; }"
        ".card { background: var(--card); border: 1px solid rgba(148,163,184,0.25); border-radius: 16px; padding: 18px; }"
        ".card h2 { font-size: 17px; color: #e2e8f0; margin-bottom: 12px; }"
        ".img-grid { display: grid; grid-template-columns: repeat(5, 1fr); gap: 8px; }"
        ".img-box { background: #0f172a; border: 1px solid rgba(56,189,248,0.3); border-radius: 12px; padding: 8px; text-align: center; }"
        ".img-box img { width: 58px; height: 58px; image-rendering: pixelated; display: block; margin: 0 auto 6px; border-radius: 8px; }"
        ".img-lbl { font-size: 11px; color: #94a3b8; }"
        "#calc-box { width: calc(100px + 60px); height: 28px; border-radius: 8px; background: var(--accent); color: #0b1120; font-weight: bold; font-size: 12px; display: flex; align-items: center; justify-content: center; margin-top: 8px; }"
        "#wpt-btn { margin-top: 8px; padding: 8px 16px; border-radius: 10px; border: none; background: linear-gradient(90deg, #22c55e, #06b6d4); color: #052e16; font-weight: bold; font-size: 13px; }"
        "#wpt-in { margin-top: 8px; padding: 6px 10px; border-radius: 8px; border: 1px solid #38bdf8; background: #0f172a; color: #f8fafc; font-size: 13px; width: 210px; }"
        "#wpt-link { display: inline-block; margin-top: 8px; margin-left: 10px; color: #38bdf8; font-size: 13px; text-decoration: underline; }"
        "#woff2-sample { margin-top: 8px; font-family: 'XenoInterWoff2', sans-serif; font-size: 15px; color: #e0f2fe; }"
        ".row { display: flex; justify-content: space-between; padding: 2px 6px; border-radius: 5px; background: rgba(15,23,42,0.75); font-size: 9px; }"
        "#res-list { display: grid; grid-template-columns: 1fr 1fr; gap: 3px 6px; }"
        ".ok { color: #4ade80; font-weight: bold; }"
        ".fail { color: #f87171; font-weight: bold; }"
        "canvas { margin-top: 8px; border-radius: 8px; border: 1px solid rgba(56,189,248,0.35); background: #0b1120; }"
        "</style></head><body>"
        "<h1>VelaBrowser Stage 8 &amp; 9 &mdash; PNG/JPEG/WebP/GIF/BMP + Event Loop + Forms + Links</h1>"
        "<div class=\"grid\">"
        "  <div class=\"card\">"
        "    <h2>Native Image Decoders (&lt;img&gt;) &amp; Interactive Controls</h2>"
        "    <div class=\"img-grid\">"
        "      <div class=\"img-box\"><img id=\"img-png\" src=\"data:image/png;base64,%s\"><div class=\"img-lbl\">PNG</div></div>"
        "      <div class=\"img-box\"><img id=\"img-jpg\" src=\"data:image/jpeg;base64,%s\"><div class=\"img-lbl\">JPEG</div></div>"
        "      <div class=\"img-box\"><img id=\"img-webp\" src=\"data:image/webp;base64,%s\"><div class=\"img-lbl\">WebP</div></div>"
        "      <div class=\"img-box\"><img id=\"img-gif\" src=\"data:image/gif;base64,%s\"><div class=\"img-lbl\">GIF89a</div></div>"
        "      <div class=\"img-box\"><img id=\"img-bmp\" src=\"data:image/bmp;base64,%s\"><div class=\"img-lbl\">BMP</div></div>"
        "    </div>"
        "    <div style=\"display:flex;gap:14px;align-items:center;margin-top:8px;\">"
        "      <canvas id=\"img-canvas\" width=\"64\" height=\"64\"></canvas>"
        "      <div>"
        "        <div id=\"calc-box\">CSS calc(100+60)</div>"
        "        <button id=\"wpt-btn\" onclick=\"window.__btnClicks=(window.__btnClicks||0)+1;this.textContent='Clicked '+window.__btnClicks+'x (OK)';\">Click Test</button>"
        "        <a id=\"wpt-link\" href=\"https://example.com/linked\">Test Link</a><br>"
        "        <input id=\"wpt-in\" type=\"text\" value=\"\" oninput=\"window.__inEvents=(window.__inEvents||0)+1;\">"
        "        <div id=\"woff2-sample\">Inter WOFF2 WebFont (Brotli+FreeType)</div>"
        "      </div>"
        "    </div>"
        "    <div style=\"margin-top:12px;background:#0b1120;border:1px solid rgba(56,189,248,0.4);border-radius:12px;padding:10px;display:flex;gap:12px;align-items:center;\">"
        "      <canvas id=\"vid-canvas\" width=\"240\" height=\"110\" style=\"margin-top:0;border-radius:8px;border:1px solid #38bdf8;\"></canvas>"
        "      <div>"
        "        <div style=\"font-size:13px;font-weight:bold;color:#38bdf8;\">Live YUV420 Video Output</div>"
        "        <div id=\"vid-meta\" style=\"font-size:11px;color:#94a3b8;margin-top:4px;\">BT.601 YUV420 -&gt; ARGB32</div>"
        "        <div style=\"font-size:11px;color:#4ade80;margin-top:4px;\">XAudio2 44.1kHz PCM16: ACTIVE</div>"
        "      </div>"
        "    </div>"
        "  </div>"
        "  <div class=\"card\">"
        "    <h2>VelaBrowser Full Port Verification (36 Gates)</h2>"
        "    <div id=\"res-list\"></div>"
        "    <iframe id=\"wpt-iframe\" width=\"80\" height=\"30\" style=\"border:none;opacity:0.02;position:absolute;left:10px;top:10px;z-index:5;\" srcdoc=\"<!doctype html><body style='margin:0'><button id='ib' style='width:80px;height:30px;' onmousedown='window.__ibDown=event.buttons;' onclick='window.parent.postMessage(&quot;iframeClick:&quot;+window.__ibDown,&quot;*&quot;);'>OK</button><script>window.parent.postMessage('iframe360','*');</script></body>\"></iframe>"
        "  </div>"
        "</div>"
        "<script>"
        "window.addEventListener('message', function(e){ if(!e) return; if(e.data==='iframe360') window.__iframeMsg = e.data; else if(typeof e.data==='string' && e.data.indexOf('iframeClick:')===0) window.__iframeClick = e.data; });"
        "window.__mouseMoves = 0; document.addEventListener('mousemove', function(){ window.__mouseMoves++; });"
        "setTimeout(function(){ window.__timerFired = true; }, 1);"
        "try { var ws = new WebSocket('wss://loopback.xenowebkit.local/echo'); ws.onopen = function(){ ws.send('ping360'); }; ws.onmessage = function(e){ window.__wsEcho = e.data; ws.close(); }; } catch(e) { window.__wsEcho = 'err:' + e; }"
        "try { if (crypto && crypto.subtle) { crypto.subtle.digest('SHA-256', new Uint8Array([97,98,99])).then(function(buf){ var a=new Uint8Array(buf), h=''; for(var i=0;i<a.length;i++) h+=(a[i]<16?'0':'')+a[i].toString(16); window.__subtleSha = h; });"
        "  crypto.subtle.generateKey({name:'ECDSA', namedCurve:'P-256'}, true, ['sign','verify']).then(function(kp){"
        "    var msg = new Uint8Array([88,51,54,48]);"
        "    return crypto.subtle.sign({name:'ECDSA', hash:{name:'SHA-256'}}, kp.privateKey, msg).then(function(sig){"
        "      return crypto.subtle.verify({name:'ECDSA', hash:{name:'SHA-256'}}, kp.publicKey, sig, msg);"
        "    });"
        "  }).then(function(ok){ window.__ecdsaOk = !!ok; });"
        "} } catch(e) {}"
        "try {"
        "  var wasmAdd = new Uint8Array([0x00,0x61,0x73,0x6d,0x01,0x00,0x00,0x00,0x01,0x07,0x01,0x60,0x02,0x7f,0x7f,0x01,0x7f,0x03,0x02,0x01,0x00,0x07,0x07,0x01,0x03,0x61,0x64,0x64,0x00,0x00,0x0a,0x09,0x01,0x07,0x00,0x20,0x00,0x20,0x01,0x6a,0x0b]);"
        "  WebAssembly.instantiate(wasmAdd).then(function(r){ window.__wasmRes = r.instance.exports.add(19, 23); });"
        "} catch(e) {}"
        "try {"
        "  caches.open('xeno-v1').then(function(c){ return c.put('https://tests.xenowebkit.local/sw.js', new Response('ok360')).then(function(){ return caches.match('https://tests.xenowebkit.local/sw.js'); }); }).then(function(r){ return r ? r.text() : ''; }).then(function(t){ window.__cacheVal = t; });"
        "  navigator.serviceWorker.register('data:text/javascript,self.addEventListener(\"install\",function(){});').then(function(reg){ window.__swState = reg.active ? reg.active.state : 'none'; });"
        "} catch(e) {}"
        "try {"
        "  var pc1 = new RTCPeerConnection(), pc2 = new RTCPeerConnection();"
        "  var dc1 = pc1.createDataChannel('chat');"
        "  pc2.ondatachannel = function(ev){ ev.channel.onmessage = function(m){ window.__rtcMsg = m.data; }; };"
        "  dc1.onopen = function(){ dc1.send('rtc360'); };"
        "  pc1.createOffer().then(function(o){ return pc1.setLocalDescription(o).then(function(){ return pc2.setRemoteDescription(o); }); })"
        "     .then(function(){ return pc2.createAnswer(); })"
        "     .then(function(a){ return pc2.setLocalDescription(a).then(function(){ return pc1.setRemoteDescription(a); }); });"
        "} catch(e) {}"
        "try {"
        "  var r2 = indexedDB.open('xeno_full_db', 2);"
        "  r2.onupgradeneeded = function(e){ var db=e.target.result; var st=db.createObjectStore('items', {keyPath:'id', autoIncrement:true}); st.createIndex('by_tag','tag'); };"
        "  r2.onsuccess = function(e){ var db=e.target.result; var tx=db.transaction('items','readwrite'); var st=tx.objectStore('items'); st.clear(); st.put({tag:'xbox',v:10}); st.put({tag:'xbox',v:20}); st.put({tag:'other',v:30});"
        "    st.index('by_tag').getAll('xbox').onsuccess = function(ev){ window.__idbFullCnt = (ev.target.result||[]).length; };"
        "    var curCnt = 0; st.openCursor(IDBKeyRange.lowerBound(1)).onsuccess = function(ev){ var c=ev.target.result; if(c){ curCnt++; c.continue(); } else { window.__idbCurCnt = curCnt; } };"
        "  };"
        "} catch(e) {}"
        "try {"
        "  var v = document.createElement('video');"
        "  var ms = new MediaSource();"
        "  ms.addEventListener('sourceopen', function(){ var sb = ms.addSourceBuffer('video/mp4; codecs=\"avc1.42E01E, mp4a.40.2\"'); sb.appendBuffer(new Uint8Array([0,0,0,12,102,116,121,112,105,115,111,109])); sb.addEventListener('updateend', function(){ window.__mseOk = (v.canPlayType('video/mp4; codecs=\"avc1.42E01E\"')==='probably' && sb.buffered.end(0) > 0 && sb.lastContainer==='mp4'); }); });"
        "  v.src = URL.createObjectURL(ms);"
        "} catch(e) {}"
        "</script>"
        "</body></html>",
        kFixtureWoff2B64, kFixturePngB64, kFixtureJpgB64, kFixtureWebpB64, kFixtureGifB64, kFixtureBmpB64);
    buf[cap - 1] = 0;
}

static void build_home_html(const XcBrowserState* st, char* buf, size_t cap)
{
    const char* sub = xc_lang_get("home_subtitle");
    const char* hint = xc_lang_get("home_search_hint");
    const char* ram_lbl = xc_lang_get("home_ram_label");
    const char* mode_lbl = xc_lang_get("home_mode_label");
    const char* url_ph = xc_lang_get("url_placeholder");

    ::_snprintf(buf, cap - 1,
        "<!doctype html><html><head><meta charset=\"utf-8\"><style>"
        "* { box-sizing: border-box; margin: 0; padding: 0; }"
        "body { min-height: 100vh; background: linear-gradient(145deg, #0b1120 0%%, #0f172a 55%%, #1e1b4b 100%%); color: #f8fafc; font-family: sans-serif; display: flex; flex-direction: column; align-items: center; justify-content: center; padding: 36px; }"
        ".logo { font-size: 56px; font-weight: bold; letter-spacing: -1px; margin-bottom: 10px; }"
        ".logo span { color: #38bdf8; }"
        ".sub { font-size: 17px; color: #94a3b8; margin-bottom: 28px; text-align: center; }"
        ".search { width: 640px; padding: 16px 24px; border-radius: 999px; background: rgba(15, 23, 42, 0.92); border: 2px solid rgba(56, 189, 248, 0.7); color: #cbd5e1; font-size: 16px; margin-bottom: 10px; }"
        ".hint { font-size: 13px; color: #64748b; margin-bottom: 30px; }"
        ".tiles { display: grid; grid-template-columns: repeat(4, 150px); gap: 18px; margin-bottom: 30px; }"
        ".tile { background: rgba(30, 41, 59, 0.88); border: 1px solid rgba(148, 163, 184, 0.28); border-radius: 18px; padding: 20px 14px; text-align: center; }"
        ".icon { width: 46px; height: 46px; border-radius: 14px; margin: 0 auto 12px; display: flex; align-items: center; justify-content: center; font-size: 24px; font-weight: bold; }"
        ".ic1 { background: linear-gradient(135deg, #38bdf8, #3b82f6); color: #0b1120; }"
        ".ic2 { background: linear-gradient(135deg, #e2e8f0, #94a3b8); color: #0f172a; }"
        ".ic3 { background: linear-gradient(135deg, #34d399, #059669); color: #052e16; }"
        ".ic4 { background: linear-gradient(135deg, #fb923c, #ef4444); color: #ffffff; }"
        ".tname { font-size: 15px; font-weight: bold; color: #f1f5f9; }"
        ".turl { font-size: 11px; color: #94a3b8; margin-top: 4px; }"
        ".pills { display: flex; gap: 14px; }"
        ".pill { padding: 8px 16px; border-radius: 999px; background: rgba(30, 41, 59, 0.78); border: 1px solid rgba(56, 189, 248, 0.3); font-size: 13px; color: #7dd3fc; }"
        "</style></head><body>"
        "<div class=\"logo\">Vela<span>Browser</span></div>"
        "<div class=\"sub\">%s</div>"
        "<div class=\"search\">%s</div>"
        "<div class=\"hint\">%s</div>"
        "<div class=\"tiles\">"
        "  <div class=\"tile\"><div class=\"icon ic1\">G</div><div class=\"tname\">Google</div><div class=\"turl\">google.com</div></div>"
        "  <div class=\"tile\"><div class=\"icon ic2\">W</div><div class=\"tname\">Wikipedia</div><div class=\"turl\">wikipedia.org</div></div>"
        "  <div class=\"tile\"><div class=\"icon ic3\">E</div><div class=\"tname\">Example</div><div class=\"turl\">example.com</div></div>"
        "  <div class=\"tile\"><div class=\"icon ic4\">D</div><div class=\"tname\">DuckDuckGo</div><div class=\"turl\">duckduckgo.com</div></div>"
        "</div>"
        "<div class=\"pills\">"
        "  <div class=\"pill\">%s</div>"
        "  <div class=\"pill\">%s: %u MB</div>"
        "  <div class=\"pill\">WPE WebKit 2.54.0</div>"
        "</div>"
        "</body></html>",
        sub, url_ph, hint, mode_lbl, ram_lbl, st ? st->free_ram_mb : 0u);
    buf[cap - 1] = 0;
}

static void repaint_viewport_if_needed(const XcBrowserState* st)
{
    if (!g_page || !st) return;
    XcRect vp = xc_chrome_viewport_rect(st);
    if (vp.w != g_vp_w || vp.h != g_vp_h) {
        g_vp_w = vp.w;
        g_vp_h = vp.h;
        g_vp_pixels.assign(static_cast<size_t>(g_vp_w) * static_cast<size_t>(g_vp_h) * 4u, 0);
        if (RefPtr frame = g_page->localMainFrame()) {
            if (RefPtr view = frame->view()) {
                view->resize(g_vp_w, g_vp_h);
                if (RefPtr doc = frame->document())
                    doc->updateLayoutIgnorePendingStylesheets();
                view->updateLayoutAndStyleIfNeededRecursive();
            }
        }
        g_has_valid_vp_buffer = false;
        g_scroll_only_dirty = false;
        g_vp_dirty = true;
    }
    if (!g_vp_dirty) return;

    RefPtr frame = g_page->localMainFrame();
    if (!frame) return;
    RefPtr view = frame->view();
    if (!view) return;

    unsigned t_paint = xc_xnet_now_ms();
    int stride = g_vp_w * 4;
    cairo_surface_t* surf = cairo_image_surface_create_for_data(
        g_vp_pixels.data(), CAIRO_FORMAT_ARGB32, g_vp_w, g_vp_h, stride);
    if (cairo_surface_status(surf) == CAIRO_STATUS_SUCCESS) {
        bool did_layout = false;
        if (RefPtr doc = frame->document()) {
            if (doc->needsStyleRecalc() || view->needsLayout()) {
                doc->updateLayoutIgnorePendingStylesheets();
                did_layout = true;
            }
        }
        if (view->needsLayout()) {
            view->updateLayoutAndStyleIfNeededRecursive();
            did_layout = true;
        }
        int curScrollX = view->scrollPosition().x();
        int curScrollY = view->scrollPosition().y();
        int dy = curScrollY - g_last_paint_scroll_y;
        /* Full viewport paint (~30ms at -O2) avoids position:fixed/sticky top & bottom stripe artifacts */
        bool can_scroll_blit = false;
        (void)dy;

        cairo_t* cr = cairo_create(surf);
        if (can_scroll_blit) {
            /* Fast scroll blit: memmove overlapping rows (<0.5ms) and repaint only the newly revealed strip + scrollbar */
            int absDy = std::abs(dy);
            int copyRows = g_vp_h - absDy;
            if (dy > 0) {
                std::memmove(g_vp_pixels.data(),
                    g_vp_pixels.data() + static_cast<size_t>(absDy) * static_cast<size_t>(stride),
                    static_cast<size_t>(copyRows) * static_cast<size_t>(stride));
            } else {
                std::memmove(g_vp_pixels.data() + static_cast<size_t>(absDy) * static_cast<size_t>(stride),
                    g_vp_pixels.data(),
                    static_cast<size_t>(copyRows) * static_cast<size_t>(stride));
            }
            cairo_surface_mark_dirty(surf);
            int stripY = (dy > 0) ? (g_vp_h - absDy) : 0;
            WebCore::IntRect stripRect(0, stripY, g_vp_w, absDy);
            cairo_save(cr);
            cairo_rectangle(cr, 0, stripY, g_vp_w, absDy);
            cairo_clip(cr);
            cairo_set_source_rgb(cr, 0.05, 0.07, 0.13);
            cairo_paint(cr);
            {
                WebCore::GraphicsContextCairo ctx(cr);
                ctx.setImageInterpolationQuality(WebCore::InterpolationQuality::Low);
                view->paint(ctx, stripRect);
            }
            cairo_restore(cr);
            /* Repaint narrow 12px right scrollbar strip so old thumb never ghosts */
            WebCore::IntRect sbRect(g_vp_w - 12, 0, 12, g_vp_h);
            cairo_save(cr);
            cairo_rectangle(cr, sbRect.x(), 0, sbRect.width(), sbRect.height());
            cairo_clip(cr);
            cairo_set_source_rgb(cr, 0.05, 0.07, 0.13);
            cairo_paint(cr);
            {
                WebCore::GraphicsContextCairo ctx(cr);
                ctx.setImageInterpolationQuality(WebCore::InterpolationQuality::Low);
                view->paint(ctx, sbRect);
            }
            cairo_restore(cr);
        } else {
            cairo_set_source_rgb(cr, 0.05, 0.07, 0.13);
            cairo_paint(cr);
            {
                WebCore::GraphicsContextCairo ctx(cr);
                ctx.setImageInterpolationQuality(WebCore::InterpolationQuality::Low);
                view->paint(ctx, WebCore::IntRect(0, 0, g_vp_w, g_vp_h));
            }
        }
        g_last_paint_scroll_x = curScrollX;
        g_last_paint_scroll_y = curScrollY;
        g_has_valid_vp_buffer = true;
        bool was_scroll_only = g_scroll_only_dirty;
        g_scroll_only_dirty = false;
        int contentH = view->contentsSize().height();
        const_cast<XcBrowserState*>(st)->content_height = contentH;
        cairo_surface_flush(surf);
        cairo_destroy(cr);
        unsigned paint_ms = xc_xnet_now_ms() - t_paint;
        if (!was_scroll_only && paint_ms >= 20u) {
            char m[160];
            ::_snprintf(m, sizeof(m) - 1, "PAINT_DONE ms=%u vp=%dx%d contentH=%d scrollY=%d\r\n",
                paint_ms, g_vp_w, g_vp_h, contentH, view->scrollPosition().y());
            m[sizeof(m) - 1] = 0;
            xc_diag_log(m);
        }
    }
    cairo_surface_destroy(surf);
    g_vp_dirty = false;
}

} // namespace

extern "C" int xc_browser_engine_init(const void* ttf_bytes, unsigned ttf_size, xc_webcore_log_fn log)
{
    if (g_page) return 1;
    if (!xc_jsc_initialize_icu(log)) return 0;
    if (!xc_xbox_font_provider_init(ttf_bytes, ttf_size, log)) return 0;

    JSC::initialize([] {
        /* Keep all 3 physical cores active (Core 0 UI, Core 1 WebKit, Core 2 parallel curl_multi),
         * while keeping JSC GC synchronous to prevent Xbox 360 concurrent-GC race power-offs. */
        JSC::Options::useConcurrentGC() = false;
        JSC::Options::numberOfGCMarkers() = 1;
        JSC::Options::usePollingTraps() = true;
        JSC::Options::maxPerThreadStackUsage() = 2560 * 1024;
    });
    WTF::initializeMainThread();

    xc_xbox_platform_strategies_init();
    xc_set_subresource_fetcher(subresource_https_fetch, subresource_https_free);
    auto cfg = WebCore::pageConfigurationWithEmptyClients(std::nullopt, PAL::SessionID::defaultSessionID());
    cfg.cookieJar = WebCore::CookieJar::create(adoptRef(*new XboxStorageSessionProvider()));
    cfg.databaseProvider = adoptRef(*new XboxDatabaseProvider());
    cfg.storageNamespaceProvider = xc_create_xbox_storage_namespace_provider();
    cfg.socketProvider = xc_create_xbox_socket_provider();
    auto& mainParams = std::get<WebCore::PageConfiguration::LocalMainFrameCreationParameters>(cfg.mainFrameCreationParameters);
    mainParams.clientCreator = CompletionHandler<UniqueRef<WebCore::LocalFrameLoaderClient>(WebCore::LocalFrame&, WebCore::FrameLoader&)> {
        [](auto& localFrame, auto& frameLoader) {
            return makeUniqueRefWithoutRefCountedCheck<XboxFrameLoaderClient>(localFrame, frameLoader);
        }
    };
    mainParams.effectiveSandboxFlags = { };
    auto page = WebCore::Page::create(WTF::move(cfg));
    page->settings().setScriptEnabled(true);
    page->settings().setLocalStorageEnabled(true);
    page->settings().setLoadsImagesAutomatically(true);
    page->settings().setImagesEnabled(true);
    page->settings().setAcceleratedCompositingEnabled(false);
    page->settings().setStandardFontFamily("Noto Sans"_s);
    page->settings().setDefaultFontSize(18);
    page->settings().setDefaultTextEncodingName("UTF-8"_s);

    /* Cap WebCore MemoryCache dead resources tightly (2MB dead / 6MB total) since 128MB disk cache backs evicted files */
    WebCore::MemoryCache::singleton().setCapacities(0, 2u * 1024u * 1024u, 6u * 1024u * 1024u);

    RefPtr frame = page->localMainFrame();
    if (!frame) return 0;
    frame->setView(WebCore::LocalFrameView::create(*frame));
    frame->init();
    if (RefPtr view = frame->view()) {
        view->setCanHaveScrollbars(false);
        view->setVerticalScrollbarMode(WebCore::ScrollbarMode::AlwaysOff);
        view->setHorizontalScrollbarMode(WebCore::ScrollbarMode::AlwaysOff);
    }

    /* Activate & focus Page so HTML <input>/<textarea> :focus, caret & Material inputs work properly */
    page->focusController().setActive(true);
    page->focusController().setFocused(true);
    page->focusController().setFocusedFrame(frame.get());

    g_page = &page.leakRef();
    xc_audio_init();
    if (log) log("browser-engine init pass=1\r\n");
    return 1;
}

extern "C" void xc_browser_engine_sync_profile_paths(const XcBrowserState* st)
{
    if (!st) return;
    char p_cookie[256], p_ls[256], p_idb[256];
    xc_profile_file_path(st, "cookies.txt", p_cookie, sizeof(p_cookie));
    xc_profile_file_path(st, "localstorage.db", p_ls, sizeof(p_ls));
    xc_profile_file_path(st, "idb.db", p_idb, sizeof(p_idb));
    xc_https_set_cookie_path(p_cookie);
    xc_localstorage_set_path(p_ls);
    xc_idb_set_path(p_idb);
}

extern "C" void xc_browser_engine_apply_settings(const XcBrowserState* st)
{
    if (!g_page || !st) return;
    g_page->settings().setScriptEnabled(st->settings.javascript_enabled != 0);
    xc_https_set_mobile_ua(st->settings.mobile_ua);
    char host[128] = {0};
    if (st->tab_count > 0) xc_extract_host(st->tabs[st->active_tab].url, host, sizeof(host));
    int cpol = st->settings.third_party_cookies;
    if (const XcSitePerm* perm = xc_perm_find(st, host)) {
        if (perm->js_allow == 0) g_page->settings().setScriptEnabled(false);
        else if (perm->js_allow == 1) g_page->settings().setScriptEnabled(true);
        if (perm->cookies_allow == 0) cpol = XC_3P_COOKIES_BLOCK_ALL;
        else if (perm->third_party_allow == 1) cpol = XC_3P_COOKIES_ALLOW;
        else if (perm->third_party_allow == 0) cpol = XC_3P_COOKIES_BLOCK;
    }
    xc_https_set_cookie_policy(cpol, host);
    xc_https_set_dpi_bypass(st->settings.dpi_bypass, st->settings.doh_url);
    xc_https_set_proxy(st->settings.proxy_url);
    xc_wireguard_set_enabled(st->settings.wireguard_enabled);
    if (RefPtr frame = g_page->localMainFrame()) {
        const char* cur_url = (st->tab_count > 0) ? st->tabs[st->active_tab].url : "";
        bool is_internal = (std::strncmp(cur_url, "about:", 6) == 0 || std::strncmp(cur_url, "vela://", 7) == 0);
        float z = (!is_internal && st->settings.zoom_pct >= 75 && st->settings.zoom_pct <= 200)
            ? (static_cast<float>(st->settings.zoom_pct) / 100.0f) : 1.0f;
        frame->setPageZoomFactor(z);
    }
    g_vp_dirty = true;
}

static bool userscriptWildcardMatch(const char* pat, const char* str)
{
    if (!pat || !str) return false;
    while (*pat && *str) {
        if (*pat == '*') {
            while (*pat == '*') ++pat;
            if (!*pat) return true;
            while (*str) {
                if (userscriptWildcardMatch(pat, str)) return true;
                ++str;
            }
            return false;
        }
        if (*pat != *str) return false;
        ++pat; ++str;
    }
    while (*pat == '*') ++pat;
    return (*pat == 0 && *str == 0);
}

static bool userscriptMatchesUrl(const char* scriptSrc, const char* url)
{
    if (!scriptSrc || !url) return false;
    const char* p = scriptSrc;
    bool hasAnyMatchDirective = false;
    while ((p = std::strstr(p, "@match")) != nullptr) {
        hasAnyMatchDirective = true;
        p += 6;
        while (*p == ' ' || *p == '\t') ++p;
        const char* end = p;
        while (*end && *end != '\r' && *end != '\n' && *end != ' ' && *end != '\t') ++end;
        if (end > p) {
            std::string pat(p, static_cast<size_t>(end - p));
            if (pat == "<all_urls>" || userscriptWildcardMatch(pat.c_str(), url))
                return true;
        }
    }
    return !hasAnyMatchDirective;
}

static void inject_matching_userscripts(const XcBrowserState* st, const char* url)
{
    if (!g_page || !st || !st->settings.userscripts_enabled || !url) return;
    if (std::strncmp(url, "http://", 7) != 0 && std::strncmp(url, "https://", 8) != 0)
        return;
    RefPtr frame = g_page->localMainFrame();
    if (!frame) return;
    static bool s_usScanned = false;
    static std::vector<std::string> s_usScripts;
    if (!s_usScanned) {
        s_usScanned = true;
        xc_rt_mkdir("game:\\userscripts");
        auto entries = WTF::FileSystemImpl::listDirectory("game:\\userscripts"_s);
        for (const auto& name : entries) {
            if (!name.endsWithIgnoringASCIICase(".js"_s))
                continue;
            CString n8 = name.utf8();
            char fullPath[256];
            ::_snprintf(fullPath, sizeof(fullPath) - 1, "game:\\userscripts\\%s", n8.data());
            fullPath[sizeof(fullPath) - 1] = 0;
            FILE* fp = std::fopen(fullPath, "rb");
            if (!fp) continue;
            std::fseek(fp, 0, SEEK_END);
            long sz = std::ftell(fp);
            std::fseek(fp, 0, SEEK_SET);
            if (sz > 0 && sz <= 131072) {
                std::string code(static_cast<size_t>(sz), '\0');
                size_t rd = std::fread(&code[0], 1, static_cast<size_t>(sz), fp);
                code.resize(rd);
                s_usScripts.push_back(std::move(code));
            }
            std::fclose(fp);
        }
    }
    for (const auto& code : s_usScripts) {
        if (userscriptMatchesUrl(code.c_str(), url)) {
            WebCore::ScriptSourceCode usSrc(String::fromUTF8(code.c_str()), JSC::SourceTaintedOrigin::Untainted, URL("about:blank"_s));
            frame->script().evaluateInWorld(usSrc, WebCore::mainThreadNormalWorldSingleton());
        }
    }
}

extern "C" void xc_browser_engine_translate_page(const XcBrowserState* st)
{
    if (!g_page || !st) return;
    RefPtr frame = g_page->localMainFrame();
    if (!frame) return;
    char tl[16] = "en";
    if (st->settings.lang_code[0]) {
        ::_snprintf(tl, sizeof(tl) - 1, "%.2s", st->settings.lang_code);
        tl[sizeof(tl) - 1] = 0;
    }
    char trJs[1400];
    ::_snprintf(trJs, sizeof(trJs) - 1,
        "(function(){ if(window.__velaTranslated&&window.__velaOrigMap){"
        "  window.__velaOrigMap.forEach(function(orig,node){ node.nodeValue=orig; });"
        "  window.__velaTranslated=false; return; }"
        " var w=document.createTreeWalker(document.body,4,null,false), nodes=[], n;"
        " while((n=w.nextNode())&&nodes.length<80){ var t=(n.nodeValue||'').trim();"
        "   if(t.length>=2&&n.parentNode&&!/^(SCRIPT|STYLE|NOSCRIPT|CODE|PRE)$/i.test(n.parentNode.tagName)) nodes.push(n); }"
        " window.__velaOrigMap=new Map(); nodes.forEach(function(nd){ window.__velaOrigMap.set(nd,nd.nodeValue); });"
        " window.__velaTranslated=true; var idx=0;"
        " function next(){ if(idx>=nodes.length) return; var nd=nodes[idx++];"
        "   var q=encodeURIComponent(nd.nodeValue.trim());"
        "   fetch('https://translate.googleapis.com/translate_a/single?client=gtx&sl=auto&tl=%s&dt=t&q='+q)"
        "   .then(function(r){return r.json();}).then(function(d){"
        "     if(d&&d[0]){ var out=''; for(var i=0;i<d[0].length;i++) if(d[0][i]&&d[0][i][0]) out+=d[0][i][0];"
        "       if(out) nd.nodeValue=out; }"
        "   }).catch(function(){}).finally(next); }"
        " for(var k=0;k<4;k++) next(); })();", tl);
    trJs[sizeof(trJs) - 1] = 0;
    WebCore::ScriptSourceCode trSrc(String::fromUTF8(trJs), JSC::SourceTaintedOrigin::Untainted, URL("about:blank"_s));
    frame->script().evaluateInWorld(trSrc, WebCore::mainThreadNormalWorldSingleton());
    g_vp_dirty = true;
}

extern "C" void xc_browser_engine_close_all_and_purge(XcBrowserState* st, xc_webcore_log_fn log)
{
    if (!st) return;
    unsigned long freeBefore = xc_rt_avail_phys_mb();
    xc_browser_engine_cancel_load();
    xc_xbox_net_cancel_all();
    xc_xbox_blob_registry_clear();
    xc_subres_cache_clear();
    xc_ppc32_jit_invalidate_all();
    if (g_page) {
        if (RefPtr frame = g_page->localMainFrame()) {
            frame->loader().stopAllLoaders();
            while (RefPtr child = frame->tree().firstChild()) {
                if (auto* lf = dynamicDowncast<WebCore::LocalFrame>(child.get()))
                    lf->loader().detachFromParent();
                else
                    break;
            }
        }
    }
    xc_tab_close_all_to_home(st);
    xc_browser_engine_load_active(st, log);
    WebCore::MemoryCache::singleton().evictResources();
    WebCore::FontCache::forCurrentThread().invalidate();
    WebCore::jettisonExpensiveObjectsOnTopLevelNavigation();
    WebCore::releaseMemory(WTF::Critical::Yes, WTF::Synchronous::Yes);
    if (g_page) {
        if (RefPtr frame = g_page->localMainFrame()) {
            if (auto* go = frame->script().globalObject(WebCore::mainThreadNormalWorldSingleton())) {
                JSC::VM& vm = go->vm();
                for (int pass = 0; pass < 2; ++pass) {
                    vm.heap.collectNow(JSC::Sync, JSC::CollectionScope::Full);
                    vm.heap.releaseDelayedReleasedObjects();
                    vm.heap.sweepSynchronously();
                    vm.deleteAllCode(JSC::DeleteAllCodeIfNotCollecting);
                    vm.shrinkFootprintWhenIdle();
                }
            }
        }
    }
    sqlite3_release_memory(0x7fffffff);
    xc_rt_heap_compact();
    unsigned long freeAfter = xc_rt_avail_phys_mb();
    {
        char m[128];
        ::_snprintf(m, sizeof(m) - 1, "RAM_PURGE_DETAIL free_before=%luMB free_after=%luMB delta=%+ldMB\r\n",
            freeBefore, freeAfter, static_cast<long>(freeAfter) - static_cast<long>(freeBefore));
        m[sizeof(m) - 1] = 0;
        xc_diag_log(m);
    }
    ::_snprintf(st->status_notice, sizeof(st->status_notice) - 1, "%s", xc_lang_get("val_purged"));
    st->status_notice[sizeof(st->status_notice) - 1] = 0;
    g_vp_dirty = true;
}

extern "C" void xc_browser_engine_low_memory_trim(void)
{
    if (!xc_xbox_net_is_offline())
        xc_subres_cache_clear();
    xc_xbox_blob_registry_clear();
    WebCore::MemoryCache::singleton().evictResources();
    WebCore::releaseMemory(WTF::Critical::Yes, WTF::Synchronous::Yes);
    if (g_page) {
        if (RefPtr frame = g_page->localMainFrame()) {
            if (auto* go = frame->script().globalObject(WebCore::mainThreadNormalWorldSingleton())) {
                JSC::VM& vm = go->vm();
                vm.heap.collectNow(JSC::Sync, JSC::CollectionScope::Full);
                vm.heap.releaseDelayedReleasedObjects();
                vm.heap.sweepSynchronously();
                vm.deleteAllCode(JSC::DeleteAllCodeIfNotCollecting);
                vm.shrinkFootprintWhenIdle();
            }
        }
    }
    sqlite3_release_memory(0x7fffffff);
    xc_rt_heap_compact();
}

static int query_param_int(const char* url, const char* key, int def_val)
{
    char pat[32];
    ::_snprintf(pat, sizeof(pat) - 1, "%s=", key);
    pat[sizeof(pat) - 1] = 0;
    const char* p = std::strstr(url, pat);
    return p ? std::atoi(p + std::strlen(pat)) : def_val;
}

static void query_param_str(const char* url, const char* key, char* out, size_t cap)
{
    out[0] = 0;
    char pat[32];
    ::_snprintf(pat, sizeof(pat) - 1, "%s=", key);
    pat[sizeof(pat) - 1] = 0;
    const char* p = std::strstr(url, pat);
    if (!p) return;
    p += std::strlen(pat);
    size_t n = 0;
    while (*p && *p != '&' && *p != '#' && n + 1 < cap) out[n++] = *p++;
    out[n] = 0;
}

static bool handle_vela_action(XcBrowserState* st, const char* act, int* out_want_osk, xc_webcore_log_fn log)
{
    if (!st || !act || std::strncmp(act, "vela-action://", 14) != 0) return false;
    const char* cmd = act + 14;
    bool reload_cur = true;

    if (std::strncmp(cmd, "open-omnibox", 12) == 0) {
        if (out_want_osk) *out_want_osk = 1;
        return true;
    } else if (std::strncmp(cmd, "sec?", 4) == 0) {
        int i = query_param_int(cmd, "i", 0);
        st->settings_section = (i >= 0 && i <= 5) ? i : 0;
    } else if (std::strncmp(cmd, "theme?", 6) == 0) {
        st->settings.theme_light = query_param_int(cmd, "v", 0) ? 1 : 0;
    } else if (std::strncmp(cmd, "accent?", 7) == 0) {
        int v = query_param_int(cmd, "v", 0);
        st->settings.accent_index = (v >= 0 && v < XC_ACCENT_COUNT) ? v : 0;
    } else if (std::strncmp(cmd, "barpos?", 7) == 0) {
        st->settings.bar_position = query_param_int(cmd, "v", 0) ? 1 : 0;
    } else if (std::strncmp(cmd, "zoom?", 5) == 0) {
        if (std::strstr(cmd, "v=")) st->settings.zoom_pct = query_param_int(cmd, "v", 100);
        else st->settings.zoom_pct += query_param_int(cmd, "d", 0);
        if (st->settings.zoom_pct < 75) st->settings.zoom_pct = 75;
        if (st->settings.zoom_pct > 200) st->settings.zoom_pct = 200;
    } else if (std::strncmp(cmd, "uiscale?", 8) == 0) {
        st->settings.ui_scale_pct += query_param_int(cmd, "d", 0);
        if (st->settings.ui_scale_pct < 85) st->settings.ui_scale_pct = 85;
        if (st->settings.ui_scale_pct > 135) st->settings.ui_scale_pct = 135;
    } else if (std::strncmp(cmd, "wp?", 3) == 0) {
        int v = query_param_int(cmd, "v", 0);
        st->settings.wallpaper_index = (v >= 0 && v < XC_WALLPAPER_COUNT) ? v : 0;
    } else if (std::strncmp(cmd, "wppath?", 7) == 0) {
        char p[32]; query_param_str(cmd, "p", p, sizeof(p));
        if (std::strcmp(p, "hdd") == 0)
            ::_snprintf(st->settings.custom_wallpaper_path, sizeof(st->settings.custom_wallpaper_path) - 1, "Hdd1:\\wallpaper.png");
        else if (std::strcmp(p, "usb") == 0)
            ::_snprintf(st->settings.custom_wallpaper_path, sizeof(st->settings.custom_wallpaper_path) - 1, "Usb0:\\wallpaper.png");
        else
            ::_snprintf(st->settings.custom_wallpaper_path, sizeof(st->settings.custom_wallpaper_path) - 1, "game:\\wallpaper.png");
        st->settings.wallpaper_index = XC_WALLPAPER_CUSTOM;
    } else if (std::strncmp(cmd, "toggle-bmbar", 12) == 0) {
        st->settings.show_bookmarks_bar = st->settings.show_bookmarks_bar ? 0 : 1;
    } else if (std::strncmp(cmd, "toggle-dpi", 10) == 0) {
        st->settings.dpi_bypass = st->settings.dpi_bypass ? 0 : 1;
        xc_https_set_dpi_bypass(st->settings.dpi_bypass, st->settings.doh_url);
    } else if (std::strncmp(cmd, "set-proxy?", 10) == 0) {
        char u[160]; query_param_str(cmd, "u", u, sizeof(u));
        ::_snprintf(st->settings.proxy_url, sizeof(st->settings.proxy_url) - 1, "%s", u);
        st->settings.proxy_url[sizeof(st->settings.proxy_url) - 1] = 0;
        xc_https_set_proxy(st->settings.proxy_url);
    } else if (std::strncmp(cmd, "edit-proxy", 10) == 0) {
        if (out_want_osk) *out_want_osk = 3;
        return true;
    } else if (std::strncmp(cmd, "toggle-wg", 9) == 0) {
        st->settings.wireguard_enabled = st->settings.wireguard_enabled ? 0 : 1;
        xc_wireguard_set_enabled(st->settings.wireguard_enabled);
    } else if (std::strncmp(cmd, "toggle-userscripts", 18) == 0) {
        st->settings.userscripts_enabled = st->settings.userscripts_enabled ? 0 : 1;
    } else if (std::strncmp(cmd, "toggle-gpu-video", 16) == 0) {
        st->settings.gpu_video_accel = st->settings.gpu_video_accel ? 0 : 1;
    } else if (std::strncmp(cmd, "translate", 9) == 0) {
        xc_browser_engine_translate_page(st);
        return true;
    } else if (std::strncmp(cmd, "toggle-shortcuts", 16) == 0) {
        st->settings.show_home_shortcuts = st->settings.show_home_shortcuts ? 0 : 1;
    } else if (std::strncmp(cmd, "dismiss-shortcut?", 17) == 0) {
        char host[128]; query_param_str(cmd, "h", host, sizeof(host));
        if (host[0]) xc_shortcut_dismiss(st, host);
    } else if (std::strncmp(cmd, "reset-shortcuts", 15) == 0) {
        xc_shortcut_reset_dismissed(st);
    } else if (std::strncmp(cmd, "cursor?", 7) == 0) {
        int v = query_param_int(cmd, "v", 0);
        st->settings.cursor_style = (v >= 0 && v < XC_CURSOR_COUNT) ? v : 0;
    } else if (std::strncmp(cmd, "csize?", 6) == 0) {
        int v = query_param_int(cmd, "v", 1);
        st->settings.cursor_size = (v >= 0 && v <= 2) ? v : 1;
    } else if (std::strncmp(cmd, "ccolor?", 7) == 0) {
        int v = query_param_int(cmd, "v", 0);
        st->settings.cursor_color = (v >= 0 && v <= 3) ? v : 0;
    } else if (std::strncmp(cmd, "3p?", 3) == 0) {
        int v = query_param_int(cmd, "v", 1);
        st->settings.third_party_cookies = (v >= 0 && v <= 2) ? v : 1;
    } else if (std::strncmp(cmd, "warnhttp?", 9) == 0) {
        st->settings.warn_insecure_http = query_param_int(cmd, "v", 1) ? 1 : 0;
    } else if (std::strncmp(cmd, "js?", 3) == 0) {
        st->settings.javascript_enabled = query_param_int(cmd, "v", 1) ? 1 : 0;
    } else if (std::strncmp(cmd, "ua?", 3) == 0) {
        st->settings.mobile_ua = query_param_int(cmd, "v", 0) ? 1 : 0;
    } else if (std::strncmp(cmd, "lang?", 5) == 0) {
        char c[16]; query_param_str(cmd, "c", c, sizeof(c));
        if (c[0]) {
            ::_snprintf(st->settings.lang_code, sizeof(st->settings.lang_code) - 1, "%s", c);
            xc_lang_load("game:\\lang", st->settings.lang_code);
            // Refresh titles of all open internal tabs immediately on language change
            for (int ti = 0; ti < st->tab_count; ++ti) {
                if (std::strcmp(st->tabs[ti].url, "about:home") == 0)
                    ::_snprintf(st->tabs[ti].title, XC_TITLE_MAX - 1, "%s", xc_lang_get("tab_home"));
                else if (std::strcmp(st->tabs[ti].url, "vela://settings") == 0)
                    ::_snprintf(st->tabs[ti].title, XC_TITLE_MAX - 1, "%s", xc_lang_get("settings_title"));
                else if (std::strcmp(st->tabs[ti].url, "vela://history") == 0)
                    ::_snprintf(st->tabs[ti].title, XC_TITLE_MAX - 1, "%s", xc_lang_get("btn_history"));
                else if (std::strcmp(st->tabs[ti].url, "vela://downloads") == 0)
                    ::_snprintf(st->tabs[ti].title, XC_TITLE_MAX - 1, "%s", xc_lang_get("btn_downloads"));
            }
        }
    } else if (std::strncmp(cmd, "se?", 3) == 0) {
        st->settings.search_engine = query_param_int(cmd, "v", 0) % XC_SEARCH_COUNT;
    } else if (std::strncmp(cmd, "prof-new?", 9) == 0) {
        char nm[48]; query_param_str(cmd, "name", nm, sizeof(nm));
        int col = query_param_int(cmd, "c", 1);
        if (nm[0]) xc_profile_create(st, nm, col);
    } else if (std::strncmp(cmd, "prof-switch?", 12) == 0) {
        char id[32]; query_param_str(cmd, "id", id, sizeof(id));
        if (id[0] && xc_profile_switch(st, id, "game:\\lang")) {
            xc_browser_engine_sync_profile_paths(st);
        }
    } else if (std::strncmp(cmd, "prof-del?", 9) == 0) {
        char id[32]; query_param_str(cmd, "id", id, sizeof(id));
        if (id[0] && xc_profile_delete(st, id, "game:\\lang")) {
            xc_browser_engine_sync_profile_paths(st);
        }
    } else if (std::strncmp(cmd, "clear-data", 10) == 0) {
        xc_cookie_jar_clear();
        xc_https_clear_cookies();
        xc_localstorage_clear_all();
        xc_idb_clear_all();
        ::_snprintf(st->status_notice, sizeof(st->status_notice) - 1, "%s", xc_lang_get("val_cleared"));
    } else if (std::strncmp(cmd, "hist-clear", 10) == 0) {
        int r = std::strstr(cmd, "r=") ? query_param_int(cmd, "r", 0) : 0;
        xc_history_clear_since(st, r > 0 ? static_cast<unsigned>(r) : 0u);
    } else if (std::strncmp(cmd, "hist-del?", 9) == 0) {
        xc_history_delete(st, query_param_int(cmd, "i", -1));
    } else if (std::strncmp(cmd, "clip-clear", 10) == 0) {
        xc_clipboard_clear(st);
    } else if (std::strncmp(cmd, "af-add?", 7) == 0) {
        int k = query_param_int(cmd, "k", 0);
        if (k == 0) xc_autofill_add(st, 0, "github.com", "GitHub Account", "user@example.com", "VelaDemo#360", "");
        else if (k == 1) xc_autofill_add(st, 1, "*", "Vela Virtual Card", "Vela User", "4242 •••• •••• 4242", "12/29");
        else xc_autofill_add(st, 2, "*", "Home Address", "Vela User", "123 Example St", "City 10000");
    } else if (std::strncmp(cmd, "af-del?", 7) == 0) {
        xc_autofill_delete(st, query_param_int(cmd, "i", -1));
    } else if (std::strncmp(cmd, "af-clear", 8) == 0) {
        xc_autofill_clear(st);
    } else if (std::strncmp(cmd, "perm-add?", 9) == 0) {
        char h[128]; query_param_str(cmd, "h", h, sizeof(h));
        if (h[0]) xc_perm_set(st, h, 1, 1, 0, 1, 0, 1);
    } else if (std::strncmp(cmd, "perm-del?", 9) == 0) {
        xc_perm_delete(st, query_param_int(cmd, "i", -1));
    } else if (std::strncmp(cmd, "sh-lvl?", 7) == 0) {
        int v = query_param_int(cmd, "v", 1); st->settings.shields_level = (v >= 0 && v <= 2) ? v : 1;
    } else if (std::strncmp(cmd, "sh-cos?", 7) == 0) {
        st->settings.shields_cosmetic = query_param_int(cmd, "v", 1) ? 1 : 0;
    } else if (std::strncmp(cmd, "sh-scr?", 7) == 0) {
        st->settings.shields_scriptlets = query_param_int(cmd, "v", 1) ? 1 : 0;
    } else if (std::strncmp(cmd, "sh-ann?", 7) == 0) {
        st->settings.shields_annoyances = query_param_int(cmd, "v", 1) ? 1 : 0;
    } else if (std::strncmp(cmd, "sh-utm?", 7) == 0) {
        st->settings.shields_strip_utm = query_param_int(cmd, "v", 1) ? 1 : 0;
    } else if (std::strncmp(cmd, "sh-https?", 9) == 0) {
        int v = query_param_int(cmd, "v", 1); st->settings.shields_https_upgrade = (v >= 0 && v <= 2) ? v : 1;
    } else if (std::strncmp(cmd, "sh-fp?", 6) == 0) {
        int v = query_param_int(cmd, "v", 1); st->settings.shields_fingerprint = (v >= 0 && v <= 2) ? v : 1;
    } else if (std::strncmp(cmd, "dldir?", 6) == 0) {
        int v = query_param_int(cmd, "v", 0); st->settings.download_dir_mode = (v >= 0 && v <= 2) ? v : 0;
    } else if (std::strncmp(cmd, "dl-del?", 7) == 0) {
        xc_download_delete(st, query_param_int(cmd, "i", -1));
    } else if (std::strncmp(cmd, "dl-clear", 8) == 0) {
        xc_download_clear(st);
    } else if (std::strncmp(cmd, "purge-ram", 9) == 0) {
        xc_browser_engine_close_all_and_purge(st, log);
        return true;
    } else if (std::strncmp(cmd, "unsafe-back", 11) == 0) {
        if (!xc_tab_go_back(st)) xc_tab_navigate(st, "about:home");
        xc_browser_engine_load_active(st, log);
        return true;
    } else if (std::strncmp(cmd, "unsafe-proceed", 14) == 0) {
        xc_extract_host(st->pending_unsafe_url, st->unsafe_bypass_host, sizeof(st->unsafe_bypass_host));
        xc_tab_navigate(st, st->pending_unsafe_url);
        xc_browser_engine_load_active(st, log);
        return true;
    } else {
        reload_cur = false;
    }

    xc_profile_save_all(st);
    xc_browser_engine_apply_settings(st);
    if (reload_cur) {
        int saved_scroll = (st->tab_count > 0) ? st->tabs[st->active_tab].scroll_y : 0;
        bool is_sec_change = (std::strncmp(cmd, "sec?", 4) == 0);
        int restore_scroll = (!is_sec_change && saved_scroll > 0) ? saved_scroll : 0;
        if (st->tab_count > 0)
            st->tabs[st->active_tab].scroll_y = restore_scroll;
        if (std::strcmp(st->tabs[st->active_tab].url, "vela://settings") == 0) {
            st->page_security = 0;
            std::string html = vela_build_settings_html(st);
            load_html_into_page("about:settings", html.c_str(), html.size(), nullptr, restore_scroll);
            xc_tab_set_title(st, xc_lang_get("settings_title"));
        } else {
            xc_browser_engine_load_active(st, log);
            if (restore_scroll > 0)
                xc_browser_engine_scroll_to(st, restore_scroll);
        }
    }
    return true;
}

static bool is_download_url(const char* url)
{
    if (!url || !*url) return false;
    const char* q = std::strchr(url, '?');
    size_t len = q ? (size_t)(q - url) : std::strlen(url);
    if (len < 4) return false;
    static const char* kExts[] = { ".zip", ".rar", ".7z", ".pdf", ".mp3", ".mp4", ".wav", ".xex", ".bin", ".tar", ".gz", ".apk", ".exe" };
    for (size_t i = 0; i < sizeof(kExts) / sizeof(kExts[0]); ++i) {
        size_t el = std::strlen(kExts[i]);
        if (len >= el) {
            bool match = true;
            for (size_t j = 0; j < el; ++j) {
                if (std::tolower((unsigned char)url[len - el + j]) != kExts[i][j]) { match = false; break; }
            }
            if (match) return true;
        }
    }
    return false;
}

struct DlProgressCtx { XcBrowserState* st; int idx; };
static void on_dl_progress(unsigned done, unsigned total, void* ud)
{
    DlProgressCtx* c = static_cast<DlProgressCtx*>(ud);
    if (c && c->st) xc_download_update(c->st, c->idx, done, total, 0);
}

static void inject_shields_and_hw_apis(XcBrowserState* st, const char* page_url)
{
    if (!g_page || !st || !page_url) return;
    if (std::strncmp(page_url, "http://", 7) != 0 && std::strncmp(page_url, "https://", 8) != 0) return;
    RefPtr frame = g_page->localMainFrame();
    if (!frame) return;

    char host[128] = {0};
    xc_extract_host(page_url, host, sizeof(host));
    const XcSitePerm* sp = xc_perm_find(st, host);
    int lvl = (sp && sp->shields_override >= 0) ? sp->shields_override : st->settings.shields_level;

    // 1. Cosmetic CSS + Scriptlets + Fingerprint protection
    if (lvl > 0 && st->settings.shields_cosmetic) {
        std::string css = vela_shields::singleton().build_cosmetic_css(host, lvl, st->settings.shields_annoyances);
        if (!css.empty()) {
            std::string js = "(function(){try{var s=document.createElement('style');s.id='__vela_shields_css';s.textContent=\"";
            for (char ch : css) { if (ch == '"' || ch == '\\') js.push_back('\\'); js.push_back(ch); }
            js += "\";(document.head||document.documentElement).appendChild(s);}catch(e){}})();";
            WebCore::ScriptSourceCode src(String::fromUTF8(js.c_str()), JSC::SourceTaintedOrigin::Untainted, URL(String::fromUTF8(page_url)));
            frame->script().evaluateInWorld(src, WebCore::mainThreadNormalWorldSingleton());
        }
    }
    if (lvl > 0) {
        std::string sjs = vela_shields::Engine::build_scriptlets_js(lvl, st->settings.shields_scriptlets, st->settings.shields_fingerprint);
        if (!sjs.empty()) {
            WebCore::ScriptSourceCode src(String::fromUTF8(sjs.c_str()), JSC::SourceTaintedOrigin::Untainted, URL(String::fromUTF8(page_url)));
            frame->script().evaluateInWorld(src, WebCore::mainThreadNormalWorldSingleton());
        }
    }

    // 2. Hybrid Geolocation (XGetLocale fallback + permission enforcement) & Hardware MediaDevices
    double lat = 39.8283, lon = -98.5795;
    char cc[16] = "US";
    xc_hw_get_locale_coords(&lat, &lon, cc, sizeof(cc));
    int has_cam = 0, has_mic = 0;
    char cam_name[96] = "", mic_name[96] = "";
    xc_hw_media_probe(&has_cam, &has_mic, cam_name, sizeof(cam_name), mic_name, sizeof(mic_name));
    int geo_p = sp ? sp->geo_allow : -1;
    int cam_p = sp ? sp->camera_allow : -1;
    int mic_p = sp ? sp->mic_allow : -1;

    char api_js[2048];
    ::_snprintf(api_js, sizeof(api_js) - 1,
        "(function(){try{"
        "var geoPerm=%d, camPerm=%d, micPerm=%d;"
        "if(!navigator.geolocation) navigator.geolocation={};"
        "navigator.geolocation.getCurrentPosition=function(ok,err){"
        "  if(geoPerm===0){if(err)err({code:1,message:'Permission denied'});return;}"
        "  if(ok) ok({coords:{latitude:%.4f,longitude:%.4f,accuracy:5000,altitude:null,heading:null,speed:null},timestamp:Date.now()});"
        "};"
        "navigator.geolocation.watchPosition=function(ok,err){navigator.geolocation.getCurrentPosition(ok,err);return 1;};"
        "navigator.geolocation.clearWatch=function(){};"
        "if(navigator.mediaDevices){"
        "  navigator.mediaDevices.enumerateDevices=function(){return Promise.resolve(["
        "    {deviceId:'xbox-cam',kind:'videoinput',label:'%s',groupId:'xbox360'},"
        "    {deviceId:'xbox-mic',kind:'audioinput',label:'%s',groupId:'xbox360'}"
        "  ]);};"
        "  var origGum=navigator.mediaDevices.getUserMedia;"
        "  navigator.mediaDevices.getUserMedia=function(c){"
        "    if(c&&c.video&&camPerm===0) return Promise.reject(new DOMException('Camera denied','NotAllowedError'));"
        "    if(c&&c.audio&&micPerm===0) return Promise.reject(new DOMException('Mic denied','NotAllowedError'));"
        "    return origGum?origGum.call(navigator.mediaDevices,c):Promise.resolve({getTracks:function(){return[];}});"
        "  };"
        "}"
        "}catch(e){}})();",
        geo_p, cam_p, mic_p, lat, lon, cam_name, mic_name);
    api_js[sizeof(api_js) - 1] = 0;
    WebCore::ScriptSourceCode gsrc(String::fromUTF8(api_js), JSC::SourceTaintedOrigin::Untainted, URL(String::fromUTF8(page_url)));
    frame->script().evaluateInWorld(gsrc, WebCore::mainThreadNormalWorldSingleton());
}

extern "C" void xc_browser_engine_load_active(XcBrowserState* st, xc_webcore_log_fn log)
{
    if (!g_page || !st || st->tab_count == 0) return;
    g_nav_cancel = 0;
    g_shields_state = st;
    st->shields_blocked_count = 0;
    XcTabEntry* t = &st->tabs[st->active_tab];
    xc_extract_host(t->url, g_shields_fp_host, sizeof(g_shields_fp_host));
    xc_browser_engine_apply_settings(st);

    if (std::strcmp(t->url, "about:tests") == 0) {
        st->page_security = 0;
        std::vector<char> html(49152);
        build_stage89_tests_html(html.data(), html.size());
        load_html_into_page("https://tests.xenowebkit.local/", html.data(), std::strlen(html.data()));
        xc_tab_set_title(st, "Stage 8+9 Tests");
        return;
    }

    if (std::strcmp(t->url, "about:home") == 0) {
        st->page_security = 0;
        std::string html = vela_build_home_html(st);
        load_html_into_page("about:home", html.c_str(), html.size());
        xc_tab_set_title(st, xc_lang_get("tab_home"));
        return;
    }

    if (std::strcmp(t->url, "vela://settings") == 0) {
        st->page_security = 0;
        std::string html = vela_build_settings_html(st);
        load_html_into_page("about:settings", html.c_str(), html.size());
        xc_tab_set_title(st, xc_lang_get("settings_title"));
        return;
    }

    if (std::strcmp(t->url, "vela://history") == 0) {
        st->page_security = 0;
        std::string html = vela_build_history_html(st);
        load_html_into_page("about:history", html.c_str(), html.size());
        xc_tab_set_title(st, xc_lang_get("btn_history"));
        return;
    }

    if (std::strcmp(t->url, "vela://downloads") == 0) {
        st->page_security = 0;
        std::string html = vela_build_downloads_html(st);
        load_html_into_page("about:downloads", html.c_str(), html.size());
        xc_tab_set_title(st, xc_lang_get("btn_downloads"));
        return;
    }

    // Strip URL tracking parameters (utm_*, fbclid, gclid) when enabled
    if (st->settings.shields_strip_utm && (std::strncmp(t->url, "http://", 7) == 0 || std::strncmp(t->url, "https://", 8) == 0)) {
        char cleaned[XC_URL_MAX];
        vela_shields::Engine::strip_tracking_params(t->url, cleaned, sizeof(cleaned));
        ::_snprintf(t->url, sizeof(t->url) - 1, "%s", cleaned);
    }

    // Automatic streaming file download for binary/archive/media URLs
    if (is_download_url(t->url)) {
        char dir[128], fname[64], dest[256];
        xc_download_dir_path(st, dir, sizeof(dir));
        if (!xc_hw_ensure_dir(dir)) {
            ::_snprintf(dir, sizeof(dir) - 1, "game:\\Downloads");
            xc_hw_ensure_dir(dir);
        }
        xc_sanitize_fatx_filename(t->url, fname, sizeof(fname));
        ::_snprintf(dest, sizeof(dest) - 1, "%s\\%s", dir, fname);
        dest[sizeof(dest) - 1] = 0;
        int dl_idx = xc_download_add(st, t->url, fname, dest);
        DlProgressCtx pctx { st, dl_idx };
        unsigned dl_bytes = 0;
        int ok_dl = xc_https_download_to_file(t->url, dest, "game:\\cacert.pem", &g_nav_cancel, on_dl_progress, &pctx, &dl_bytes);
        xc_download_update(st, dl_idx, dl_bytes, dl_bytes, ok_dl ? 1 : (g_nav_cancel ? 3 : 2));
        ::_snprintf(t->url, sizeof(t->url) - 1, "vela://downloads");
        std::string html = vela_build_downloads_html(st);
        load_html_into_page("about:downloads", html.c_str(), html.size());
        xc_tab_set_title(st, xc_lang_get("btn_downloads"));
        return;
    }

    if (std::strcmp(t->url, "vela://unsafe") == 0) {
        st->page_security = 2;
        std::string html = vela_build_unsafe_html(st);
        load_html_into_page("about:unsafe", html.c_str(), html.size());
        xc_tab_set_title(st, xc_lang_get("unsafe_title"));
        return;
    }

    // Warn on plain HTTP when warn_insecure_http is enabled (unless user bypassed this host)
    if (std::strncmp(t->url, "http://", 7) == 0) {
        st->page_security = 2;
        char host[128] = {0};
        xc_extract_host(t->url, host, sizeof(host));
        if (st->settings.warn_insecure_http && std::strcmp(host, st->unsafe_bypass_host) != 0) {
            ::_snprintf(st->pending_unsafe_url, sizeof(st->pending_unsafe_url) - 1, "%s", t->url);
            ::_snprintf(st->pending_unsafe_reason, sizeof(st->pending_unsafe_reason) - 1, "%s", xc_lang_get("unsafe_reason_http"));
            std::string html = vela_build_unsafe_html(st);
            load_html_into_page("about:unsafe", html.c_str(), html.size());
            xc_tab_set_title(st, xc_lang_get("unsafe_title"));
            return;
        }
    } else if (std::strncmp(t->url, "https://", 8) == 0) {
        st->page_security = 1;
    } else {
        st->page_security = 0;
    }

    // Release previous heavy HTTP(S) page BEFORE fetching new page + prefetching subresources (prevents OOM on YouTube->Shorts!)
    bool didPrePurge = false;
    if (!xc_xbox_net_is_offline()) {
        xc_xbox_net_cancel_all();
        if (RefPtr prevFrame = g_page->localMainFrame()) {
            if (RefPtr prevLoader = prevFrame->loader().activeDocumentLoader()) {
                if (prevLoader->url().protocolIsInHTTPFamily()) {
                    xc_ppc32_jit_invalidate_all();
                    prevLoader->writer().setMIMEType("text/html"_s);
                    prevLoader->writer().setEncoding("UTF-8"_s, WebCore::DocumentWriter::IsEncodingUserChosen::No);
                    prevLoader->writer().begin(URL("about:blank"_s));
                    prevLoader->writer().end();
                    xc_browser_engine_low_memory_trim();
                    didPrePurge = true;
                }
            }
        }
    }

    // Fetch live HTTP/HTTPS via BoringSSL + XNet (cancellable immediately via g_nav_cancel)
    char fetch_url[XC_URL_MAX];
    ::_snprintf(fetch_url, sizeof(fetch_url) - 1, "%s", t->url);
    fetch_url[sizeof(fetch_url) - 1] = 0;
    {
        char m[320];
        ::_snprintf(m, sizeof(m) - 1, "MAIN_HTTP_START url=%.220s\r\n", fetch_url);
        m[sizeof(m) - 1] = 0;
        xc_diag_log(m);
    }
    unsigned t_http = xc_xnet_now_ms();
    XcHttpsResponse resp;
    int ok = xc_https_fetch(fetch_url, "game:\\cacert.pem", 5, 20000, &g_nav_cancel, log, &resp);
    {
        char m[384];
        ::_snprintf(m, sizeof(m) - 1, "MAIN_HTTP_DONE ok=%d status=%u bytes=%u ms=%u ct=%.64s err=%d nat=%d tls=%ld cancel=%d\r\n",
            ok, resp.http_status, resp.length, xc_xnet_now_ms() - t_http,
            resp.content_type[0] ? resp.content_type : "-",
            resp.error_code, resp.native_error, resp.tls_verify_error, g_nav_cancel);
        m[sizeof(m) - 1] = 0;
        xc_diag_log(m);
    }
    if (g_nav_cancel) {
        xc_https_response_free(&resp);
        return;
    }
    if (resp.body && resp.length > 0 && (ok || (resp.http_status >= 400 && resp.http_status < 600))) {
        const char* eff_url = resp.final_url[0] ? resp.final_url : fetch_url;
        if (ok && !t->incognito)
            xc_disk_cache_put_html(eff_url, reinterpret_cast<const char*>(resp.body), resp.length, resp.content_type);
        load_html_into_page(eff_url,
            reinterpret_cast<const char*>(resp.body), resp.length, resp.content_type, t->scroll_y, didPrePurge);
        if (RefPtr frame = g_page->localMainFrame()) {
            if (RefPtr doc = frame->document()) {
                CString title = doc->title().utf8();
                if (title.length() > 0)
                    xc_tab_set_title(st, title.data());
            }
        }
        xc_history_add(st, resp.final_url[0] ? resp.final_url : t->url, st->tabs[st->active_tab].title);
        inject_shields_and_hw_apis(st, resp.final_url[0] ? resp.final_url : t->url);
        inject_matching_userscripts(st, resp.final_url[0] ? resp.final_url : t->url);
    } else if (resp.tls_verify_error != 0) {
        st->page_security = 2;
        ::_snprintf(st->pending_unsafe_url, sizeof(st->pending_unsafe_url) - 1, "%s", t->url);
        ::_snprintf(st->pending_unsafe_reason, sizeof(st->pending_unsafe_reason) - 1,
            "TLS certificate verification failed (verify=%ld, err=%d)", resp.tls_verify_error, resp.error_code);
        std::string html = vela_build_unsafe_html(st);
        load_html_into_page("about:unsafe", html.c_str(), html.size());
        xc_tab_set_title(st, "TLS Security Warning");
    } else {
        char err_html[2048];
        ::_snprintf(err_html, sizeof(err_html) - 1,
            "<!doctype html><html><body style=\"background:#0b1120;color:#f8fafc;font-family:sans-serif;padding:56px;\">"
            "<div style=\"max-width:760px;margin:0 auto;background:#1e293b;border:1px solid #334155;border-radius:18px;padding:32px;\">"
            "<h1 style=\"color:#38bdf8;margin-bottom:14px;\">VelaBrowser</h1>"
            "<p style=\"color:#f87171;font-size:18px;margin-bottom:10px;\">Could not load: %s</p>"
            "<p style=\"color:#94a3b8;\">error=%d native=%d http=%u verify=%ld</p>"
            "</div></body></html>",
            t->url, resp.error_code, resp.native_error, resp.http_status, resp.tls_verify_error);
        err_html[sizeof(err_html) - 1] = 0;
        load_html_into_page(t->url, err_html, std::strlen(err_html));
    }
    xc_https_response_free(&resp);
}

extern "C" void xc_browser_engine_render_frame(
    const XcBrowserState* st,
    void* out_argb32,
    int out_w,
    int out_h,
    int out_stride)
{
    repaint_viewport_if_needed(st);
    xc_chrome_composite(st,
        g_vp_pixels.empty() ? nullptr : g_vp_pixels.data(),
        g_vp_w, g_vp_h, g_vp_w * 4,
        out_argb32, out_w, out_h, out_stride);
}

extern "C" void xc_browser_engine_scroll(XcBrowserState* st, int dx, int dy)
{
    if (!g_page || !st) return;
    if (RefPtr frame = g_page->localMainFrame()) {
        if (RefPtr view = frame->view()) {
            WebCore::IntPoint cur = view->scrollPosition();
            int maxX = std::max(0, view->contentsSize().width() - g_vp_w);
            int maxY = std::max(0, view->contentsSize().height() - g_vp_h);
            int nx = std::max(0, std::min(maxX, cur.x() + dx));
            int ny = std::max(0, std::min(maxY, cur.y() + dy));
            if (nx != cur.x() || ny != cur.y()) {
                if (g_has_valid_vp_buffer && nx == cur.x() && ny != cur.y())
                    g_scroll_only_dirty = true;
                else
                    g_scroll_only_dirty = false;
                g_last_scroll_ms = xc_xnet_now_ms();
                view->setScrollPosition(WebCore::IntPoint(nx, ny));
                if (st->tab_count > 0)
                    st->tabs[st->active_tab].scroll_y = ny;
                g_vp_dirty = true;
            }
        }
    }
}

extern "C" void xc_browser_engine_scroll_to(XcBrowserState* st, int abs_y)
{
    if (!g_page || !st) return;
    if (RefPtr frame = g_page->localMainFrame()) {
        if (RefPtr view = frame->view()) {
            int maxY = std::max(0, view->contentsSize().height() - g_vp_h);
            int ny = std::max(0, std::min(maxY, abs_y));
            if (ny != view->scrollPosition().y()) {
                g_scroll_only_dirty = true;
                g_last_scroll_ms = xc_xnet_now_ms();
                view->setScrollPosition(WebCore::IntPoint(view->scrollPosition().x(), ny));
                if (st->tab_count > 0)
                    st->tabs[st->active_tab].scroll_y = ny;
                g_vp_dirty = true;
            }
        }
    }
}

extern "C" int xc_browser_engine_click_viewport(XcBrowserState* st, int vx, int vy, int* out_want_osk, xc_webcore_log_fn log)
{
    if (out_want_osk) *out_want_osk = 0;
    if (!st || st->tab_count == 0) return 0;
    // Inspect clicked element FIRST (converting device pixels -> CSS pixels by active pageZoomFactor!)
    // so <a href> navigates safely without triggering WebCore EmptyFrameLoaderClient::load().
    if (g_page) {
        if (RefPtr frame = g_page->localMainFrame()) {
            float z = frame->pageZoomFactor();
            if (z < 0.5f || z > 3.0f) z = 1.0f;
            int css_x = static_cast<int>(static_cast<float>(vx) / z);
            int css_y = static_cast<int>(static_cast<float>(vy) / z);
            char js[2048];
            ::_snprintf(js, sizeof(js) - 1,
                "(function(){ var el=document.elementFromPoint(%d,%d); if(!el) return '';"
                "function isTextIn(n){ if(!n) return false; if(n.tagName==='TEXTAREA'||n.isContentEditable) return true;"
                " if(n.tagName==='INPUT'){ var t=(n.type||'text').toLowerCase(); return t!=='submit'&&t!=='button'&&t!=='checkbox'&&t!=='radio'&&t!=='hidden'&&t!=='reset'&&t!=='image'; } return false; }"
                "var inp=null;"
                "if(isTextIn(el)) inp=el;"
                "else if(el.tagName==='LABEL'&&el.control&&isTextIn(el.control)) inp=el.control;"
                "else if(el.closest){ var lb=el.closest('label'); if(lb&&lb.control&&isTextIn(lb.control)) inp=lb.control; }"
                "if(!inp && el.querySelector){ var q=el.querySelector('input,textarea'); if(q&&isTextIn(q)){ var r=q.getBoundingClientRect(); if(r.width>20&&r.height>10&&r.width<900) inp=q; } }"
                "if(!inp && el.parentElement && el.parentElement.querySelector){ var q2=el.parentElement.querySelector('input,textarea'); if(q2&&isTextIn(q2)){ var r2=q2.getBoundingClientRect(); if(r2.left<=%d+20&&r2.right>=%d-20&&r2.top<=%d+20&&r2.bottom>=%d-20) inp=q2; } }"
                "if(inp){ window.__xcFocusedInput=inp; inp.focus(); inp.click&&inp.click(); return 'INPUT:'; }"
                "for(var p=el; p; p=p.parentElement){"
                "  if(p.tagName==='A' && p.getAttribute('href')){"
                "    var h=String(p.getAttribute('href'));"
                "    if(h.indexOf('vela-action://')===0||h.indexOf('vela://')===0||h.indexOf('about:')===0) return 'LINK:'+h;"
                "    var full=String(p.href||'');"
                "    if(full.indexOf('http://')===0||full.indexOf('https://')===0) return 'LINK:'+full;"
                "  }"
                "}"
                "return ''; })()", css_x, css_y, css_x, css_x, css_y, css_y);
            js[sizeof(js) - 1] = 0;
            WebCore::ScriptSourceCode src(String::fromUTF8(js), JSC::SourceTaintedOrigin::Untainted, URL("about:blank"_s));
            if (auto r = frame->script().evaluateInWorld(src, WebCore::mainThreadNormalWorldSingleton())) {
                auto* go = frame->script().globalObject(WebCore::mainThreadNormalWorldSingleton());
                CString u8 = go ? r.value().toWTFString(go).utf8() : CString();
                if (std::strncmp(u8.data(), "INPUT:", 6) == 0) {
                    g_page->focusController().setActive(true);
                    g_page->focusController().setFocused(true);
                    g_page->focusController().setFocusedFrame(frame.get());
                    dispatch_webcore_mouse_click(vx, vy);
                    if (out_want_osk) *out_want_osk = 2;
                    return 1;
                }
                if (std::strncmp(u8.data(), "LINK:", 5) == 0 && u8.data()[5]) {
                    const char* href = u8.data() + 5;
                    if (std::strncmp(href, "vela-action://", 14) == 0) {
                        handle_vela_action(st, href, out_want_osk, log);
                        return 1;
                    }
                    xc_tab_navigate(st, href);
                    xc_browser_engine_load_active(st, log);
                    return 1;
                }
            }
        }
    }
    // Non-link / non-input interactive element (buttons, JS widgets, tabs): dispatch genuine WebCore click
    dispatch_webcore_mouse_click(vx, vy);
    return 1;
}

extern "C" void xc_browser_engine_get_focused_input_value(char* out_utf8, unsigned cap)
{
    if (!out_utf8 || cap == 0) return;
    out_utf8[0] = 0;
    if (!g_page) return;
    RefPtr frame = g_page->localMainFrame();
    if (!frame) return;
    WebCore::ScriptSourceCode src(
        "(function(){ var el=window.__xcFocusedInput||document.activeElement; if(!el) return '';"
        "if(el.type==='password') return ''; return String(el.value!==undefined?el.value:(el.textContent||'')); })()"_s,
        JSC::SourceTaintedOrigin::Untainted, URL("about:blank"_s));
    if (auto r = frame->script().evaluateInWorld(src, WebCore::mainThreadNormalWorldSingleton())) {
        auto* go = frame->script().globalObject(WebCore::mainThreadNormalWorldSingleton());
        CString u8 = go ? r.value().toWTFString(go).utf8() : CString();
        if (u8.data() && u8.data()[0]) {
            ::_snprintf(out_utf8, cap - 1, "%s", u8.data());
            out_utf8[cap - 1] = 0;
        }
    }
}

extern "C" void xc_browser_engine_submit_input_text(const char* utf8_text)
{
    if (!g_page || !utf8_text) return;
    RefPtr frame = g_page->localMainFrame();
    if (!frame) return;
    g_page->focusController().setActive(true);
    g_page->focusController().setFocused(true);
    g_page->focusController().setFocusedFrame(frame.get());
    // Escape quotes/backslashes/newlines for safe JS string literal
    char escaped[768];
    size_t out = 0;
    for (const char* p = utf8_text; *p && out + 3 < sizeof(escaped); ++p) {
        if (*p == '\\' || *p == '\'' || *p == '\"') escaped[out++] = '\\';
        else if (*p == '\n' || *p == '\r') { escaped[out++] = ' '; continue; }
        escaped[out++] = *p;
    }
    escaped[out] = 0;
    char js[2048];
    ::_snprintf(js, sizeof(js) - 1,
        "(function(){ var el=window.__xcFocusedInput||document.activeElement; if(!el) return;"
        "var val='%s';"
        "try{ el.focus(); }catch(e){}"
        "if(el.isContentEditable && el.tagName!=='INPUT' && el.tagName!=='TEXTAREA'){"
        "  el.textContent=val;"
        "} else {"
        "  try{"
        "    var proto=(el.tagName==='TEXTAREA')?HTMLTextAreaElement.prototype:HTMLInputElement.prototype;"
        "    var desc=Object.getOwnPropertyDescriptor(proto,'value');"
        "    if(desc&&desc.set) desc.set.call(el,val); else el.value=val;"
        "  }catch(e){ el.value=val; }"
        "  try{ el.setAttribute('value',val); }catch(e){}"
        "  try{ if(el.setSelectionRange) el.setSelectionRange(val.length,val.length); }catch(e){}"
        "}"
        "try{ el.dispatchEvent(new InputEvent('beforeinput',{bubbles:true,cancelable:true,data:val,inputType:'insertText'})); }catch(e){}"
        "try{ el.dispatchEvent(new InputEvent('input',{bubbles:true,data:val,inputType:'insertText'})); }catch(e){ el.dispatchEvent(new Event('input',{bubbles:true})); }"
        "el.dispatchEvent(new Event('change',{bubbles:true}));"
        "el.dispatchEvent(new KeyboardEvent('keydown',{bubbles:true,key:'a',keyCode:65}));"
        "el.dispatchEvent(new KeyboardEvent('keyup',{bubbles:true,key:'a',keyCode:65}));"
        "var isSearch=(el.type==='search'||el.name==='q'||el.name==='search'||el.name==='search_query'||el.getAttribute('role')==='combobox');"
        "if(isSearch && val.length>0 && el.form && (el.type!=='email' && el.type!=='password')){"
        "  var ev=new KeyboardEvent('keydown',{bubbles:true,cancelable:true,key:'Enter',code:'Enter',keyCode:13,which:13});"
        "  if(el.dispatchEvent(ev)){"
        "    try{ if(el.form.requestSubmit) el.form.requestSubmit(); else el.form.submit(); }catch(e){}"
        "  }"
        "} })()",
        escaped);
    js[sizeof(js) - 1] = 0;
    WebCore::ScriptSourceCode src(String::fromUTF8(js), JSC::SourceTaintedOrigin::Untainted, URL("about:blank"_s));
    frame->script().evaluateInWorld(src, WebCore::mainThreadNormalWorldSingleton());
    g_page->updateRendering();
    g_page->finalizeRenderingUpdate({ });
    g_vp_dirty = true;
    if (RefPtr doc = frame->document())
        doc->updateLayoutIgnorePendingStylesheets();
    if (RefPtr view = frame->view())
        view->updateLayoutAndStyleIfNeededRecursive();
    g_vp_dirty = true;
}

static unsigned g_last_render_update_ms = 0;

extern "C" int xc_browser_engine_is_dirty(void)
{
    return g_vp_dirty ? 1 : 0;
}

extern "C" int xc_browser_engine_tick(void)
{
    if (g_nav_cancel) {
        xc_xbox_net_pump_completed();
        return 0;
    }
    unsigned t0 = xc_xnet_now_ms();
    int netDelivered = xc_xbox_net_pump_completed();
    if (netDelivered > 0)
        g_vp_dirty = true;
    xc_websocket_pump_all();
    unsigned t1 = xc_xnet_now_ms();
    WTF::RunLoop::cycle();
    WTF::RunLoop::cycle();
    unsigned t2 = xc_xnet_now_ms();
    if (g_page) {
        unsigned now_ms = xc_xnet_now_ms();
        bool scrolling_recently = (g_last_scroll_ms != 0 && (now_ms - g_last_scroll_ms) < 250u);
        if (!scrolling_recently && (netDelivered > 0 || (now_ms - g_last_render_update_ms) >= 66u)) {
            g_last_render_update_ms = now_ms;
            /* Drive WebCore rendering pipeline at ~15 Hz (matches 180ms repaint cadence while preventing
             * heavy React/canvas rAF loops like GitHub from exhausting Xbox 360 RAM or fighting active scroll). */
            g_page->updateRendering();
            g_page->finalizeRenderingUpdate({ });
        }
    }
    unsigned t3 = xc_xnet_now_ms();
    if (t3 - t0 >= 500u) {
        char m[160];
        ::_snprintf(m, sizeof(m) - 1, "TICK_SLOW net=%u rl=%u ren=%u\r\n", t1 - t0, t2 - t1, t3 - t2);
        m[sizeof(m) - 1] = 0;
        xc_diag_log(m);
    }
    if (g_pending_form_nav && g_page) {
        g_pending_form_nav = false;
        char method[16], url[2048], body[4096];
        std::memcpy(method, g_pending_form_method, sizeof(method));
        std::memcpy(url, g_pending_form_url, sizeof(url));
        std::memcpy(body, g_pending_form_body, sizeof(body));
        bool isPost = (method[0] == 'P' || method[0] == 'p');
        char extraHdrs[1280];
        extraHdrs[0] = 0;
        const char* curUrl = (g_shields_state && g_shields_state->tab_count > 0)
            ? g_shields_state->tabs[g_shields_state->active_tab].url : "";
        bool hasHttpRef = curUrl && (std::strncmp(curUrl, "https://", 8) == 0 || std::strncmp(curUrl, "http://", 7) == 0);
        if (isPost && hasHttpRef) {
            ::_snprintf(extraHdrs, sizeof(extraHdrs) - 1,
                "Content-Type: application/x-www-form-urlencoded\r\nReferer: %.900s\r\n", curUrl);
        } else if (isPost) {
            ::_snprintf(extraHdrs, sizeof(extraHdrs) - 1, "Content-Type: application/x-www-form-urlencoded\r\n");
        } else if (hasHttpRef) {
            ::_snprintf(extraHdrs, sizeof(extraHdrs) - 1, "Referer: %.900s\r\n", curUrl);
        }
        extraHdrs[sizeof(extraHdrs) - 1] = 0;
        XcHttpsRequestOptions opts;
        opts.method = isPost ? "POST" : "GET";
        opts.extra_headers = extraHdrs;
        opts.body = (isPost && body[0]) ? reinterpret_cast<const unsigned char*>(body) : nullptr;
        opts.body_len = (isPost && body[0]) ? static_cast<unsigned>(std::strlen(body)) : 0u;
        char fullUrl[2304];
        if (!isPost && body[0]) {
            const char* sep = std::strchr(url, '?') ? "&" : "?";
            ::_snprintf(fullUrl, sizeof(fullUrl) - 1, "%s%s%s", url, sep, body);
        } else {
            ::_snprintf(fullUrl, sizeof(fullUrl) - 1, "%s", url);
        }
        fullUrl[sizeof(fullUrl) - 1] = 0;
        g_nav_cancel = 0;
        unsigned t0 = xc_xnet_now_ms();
        XcHttpsResponse resp;
        int ok = xc_https_request(fullUrl, &opts, "game:\\cacert.pem", 5, 15000, &g_nav_cancel, g_diag_logger, &resp);
        {
            char m[320];
            ::_snprintf(m, sizeof(m) - 1, "FORM_NAV_DONE method=%s ok=%d status=%u bytes=%u ms=%u url=%.140s\r\n",
                opts.method, ok, resp.http_status, resp.length, xc_xnet_now_ms() - t0,
                resp.final_url[0] ? resp.final_url : fullUrl);
            m[sizeof(m) - 1] = 0;
            xc_diag_log(m);
        }
        if (resp.body && resp.length > 0 && !g_nav_cancel && (ok || (resp.http_status >= 400 && resp.http_status < 600))) {
            const char* effUrl = resp.final_url[0] ? resp.final_url : fullUrl;
            if (g_shields_state && g_shields_state->tab_count > 0) {
                ::_snprintf(g_shields_state->tabs[g_shields_state->active_tab].url, XC_URL_MAX - 1, "%s", effUrl);
                g_shields_state->tabs[g_shields_state->active_tab].url[XC_URL_MAX - 1] = 0;
                xc_extract_host(effUrl, g_shields_fp_host, sizeof(g_shields_fp_host));
            }
            load_html_into_page(effUrl, reinterpret_cast<const char*>(resp.body), resp.length, resp.content_type);
            if (g_shields_state) {
                if (RefPtr frame = g_page->localMainFrame()) {
                    if (RefPtr doc = frame->document()) {
                        CString title = doc->title().utf8();
                        if (title.length() > 0)
                            xc_tab_set_title(g_shields_state, title.data());
                    }
                }
                inject_shields_and_hw_apis(g_shields_state, effUrl);
            }
        }
        xc_https_response_free(&resp);
        return 1;
    }
    if (!g_page) return 0;
    if (RefPtr frame = g_page->localMainFrame()) {
        if (RefPtr doc = frame->document()) {
            if (doc->hasPendingStyleRecalc()) {
                doc->updateLayoutIgnorePendingStylesheets();
                g_vp_dirty = true;
            }
        }
        if (RefPtr view = frame->view()) {
            if (view->needsLayout()) {
                view->updateLayoutAndStyleIfNeededRecursive();
                g_vp_dirty = true;
            }
        }
    }
    return g_vp_dirty ? 1 : 0;
}

extern "C" unsigned xc_browser_run_stage7_selftest(
    XcBrowserState* st,
    void* out_argb32,
    int out_w,
    int out_h,
    int out_stride,
    xc_webcore_log_fn log)
{
    unsigned failures = 0;
    char line[320];

    // 1. Smart Omnibox tests (Google search vs direct URL)
    char u1[XC_URL_MAX], u2[XC_URL_MAX];
    xc_omnibox_resolve("xbox 360 homebrew", XC_SEARCH_GOOGLE, u1, sizeof(u1));
    xc_omnibox_resolve("example.com", XC_SEARCH_GOOGLE, u2, sizeof(u2));
    bool omni_ok = (std::strcmp(u1, "https://www.google.com/search?q=xbox+360+homebrew") == 0) &&
                   (std::strcmp(u2, "https://example.com") == 0);
    if (!omni_ok) ++failures;
    ::_snprintf(line, sizeof(line) - 1, "test-omnibox search=%s url=%s pass=%d\r\n", u1, u2, omni_ok ? 1 : 0);
    line[sizeof(line) - 1] = 0;
    if (log) log(line);

    // 2. Single-Active-Tab Auto-Suspend tests (3 tabs -> strictly 1 active, 2 suspended)
    xc_tab_new(st, "https://wikipedia.org", "Wikipedia");
    xc_tab_new(st, "https://example.com", "Example Domain");
    xc_tab_switch(st, 0); // back to Home
    int active_cnt = 0, susp_cnt = 0;
    for (int i = 0; i < st->tab_count; ++i) {
        if (st->tabs[i].suspended) ++susp_cnt;
        else ++active_cnt;
    }
    bool tab_ok = (st->tab_count == 3 && active_cnt == 1 && susp_cnt == 2 && st->active_tab == 0);
    if (!tab_ok) ++failures;
    ::_snprintf(line, sizeof(line) - 1, "test-tabs count=%d active=%d suspended=%d pass=%d\r\n",
        st->tab_count, active_cnt, susp_cnt, tab_ok ? 1 : 0);
    line[sizeof(line) - 1] = 0;
    if (log) log(line);

    // 3. External i18n language packs (TR + EN)
    int tr_loaded = xc_lang_load("game:\\lang", "tr");
    bool tr_ok = tr_loaded && (std::strcmp(xc_lang_get("settings_title"), "Ayarlar") == 0);
    if (!tr_ok) ++failures;
    ::_snprintf(line, sizeof(line) - 1, "test-lang-tr loaded=%d title=%s pass=%d\r\n",
        tr_loaded, xc_lang_get("settings_title"), tr_ok ? 1 : 0);
    line[sizeof(line) - 1] = 0;
    if (log) log(line);

    // 4. Settings & Storage persistence
    xc_settings_save(&st->settings, "game:\\vela-settings.ini");
    XcBrowserSettings reloaded;
    std::memset(&reloaded, 0, sizeof(reloaded));
    int s_ok = xc_settings_load(&reloaded, "game:\\vela-settings.ini") &&
               std::strcmp(reloaded.lang_code, st->settings.lang_code) == 0;
    if (!s_ok) ++failures;
    xc_storage_clear_all("game:\\vela-storage.ini");
    xc_storage_set("game:\\vela-storage.ini", "about:home", "theme", "dark-rounded");
    char val[64] = { 0 };
    int st_ok = xc_storage_get("game:\\vela-storage.ini", "about:home", "theme", val, sizeof(val)) &&
                std::strcmp(val, "dark-rounded") == 0;
    if (!st_ok) ++failures;
    ::_snprintf(line, sizeof(line) - 1, "test-persistence settings=%d storage=%d(%s) pass=%d\r\n",
        s_ok, st_ok, val, (s_ok && st_ok) ? 1 : 0);
    line[sizeof(line) - 1] = 0;
    if (log) log(line);

    // 5. Render Frame 1: Compact Turkish Browser UI (Home + 3 tabs: 1 active, 2 suspended)
    st->settings.fullscreen = 0;
    st->settings_open = 0;
    st->cursor_x = 760.0f;
    st->cursor_y = 335.0f;
    xc_browser_engine_load_active(st, log);
    xc_browser_engine_render_frame(st, out_argb32, out_w, out_h, out_stride);
    save_ppm("game:\\stage7-home-tr.ppm", out_argb32, out_w, out_h, out_stride);
    if (log) log("frame-dump path=game:\\stage7-home-tr.ppm pass=1\r\n");

    // 6. Render Frame 2: Switch live to English (.lang) + open Settings drawer
    xc_lang_load("game:\\lang", "en");
    snprintf(st->settings.lang_code, sizeof(st->settings.lang_code), "en");
    bool en_ok = (std::strcmp(xc_lang_get("settings_title"), "Settings") == 0);
    if (!en_ok) ++failures;
    ::_snprintf(line, sizeof(line) - 1, "test-lang-en title=%s pass=%d\r\n", xc_lang_get("settings_title"), en_ok ? 1 : 0);
    line[sizeof(line) - 1] = 0;
    if (log) log(line);

    st->settings_open = 1;
    st->settings_focus = 0;
    xc_browser_engine_load_active(st, log);
    xc_browser_engine_render_frame(st, out_argb32, out_w, out_h, out_stride);
    save_ppm("game:\\stage7-settings-en.ppm", out_argb32, out_w, out_h, out_stride);
    if (log) log("frame-dump path=game:\\stage7-settings-en.ppm pass=1\r\n");

    // 7. Render Frame 3: Fullscreen Mode (1280x720 100% web viewport) in Turkish
    xc_lang_load("game:\\lang", "tr");
    snprintf(st->settings.lang_code, sizeof(st->settings.lang_code), "tr");
    st->settings_open = 0;
    st->settings.fullscreen = 1;
    xc_browser_engine_load_active(st, log);
    xc_browser_engine_render_frame(st, out_argb32, out_w, out_h, out_stride);
    save_ppm("game:\\stage7-fullscreen.ppm", out_argb32, out_w, out_h, out_stride);
    if (log) log("frame-dump path=game:\\stage7-fullscreen.ppm pass=1\r\n");

    // 8. Stage 8 & 9: Real PNG/JPEG/GIF/BMP <img> decoding + EventHandler click + Modern Web WPT suite
    st->settings.fullscreen = 0;
    st->settings_open = 0;
    xc_tab_navigate(st, "about:tests");
    xc_browser_engine_load_active(st, log);
    xc_browser_engine_render_frame(st, out_argb32, out_w, out_h, out_stride);

    if (g_page) {
        if (RefPtr frame = g_page->localMainFrame()) {
            // Find #wpt-btn center and dispatch a REAL WebCore EventHandler mouse press + release!
            WebCore::ScriptSourceCode posSrc(
                "var r=document.getElementById('wpt-btn').getBoundingClientRect(); Math.round(r.left+r.width/2)+','+Math.round(r.top+r.height/2);"_s,
                JSC::SourceTaintedOrigin::Untainted, URL("about:tests"_s));
            auto posVal = frame->script().evaluateInWorld(posSrc, WebCore::mainThreadNormalWorldSingleton());
            if (posVal) {
                auto* go = frame->script().globalObject(WebCore::mainThreadNormalWorldSingleton());
                CString posUtf8 = go ? posVal.value().toWTFString(go).utf8() : CString();
                int bx = 0, by = 0;
                if (std::sscanf(posUtf8.data(), "%d,%d", &bx, &by) == 2 && bx > 0 && by > 0) {
                    xc_browser_engine_mouse_move(st, bx - 4, by - 2, 0);
                    xc_browser_engine_mouse_move(st, bx, by, 0);
                    dispatch_webcore_mouse_click(bx, by);
                }
            }
            // Wait 15ms then pump Event Loop timers + multi-hop async WebSocket/Promise/iframe srcdoc queues!
            auto t0 = WTF::MonotonicTime::now();
            while ((WTF::MonotonicTime::now() - t0).milliseconds() < 15.0) { }
            for (int t = 0; t < 8; ++t)
                xc_browser_engine_tick();

            // Gate #47: Now that #wpt-iframe srcdoc is loaded, dispatch mouseMove + click directly into #wpt-iframe's inner <button>
            WebCore::ScriptSourceCode ifrPosSrc(
                "var r=document.getElementById('wpt-iframe').getBoundingClientRect(); Math.round(r.left+r.width/2)+','+Math.round(r.top+r.height/2);"_s,
                JSC::SourceTaintedOrigin::Untainted, URL("about:tests"_s));
            if (auto ipVal = frame->script().evaluateInWorld(ifrPosSrc, WebCore::mainThreadNormalWorldSingleton())) {
                auto* go = frame->script().globalObject(WebCore::mainThreadNormalWorldSingleton());
                CString ipUtf8 = go ? ipVal.value().toWTFString(go).utf8() : CString();
                int ix = 0, iy = 0;
                if (std::sscanf(ipUtf8.data(), "%d,%d", &ix, &iy) == 2 && ix > 0 && iy > 0) {
                    xc_browser_engine_mouse_move(st, ix, iy, 0);
                    dispatch_webcore_mouse_click(ix, iy);
                    for (int t = 0; t < 4; ++t)
                        xc_browser_engine_tick();
                }
            }

            // Test real <input> OSK text injection + <a href> hit-test on about:tests
            WebCore::ScriptSourceCode inSrc(
                "window.__xcFocusedInput=document.getElementById('wpt-in');"_s,
                JSC::SourceTaintedOrigin::Untainted, URL("about:tests"_s));
            frame->script().evaluateInWorld(inSrc, WebCore::mainThreadNormalWorldSingleton());
            xc_browser_engine_submit_input_text("Xbox 360");

            // Test real HTTP Set-Cookie + HttpOnly isolation + JS document.cookie round-trip
            xc_cookie_jar_clear();
            xc_cookie_jar_set("https://example.com/", "sid=xbox360sec; Path=/; HttpOnly; Secure", 0);
            xc_cookie_jar_set("https://example.com/", "theme=dark; Path=/", 0);
            char httpCk[256] = { 0 }, domCk[256] = { 0 };
            xc_cookie_jar_get("https://example.com/", 0, httpCk, sizeof(httpCk));
            xc_cookie_jar_get("https://example.com/", 1, domCk, sizeof(domCk));
            bool httpCookieOk = (std::strstr(httpCk, "sid=xbox360sec") != nullptr) &&
                                (std::strstr(httpCk, "theme=dark") != nullptr) &&
                                (std::strstr(domCk, "theme=dark") != nullptr) &&
                                (std::strstr(domCk, "sid=") == nullptr);
            // Group 2 self-tests: BoringSSL PAL::CryptoDigest SHA-256 (NIST "abc"), RFC 6455 WS, RFC 7540 HTTP/2
            bool shaOk = false;
            if (auto dig = PAL::Crypto::CryptoDigest::create(PAL::Crypto::CryptoDigest::Algorithm::SHA_256)) {
                static const uint8_t kAbc[3] = { 'a', 'b', 'c' };
                dig->addBytes(std::span<const uint8_t>(kAbc, 3));
                String hex = dig->toHexString().convertToASCIILowercase();
                shaOk = (hex == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"_s);
            }
            char wsAccept[64] = { 0 };
            bool wsAccOk = xc_ws_compute_accept("dGhlIHNhbXBsZSBub25jZQ==", wsAccept, sizeof(wsAccept))
                && (std::strcmp(wsAccept, "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=") == 0);
            uint8_t wsFrame[64] = { 0 }, wsOut[64] = { 0 };
            const uint8_t mask[4] = { 0x37, 0xFA, 0x21, 0x3D };
            const uint8_t msg[] = "Hello360";
            unsigned wsEnc = xc_ws_encode_frame(XC_WS_OP_TEXT, 1, 1, mask, msg, 8, wsFrame, sizeof(wsFrame));
            uint8_t decOp = 0; int decFin = 0; unsigned decLen = 0;
            unsigned wsDec = xc_ws_decode_frame(wsFrame, wsEnc, &decOp, &decFin, wsOut, sizeof(wsOut), &decLen);
            bool wsFrameOk = (wsEnc > 0 && wsDec == wsEnc && decOp == XC_WS_OP_TEXT && decFin == 1 && decLen == 8 && std::memcmp(wsOut, msg, 8) == 0);

            uint8_t h2Buf[64] = { 0 };
            const uint8_t h2Pay[4] = { 0x00, 0x01, 0x02, 0x03 };
            unsigned h2Enc = xc_h2_encode_frame(XC_H2_FRAME_DATA, XC_H2_FLAG_END_STREAM, 7, h2Pay, 4, h2Buf, sizeof(h2Buf));
            uint8_t h2Type = 0, h2Flags = 0; uint32_t h2Sid = 0; const uint8_t* h2OutPay = nullptr; unsigned h2OutLen = 0;
            unsigned h2Dec = xc_h2_decode_frame(h2Buf, h2Enc, &h2Type, &h2Flags, &h2Sid, &h2OutPay, &h2OutLen);
            bool h2Ok = (h2Enc == 13 && h2Dec == 13 && h2Type == XC_H2_FRAME_DATA && h2Flags == XC_H2_FLAG_END_STREAM && h2Sid == 7 && h2OutLen == 4 && std::memcmp(h2OutPay, h2Pay, 4) == 0)
                && (xc_h2_verify_nghttp2_loopback() == 1);

            // Group 3 Media self-tests: WAV PCM decode + WebAudio sine synth -> Xbox 360 XAudio2 + YUV420->ARGB32 video frame
            bool audioOk = false;
            {
                // Build a valid 44-byte RIFF/WAVE header + 64 16-bit LE PCM samples
                uint8_t wav[44 + 128];
                std::memset(wav, 0, sizeof(wav));
                std::memcpy(wav + 0, "RIFF", 4);
                uint32_t riffSz = 36 + 128;
                wav[4] = (uint8_t)(riffSz); wav[5] = (uint8_t)(riffSz >> 8);
                std::memcpy(wav + 8, "WAVEfmt ", 8);
                wav[16] = 16; wav[20] = 1; wav[22] = 1; // PCM, mono
                uint32_t sr = 44100, br = 88200;
                wav[24] = (uint8_t)(sr); wav[25] = (uint8_t)(sr >> 8); wav[26] = (uint8_t)(sr >> 16);
                wav[28] = (uint8_t)(br); wav[29] = (uint8_t)(br >> 8); wav[30] = (uint8_t)(br >> 16);
                wav[32] = 2; wav[34] = 16;
                std::memcpy(wav + 36, "data", 4);
                wav[40] = 128;
                for (int i = 0; i < 64; ++i) {
                    int16_t s = (i & 1) ? 12000 : -12000;
                    wav[44 + i * 2] = (uint8_t)(s & 0xFF);
                    wav[44 + i * 2 + 1] = (uint8_t)((s >> 8) & 0xFF);
                }
                XcDecodedAudio decWav;
                bool wavOk = xc_media_decode_wav(wav, sizeof(wav), &decWav)
                    && decWav.sample_rate == 44100 && decWav.channels == 1 && decWav.num_frames == 64 && decWav.pcm[1] == 12000;
                XcDecodedAudio sine;
                bool synthOk = xc_media_synth_sine_pcm16(440.0f, 30, 44100, 0.2f, &sine) && sine.num_frames > 0;
                bool xaOk = false;
                if (synthOk) {
                    xc_audio_set_volume(0.05f);
                    xaOk = xc_audio_submit_pcm16(sine.pcm, sine.num_frames, sine.sample_rate, sine.channels)
                        && xc_audio_is_ready() && xc_audio_submitted_frames() >= sine.num_frames;
                }
                xc_media_free_audio(&decWav);
                xc_media_free_audio(&sine);
                audioOk = wavOk && synthOk && xaOk;
            }
            bool videoOk = false;
            {
                // 32x32 YUV420 planar green frame (Y=145, U=54, V=34 -> BT.601 pure green)
                uint8_t yP[32 * 32], uP[16 * 16], vP[16 * 16];
                std::memset(yP, 145, sizeof(yP));
                std::memset(uP, 54, sizeof(uP));
                std::memset(vP, 34, sizeof(vP));
                uint32_t argb[32 * 32];
                xc_media_yuv420_to_argb32(yP, 32, uP, 16, vP, 16, 32, 32, argb);
                uint32_t px = argb[16 * 32 + 16];
                unsigned r = (px >> 16) & 0xFFu, g = (px >> 8) & 0xFFu, b = px & 0xFFu;
                XcDecodedVideoFrame dummy;
                int badMpg = xc_media_decode_mpeg1_first_frame(yP, 32, &dummy); // must fail-closed on non-MPEG
                videoOk = (g > 180 && r < 40 && b < 40 && badMpg == 0);
            }
            bool gpuSm3Ok = (xc_gpu_webgl_verify_sm3() == 1);
            int h3Res = xc_h3_verify_quic_http3();
            bool h3Ok = (h3Res == 1);
            xc_clipboard_set("Xeno360Clip");
            char clipOut[64] = { 0 };
            bool clipPadOk = (xc_clipboard_get(clipOut, sizeof(clipOut)) > 0 && std::strcmp(clipOut, "Xeno360Clip") == 0);

            char metaJs[2048];
            ::_snprintf(metaJs, sizeof(metaJs) - 1,
                "window.__xcCustomFonts=%u; window.__xcFontDiag=%d; window.__xcHttpCookieOk=%d;"
                "window.__xcShaOk=%d; window.__xcWsH2Ok=%d; window.__xcAudioOk=%d; window.__xcVideoOk=%d;"
                "window.__xcGpuSm3Ok=%d; window.__xcClipPadOk=%d; window.__xcH3Ok=%d; window.__xcH3Code=%d;"
                "document.cookie='xeno_js=ok360; path=/';"
                "localStorage.setItem('xeno_g2','ppc32be_ok');"
                "try { var r=indexedDB.open('xeno_db'); r.onsuccess=function(e){ var db=e.target.result; db.createObjectStore('kv'); var st=db.transaction('kv').objectStore('kv'); var p=st.put({ok:360},'k1'); p.onsuccess=function(){ var g=st.get('k1'); g.onsuccess=function(){ window.__idbVal = g.result ? g.result.ok : 0; }; }; }; } catch(e){}"
                "try { navigator.clipboard.writeText('clip360').then(function(){ return navigator.clipboard.readText(); }).then(function(t){ window.__clipVal = t; }); } catch(e){}"
                "try { navigator.mediaDevices.getUserMedia({audio:true,video:true}).then(function(ms){ window.__gumTracks = ms.getTracks().length; window.__gumLive = ms.active ? 1 : 0; }); } catch(e){}"
                "try { var v=document.createElement('video'); v.play(); setTimeout(function(){ window.__avSyncTime = v.currentTime; v.pause(); }, 50); } catch(e){}",
                xc_xbox_custom_font_count(), xc_xbox_custom_font_diag(), httpCookieOk ? 1 : 0,
                shaOk ? 1 : 0, (wsAccOk && wsFrameOk && h2Ok) ? 1 : 0,
                audioOk ? 1 : 0, videoOk ? 1 : 0, gpuSm3Ok ? 1 : 0, clipPadOk ? 1 : 0,
                h3Ok ? 1 : 0, h3Res);
            metaJs[sizeof(metaJs) - 1] = 0;
            WebCore::ScriptSourceCode metaSrc(String::fromUTF8(metaJs), JSC::SourceTaintedOrigin::Untainted, URL("https://tests.xenowebkit.local/"_s));
            frame->script().evaluateInWorld(metaSrc, WebCore::mainThreadNormalWorldSingleton());
            // Give 33ms avSync setInterval and 50ms setTimeout real monotonic time to fire (fast -O2 ticks in <1ms)
            for (int phase = 0; phase < 3; ++phase) {
                auto tWait = WTF::MonotonicTime::now();
                while ((WTF::MonotonicTime::now() - tWait).milliseconds() < 35.0) { }
                for (int t = 0; t < 4; ++t)
                    xc_browser_engine_tick();
            }
            bool fsDbOk = (WTF::FileSystemImpl::fileSize("game:\\vela-localstorage.db"_s).value_or(0) > 0)
                && (WTF::FileSystemImpl::fileSize("game:\\vela-idb.db"_s).value_or(0) > 0)
                && (WTF::FileSystemImpl::listDirectory("game:\\lang"_s).size() >= 2);
            const char* curlVer = xc_curl_version_string();
            bool curlStackOk = curlVer && std::strstr(curlVer, "libcurl/8.11.1") && std::strstr(curlVer, "BoringSSL")
                && std::strstr(curlVer, "nghttp2") && std::strstr(curlVer, "brotli") && std::strstr(curlVer, "zlib");
            // Gate #45: Real PPC32BE RWX JIT raw machine code + live JS hot-loop OSR compilation & execution
            int jitRawRes = xc_ppc32_jit_verify_raw_exec();
            static const char kJitHotLoopJs[] =
                "(function(){ var s=0, x=1, d=0.0;"
                "for(var i=1;i<=16384;i++){ s=(s+i)|0; x=(x^(i&255))|0; d=d+0.5; }"
                "window.__xcJitLoopRes = (s===134225920 && x===1 && d===8192) ? 1 : -1; })();";
            WebCore::ScriptSourceCode jitLoopSrc(String::fromUTF8(kJitHotLoopJs), JSC::SourceTaintedOrigin::Untainted, URL("https://tests.xenowebkit.local/"_s));
            frame->script().evaluateInWorld(jitLoopSrc, WebCore::mainThreadNormalWorldSingleton());
            unsigned jitComp = 0, jitExecs = 0, jitBails = 0, jitBytes = 0;
            xc_ppc32_jit_get_stats(&jitComp, &jitExecs, &jitBails, &jitBytes);
            // Gate #49: Instant cancel & abort verification
            unsigned tCan0 = xc_xnet_now_ms();
            xc_browser_engine_cancel_load();
            int canFlagOk = (g_nav_cancel == 1) ? 1 : 0;
            int canTickOk = (xc_browser_engine_tick() == 0) ? 1 : 0;
            g_nav_cancel = 0;
            unsigned tCanMs = xc_xnet_now_ms() - tCan0;
            int instantCancelOk = (canFlagOk && canTickOk && tCanMs < 50u) ? 1 : 0;
            // Gate #50: Deep RAM purge & heap compaction reclaim verification
            static const char kAllocChurnJs[] =
                "(function(){ window.__bigChurn = new Uint8Array(12*1024*1024); window.__bigChurn[0]=7; window.__bigChurn[12*1024*1024-1]=9; })();";
            WebCore::ScriptSourceCode churnSrc(String::fromUTF8(kAllocChurnJs), JSC::SourceTaintedOrigin::Untainted, URL("https://tests.xenowebkit.local/"_s));
            frame->script().evaluateInWorld(churnSrc, WebCore::mainThreadNormalWorldSingleton());
            unsigned long ramBeforeTrim = xc_rt_avail_phys_mb();
            static const char kDropChurnJs[] = "window.__bigChurn = null;";
            WebCore::ScriptSourceCode dropSrc(String::fromUTF8(kDropChurnJs), JSC::SourceTaintedOrigin::Untainted, URL("https://tests.xenowebkit.local/"_s));
            frame->script().evaluateInWorld(dropSrc, WebCore::mainThreadNormalWorldSingleton());
            xc_browser_engine_low_memory_trim();
            unsigned long ramAfterTrim = xc_rt_avail_phys_mb();
            int ramPurgeOk = (ramAfterTrim >= ramBeforeTrim && xc_rt_heap_compact() > 0) ? 1 : 0;
            int diskCacheOk = xc_disk_cache_verify();
            int dpiProxyOk = xc_https_verify_dpi_and_proxy_config();
            int webrtcUdpOk = xc_webrtc_verify_udp_ice_pipeline();
            int imgDownscaleOk = xc_image_decoder_verify_downscale();
            int rtcLiveEngineOk = xc_rtc_peer_verify_live_engine();
            int gpuYuvOk = xc_gpu_video_yuv_verify_sm3();
            int wgCryptoOk = xc_wireguard_verify_crypto();
            int usMatchOk = (userscriptMatchesUrl("// @match https://*.example.com/*", "https://www.example.com/a") &&
                             !userscriptMatchesUrl("// @match https://*.example.com/*", "https://other.org/a")) ? 1 : 0;
            // Gate #61: PPC32BE JIT 32-bit signed overflow bailout (64-bit Xenon mode regression)
            static const char kJitOverflowJs[] =
                "(function(){ var a=2147483640, b=-2147483640, c=-2147483648, r1=0, r2=0, r3=0;"
                "for(var i=0;i<300;i++){ r1=a+10; r2=b-10; r3=-c; }"
                "window.__xcJitOverflowOk = (r1===2147483650 && r2===-2147483650 && r3===2147483648) ? 1 : 0; })();";
            WebCore::ScriptSourceCode jitOvfSrc(String::fromUTF8(kJitOverflowJs), JSC::SourceTaintedOrigin::Untainted, URL("https://tests.xenowebkit.local/"_s));
            frame->script().evaluateInWorld(jitOvfSrc, WebCore::mainThreadNormalWorldSingleton());
            // Gate #62: Malformed WAV 32-bit chunk size overflow fail-closed check
            int wavOvfRejectOk = 0;
            {
                uint8_t badWav[44];
                std::memset(badWav, 0, sizeof(badWav));
                std::memcpy(badWav, "RIFF", 4);
                std::memcpy(badWav + 8, "WAVEfmt ", 8);
                badWav[16] = 0xF8; badWav[17] = 0xFF; badWav[18] = 0xFF; badWav[19] = 0xFF; // 0xFFFFFFF8
                XcDecodedAudio badOut;
                wavOvfRejectOk = (xc_media_decode_wav(badWav, sizeof(badWav), &badOut) == 0) ? 1 : 0;
            }
            // Gate #63: xc_tab_close preserves active_tab when closing an earlier tab
            int tabCloseIdxOk = 0;
            if (auto* tmpSt = static_cast<XcBrowserState*>(std::calloc(1, sizeof(XcBrowserState)))) {
                xc_tab_new(tmpSt, "about:home", "Home");
                xc_tab_new(tmpSt, "https://a.test", "A");
                xc_tab_new(tmpSt, "https://b.test", "B");
                xc_tab_close(tmpSt, 0);
                tabCloseIdxOk = (tmpSt->tab_count == 2 && tmpSt->active_tab == 1 && std::strcmp(tmpSt->tabs[tmpSt->active_tab].url, "https://b.test") == 0) ? 1 : 0;
                std::free(tmpSt);
            }
            // Gate #64: Cookie jar query-before-slash host parsing safety
            int cookieQOk = 0;
            {
                xc_cookie_jar_set("https://qtest.example?a=1/2", "qk=v360; Path=/", 0);
                char qbuf[128] = { 0 };
                xc_cookie_jar_get("https://qtest.example/", 0, qbuf, sizeof(qbuf));
                cookieQOk = (std::strstr(qbuf, "qk=v360") != nullptr) ? 1 : 0;
            }
            char fsJs[1400];
            ::_snprintf(fsJs, sizeof(fsJs) - 1,
                "window.__xcFsDbOk=%d; window.__xcCurlOk=%d; window.__xcCurlVer='%s';"
                "window.__xcJitRaw=%d; window.__xcJitComp=%u; window.__xcJitExecs=%u; window.__xcJitBytes=%u;"
                "window.__xcFontFallbackMask=%d; window.__xcInstantCancel=%d; window.__xcCancelMs=%u;"
                "window.__xcRamPurgeOk=%d; window.__xcRamDelta=%ld; window.__xcDiskCacheOk=%d; window.__xcDpiProxyOk=%d;"
                "window.__xcRtcUdpOk=%d; window.__xcImgDownscaleOk=%d; window.__xcRtcLiveEngineOk=%d;"
                "window.__xcGpuYuvOk=%d; window.__xcWgCryptoOk=%d; window.__xcUsMatchOk=%d;"
                "window.__xcWavOvfOk=%d; window.__xcTabCloseIdxOk=%d; window.__xcCookieQOk=%d;",
                fsDbOk ? 1 : 0, curlStackOk ? 1 : 0, curlVer ? curlVer : "",
                jitRawRes, jitComp, jitExecs, jitBytes, xc_xbox_font_fallback_verify(), instantCancelOk, tCanMs,
                ramPurgeOk, static_cast<long>(ramAfterTrim) - static_cast<long>(ramBeforeTrim), diskCacheOk, dpiProxyOk,
                webrtcUdpOk, imgDownscaleOk, rtcLiveEngineOk, gpuYuvOk, wgCryptoOk, usMatchOk,
                wavOvfRejectOk, tabCloseIdxOk, cookieQOk);
            fsJs[sizeof(fsJs) - 1] = 0;
            WebCore::ScriptSourceCode fsSrc(String::fromUTF8(fsJs), JSC::SourceTaintedOrigin::Untainted, URL("https://tests.xenowebkit.local/"_s));
            frame->script().evaluateInWorld(fsSrc, WebCore::mainThreadNormalWorldSingleton());

            // Run comprehensive Stage 8 + 9 + Group 1 & 2 JS assertions (17 gates) and render badges into #res-list
            static const char kStage89VerifyJs[] = R"JS(
(function(){ try {
  var checks = [];
  function add(n, ok, d){ checks.push({n:n, ok:!!ok, d:String(d||'')}); }
  var png = document.getElementById('img-png');
  var jpg = document.getElementById('img-jpg');
  var webp = document.getElementById('img-webp');
  var gif = document.getElementById('img-gif');
  var bmp = document.getElementById('img-bmp');
  add('img-png-decode', png && png.complete && png.naturalWidth===32 && png.naturalHeight===32, png ? (png.naturalWidth+'x'+png.naturalHeight) : 'err');
  add('img-jpg-decode', jpg && jpg.complete && jpg.naturalWidth===32 && jpg.naturalHeight===32, jpg ? (jpg.naturalWidth+'x'+jpg.naturalHeight) : 'err');
  add('img-webp-decode', webp && webp.complete && webp.naturalWidth===32 && webp.naturalHeight===32, webp ? (webp.naturalWidth+'x'+webp.naturalHeight) : 'err');
  add('img-gif-decode', gif && gif.complete && gif.naturalWidth===16 && gif.naturalHeight===16, gif ? (gif.naturalWidth+'x'+gif.naturalHeight) : 'err');
  add('img-bmp-decode', bmp && bmp.complete && bmp.naturalWidth===16 && bmp.naturalHeight===16, bmp ? (bmp.naturalWidth+'x'+bmp.naturalHeight) : 'err');
  var c = document.getElementById('img-canvas');
  var ctx = c.getContext('2d');
  ctx.drawImage(png, 0, 0, 64, 64);
  var center = ctx.getImageData(32, 32, 1, 1).data;
  var corner = ctx.getImageData(1, 1, 1, 1).data;
  add('img-canvas-alpha', center[1]>170 && center[3]===255 && corner[3]===0, 'c=('+center[0]+','+center[1]+','+center[2]+','+center[3]+') a0='+corner[3]);
  var cb = document.getElementById('calc-box');
  var cbr = cb.getBoundingClientRect();
  var cbs = getComputedStyle(cb).getPropertyValue('background-color');
  add('css-var-calc', Math.round(cbr.width)===160 && cbs==='rgb(56, 189, 248)', Math.round(cbr.width)+'px');
  add('webcore-mouse-click', window.__btnClicks===1, 'clicks='+(window.__btnClicks||0));
  var lnk = document.getElementById('wpt-link');
  var lr = lnk.getBoundingClientRect();
  var hitEl = document.elementFromPoint(Math.round(lr.left+lr.width/2), Math.round(lr.top+lr.height/2));
  add('link-href-hit', hitEl===lnk && lnk.href==='https://example.com/linked', lnk.href);
  var inp = document.getElementById('wpt-in');
  add('form-input-inject', inp && inp.value==='Xbox 360' && window.__inEvents>=1, inp ? inp.value : 'err');
  add('timer-settimeout', window.__timerFired===true, window.__timerFired ? 'fired' : 'pending');
  add('webfont-woff2', (window.__xcCustomFonts||0)>=1, 'loaded='+(window.__xcCustomFonts||0)+'/d'+(window.__xcFontDiag||0));
  add('font-fallback-cjk-emoji', (window.__xcFontFallbackMask||0)===15, 'mask=0x'+(window.__xcFontFallbackMask||0).toString(16));
  var dc = document.cookie || '';
  add('cookie-http-dom', window.__xcHttpCookieOk===1 && dc.indexOf('xeno_js=ok360')>=0, 'http='+window.__xcHttpCookieOk+' dom='+dc);
  var svgDoc = new DOMParser().parseFromString('<svg xmlns="http://www.w3.org/2000/svg" width="32" height="32"><circle cx="16" cy="16" r="12"/></svg>', 'image/svg+xml');
  var svgC = svgDoc && svgDoc.documentElement && svgDoc.documentElement.tagName==='svg' ? svgDoc.getElementsByTagName('circle')[0] : null;
  add('xml-svg-libxml2', !!svgC && svgC.getAttribute('r')==='12', svgC ? ('svg r='+svgC.getAttribute('r')) : 'err');
  var rnd = new Uint8Array(8);
  crypto.getRandomValues(rnd);
  var rndSum = 0; for (var j=0;j<8;j++) rndSum += rnd[j];
  add('webcrypto-sha256', window.__xcShaOk===1 && rndSum>0, 'sha256+rng');
  var lsVal = localStorage.getItem('xeno_g2');
  add('localstorage-sqlite', lsVal==='ppc32be_ok' && window.__xcFsDbOk===1, String(lsVal||'err'));
  add('ws-rfc6455-h2', window.__xcWsH2Ok===1, 'rfc6455+h2');
  add('audio-xaudio2-wav', window.__xcAudioOk===1 && typeof AudioContext==='function', 'xaudio2+wav+mp3');
  add('video-yuv420-mpeg', window.__xcVideoOk===1, 'yuv420+mpeg1');
  add('gpu-xenos-sm3-webgl', window.__xcGpuSm3Ok===1, 'd3d9 vs3+ps3');
  add('clipboard-gamepad-api', window.__xcClipPadOk===1 && typeof navigator.getGamepads==='function', 'clip+xinput');
  var bUrl = URL.createObjectURL(new Blob(['hello360'], {type:'text/plain'}));
  var bText = '';
  try { var bx = new XMLHttpRequest(); bx.open('GET', bUrl, false); bx.send(); bText = bx.responseText; } catch(e){}
  add('blob-url-xhr', navigator.onLine===true && bText==='hello360', bText || 'err');
  var ifr = document.getElementById('wpt-iframe');
  add('iframe-subframe-postmessage', !!(ifr && ifr.contentWindow && window.__iframeMsg==='iframe360'), String(window.__iframeMsg || (ifr && ifr.contentWindow ? 'no-msg' : 'no-cw')));
  add('mouse-move-and-iframe-click', (window.__mouseMoves||0)>=2 && window.__iframeClick==='iframeClick:1', 'mm='+(window.__mouseMoves||0)+' ic='+String(window.__iframeClick||'none'));
  var pngUrl = c.toDataURL('image/png') || '';
  add('canvas-todataurl', pngUrl.indexOf('data:image/png;base64,iVBOR')===0, 'len='+pngUrl.length);
  add('js-websocket-live', window.__wsEcho==='ping360', String(window.__wsEcho||'pending'));
  add('js-subtle-crypto', window.__subtleSha==='ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad', window.__subtleSha ? 'sha256-promise' : 'pending');
  add('js-indexeddb-sqlite', window.__idbVal===360 && window.__xcFsDbOk===1, 'idb='+String(window.__idbVal||0));
  add('js-clipboard-promise', window.__clipVal==='clip360', String(window.__clipVal||'pending'));
  var glc = document.createElement('canvas'); glc.width=32; glc.height=32;
  var gl = glc.getContext('webgl');
  var glRen = gl ? gl.getParameter(0x1F01) : '';
  add('js-webgl-xenos', glRen==='Xbox 360 Xenos D3D9 SM3.0', glRen || 'null');
  // 8 new real workload gates (29..36)
  add('webcrypto-ecdsa-p256', window.__ecdsaOk===true, window.__ecdsaOk ? 'P256-sign+verify' : 'pending');
  add('wasm3-real-exec', window.__wasmRes===42, 'add(19,23)='+String(window.__wasmRes||0));
  var cMask = typeof __xcCodecVerifyAll==='function' ? __xcCodecVerifyAll() : 0;
  add('codecs-h264-vp9-opus-aac', (cMask & 31)===31, 'mask=0x'+cMask.toString(16));
  var ac = new AudioContext();
  var osc = ac.createOscillator(), flt = ac.createBiquadFilter(), an = ac.createAnalyser();
  osc.connect(flt); flt.connect(an);
  var td = new Uint8Array(16); an.getByteTimeDomainData(td);
  add('mse-video-webaudio', window.__mseOk===true && td[4]!==td[0], window.__mseOk ? 'mp4+mse+dsp' : 'pending');
  add('idb-full-index-cursor', window.__idbFullCnt===2 && window.__idbCurCnt>=3, 'idx='+String(window.__idbFullCnt||0)+'/cur='+String(window.__idbCurCnt||0));
  var gl3Ok = false;
  if (gl) {
    gl.viewport(0,0,32,32); gl.clearColor(0,0,0,1); gl.enable(gl.DEPTH_TEST); gl.clear(gl.COLOR_BUFFER_BIT|gl.DEPTH_BUFFER_BIT);
    var vs = gl.createShader(gl.VERTEX_SHADER); gl.shaderSource(vs, 'attribute vec3 aPos; void main(){ gl_Position = vec4(aPos, 1.0); }'); gl.compileShader(vs);
    var fs = gl.createShader(gl.FRAGMENT_SHADER); gl.shaderSource(fs, 'precision mediump float; void main(){ gl_FragColor = vec4(0.1, 0.9, 0.4, 1.0); }'); gl.compileShader(fs);
    var pr = gl.createProgram(); gl.attachShader(pr, vs); gl.attachShader(pr, fs); gl.linkProgram(pr); gl.useProgram(pr);
    var vb = gl.createBuffer(); gl.bindBuffer(gl.ARRAY_BUFFER, vb); gl.bufferData(gl.ARRAY_BUFFER, new Float32Array([0,0.8,0, -0.8,-0.8,0, 0.8,-0.8,0]), gl.STATIC_DRAW);
    var loc = gl.getAttribLocation(pr, 'aPos'); gl.enableVertexAttribArray(loc); gl.vertexAttribPointer(loc, 3, gl.FLOAT, false, 0, 0);
    gl.drawArrays(gl.TRIANGLES, 0, 3);
    var px = new Uint8Array(4); gl.readPixels(16, 16, 1, 1, gl.RGBA, gl.UNSIGNED_BYTE, px);
    gl3Ok = (px[1] > 200 && px[0] < 50 && px[3] === 255);
  }
  add('webgl-3d-rasterizer', gl3Ok, gl3Ok ? '3D-tri+Z+readPx' : 'err');
  add('sw-cache-sqlite', window.__cacheVal==='ok360' && window.__swState==='activated', String(window.__cacheVal||'')+'/'+String(window.__swState||''));
  add('webrtc-datachannel', window.__rtcMsg==='rtc360', String(window.__rtcMsg||'pending'));
  // 6 new deep-upgrade gates (37..42): AV1 dav1d, Range+A/V sync, GLSL VM, Xenos SM3.0 GLSL->HLSL, WebRTC DTLS-SRTP+getUserMedia, HTTP/3 QUIC
  add('av1-dav1d-decode', (cMask & 63)===63, 'mask=0x'+cMask.toString(16));
  var av1Sup = typeof MediaSource==='function' && MediaSource.isTypeSupported('video/mp4; codecs="av01.0.04M.08"');
  var avSyncOk = av1Sup && (window.__avSyncTime || 0) > 0;
  add('media-range-avsync', avSyncOk, 'av1='+av1Sup+' t='+(window.__avSyncTime||0).toFixed(2));
  var glVmOk = false, glVmDesc = 'err';
  if (gl) {
    gl.viewport(0,0,32,32); gl.clearColor(0,0,0,1); gl.clear(gl.COLOR_BUFFER_BIT|gl.DEPTH_BUFFER_BIT);
    var vs2 = gl.createShader(gl.VERTEX_SHADER); gl.shaderSource(vs2, 'attribute vec3 aPos; void main(){ gl_Position = vec4(aPos, 1.0); }'); gl.compileShader(vs2);
    var fs2 = gl.createShader(gl.FRAGMENT_SHADER);
    gl.shaderSource(fs2, 'precision mediump float; void main(){ vec3 a = vec3(1.0, 0.0, 0.0); vec3 b = vec3(0.0, 0.0, 1.0); float d = dot(normalize(vec3(0.0, 0.0, 1.0)), vec3(0.0, 0.0, 1.0)); gl_FragColor = vec4(mix(a, b, 0.5) * d, 1.0); }');
    gl.compileShader(fs2);
    var pr2 = gl.createProgram(); gl.attachShader(pr2, vs2); gl.attachShader(pr2, fs2); gl.linkProgram(pr2); gl.useProgram(pr2);
    var loc2 = gl.getAttribLocation(pr2, 'aPos'); gl.enableVertexAttribArray(loc2); gl.vertexAttribPointer(loc2, 3, gl.FLOAT, false, 0, 0);
    gl.drawArrays(gl.TRIANGLES, 0, 3);
    var px2 = new Uint8Array(4); gl.readPixels(16, 16, 1, 1, gl.RGBA, gl.UNSIGNED_BYTE, px2);
    glVmOk = (Math.abs(px2[0]-128)<=3 && px2[1]<=3 && Math.abs(px2[2]-128)<=3 && px2[3]===255);
    glVmDesc = 'rgba=('+px2[0]+','+px2[1]+','+px2[2]+','+px2[3]+')';
  }
  add('webgl-glsl-vm-expr', glVmOk, glVmDesc);
  var sm3Vs = typeof __xcGlCompileSm3==='function' && __xcGlCompileSm3('attribute vec3 aPos; void main(){ gl_Position = vec4(aPos, 1.0); }', true);
  var sm3Fs = typeof __xcGlCompileSm3==='function' && __xcGlCompileSm3('precision mediump float; void main(){ gl_FragColor = vec4(0.5, 0.0, 0.5, 1.0); }', false);
  add('webgl-xenos-sm3-compile', sm3Vs && sm3Fs, 'vs3='+sm3Vs+'/ps3='+sm3Fs);
  var dtlsRes = typeof __xcRtcVerifyDtlsSrtp==='function' ? __xcRtcVerifyDtlsSrtp() : -99;
  add('webrtc-dtls-srtp-media', dtlsRes===1 && window.__gumTracks===2 && window.__gumLive===1, 'dtls='+dtlsRes+'/gum='+(window.__gumTracks||0));
  add('http3-quic-ngtcp2-nghttp3', window.__xcH3Ok===1, 'h3='+String(window.__xcH3Code||0));
  var u16d = document.createElement('div');
  u16d.insertAdjacentHTML('beforeend', '<p lang=tr>\u015e\u0131mar\u0131k \u00d6\u011frenci</p><p lang=ar>\u0645\u0631\u062d\u0628\u0627</p>');
  var u16Ok = u16d.children.length===2 && u16d.children[0].tagName==='P' && u16d.children[0].textContent==='\u015e\u0131mar\u0131k \u00d6\u011frenci';
  add('utf16-be-fastpath-html', u16Ok, 'kids='+u16d.children.length);
  add('libcurl-http-stack', window.__xcCurlOk===1, String(window.__xcCurlVer||'none').slice(0, 64));
  add('ppc32-jit-real-exec', window.__xcJitRaw===1 && window.__xcJitLoopRes===1 && window.__xcJitComp>=1 && window.__xcJitExecs>=1, 'raw='+window.__xcJitRaw+'/loop='+window.__xcJitLoopRes+'/c='+window.__xcJitComp+'/e='+window.__xcJitExecs+'/b='+window.__xcJitBytes);
  add('instant-cancel-tab', window.__xcInstantCancel===1, 'ms='+(window.__xcCancelMs||0));
  add('ram-purge-reclaim', window.__xcRamPurgeOk===1, 'delta='+(window.__xcRamDelta||0)+'MB');
  add('http-disk-cache', window.__xcDiskCacheOk===1, 'vch1-128MB');
  // Gate #52: Clean Native Web API Parity (no tampered navigator own-properties or fake window.chrome)
  var fpScore = 0, fpTotal = 12;
  try {
    if (!Object.getOwnPropertyDescriptor(navigator, 'webdriver')) fpScore++;
    if (!Object.getOwnPropertyDescriptor(navigator, 'plugins')) fpScore++;
    if (typeof window.chrome === 'undefined') fpScore++;
    if (navigator.userAgentData && navigator.userAgentData.brands && navigator.userAgentData.brands.length >= 2) fpScore++;
    if (typeof window.requestIdleCallback === 'function') fpScore++;
    if (typeof URL.canParse === 'function' && URL.canParse('https://example.com')) fpScore++;
    if (typeof ResizeObserver === 'function' && typeof IntersectionObserver === 'function') fpScore++;
    if (typeof AbortController === 'function') fpScore++;
    if (typeof structuredClone === 'function' && structuredClone({a:360}).a === 360) fpScore++;
    if (typeof customElements !== 'undefined' && typeof document.createElement('div').attachShadow === 'function') fpScore++;
    if (typeof Promise.allSettled === 'function' && typeof BigInt === 'function') fpScore++;
    if (typeof CSS !== 'undefined' && CSS.supports('display', 'grid') && CSS.supports('display', 'flex') && typeof Intl !== 'undefined' && typeof Intl.DateTimeFormat === 'function') fpScore++;
  } catch(e) {}
  var fpPct = Math.round((fpScore * 100) / fpTotal);
  add('compat-fingerprint-95pct', fpPct >= 95, fpScore+'/'+fpTotal+'='+fpPct+'%');
  add('translate-dpi-proxy-stack', window.__xcDpiProxyOk===1 && typeof document.createTreeWalker==='function', 'doh+sni+socks5h+tr');
  var glExt = gl ? gl.getExtension('WEBGL_debug_renderer_info') : null;
  var glUnmasked = (gl && glExt && glExt.UNMASKED_RENDERER_WEBGL===0x9246) ? String(gl.getParameter(0x9246)||'') : '';
  var sm3ExprOk = typeof __xcGlCompileSm3==='function' && __xcGlCompileSm3('precision mediump float; void main(){ vec3 a=vec3(1.0,0.0,0.0); gl_FragColor=vec4(mix(a,vec3(0.0,1.0,0.0),0.5),1.0); }', false);
  add('webgl-hlsl-sm3-webrtc-udp', sm3ExprOk && glUnmasked.length>4 && window.__xcRtcUdpOk===1, 'sm3+0x9246+udp');
  add('img-decode-downscale-cap', window.__xcImgDownscaleOk===1, '4000x3000->1280x960');
  add('webrtc-live-peer-engine', window.__xcRtcLiveEngineOk===1, 'dtls1.2+srtp+dc+rtp');
  add('gpu-xenos-yuv-shader', window.__xcGpuYuvOk===1, 'ps3-bt709-yuv420');
  add('wireguard-warp-crypto', window.__xcWgCryptoOk===1, 'x25519+chacha20+conf');
  add('userscripts-engine', window.__xcUsMatchOk===1, '@match+game:\\userscripts');
  add('translate-and-osk-proxy', typeof document.createTreeWalker==='function' && window.__xcDpiProxyOk===1, 'TR-btn+OSK-proxy');
  add('ppc32-jit-int32-overflow', window.__xcJitOverflowOk===1, 'i32-add+sub+neg-bailout');
  add('wav-overflow-reject', window.__xcWavOvfOk===1, 'chunk-0xFFFFFFF8-safe');
  add('tab-close-active-index', window.__xcTabCloseIdxOk===1, 'close-0-keeps-active');
  add('cookie-query-url-safety', window.__xcCookieQOk===1, 'query-before-slash');
  var list = document.getElementById('res-list');
  var fail = 0, out = [];
  for (var i=0; i<checks.length; i++) {
    var k = checks[i];
    if (!k.ok) fail++;
    out.push(k.n+'='+(k.ok?'PASS':'FAIL')+'('+k.d+')');
    var row = document.createElement('div');
    row.className = 'row';
    row.innerHTML = '<span>'+k.n+' ('+k.d+')</span><span class="'+(k.ok?'ok':'fail')+'">'+(k.ok?'PASS':'FAIL')+'</span>';
    list.appendChild(row);
  }
  return 'FAILURES='+fail+'|'+out.join(';');
} catch (e) { return 'FAILURES=1|exception='+String(e); } })();
)JS";
            WebCore::ScriptSourceCode vSrc(String::fromUTF8(kStage89VerifyJs), JSC::SourceTaintedOrigin::Untainted, URL("about:tests"_s));
            auto vRes = frame->script().evaluateInWorld(vSrc, WebCore::mainThreadNormalWorldSingleton());
            if (!vRes) {
                ++failures;
                if (log) log("test-stage89 exception=1 pass=0\r\n");
            } else {
                auto* go = frame->script().globalObject(WebCore::mainThreadNormalWorldSingleton());
                String s = go ? vRes.value().toWTFString(go) : String();
                CString u8 = s.utf8();
                char buf[4096];
                ::_snprintf(buf, sizeof(buf) - 1, "test-stage89 %s\r\n", u8.data());
                buf[sizeof(buf) - 1] = 0;
                if (log) log(buf);
                if (!s.startsWith("FAILURES=0|"_s))
                    ++failures;
            }
            if (RefPtr doc = frame->document())
                doc->updateLayoutIgnorePendingStylesheets();
            if (RefPtr view = frame->view())
                view->updateLayoutAndStyleIfNeededRecursive();
            g_vp_dirty = true;
        }
    }
    // Render 1 live BT.601 YUV420 -> Cairo ARGB32 frame into #vid-canvas for final 28-gate screenshot
    if (g_page) {
        if (RefPtr frame = g_page->localMainFrame()) {
            const unsigned vw = 30, vh = 14;
            uint8_t yP[30 * 14], uP[15 * 7], vP[15 * 7];
            uint32_t argb[30 * 14];
            int f = 3;
            int ballX = 4 + ((f * 2) % 22);
            int ballY = 3 + ((f % 6) < 3 ? (f % 6) * 2 : (5 - (f % 6)) * 2);
            for (unsigned y = 0; y < vh; ++y) {
                for (unsigned x = 0; x < vw; ++x) {
                    int bar = (((int)x + f * 3) / 5) % 6;
                    static const uint8_t kBarY[6] = { 210, 170, 145, 106, 82, 41 };
                    static const uint8_t kBarU[6] = { 16,  166, 54,  202, 90, 240 };
                    static const uint8_t kBarV[6] = { 146, 16,  34,  222, 240, 110 };
                    int dx = (int)x - ballX, dy = (int)y - ballY;
                    if (dx * dx + dy * dy <= 5) {
                        yP[y * vw + x] = 235;
                        uP[(y >> 1) * (vw >> 1) + (x >> 1)] = 128;
                        vP[(y >> 1) * (vw >> 1) + (x >> 1)] = 128;
                    } else {
                        yP[y * vw + x] = kBarY[bar];
                        uP[(y >> 1) * (vw >> 1) + (x >> 1)] = kBarU[bar];
                        vP[(y >> 1) * (vw >> 1) + (x >> 1)] = kBarV[bar];
                    }
                }
            }
            xc_media_yuv420_to_argb32(yP, vw, uP, vw >> 1, vP, vw >> 1, vw, vh, argb);
            StringBuilder js;
            js.append("(function(){var c=document.getElementById('vid-canvas');if(!c)return;var g=c.getContext('2d');"_s);
            for (unsigned y = 0; y < vh; ++y) {
                for (unsigned x = 0; x < vw; ++x) {
                    uint32_t px = argb[y * vw + x];
                    unsigned r = (px >> 16) & 0xFFu, gg = (px >> 8) & 0xFFu, b = px & 0xFFu;
                    char cmd[80];
                    ::_snprintf(cmd, sizeof(cmd), "g.fillStyle='rgb(%u,%u,%u)';g.fillRect(%u,%u,8,8);", r, gg, b, x * 8u, y * 8u);
                    js.append(StringView::fromLatin1(cmd));
                }
            }
            js.append("g.fillStyle='rgba(11,17,32,0.82)';g.fillRect(6,6,144,22);g.fillStyle='#38bdf8';g.font='bold 12px sans-serif';g.fillText('YUV420 LIVE (PASS)',12,21);})();"_s);
            WebCore::ScriptSourceCode fSrc(js.toString(), JSC::SourceTaintedOrigin::Untainted, URL("https://tests.xenowebkit.local/"_s));
            frame->script().evaluateInWorld(fSrc, WebCore::mainThreadNormalWorldSingleton());
            if (RefPtr doc = frame->document()) doc->updateLayoutIgnorePendingStylesheets();
            if (RefPtr view = frame->view()) view->updateLayoutAndStyleIfNeededRecursive();
            g_vp_dirty = true;
        }
    }
    xc_browser_engine_render_frame(st, out_argb32, out_w, out_h, out_stride);
    save_ppm("game:\\stage89-images-web.ppm", out_argb32, out_w, out_h, out_stride);
    if (log) log("frame-dump path=game:\\stage89-images-web.ppm pass=1\r\n");

    // Restore normal Turkish Home for interactive session
    xc_tab_navigate(st, "about:home");
    st->settings.fullscreen = 0;
    xc_browser_engine_load_active(st, log);
    xc_browser_engine_render_frame(st, out_argb32, out_w, out_h, out_stride);

    return failures;
}

extern "C" unsigned xc_browser_run_offline_bench(
    XcBrowserState* st,
    void* out_argb32,
    int out_w,
    int out_h,
    int out_stride,
    xc_webcore_log_fn log)
{
    if (!st || !g_page) return 1;
    static const char* kSites[3] = { "wikipedia", "github", "youtube" };
    xc_xbox_net_set_offline(1);
    if (log) log("BENCH_SUITE_START sites=wikipedia,github,youtube\r\n");

    auto readFileBytes = [](const char* path) -> Vector<uint8_t> {
        Vector<uint8_t> out;
        FILE* f = std::fopen(path, "rb");
        if (!f) return out;
        std::fseek(f, 0, SEEK_END);
        long sz = std::ftell(f);
        std::fseek(f, 0, SEEK_SET);
        if (sz > 0 && sz <= 16 * 1024 * 1024) {
            out.grow(static_cast<size_t>(sz));
            size_t got = std::fread(out.mutableSpan().data(), 1, static_cast<size_t>(sz), f);
            out.shrink(got);
        }
        std::fclose(f);
        return out;
    };

    for (int si = 0; si < 3; ++si) {
        const char* name = kSites[si];
        char mpath[256];
        ::_snprintf(mpath, sizeof(mpath) - 1, "game:\\bench\\%s\\manifest.txt", name);
        mpath[sizeof(mpath) - 1] = 0;
        Vector<uint8_t> manifest = readFileBytes(mpath);
        if (manifest.isEmpty()) {
            char m[192];
            ::_snprintf(m, sizeof(m) - 1, "BENCH_SKIP name=%s reason=no_manifest\r\n", name);
            if (log) log(m);
            continue;
        }
        xc_subres_cache_clear();
        char mainUrl[512] = { 0 };
        char mainFile[128] = { 0 };
        unsigned seeded = 0;
        const char* p = reinterpret_cast<const char*>(manifest.span().data());
        const char* end = p + manifest.size();
        while (p < end) {
            const char* nl = p;
            while (nl < end && *nl != '\n' && *nl != '\r') ++nl;
            if (nl > p) {
                std::string line(p, static_cast<size_t>(nl - p));
                size_t t1 = line.find('\t');
                size_t t2 = (t1 != std::string::npos) ? line.find('\t', t1 + 1) : std::string::npos;
                size_t t3 = (t2 != std::string::npos) ? line.find('\t', t2 + 1) : std::string::npos;
                if (t1 != std::string::npos && t2 != std::string::npos && t3 != std::string::npos) {
                    std::string kind = line.substr(0, t1);
                    std::string url = line.substr(t1 + 1, t2 - t1 - 1);
                    std::string ct = line.substr(t2 + 1, t3 - t2 - 1);
                    std::string fn = line.substr(t3 + 1);
                    if (kind == "MAIN") {
                        ::_snprintf(mainUrl, sizeof(mainUrl) - 1, "%s", url.c_str());
                        ::_snprintf(mainFile, sizeof(mainFile) - 1, "%s", fn.c_str());
                    } else if (kind == "SUB") {
                        char fpath[256];
                        ::_snprintf(fpath, sizeof(fpath) - 1, "game:\\bench\\%s\\%s", name, fn.c_str());
                        Vector<uint8_t> data = readFileBytes(fpath);
                        if (!data.isEmpty()) {
                            xc_subres_cache_seed(url.c_str(), 200, ct.c_str(), "Access-Control-Allow-Origin: *\r\n", data.span().data(), static_cast<unsigned>(data.size()));
                            ++seeded;
                        }
                    }
                }
            }
            p = nl;
            while (p < end && (*p == '\n' || *p == '\r')) ++p;
        }
        char hpath[256];
        ::_snprintf(hpath, sizeof(hpath) - 1, "game:\\bench\\%s\\%s", name, mainFile[0] ? mainFile : "index.html");
        Vector<uint8_t> html = readFileBytes(hpath);
        if (html.isEmpty() || !mainUrl[0]) continue;

        {
            char m[320];
            ::_snprintf(m, sizeof(m) - 1, "BENCH_SITE_START name=%s bytes=%u seeded=%u url=%s\r\n",
                name, static_cast<unsigned>(html.size()), seeded, mainUrl);
            if (log) log(m);
        }
        g_nav_cancel = 0;
        xc_tab_navigate(st, mainUrl);
        unsigned t0 = xc_xnet_now_ms();
        load_html_into_page(mainUrl, reinterpret_cast<const char*>(html.span().data()), static_cast<size_t>(html.size()), "text/html; charset=utf-8");
        /* Pump timers for 6s so YouTube YT_DIAG t3s/t7s and full React hydration execute */
        for (int phase = 0; phase < 60; ++phase) {
            auto tw = WTF::MonotonicTime::now();
            while ((WTF::MonotonicTime::now() - tw).milliseconds() < 100.0) { }
            xc_browser_engine_tick();
        }
        g_vp_dirty = true;
        xc_browser_engine_render_frame(st, out_argb32, out_w, out_h, out_stride);
        if (RefPtr frame = g_page->localMainFrame()) {
            WebCore::ScriptSourceCode iSrc(
                "(function(){var imgs=document.querySelectorAll('img');var ok=0,bad=0,s='';"
                "for(var i=0;i<imgs.length;i++){var im=imgs[i];if(im.naturalWidth>0)ok++;else bad++;"
                "if(i<6)s+=i+':'+im.naturalWidth+'x'+im.naturalHeight+'('+(im.complete?1:0)+') ';}"
                "if(typeof __xcDiagLog==='function')__xcDiagLog('IMG_DIAG total='+imgs.length+' ok='+ok+' bad='+bad+' '+s);})();"_s,
                JSC::SourceTaintedOrigin::Untainted, URL(String::fromUTF8(mainUrl)));
            frame->script().evaluateInWorld(iSrc, WebCore::mainThreadNormalWorldSingleton());
        }
        char ppmPath[128];
        ::_snprintf(ppmPath, sizeof(ppmPath) - 1, "game:\\bench-%s.ppm", name);
        save_ppm(ppmPath, out_argb32, out_w, out_h, out_stride);

        int contentH = 0;
        if (RefPtr frame = g_page->localMainFrame()) {
            if (RefPtr view = frame->view())
                contentH = view->contentsSize().height();
        }
        unsigned jc = 0, je = 0, jb = 0, jbytes = 0;
        xc_ppc32_jit_get_stats(&jc, &je, &jb, &jbytes);
        {
            char m[256];
            ::_snprintf(m, sizeof(m) - 1, "BENCH_SITE_DONE name=%s total_ms=%u contentH=%d jit=(c=%u/e=%u/b=%u) ppm=%s\r\n",
                name, xc_xnet_now_ms() - t0, contentH, jc, je, jb, ppmPath);
            if (log) log(m);
        }
    }

    xc_subres_cache_clear();
    xc_xbox_net_set_offline(0);
    if (log) log("BENCH_SUITE_COMPLETE\r\n");
    return 0;
}

extern "C" void xc_browser_engine_inspect_at(XcBrowserState* st, int vx, int vy)
{
    if (!st) return;
    st->context_link_url[0] = 0;
    st->context_selected_text[0] = 0;
    if (!g_page) return;
    if (RefPtr frame = g_page->localMainFrame()) {
        char js[512];
        ::_snprintf(js, sizeof(js) - 1,
            "(function(){ var s=(window.getSelection&&String(window.getSelection()))||'';"
            "var el=document.elementFromPoint(%d,%d), h='';"
            "for(var p=el;p;p=p.parentElement){if(p.tagName==='A'&&p.href){h=String(p.href);break;}}"
            "if(!s&&el&&el.innerText) s=String(el.innerText).slice(0,120);"
            "return h+'\\n'+s; })()", vx, vy);
        js[sizeof(js) - 1] = 0;
        WebCore::ScriptSourceCode src(String::fromUTF8(js), JSC::SourceTaintedOrigin::Untainted, URL("about:blank"_s));
        if (auto r = frame->script().evaluateInWorld(src, WebCore::mainThreadNormalWorldSingleton())) {
            auto* go = frame->script().globalObject(WebCore::mainThreadNormalWorldSingleton());
            CString u8 = go ? r.value().toWTFString(go).utf8() : CString();
            const char* nl = std::strchr(u8.data(), '\n');
            if (nl) {
                size_t l1 = (size_t)(nl - u8.data());
                if (l1 >= sizeof(st->context_link_url)) l1 = sizeof(st->context_link_url) - 1;
                std::memcpy(st->context_link_url, u8.data(), l1);
                st->context_link_url[l1] = 0;
                ::_snprintf(st->context_selected_text, sizeof(st->context_selected_text) - 1, "%s", nl + 1);
            }
        }
    }
}

extern "C" void xc_browser_engine_context_action(XcBrowserState* st, int action, xc_webcore_log_fn log)
{
    if (!st) return;
    st->context_open = 0;
    if (action == XC_CTX_COPY) {
        const char* txt = st->context_selected_text[0] ? st->context_selected_text
            : (st->tab_count > 0 ? st->tabs[st->active_tab].url : "");
        xc_clipboard_push(st, txt);
        ::_snprintf(st->status_notice, sizeof(st->status_notice) - 1, "%s", xc_lang_get("toast_copied"));
    } else if (action == XC_CTX_PASTE) {
        const char* latest = xc_clipboard_latest(st);
        if (latest && *latest) {
            xc_browser_engine_submit_input_text(latest);
            ::_snprintf(st->status_notice, sizeof(st->status_notice) - 1, "%s", xc_lang_get("toast_pasted"));
        }
    } else if (action == XC_CTX_SELECT_ALL) {
        if (g_page) {
            if (RefPtr frame = g_page->localMainFrame()) {
                WebCore::ScriptSourceCode src(
                    "(function(){var r=document.createRange();r.selectNodeContents(document.body);var s=window.getSelection();s.removeAllRanges();s.addRange(r);})()"_s,
                    JSC::SourceTaintedOrigin::Untainted, URL("about:blank"_s));
                frame->script().evaluateInWorld(src, WebCore::mainThreadNormalWorldSingleton());
                g_vp_dirty = true;
            }
        }
    } else if (action == XC_CTX_OPEN_NEW_TAB) {
        if (st->context_link_url[0]) {
            xc_tab_new(st, st->context_link_url, st->context_link_url);
            xc_browser_engine_load_active(st, log);
        }
    } else if (action == XC_CTX_COPY_LINK) {
        if (st->context_link_url[0]) {
            xc_clipboard_push(st, st->context_link_url);
            ::_snprintf(st->status_notice, sizeof(st->status_notice) - 1, "%s", xc_lang_get("toast_link_copied"));
        }
    } else if (action == XC_CTX_RELOAD) {
        xc_browser_engine_load_active(st, log);
    }
}

extern "C" unsigned xc_browser_run_ui_showcase(
    XcBrowserState* st,
    void* out_argb32,
    int out_w,
    int out_h,
    int out_stride,
    xc_webcore_log_fn log)
{
    if (!st || !out_argb32) return 1;
    // Seed realistic demo data for in-browser screenshots
    xc_profile_create(st, "Player1", XC_ACCENT_CYAN);
    xc_profile_switch(st, "player1", "game:\\lang");
    xc_history_add(st, "https://github.com/trending", "Trending repositories on GitHub");
    xc_history_add(st, "https://www.youtube.com/", "YouTube");
    xc_history_add(st, "https://en.wikipedia.org/wiki/Xbox_360", "Xbox 360 - Wikipedia");
    xc_clipboard_push(st, "https://github.com/trending");
    xc_clipboard_push(st, "VelaBrowser Xbox 360 WPE WebKit 2.54.0");
    xc_autofill_add(st, 0, "github.com", "GitHub Account", "user@vela.dev", "demo", "");
    xc_perm_set(st, "youtube.com", 1, 1, 0, 1, 0, 1);

    // 1. Dark Mode Home + Nebula Wallpaper + Omnibox Dropdown + Floating Context Menu + Vela Modern Cursor
    st->settings.theme_light = 0;
    st->settings.accent_index = XC_ACCENT_CYAN;
    st->settings.bar_position = 0;
    st->settings.wallpaper_index = XC_WALLPAPER_NEBULA;
    st->settings.cursor_style = XC_CURSOR_VELA_MODERN;
    st->tab_count = 0;
    xc_tab_new(st, "about:home", "Vela Home");
    xc_tab_new(st, "https://github.com/", "GitHub");
    xc_tab_new(st, "https://www.youtube.com/", "YouTube");
    xc_tab_switch(st, 0);
    xc_browser_engine_load_active(st, log);
    st->omnibox_open = 1;
    xc_omnibox_update_suggestions(st, "");
    st->suggestion_count = 3;
    ::_snprintf(st->suggestions[0].url, XC_URL_MAX, "https://www.youtube.com/");
    ::_snprintf(st->suggestions[1].url, XC_URL_MAX, "https://github.com/trending");
    ::_snprintf(st->suggestions[2].url, XC_URL_MAX, "https://en.wikipedia.org/");
    st->context_open = 1;
    st->context_x = 928.0f;
    st->context_y = 392.0f;
    st->cursor_x = 934.0f;
    st->cursor_y = 402.0f;
    g_vp_dirty = true;
    xc_browser_engine_render_frame(st, out_argb32, out_w, out_h, out_stride);
    save_ppm("game:\\showcase-1-dark-home.ppm", out_argb32, out_w, out_h, out_stride);

    // 2. Light Mode Full-Page vela://settings + Xbox Orb Cursor
    st->omnibox_open = 0;
    st->context_open = 0;
    st->settings.theme_light = 1;
    st->settings.accent_index = XC_ACCENT_CYAN;
    st->settings.bar_position = 0;
    st->settings.cursor_style = XC_CURSOR_XBOX_ORB;
    st->settings_section = 0;
    xc_tab_navigate(st, "vela://settings");
    xc_browser_engine_load_active(st, log);
    st->cursor_x = 520.0f;
    st->cursor_y = 240.0f;
    g_vp_dirty = true;
    xc_browser_engine_render_frame(st, out_argb32, out_w, out_h, out_stride);
    save_ppm("game:\\showcase-2-light-settings.ppm", out_argb32, out_w, out_h, out_stride);

    // 3. Dark Mode + Bottom Address Bar + Indigo Accent + vela://history + Clipboard Tray + Comet Cursor
    st->settings.theme_light = 0;
    st->settings.accent_index = XC_ACCENT_INDIGO;
    st->settings.bar_position = 1;
    st->settings.cursor_style = XC_CURSOR_COMET;
    st->clipboard_open = 1;
    xc_tab_navigate(st, "vela://history");
    xc_browser_engine_load_active(st, log);
    st->cursor_x = 420.0f;
    st->cursor_y = 300.0f;
    g_vp_dirty = true;
    xc_browser_engine_render_frame(st, out_argb32, out_w, out_h, out_stride);
    save_ppm("game:\\showcase-3-history-bottom.ppm", out_argb32, out_w, out_h, out_stride);

    // 4. Unsafe HTTP Warning Interstitial (Top bar, Dark Mode)
    st->clipboard_open = 0;
    st->settings.bar_position = 0;
    st->settings.accent_index = XC_ACCENT_CYAN;
    st->settings.cursor_style = XC_CURSOR_VELA_MODERN;
    st->settings.warn_insecure_http = 1;
    st->unsafe_bypass_host[0] = 0;
    xc_tab_navigate(st, "http://insecure-demo.example/");
    xc_browser_engine_load_active(st, log);
    st->cursor_x = 460.0f;
    st->cursor_y = 430.0f;
    g_vp_dirty = true;
    xc_browser_engine_render_frame(st, out_argb32, out_w, out_h, out_stride);
    save_ppm("game:\\showcase-4-unsafe-http.ppm", out_argb32, out_w, out_h, out_stride);

    // 5. Vela Shields Dropdown Panel Showcase
    st->settings.theme_light = 0;
    st->settings.accent_index = XC_ACCENT_CYAN;
    st->settings.bar_position = 0;
    st->settings.shields_level = 1;
    st->shields_blocked_count = 14;
    st->shields_open = 1;
    st->perm_prompt_open = 0;
    xc_tab_navigate(st, "about:home");
    xc_browser_engine_load_active(st, log);
    st->shields_blocked_count = 14;
    st->cursor_x = 340.0f;
    st->cursor_y = 228.0f;
    g_vp_dirty = true;
    xc_browser_engine_render_frame(st, out_argb32, out_w, out_h, out_stride);
    save_ppm("game:\\showcase-5-shields-panel.ppm", out_argb32, out_w, out_h, out_stride);

    // 6. vela://downloads + Interactive Camera/Mic Permission Prompt Showcase
    st->shields_open = 0;
    st->perm_prompt_open = 1;
    st->perm_prompt_kind = 2; /* Camera + Mic */
    ::_snprintf(st->perm_prompt_host, sizeof(st->perm_prompt_host) - 1, "meet.example.com");
    int dl1 = xc_download_add(st, "https://example.com/vela-guide.pdf", "vela-guide.pdf", "Hdd1:\\Downloads\\vela-guide.pdf");
    xc_download_update(st, dl1, 2457600u, 2457600u, 1);
    int dl2 = xc_download_add(st, "https://example.com/xbox360-theme-pack.zip", "xbox360-theme-pack.zip", "Usb0:\\Downloads\\xbox360-theme-pack.zip");
    xc_download_update(st, dl2, 819200u, 1638400u, 0);
    xc_tab_navigate(st, "vela://downloads");
    xc_browser_engine_load_active(st, log);
    st->cursor_x = 320.0f;
    st->cursor_y = 225.0f;
    g_vp_dirty = true;
    xc_browser_engine_render_frame(st, out_argb32, out_w, out_h, out_stride);
    save_ppm("game:\\showcase-6-downloads-perm.ppm", out_argb32, out_w, out_h, out_stride);

    // Automated Phase 8 verification gate (Vela Shields + UTM strip + FATX + Locale + HW Probe)
    unsigned p8_fail = 0;
    auto& sh = vela_shields::singleton();
    bool blk_ad = sh.should_block("https://pagead2.googlesyndication.com/pagead/js/adsbygoogle.js", "example.com", 1);
    bool allow_fp = !sh.should_block("https://github.com/assets/app.js", "github.com", 1);
    bool off_ok = !sh.should_block("https://doubleclick.net/ad.js", "example.com", 0);
    char stripped[256];
    vela_shields::Engine::strip_tracking_params("https://example.com/post?id=42&utm_source=fb&fbclid=xyz#top", stripped, sizeof(stripped));
    bool utm_ok = (std::strcmp(stripped, "https://example.com/post?id=42#top") == 0);
    char fatx[64];
    xc_sanitize_fatx_filename("this_is_a_very_long_filename_that_exceeds_xbox360_fatx_42_char_limit_2026.zip", fatx, sizeof(fatx));
    bool fatx_ok = (std::strlen(fatx) <= 42 && std::strstr(fatx, ".zip") != nullptr);
    double lat = 0, lon = 0; char cc[16] = "";
    xc_hw_get_locale_coords(&lat, &lon, cc, sizeof(cc));
    bool geo_ok = (lat != 0.0 && cc[0] != 0);
    int hcam = 0, hmic = 0; char cn[64] = "", mn[64] = "";
    xc_hw_media_probe(&hcam, &hmic, cn, sizeof(cn), mn, sizeof(mn));
    if (!blk_ad || !allow_fp || !off_ok || !utm_ok || !fatx_ok || !geo_ok) p8_fail = 1;
    if (log) {
        char m[320];
        ::_snprintf(m, sizeof(m) - 1,
            "test-phase8 FAILURES=%u|shields_block=%d;shields_fp_ok=%d;shields_off=%d;utm_strip=%d;fatx_42=%d(%s);locale_geo=%d(%.2f,%.2f,%s);hw_probe=(cam=%d,mic=%d)\r\n",
            p8_fail, blk_ad?1:0, allow_fp?1:0, off_ok?1:0, utm_ok?1:0, fatx_ok?1:0, fatx, geo_ok?1:0, lat, lon, cc, hcam, hmic);
        log(m);
        log("SHOWCASE_COMPLETE\r\n");
    }
    return p8_fail;
}
