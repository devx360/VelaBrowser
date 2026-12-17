#include "config.h"
#include "webcore_dom_jsc_bridge.h"

#include <JavaScriptCore/InitializeThreading.h>
#include <JavaScriptCore/JSString.h>
#include <JavaScriptCore/Options.h>
#include <WebCore/DOMWrapperWorld.h>
#include <WebCore/Document.h>
#include <WebCore/DocumentLoader.h>
#include <WebCore/EmptyClients.h>
#include <WebCore/FrameLoader.h>
#include <WebCore/GraphicsContextCairo.h>
#include <WebCore/IntRect.h>
#include <WebCore/JSDOMWindow.h>
#include <WebCore/LocalFrame.h>
#include <WebCore/LocalFrameView.h>
#include <WebCore/Page.h>
#include <WebCore/PageConfiguration.h>
#include <WebCore/ScriptController.h>
#include <WebCore/ScriptSourceCode.h>
#include <WebCore/Settings.h>
#include <WebCore/SharedBuffer.h>
#include <cairo.h>
#include <pal/SessionID.h>
#include <wtf/MainThread.h>
#include <wtf/URL.h>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <vector>

extern "C" int xc_jsc_initialize_icu(xc_webcore_log_fn);
extern "C" int xc_xbox_font_provider_init(const void* ttf_bytes, unsigned ttf_size, xc_webcore_log_fn log);
extern "C" void xc_xbox_platform_strategies_init(void);

