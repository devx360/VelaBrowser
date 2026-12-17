#include "config.h"
#include "xbox_web_apis_bridge.h"
#include "webcore_browser_bridge.h"
#include "xbox_wasm_bridge.h"
#include "xbox_idb_full.h"
#include "xbox_media_mse_bridge.h"
#include "xbox_sw_cache.h"
#include "xbox_webrtc.h"
#include "../gpu/xbox_webgl_3d.h"
#include "../gpu/xbox_d3d9_webgl.h"

#include <JavaScriptCore/APICast.h>
#include <JavaScriptCore/JSContextRef.h>
#include <JavaScriptCore/JSObjectRef.h>
#include <JavaScriptCore/JSStringRef.h>
#include <JavaScriptCore/JSValueRef.h>
#include <WebCore/DOMWrapperWorld.h>
#include <WebCore/LocalFrame.h>
#include <WebCore/ScriptController.h>
#include <WebCore/ScriptSourceCode.h>
#include <wtf/URL.h>
#include <wtf/text/WTFString.h>
#include <cstdio>
#include <cstring>
#include <string>

namespace {

static std::string jsValToStdString(JSContextRef ctx, JSValueRef val)
{
    JSStringRef s = JSValueToStringCopy(ctx, val, nullptr);
    if (!s) return { };
    size_t cap = JSStringGetMaximumUTF8CStringSize(s);
    std::string out(cap, '\0');
    size_t n = JSStringGetUTF8CString(s, out.data(), cap);
    JSStringRelease(s);
    if (n > 0 && out[n - 1] == '\0') out.resize(n - 1);
    else out.resize(n);
    return out;
}

static JSValueRef cbSubmitForm(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t argc, const JSValueRef argv[], JSValueRef*)
{
    if (argc >= 2) {
        auto m = jsValToStdString(ctx, argv[0]);
        auto u = jsValToStdString(ctx, argv[1]);
        auto b = (argc >= 3) ? jsValToStdString(ctx, argv[2]) : std::string();
        xc_queue_form_navigation(m.c_str(), u.c_str(), b.c_str());
    }
    return JSValueMakeUndefined(ctx);
}

static JSValueRef cbDiagLog(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t argc, const JSValueRef argv[], JSValueRef*)
{
    if (argc >= 1) {
        auto s = jsValToStdString(ctx, argv[0]);
        if (!s.empty()) {
            char buf[384];
            ::_snprintf(buf, sizeof(buf) - 1, "%s\r\n", s.c_str());
            buf[sizeof(buf) - 1] = 0;
            xc_diag_log(buf);
        }
    }
    return JSValueMakeUndefined(ctx);
}

static JSValueRef cbClipSet(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t argc, const JSValueRef argv[], JSValueRef*)
{
    if (argc >= 1) {
        auto s = jsValToStdString(ctx, argv[0]);
        xc_clipboard_set(s.c_str());
    }
    return JSValueMakeUndefined(ctx);
}

static JSValueRef cbClipGet(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t, const JSValueRef[], JSValueRef*)
{
    char buf[2048] = { 0 };
    xc_clipboard_get(buf, sizeof(buf));
    JSStringRef js = JSStringCreateWithUTF8CString(buf);
    JSValueRef res = JSValueMakeString(ctx, js);
    JSStringRelease(js);
    return res;
}

static JSValueRef cbGamepadJson(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t, const JSValueRef[], JSValueRef*)
{
    int conn = 0; unsigned btns = 0; float lx = 0, ly = 0, rx = 0, ry = 0;
    xc_gamepad_read(&conn, &btns, &lx, &ly, &rx, &ry);
    char buf[256];
    ::_snprintf(buf, sizeof(buf) - 1, "{\"connected\":%s,\"buttons\":%u,\"axes\":[%.3f,%.3f,%.3f,%.3f]}",
        conn ? "true" : "false", btns, lx, ly, rx, ry);
    buf[sizeof(buf) - 1] = 0;
    JSStringRef js = JSStringCreateWithUTF8CString(buf);
    JSValueRef res = JSValueMakeString(ctx, js);
    JSStringRelease(js);
    return res;
}

static void bindNativeFn(JSContextRef ctx, JSObjectRef global, const char* name, JSObjectCallAsFunctionCallback cb)
{
    JSStringRef nm = JSStringCreateWithUTF8CString(name);
    JSObjectRef fn = JSObjectMakeFunctionWithCallback(ctx, nm, cb);
    JSObjectSetProperty(ctx, global, nm, fn, kJSPropertyAttributeNone, nullptr);
    JSStringRelease(nm);
}

static const char kClipGamepadJs[] = R"JS(
(function(){
  if (window.__xcClipPadInstalled) return;
  window.__xcClipPadInstalled = true;

  var clipObj = {
    writeText: function(txt) { __xcClipSet(String(txt || '')); return Promise.resolve(); },
    readText: function() { return Promise.resolve(__xcClipGet()); }
  };
  try { Object.defineProperty(navigator, 'clipboard', { value: clipObj, configurable: true, writable: true }); }
  catch(e) { navigator.clipboard = clipObj; }

  navigator.getGamepads = function() {
    var st = JSON.parse(__xcGamepadJson());
    var btns = [];
    for (var i = 0; i < 16; i++) {
      var p = !!(st.buttons & (1 << i));
      btns.push({ pressed: p, touched: p, value: p ? 1.0 : 0.0 });
    }
    return [{
      id: 'Xbox 360 Controller (XInput)',
      index: 0,
      connected: st.connected,
      mapping: 'standard',
      axes: st.axes,
      buttons: btns,
      timestamp: performance.now()
    }];
  };
})();
)JS";

} // namespace

