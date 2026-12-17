#include "config.h"
#include "webcore_https_bridge.h"
#include "../network/xbox_https_client.h"
#include "../network/xnet_sync_socket.h"

#include <JavaScriptCore/InitializeThreading.h>
#include <JavaScriptCore/Options.h>
#include <WebCore/Document.h>
#include <WebCore/DocumentLoader.h>
#include <WebCore/EmptyClients.h>
#include <WebCore/FrameLoader.h>
#include <WebCore/GraphicsContextCairo.h>
#include <WebCore/IntRect.h>
#include <WebCore/LocalFrame.h>
#include <WebCore/LocalFrameView.h>
#include <WebCore/Page.h>
#include <WebCore/PageConfiguration.h>
#include <WebCore/Settings.h>
#include <WebCore/SharedBuffer.h>
#include <cairo.h>
#include <pal/SessionID.h>
#include <wtf/MainThread.h>
#include <wtf/URL.h>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <string>

extern "C" int xc_jsc_initialize_icu(xc_webcore_log_fn);
extern "C" int xc_xbox_font_provider_init(const void* ttf_bytes, unsigned ttf_size, xc_webcore_log_fn log);
extern "C" void xc_xbox_platform_strategies_init(void);

namespace {

static xc_webcore_log_fn g_stage6_log = nullptr;

static void net_trace(const char* line)
{
    if (g_stage6_log && line)
        g_stage6_log(line);
}

static void render_html_into_buffer(
    WebCore::Page& page,
    WebCore::LocalFrame& frame,
    WebCore::LocalFrameView& frameView,
    const char* url_str,
    const uint8_t* html_bytes,
    size_t html_len,
    void* argb32_pixels,
    int width,
    int height,
    int stride)
{
    (void)page;
    RefPtr activeLoader = frame.loader().activeDocumentLoader();
    if (!activeLoader)
        return;
    activeLoader->writer().setMIMEType("text/html"_s);
    activeLoader->writer().begin(URL(String::fromUTF8(url_str)));
    activeLoader->writer().addData(WebCore::SharedBuffer::create(std::span { html_bytes, html_len }));
    activeLoader->writer().end();

    if (RefPtr doc = frame.document())
        doc->updateLayoutIgnorePendingStylesheets();
    frameView.updateLayoutAndStyleIfNeededRecursive();

    cairo_surface_t* surface = cairo_image_surface_create_for_data(
        static_cast<unsigned char*>(argb32_pixels), CAIRO_FORMAT_ARGB32, width, height, stride);
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surface);
        return;
    }
    cairo_t* cr = cairo_create(surface);
    cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
    cairo_paint(cr);
    {
        WebCore::GraphicsContextCairo ctx(cr);
        frameView.paint(ctx, WebCore::IntRect(0, 0, width, height));
    }
    cairo_surface_flush(surface);
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
}

} // namespace