namespace {

static const char kInitialHtml[] =
    "<!doctype html><html><head><meta charset=\"utf-8\"><style>"
    "* { box-sizing: border-box; margin: 0; padding: 0; }"
    "body { width: 1280px; height: 720px; background: #1f2937; color: #f9fafb; font-family: sans-serif; padding: 40px; }"
    "h1 { font-size: 42px; color: #f87171; }"
    "</style></head><body>"
    "<h1 id=\"initial-title\">BEFORE JS MUTATION</h1>"
    "<p id=\"inline-marker\">inline-pending</p>"
    "<script>"
    "  window.__inlineRan = true;"
    "  document.getElementById('inline-marker').textContent = 'inline-ok';"
    "</script>"
    "</body></html>";

static const char kStage5MutationScript[] = R"JS(
(function() {
  var results = [];
  function record(name, ok, detail) {
    results.push({ name: name, ok: !!ok, detail: String(detail || '') });
  }

  // 1. Verify inline <script> ran during HTML parse
  var inlineEl = document.getElementById('inline-marker');
  record('script-inline', window.__inlineRan === true && inlineEl && inlineEl.textContent === 'inline-ok',
    inlineEl ? inlineEl.textContent : 'missing');

  // 2. Live document.body.innerHTML mutation (Stage 5 core gate)
  document.head.innerHTML =
    '<meta charset="utf-8"><style>' +
    '* { box-sizing: border-box; margin: 0; padding: 0; }' +
    'body { width: 1280px; height: 720px; overflow: hidden; background: linear-gradient(135deg, #090d16 0%, #0f172a 55%, #172554 100%); color: #f8fafc; font-family: sans-serif; padding: 28px 38px; }' +
    '.top { display: flex; justify-content: space-between; align-items: center; background: rgba(30,41,59,0.88); border: 1px solid rgba(56,189,248,0.3); border-radius: 16px; padding: 16px 24px; box-shadow: 0 10px 28px rgba(0,0,0,0.4); }' +
    '.title { font-size: 28px; font-weight: bold; color: #38bdf8; }' +
    '.pill { padding: 6px 14px; border-radius: 999px; background: rgba(34,197,94,0.2); border: 1px solid rgba(34,197,94,0.5); color: #4ade80; font-size: 14px; font-weight: bold; }' +
    '.layout { display: grid; grid-template-columns: 1.35fr 1fr; gap: 22px; margin-top: 22px; }' +
    '.panel { background: rgba(30,41,59,0.86); border: 1px solid rgba(148,163,184,0.22); border-radius: 18px; padding: 22px; box-shadow: 0 14px 30px rgba(0,0,0,0.38); }' +
    '.panel h2 { font-size: 20px; color: #e2e8f0; margin-bottom: 14px; }' +
    '.row { display: flex; justify-content: space-between; align-items: center; padding: 10px 14px; margin-bottom: 10px; border-radius: 10px; background: rgba(15,23,42,0.72); border: 1px solid rgba(148,163,184,0.16); font-size: 15px; }' +
    '.ok { color: #4ade80; font-weight: bold; }' +
    '.fail { color: #f87171; font-weight: bold; }' +
    '.btn { display: inline-block; margin-top: 12px; padding: 11px 22px; border-radius: 10px; background: linear-gradient(90deg, #0ea5e9, #6366f1); color: #fff; font-weight: bold; font-size: 15px; }' +
    '#stage5-box { width: 220px; height: 48px; margin-top: 12px; border-radius: 10px; background: rgb(16, 185, 129); display: flex; align-items: center; justify-content: center; font-weight: bold; color: #052e16; }' +
    'canvas { display: block; margin-top: 12px; border-radius: 12px; border: 1px solid rgba(56,189,248,0.35); background: #0b1120; }' +
    '</style>';

  document.body.innerHTML =
    '<div class="top">' +
      '<div class="title">XenoWebKit Stage 5 &mdash; Live DOM &amp; JSC</div>' +
      '<div class="pill" id="status-pill">MUTATED BY JS</div>' +
    '</div>' +
    '<div class="layout">' +
      '<div class="panel">' +
        '<h2>DOM / CSS / Event Assertions</h2>' +
        '<div id="test-list"></div>' +
        '<div id="stage5-box">CSS Layout Box (220x48)</div>' +
      '</div>' +
      '<div class="panel">' +
        '<h2>Dynamic Event + Canvas 2D</h2>' +
        '<div class="row"><span>Click Event Counter</span><span id="click-out" class="ok">0</span></div>' +
        '<span id="action-btn" class="btn">Dispatched 0x</span>' +
        '<canvas id="demo-canvas" width="440" height="250"></canvas>' +
      '</div>' +
    '</div>';

  var mutatedOk = document.getElementById('initial-title') === null &&
                  document.getElementById('status-pill') !== null &&
                  document.getElementById('status-pill').textContent === 'MUTATED BY JS';
  record('dom-innerhtml', mutatedOk, mutatedOk ? 'replaced-body' : 'failed');

  // 3. DOM createElement + appendChild + classList + setAttribute
  var dyn = document.createElement('div');
  dyn.setAttribute('id', 'dyn-node');
  dyn.classList.add('row');
  dyn.textContent = 'Created via document.createElement()';
  document.getElementById('test-list').appendChild(dyn);
  var createOk = document.getElementById('dyn-node') === dyn && dyn.classList.contains('row');
  record('dom-create-element', createOk, createOk ? 'appended' : 'failed');

  // 4. CSS getBoundingClientRect + getComputedStyle
  var box = document.getElementById('stage5-box');
  var rect = box.getBoundingClientRect();
  var cs = window.getComputedStyle(box);
  var bgVal = cs ? (cs.getPropertyValue('background-color') || cs.backgroundColor) : '';
  var styleOk = bgVal === 'rgb(16, 185, 129)';
  var rectOk = rect && Math.round(rect.width) === 220 && Math.round(rect.height) === 48 && rect.left > 0 && rect.top > 0;
  record('css-computed-style', styleOk, bgVal || 'empty');
  record('css-layout-rect', rectOk, rect ? (Math.round(rect.width) + 'x' + Math.round(rect.height) + '@' + Math.round(rect.left) + ',' + Math.round(rect.top)) : 'null');

  // 5. DOM Event listener + dispatchEvent
  var clicks = 0;
  var btn = document.getElementById('action-btn');
  var out = document.getElementById('click-out');
  btn.addEventListener('click', function() {
    clicks += 1;
    out.textContent = clicks + ' clicks';
    btn.textContent = 'Dispatched ' + clicks + 'x (OK)';
  });
  btn.dispatchEvent(new Event('click'));
  btn.dispatchEvent(new Event('click'));
  btn.dispatchEvent(new Event('click'));
  record('dom-event-dispatch', clicks === 3 && out.textContent === '3 clicks', 'clicks=' + clicks);

  // 6. HTML5 <canvas> 2D via Cairo
  var canvasOk = false;
  var canvas = document.getElementById('demo-canvas');
  var ctx = canvas && canvas.getContext ? canvas.getContext('2d') : null;
  if (ctx) {
    var grad = ctx.createLinearGradient(0, 0, 440, 250);
    grad.addColorStop(0, '#0ea5e9');
    grad.addColorStop(1, '#8b5cf6');
    ctx.fillStyle = grad;
    ctx.fillRect(20, 20, 400, 90);
    ctx.fillStyle = '#22c55e';
    ctx.beginPath();
    ctx.arc(95, 180, 44, 0, Math.PI * 2);
    ctx.fill();
    ctx.fillStyle = '#f59e0b';
    ctx.fillRect(175, 140, 245, 80);
    ctx.fillStyle = '#ffffff';
    ctx.font = 'bold 22px sans-serif';
    ctx.fillText('WebCore Canvas 2D', 110, 72);
    ctx.fillStyle = '#0f172a';
    ctx.fillText('Xbox 360 Cairo', 210, 188);
    var px = ctx.getImageData(95, 180, 1, 1).data;
    canvasOk = px && px[1] > 150 && px[3] === 255;
    record('canvas-2d', canvasOk, 'rgba(' + px[0] + ',' + px[1] + ',' + px[2] + ',' + px[3] + ')');
  } else {
    record('canvas-2d', false, 'no-ctx');
  }

  // Render all assertion rows into #test-list
  var list = document.getElementById('test-list');
  list.innerHTML = '';
  var failed = 0;
  var summary = [];
  for (var i = 0; i < results.length; i++) {
    var r = results[i];
    if (!r.ok) failed++;
    summary.push(r.name + '=' + (r.ok ? 'PASS' : 'FAIL') + '(' + r.detail + ')');
    var row = document.createElement('div');
    row.className = 'row';
    row.innerHTML = '<span>' + r.name + ' (' + r.detail + ')</span><span class="' + (r.ok ? 'ok' : 'fail') + '">' + (r.ok ? 'PASS' : 'FAIL') + '</span>';
    list.appendChild(row);
  }
  return 'FAILURES=' + failed + '|' + summary.join(';');
})();
)JS";