void xc_install_xbox_web_apis(WebCore::LocalFrame& frame)
{
    auto* go = frame.script().globalObject(WebCore::mainThreadNormalWorldSingleton());
    if (!go)
        return;
    JSGlobalContextRef ctx = toGlobalRef(go);
    JSObjectRef global = JSContextGetGlobalObject(ctx);

    // 1. Clipboard + Live XInput Gamepad + JS error diagnostic logger + <form> GET/POST submit bridge
    bindNativeFn(ctx, global, "__xcDiagLog", cbDiagLog);
    bindNativeFn(ctx, global, "__xcSubmitForm", cbSubmitForm);
    bindNativeFn(ctx, global, "__xcClipSet", cbClipSet);
    bindNativeFn(ctx, global, "__xcClipGet", cbClipGet);
    bindNativeFn(ctx, global, "__xcGamepadJson", cbGamepadJson);
    static JSStringRef s_clipJs = nullptr;
    if (!s_clipJs)
        s_clipJs = JSStringCreateWithUTF8CString(kClipGamepadJs);
    JSEvaluateScript(ctx, s_clipJs, nullptr, nullptr, 0, nullptr);
    static const char kJsDiagHook[] = R"JS(
(function(){
  if (window.__xcJsDiagInstalled) return;
  window.__xcJsDiagInstalled = true;
  // Polyfill window.sessionStorage if missing (prevents Reddit ReferenceError + stack overflow)
  try {
    if (typeof window.getComputedStyle === 'function') {
      var origGCS = window.getComputedStyle;
      window.getComputedStyle = function(el, pseudo) {
        var cs = origGCS.call(window, el, pseudo);
        if (cs && typeof cs.fontSize !== 'string') {
          try {
            var fs = (typeof cs.getPropertyValue === 'function' ? cs.getPropertyValue('font-size') : '') || '10px';
            Object.defineProperty(cs, 'fontSize', { value: fs, configurable: true });
          } catch(e) {}
        }
        return cs;
      };
    }
  } catch(e) {}
  try {
    if (typeof window.sessionStorage === 'undefined' || !window.sessionStorage) {
      var _ss = Object.create(null);
      var _ssApi = {
        getItem: function(k) { k = String(k); return Object.prototype.hasOwnProperty.call(_ss, k) ? _ss[k] : null; },
        setItem: function(k, v) { _ss[String(k)] = String(v); },
        removeItem: function(k) { delete _ss[String(k)]; },
        clear: function() { _ss = Object.create(null); },
        key: function(i) { var ks = Object.keys(_ss); return (i >= 0 && i < ks.length) ? ks[i] : null; },
        get length() { return Object.keys(_ss).length; }
      };
      Object.defineProperty(window, 'sessionStorage', { value: _ssApi, configurable: true, writable: true });
    }
  } catch(e) {}
  var cnt = 0;
  function emit(tag, msg) {
    if (++cnt > 40) return;
    try { __xcDiagLog(tag + ' ' + String(msg).slice(0, 260)); } catch(e){}
  }
  window.addEventListener('error', function(ev){
    var st = (ev && ev.error && ev.error.stack) ? (' | ' + String(ev.error.stack).replace(/\s+/g,' ').slice(0,140)) : '';
    emit('JS_ERR', (ev && ev.message ? ev.message : String(ev)) + ' @' + (ev && ev.filename ? ev.filename.slice(-40) : '') + ':' + (ev && ev.lineno ? ev.lineno : 0) + st);
  });
  window.addEventListener('unhandledrejection', function(ev){
    var r = ev && ev.reason;
    var st = (r && r.stack) ? (' | ' + String(r.stack).replace(/\s+/g,' ').slice(0,140)) : '';
    emit('JS_REJ', (r ? String(r) : 'unknown') + st);
  });
  if (typeof console !== 'undefined' && console.error) {
    var origErr = console.error;
    console.error = function() {
      var parts = [];
      for (var i = 0; i < arguments.length && i < 3; i++) parts.push(String(arguments[i]));
      emit('JS_CON_ERR', parts.join(' '));
      return origErr.apply(console, arguments);
    };
  }
  // Provide Chrome 131 navigator.userAgentData so YouTube/Google/Reddit feature checks succeed
  try {
    if (typeof navigator !== 'undefined' && !navigator.userAgentData) {
      var isMob = /Mobile|Android/i.test(navigator.userAgent || '');
      var uad = {
        brands: [
          { brand: 'Chromium', version: '131' },
          { brand: 'Google Chrome', version: '131' },
          { brand: 'Not_A Brand', version: '24' }
        ],
        mobile: isMob,
        platform: isMob ? 'Android' : 'Windows',
        getHighEntropyValues: function() {
          return Promise.resolve({
            brands: uad.brands, mobile: uad.mobile, platform: uad.platform,
            platformVersion: isMob ? '14.0.0' : '15.0.0', architecture: isMob ? 'arm' : 'x86',
            bitness: '64', model: isMob ? 'Pixel 8' : '', uaFullVersion: '131.0.0.0',
            fullVersionList: uad.brands
          });
        }
      };
      Object.defineProperty(navigator, 'userAgentData', { value: uad, configurable: true });
    }
    // Keep standard Web API polyfills only (no navigator own-property spoofing or fake window.chrome that triggers Google BotGuard)
    if (typeof window.requestIdleCallback !== 'function') {
      window.requestIdleCallback = function(cb){ var t0 = Date.now(); return setTimeout(function(){ cb({ didTimeout: false, timeRemaining: function(){ return Math.max(0, 50 - (Date.now() - t0)); } }); }, 1); };
      window.cancelIdleCallback = function(id){ clearTimeout(id); };
    }
    if (typeof URL !== 'undefined' && typeof URL.canParse !== 'function') {
      URL.canParse = function(u, base){ try { new URL(u, base); return true; } catch(e) { return false; } };
    }
  } catch(e) {}
  // YouTube-specific deep diagnostic probe (only activates on youtube.com)
  try {
    if (location && location.hostname && location.hostname.indexOf('youtube') >= 0) {
      if (typeof console !== 'undefined' && console.warn) {
        var origWarn = console.warn, wcnt = 0;
        console.warn = function() {
          if (++wcnt <= 6) {
            var p = []; for (var i = 0; i < arguments.length && i < 2; i++) p.push(String(arguments[i]));
            emit('YT_WARN', p.join(' '));
          }
          return origWarn.apply(console, arguments);
        };
      }
      function ytSnap(tag) {
        try {
          var ce = (typeof customElements !== 'undefined');
          var ceApp = ce && !!(customElements.get('ytd-app') || customElements.get('ytm-app'));
          var ceItem = ce && !!(customElements.get('ytd-rich-item-renderer') || customElements.get('ytm-rich-item-renderer'));
          var nApp = document.querySelectorAll('ytd-app,ytm-app').length;
          var nItem = document.querySelectorAll('ytd-rich-item-renderer,ytm-rich-item-renderer,ytd-video-renderer,ytm-video-with-context-renderer').length;
          var imgs = document.querySelectorAll('img');
          var imgOk = 0; for (var i = 0; i < imgs.length; i++) if (imgs[i].complete && imgs[i].naturalWidth > 0) imgOk++;
          var skel = document.getElementById('home-page-skeleton');
          var skelVis = skel ? (getComputedStyle(skel).display !== 'none') : false;
          emit('YT_DIAG', tag + ' ua=' + (navigator.userAgent ? navigator.userAgent.length : 0) +
               ' initData=' + (!!window.ytInitialData?1:0) +
               ' ce=' + (ce?1:0) + '(app=' + (ceApp?1:0) + ',item=' + (ceItem?1:0) + ')' +
               ' dom(app=' + nApp + ',items=' + nItem + ',img=' + imgOk + '/' + imgs.length + ')' +
               ' skel=' + (skelVis?1:0));
        } catch(e) { emit('YT_DIAG', tag + ' err=' + String(e)); }
      }
      document.addEventListener('DOMContentLoaded', function(){
        setTimeout(function(){ ytSnap('t3s'); }, 3000);
        setTimeout(function(){ ytSnap('t7s'); }, 7000);
      });
    }
  } catch(e) {}
  // Intercept HTML <form> GET/POST submissions (Reddit splash, DuckDuckGo, Google, Wikipedia search)
  function serializeAndSubmit(form) {
    if (!form) return;
    var method = (form.getAttribute('method') || 'GET').toUpperCase();
    var rawAction = form.getAttribute('action') || location.href;
    var actionUrl = rawAction;
    try { actionUrl = new URL(rawAction, location.href).href; } catch(e) {}
    var pairs = [];
    var els = form.elements || form.querySelectorAll('input,textarea,select');
    for (var i = 0; i < els.length; i++) {
      var el = els[i];
      if (!el.name || el.disabled) continue;
      var tp = (el.type || '').toLowerCase();
      if ((tp === 'checkbox' || tp === 'radio') && !el.checked) continue;
      if (tp === 'submit' || tp === 'button' || tp === 'reset' || tp === 'file') continue;
      pairs.push(encodeURIComponent(el.name) + '=' + encodeURIComponent(el.value || ''));
    }
    __xcSubmitForm(method, actionUrl, pairs.join('&'));
  }
  if (typeof HTMLFormElement !== 'undefined' && HTMLFormElement.prototype) {
    HTMLFormElement.prototype.submit = function() { serializeAndSubmit(this); };
    HTMLFormElement.prototype.requestSubmit = function() {
      var ev = new Event('submit', { bubbles: true, cancelable: true });
      if (this.dispatchEvent(ev)) serializeAndSubmit(this);
    };
  }
  document.addEventListener('submit', function(ev) {
    if (ev && !ev.defaultPrevented && ev.target) {
      ev.preventDefault();
      serializeAndSubmit(ev.target);
    }
  }, false);
})();
)JS";
    static JSStringRef s_diagJs = nullptr;
    if (!s_diagJs)
        s_diagJs = JSStringCreateWithUTF8CString(kJsDiagHook);
    JSEvaluateScript(ctx, s_diagJs, nullptr, nullptr, 0, nullptr);

    // 2. Real Full-Spec SQLite3-VFS IndexedDB (IDBKeyRange, IDBIndex, IDBCursor, structured clone)
    xc_install_full_indexeddb(ctx, global);

    // 3. Real wasm3 WebAssembly 1.0 Interpreter & JS API
    xc_install_wasm_bindings(ctx, global);

    // 4. Real H.264/VP9/AAC/Opus/MP4/WebM + MSE MediaSource + <video>/<audio> + WebAudio DSP
    xc_install_media_mse_and_webaudio(ctx, global);

    // 5. Real 3D WebGL 1.0/2.0 Engine (GLSL parser, Z-buffer, textures, drawElements, readPixels)
    xc_install_webgl_3d_bindings(ctx, global);

    // 6. Real SQLite3 CacheStorage (window.caches) + ServiceWorkerContainer
    xc_install_sw_and_cache_bindings(ctx, global);

    // 7. Real BoringSSL DTLS WebRTC (RTCPeerConnection + RTCDataChannel + SDP + ICE)
    xc_install_webrtc_bindings(ctx, global);
}

extern "C" void xc_idb_clear_all(void)
{
    xc_idb_full_clear_all();
    xc_cache_storage_clear_all();
}
