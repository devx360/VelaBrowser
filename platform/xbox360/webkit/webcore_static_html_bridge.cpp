#include "config.h"
#include "webcore_static_html_bridge.h"

#include <JavaScriptCore/InitializeThreading.h>
#include <JavaScriptCore/Options.h>
#include <WebCore/Document.h>
#include <WebCore/DocumentLoader.h>
#include <WebCore/EmptyClients.h>
#include <WebCore/FrameLoader.h>
#include <WebCore/GraphicsContextCairo.h>
#include <WebCore/IntRect.h>
#include <WebCore/LocalFrame.h>
#include <WebCore/LocalFrameLoaderClient.h>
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

extern "C" int xc_jsc_initialize_icu(xc_webcore_log_fn);
extern "C" int xc_xbox_font_provider_init(const void* ttf_bytes, unsigned ttf_size, xc_webcore_log_fn log);
extern "C" void xc_xbox_platform_strategies_init(void);

unsigned xc_webcore_render_static_html(
    void* argb32_pixels,
    int width,
    int height,
    int stride,
    const char* html_utf8,
    unsigned html_bytes,
    const void* ttf_bytes,
    unsigned ttf_size,
    xc_webcore_log_fn log)
{
    if (!argb32_pixels || width <= 0 || height <= 0 || stride < width * 4 || !html_utf8 || !html_bytes) {
        log("webcore-args pass=0\r\n");
        return 1;
    }

    if (!xc_jsc_initialize_icu(log)) {
        log("webcore-icu pass=0\r\n");
        return 1;
    }

    if (!xc_xbox_font_provider_init(ttf_bytes, ttf_size, log)) {
        log("webcore-font-provider pass=0\r\n");
        return 1;
    }

    log("phase jsc-initialize begin\r\n");
    JSC::initialize([] {
        JSC::Options::useConcurrentGC() = false;
        JSC::Options::numberOfGCMarkers() = 1;
        JSC::Options::usePollingTraps() = true;
    });
    WTF::initializeMainThread();

    log("phase webcore-page-create begin\r\n");
    xc_xbox_platform_strategies_init();
    auto pageConfig = WebCore::pageConfigurationWithEmptyClients(std::nullopt, PAL::SessionID::defaultSessionID());
    auto page = WebCore::Page::create(WTF::move(pageConfig));
    page->settings().setScriptEnabled(false);
    page->settings().setAcceleratedCompositingEnabled(false);
    page->settings().setStandardFontFamily("DejaVu Sans"_s);
    page->settings().setDefaultFontSize(20);

    RefPtr localMainFrame = page->localMainFrame();
    if (!localMainFrame) {
        log("webcore-main-frame pass=0\r\n");
        return 1;
    }
    localMainFrame->setView(WebCore::LocalFrameView::create(*localMainFrame));
    localMainFrame->init();

    RefPtr frameView = localMainFrame->view();
    if (!frameView) {
        log("webcore-frame-view pass=0\r\n");
        return 1;
    }
    frameView->setCanHaveScrollbars(false);
    frameView->resize(width, height);

    log("phase webcore-html-parse begin\r\n");
    RefPtr activeLoader = localMainFrame->loader().activeDocumentLoader();
    if (!activeLoader) {
        log("webcore-doc-loader pass=0\r\n");
        return 1;
    }
    activeLoader->writer().setMIMEType("text/html"_s);
    activeLoader->writer().begin(URL("about:blank"_s));
    activeLoader->writer().addData(WebCore::SharedBuffer::create(std::span { reinterpret_cast<const uint8_t*>(html_utf8), html_bytes }));
    activeLoader->writer().end();

    log("phase webcore-layout begin\r\n");
    if (RefPtr doc = localMainFrame->document())
        doc->updateLayoutIgnorePendingStylesheets();
    frameView->updateLayoutAndStyleIfNeededRecursive();

    log("phase webcore-paint begin\r\n");
    cairo_surface_t* surface = cairo_image_surface_create_for_data(
        static_cast<unsigned char*>(argb32_pixels), CAIRO_FORMAT_ARGB32, width, height, stride);
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        log("webcore-cairo-surface pass=0\r\n");
        cairo_surface_destroy(surface);
        return 1;
    }
    cairo_t* cr = cairo_create(surface);
    // Clear to crisp white background before WebCore paints
    cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
    cairo_paint(cr);

    {
        WebCore::GraphicsContextCairo ctx(cr);
        frameView->paint(ctx, WebCore::IntRect(0, 0, width, height));
    }
    cairo_surface_flush(surface);

    // Verify real WebCore layout & paint: count background (#0f172a), card (#1e293b), and text/border/glyph pixels
    unsigned non_white = 0;
    unsigned bg_pixels = 0;
    unsigned card_pixels = 0;
    unsigned text_or_accent_pixels = 0;
    for (int y = 0; y < height; ++y) {
        const uint32_t* row = reinterpret_cast<const uint32_t*>(
            static_cast<const uint8_t*>(argb32_pixels) + static_cast<size_t>(y) * static_cast<size_t>(stride));
        for (int x = 0; x < width; ++x) {
            uint32_t rgb = row[x] & 0x00FFFFFFu;
            if (rgb != 0x00FFFFFFu)
                ++non_white;
            if (rgb == 0x000F172Au)
                ++bg_pixels;
            else if (rgb == 0x001E293Bu)
                ++card_pixels;
            else if (rgb != 0x00FFFFFFu)
                ++text_or_accent_pixels;
        }
    }
    char line[256];
    ::_snprintf(line, sizeof(line) - 1,
        "webcore-paint non_white_pixels=%u bg_pixels=%u card_pixels=%u text_or_accent_pixels=%u pass=%d\r\n",
        non_white, bg_pixels, card_pixels, text_or_accent_pixels,
        (non_white > 100 && text_or_accent_pixels > 500) ? 1 : 0);
    line[sizeof(line) - 1] = '\0';
    log(line);

    cairo_destroy(cr);
    cairo_surface_destroy(surface);

    // Keep Page alive while main thread presents the rendered framebuffer on screen
    static WebCore::Page* s_keptPage = nullptr;
    s_keptPage = &page.leakRef();
    (void)s_keptPage;

    // Release local RefPtrs cleanly while Page is still alive, then log
    activeLoader = nullptr;
    frameView = nullptr;
    localMainFrame = nullptr;
    log("phase webcore-return ok\r\n");

    return (non_white > 100 && text_or_accent_pixels > 500) ? 0 : 1;
}