void paintFrame(WebCore::LocalFrameView& frameView, void* argb32_pixels, int width, int height, int stride)
{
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

unsigned xc_webcore_run_stage5_dom_jsc(
    void* argb32_pixels,
    int width,
    int height,
    int stride,
    const void* ttf_bytes,
    unsigned ttf_size,
    xc_webcore_log_fn log)
{
    if (!argb32_pixels || width <= 0 || height <= 0 || stride < width * 4) {
        log("stage5-args pass=0\r\n");
        return 1;
    }
    if (!xc_jsc_initialize_icu(log)) {
        log("stage5-icu pass=0\r\n");
        return 1;
    }
    if (!xc_xbox_font_provider_init(ttf_bytes, ttf_size, log)) {
        log("stage5-font pass=0\r\n");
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
    std::get<WebCore::PageConfiguration::LocalMainFrameCreationParameters>(pageConfig.mainFrameCreationParameters).effectiveSandboxFlags = { };
    auto page = WebCore::Page::create(WTF::move(pageConfig));
    page->settings().setScriptEnabled(true);
    page->settings().setAcceleratedCompositingEnabled(false);
    page->settings().setStandardFontFamily("DejaVu Sans"_s);
    page->settings().setDefaultFontSize(18);

    RefPtr localMainFrame = page->localMainFrame();
    if (!localMainFrame) {
        log("stage5-main-frame pass=0\r\n");
        return 1;
    }
    localMainFrame->setView(WebCore::LocalFrameView::create(*localMainFrame));
    localMainFrame->init();

    RefPtr frameView = localMainFrame->view();
    if (!frameView) {
        log("stage5-frame-view pass=0\r\n");
        return 1;
    }
    frameView->setCanHaveScrollbars(false);
    frameView->resize(width, height);

    log("phase html-initial-load begin\r\n");
    RefPtr activeLoader = localMainFrame->loader().activeDocumentLoader();
    if (!activeLoader) {
        log("stage5-doc-loader pass=0\r\n");
        return 1;
    }
    activeLoader->writer().setMIMEType("text/html"_s);
    activeLoader->writer().begin(URL("about:blank"_s));
    activeLoader->writer().addData(WebCore::SharedBuffer::create(std::span {
        reinterpret_cast<const uint8_t*>(kInitialHtml), sizeof(kInitialHtml) - 1
    }));
    activeLoader->writer().end();

    if (RefPtr doc = localMainFrame->document())
        doc->updateLayoutIgnorePendingStylesheets();
    frameView->updateLayoutAndStyleIfNeededRecursive();

    // Paint Frame 1 (BEFORE JS DOM mutation) and snapshot a copy
    log("phase paint-before-mutation begin\r\n");
    paintFrame(*frameView, argb32_pixels, width, height, stride);
    std::vector<uint8_t> beforePixels(static_cast<size_t>(stride) * static_cast<size_t>(height));
    std::memcpy(beforePixels.data(), argb32_pixels, beforePixels.size());

    // Run live Stage 5 JS DOM/CSS/Event/Canvas mutation via ScriptController
    log("phase js-dom-mutation begin\r\n");
    unsigned failures = 0;
    WebCore::ScriptSourceCode source(
        String::fromUTF8(kStage5MutationScript),
        JSC::SourceTaintedOrigin::Untainted,
        URL("about:blank"_s));
    auto evalResult = localMainFrame->script().evaluateInWorld(source, WebCore::mainThreadNormalWorldSingleton());
    if (!evalResult) {
        log("js-eval pass=0 exception=1\r\n");
        ++failures;
    } else {
        auto* globalObj = localMainFrame->script().globalObject(WebCore::mainThreadNormalWorldSingleton());
        String resultStr = globalObj ? evalResult.value().toWTFString(globalObj) : String();
        CString utf8 = resultStr.utf8();
        char line[1024];
        ::_snprintf(line, sizeof(line) - 1, "js-results %s\r\n", utf8.data());
        line[sizeof(line) - 1] = '\0';
        log(line);
        if (!resultStr.startsWith("FAILURES=0|"_s))
            ++failures;
    }

    // Re-layout and repaint Frame 2 (AFTER JS DOM mutation)
    log("phase paint-after-mutation begin\r\n");
    if (RefPtr doc = localMainFrame->document())
        doc->updateLayoutIgnorePendingStylesheets();
    frameView->updateLayoutAndStyleIfNeededRecursive();
    paintFrame(*frameView, argb32_pixels, width, height, stride);

    // Count exact pixel delta between BEFORE and AFTER JS mutation
    unsigned changedPixels = 0;
    const uint8_t* afterBytes = static_cast<const uint8_t*>(argb32_pixels);
    for (int y = 0; y < height; ++y) {
        const uint32_t* r1 = reinterpret_cast<const uint32_t*>(beforePixels.data() + static_cast<size_t>(y) * static_cast<size_t>(stride));
        const uint32_t* r2 = reinterpret_cast<const uint32_t*>(afterBytes + static_cast<size_t>(y) * static_cast<size_t>(stride));
        for (int x = 0; x < width; ++x) {
            if (r1[x] != r2[x])
                ++changedPixels;
        }
    }
    bool deltaOk = changedPixels > 50000;
    if (!deltaOk)
        ++failures;
    char dline[192];
    ::_snprintf(dline, sizeof(dline) - 1, "repaint-pixel-delta changed_pixels=%u pass=%d\r\n", changedPixels, deltaOk ? 1 : 0);
    dline[sizeof(dline) - 1] = '\0';
    log(dline);

    // Keep Page alive while main thread presents the rendered framebuffer
    static WebCore::Page* s_keptPage = nullptr;
    s_keptPage = &page.leakRef();
    (void)s_keptPage;

    activeLoader = nullptr;
    frameView = nullptr;
    localMainFrame = nullptr;
    log("phase stage5-return ok\r\n");
    return failures;
}