unsigned xc_webcore_run_stage6_https(
    void* argb32_pixels,
    int width,
    int height,
    int stride,
    const void* ttf_bytes,
    unsigned ttf_size,
    xc_webcore_log_fn log)
{
    g_stage6_log = log;
    if (!argb32_pixels || width <= 0 || height <= 0 || stride < width * 4) {
        log("stage6-args pass=0\r\n");
        return 1;
    }
    if (!xc_jsc_initialize_icu(log)) {
        log("stage6-icu pass=0\r\n");
        return 1;
    }
    if (!xc_xbox_font_provider_init(ttf_bytes, ttf_size, log)) {
        log("stage6-font pass=0\r\n");
        return 1;
    }

    log("phase jsc-initialize begin\r\n");
    JSC::initialize([] {
        JSC::Options::useConcurrentGC() = false;
        JSC::Options::numberOfGCMarkers() = 1;
        JSC::Options::usePollingTraps() = true;
    });
    WTF::initializeMainThread();

    unsigned failures = 0;
    const char* ca_path = "game:\\cacert.pem";
    char line[512];

    // 0. Local BoringSSL TLS + Mozilla CA bundle + console clock + zlib gzip gates (always runnable on PPC32BE)
    failures += xc_https_verify_local_tls_stack(ca_path, net_trace);

    // 1. Cancel gate (must fail closed with XC_FETCH_ERR_CANCELLED)
    {
        volatile int cancelled = 1;
        XcHttpsResponse r;
        int ok = xc_https_fetch("https://example.com/", ca_path, 3, 5000, &cancelled, net_trace, &r);
        bool pass = (ok == 0 && r.error_code == XC_FETCH_ERR_CANCELLED);
        if (!pass) ++failures;
        ::_snprintf(line, sizeof(line) - 1, "gate-cancel ok=%d err=%d pass=%d\r\n", ok, r.error_code, pass ? 1 : 0);
        line[sizeof(line) - 1] = '\0';
        log(line);
        xc_https_response_free(&r);
    }

    // 2. Invalid host error gate (must fail closed cleanly)
    {
        volatile int cancelled = 0;
        XcHttpsResponse r;
        int ok = xc_https_fetch("https://nonexistent.invalid/", ca_path, 2, 8000, &cancelled, net_trace, &r);
        bool pass = (ok == 0 && r.error_code != XC_FETCH_OK);
        if (!pass) ++failures;
        ::_snprintf(line, sizeof(line) - 1, "gate-invalid-host ok=%d err=%d native=%d pass=%d\r\n", ok, r.error_code, r.native_error, pass ? 1 : 0);
        line[sizeof(line) - 1] = '\0';
        log(line);
        xc_https_response_free(&r);
    }

    // 3. Bad CA bundle fail-closed gate (missing CA file must never allow TLS)
    {
        volatile int cancelled = 0;
        XcHttpsResponse r;
        int ok = xc_https_fetch("https://example.com/", "game:\\missing-ca.pem", 2, 10000, &cancelled, net_trace, &r);
        bool pass = (ok == 0 && (r.error_code == XC_FETCH_ERR_CA || r.error_code == XC_FETCH_ERR_CONNECT));
        if (!pass) ++failures;
        ::_snprintf(line, sizeof(line) - 1, "gate-bad-ca ok=%d err=%d native=%d pass=%d\r\n", ok, r.error_code, r.native_error, pass ? 1 : 0);
        line[sizeof(line) - 1] = '\0';
        log(line);
        xc_https_response_free(&r);
    }

    // 4. Live HTTPS fetch: https://example.com/ with real BoringSSL + cacert.pem
    XcHttpsResponse mainResp;
    std::memset(&mainResp, 0, sizeof(mainResp));
    {
        volatile int cancelled = 0;
        int ok = xc_https_fetch("https://example.com/", ca_path, 5, 15000, &cancelled, net_trace, &mainResp);
        bool hasExample = ok && mainResp.body && mainResp.length > 100 &&
            (std::strstr(reinterpret_cast<const char*>(mainResp.body), "Example Domain") != nullptr);
        if (!hasExample) ++failures;
        ::_snprintf(line, sizeof(line) - 1,
            "gate-https-example ok=%d status=%u bytes=%u err=%d native=%d verify=%ld tls=%s cipher=%s pass=%d\r\n",
            ok, mainResp.http_status, mainResp.length, mainResp.error_code, mainResp.native_error,
            mainResp.tls_verify_error, mainResp.tls_version, mainResp.tls_cipher, hasExample ? 1 : 0);
        line[sizeof(line) - 1] = '\0';
        log(line);
    }

    // 5. Redirect gate: https://wikipedia.org/ -> https://www.wikipedia.org/
    {
        volatile int cancelled = 0;
        XcHttpsResponse redir;
        int ok = xc_https_fetch("https://wikipedia.org/", ca_path, 5, 15000, &cancelled, net_trace, &redir);
        bool pass = ok && redir.http_status == 200 && redir.redirects >= 1 && redir.length > 500;
        if (!pass) ++failures;
        ::_snprintf(line, sizeof(line) - 1,
            "gate-https-redirect ok=%d status=%u hops=%u bytes=%u final=%s err=%d native=%d pass=%d\r\n",
            ok, redir.http_status, redir.redirects, redir.length, redir.final_url,
            redir.error_code, redir.native_error, pass ? 1 : 0);
        line[sizeof(line) - 1] = '\0';
        log(line);
        xc_https_response_free(&redir);
    }

    // 6. Render the REAL fetched HTTPS HTML through upstream WebCore -> Cairo -> D3D9
    log("phase webcore-page-create begin\r\n");
    xc_xbox_platform_strategies_init();
    auto pageConfig = WebCore::pageConfigurationWithEmptyClients(std::nullopt, PAL::SessionID::defaultSessionID());
    std::get<WebCore::PageConfiguration::LocalMainFrameCreationParameters>(pageConfig.mainFrameCreationParameters).effectiveSandboxFlags = { };
    auto page = WebCore::Page::create(WTF::move(pageConfig));
    page->settings().setScriptEnabled(true);
    page->settings().setAcceleratedCompositingEnabled(false);
    page->settings().setStandardFontFamily("DejaVu Sans"_s);
    page->settings().setDefaultFontSize(18);

    RefPtr localMainFrame = page->localMainFrame();
    if (!localMainFrame) {
        log("stage6-main-frame pass=0\r\n");
        xc_https_response_free(&mainResp);
        return failures + 1;
    }
    localMainFrame->setView(WebCore::LocalFrameView::create(*localMainFrame));
    localMainFrame->init();

    RefPtr frameView = localMainFrame->view();
    if (!frameView) {
        log("stage6-frame-view pass=0\r\n");
        xc_https_response_free(&mainResp);
        return failures + 1;
    }
    frameView->setCanHaveScrollbars(false);
    frameView->resize(width, height);

    if (mainResp.body && mainResp.length > 0 && mainResp.error_code == XC_FETCH_OK) {
        log("phase webcore-render-live-https begin\r\n");
        render_html_into_buffer(page.get(), *localMainFrame, *frameView,
            mainResp.final_url[0] ? mainResp.final_url : "https://example.com/",
            mainResp.body, mainResp.length, argb32_pixels, width, height, stride);
    } else {
        log("phase webcore-render-diagnostic begin\r\n");
        char diag[1024];
        ::_snprintf(diag, sizeof(diag) - 1,
            "<!doctype html><html><body style=\"background:#0f172a;color:#f8fafc;font-family:sans-serif;padding:48px;\">"
            "<h1 style=\"color:#f87171;\">Stage 6 HTTPS Fetch Blocked / Offline</h1>"
            "<p>URL: https://example.com/</p>"
            "<p>error_code=%d native_error=%d verify=%ld</p>"
            "<p>Note: Xenia Canary virtual XNet may block outbound internet; run WebCoreHttpsTest.xex on real Xbox 360 hardware with cacert.pem.</p>"
            "</body></html>",
            mainResp.error_code, mainResp.native_error, mainResp.tls_verify_error);
        diag[sizeof(diag) - 1] = '\0';
        render_html_into_buffer(page.get(), *localMainFrame, *frameView,
            "about:blank", reinterpret_cast<const uint8_t*>(diag), std::strlen(diag),
            argb32_pixels, width, height, stride);
    }

    xc_https_response_free(&mainResp);

    unsigned non_white = 0;
    for (int y = 0; y < height; ++y) {
        const uint32_t* row = reinterpret_cast<const uint32_t*>(
            static_cast<const uint8_t*>(argb32_pixels) + static_cast<size_t>(y) * static_cast<size_t>(stride));
        for (int x = 0; x < width; ++x) {
            if ((row[x] & 0x00FFFFFFu) != 0x00FFFFFFu)
                ++non_white;
        }
    }
    ::_snprintf(line, sizeof(line) - 1, "stage6-paint non_white_pixels=%u pass=%d\r\n", non_white, non_white > 100 ? 1 : 0);
    line[sizeof(line) - 1] = '\0';
    log(line);
    if (non_white <= 100) ++failures;

    static WebCore::Page* s_keptPage = nullptr;
    s_keptPage = &page.leakRef();
    (void)s_keptPage;
    frameView = nullptr;
    localMainFrame = nullptr;
    return failures;
}
