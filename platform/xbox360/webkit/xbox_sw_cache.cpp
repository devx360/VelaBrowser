#include "config.h"
#include "xbox_sw_cache.h"
#include "../runtime/xbox_sqlite_vfs.h"

#include <JavaScriptCore/JSContextRef.h>
#include <JavaScriptCore/JSObjectRef.h>
#include <JavaScriptCore/JSStringRef.h>
#include <JavaScriptCore/JSValueRef.h>
#include <sqlite3.h>
#include <cstring>
#include <string>

namespace {

static const char kCacheDbPath[] = "game:\\vela-cache.db";
static sqlite3* g_cacheDb = nullptr;

static sqlite3* ensureCacheDb()
{
    if (g_cacheDb) return g_cacheDb;
    xc_sqlite_register_xbox_vfs();
    if (sqlite3_open_v2(kCacheDbPath, &g_cacheDb, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, "xbox360") != SQLITE_OK) {
        if (g_cacheDb) { sqlite3_close(g_cacheDb); g_cacheDb = nullptr; }
        return nullptr;
    }
    sqlite3_exec(g_cacheDb, "PRAGMA journal_mode=TRUNCATE; PRAGMA synchronous=NORMAL; PRAGMA temp_store=MEMORY; PRAGMA cache_size=-1024;", nullptr, nullptr, nullptr);
    sqlite3_exec(g_cacheDb,
        "CREATE TABLE IF NOT EXISTS cache_names (name TEXT PRIMARY KEY);"
        "CREATE TABLE IF NOT EXISTS cache_entries (cache_name TEXT NOT NULL, url TEXT NOT NULL, status INTEGER NOT NULL, headers TEXT NOT NULL, body TEXT NOT NULL, PRIMARY KEY(cache_name, url));"
        "CREATE INDEX IF NOT EXISTS idx_cache_url ON cache_entries(url);",
        nullptr, nullptr, nullptr);
    return g_cacheDb;
}

static std::string jsStr(JSContextRef ctx, JSValueRef v)
{
    JSStringRef s = JSValueToStringCopy(ctx, v, nullptr);
    if (!s) return { };
    size_t cap = JSStringGetMaximumUTF8CStringSize(s);
    std::string out(cap, '\0');
    size_t n = JSStringGetUTF8CString(s, out.data(), cap);
    JSStringRelease(s);
    if (n > 0 && out[n - 1] == '\0') out.resize(n - 1);
    else out.resize(n);
    return out;
}

static JSValueRef makeJsStr(JSContextRef ctx, const std::string& s)
{
    JSStringRef js = JSStringCreateWithUTF8CString(s.c_str());
    JSValueRef v = JSValueMakeString(ctx, js);
    JSStringRelease(js);
    return v;
}

static JSValueRef cbCacheOpen(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t argc, const JSValueRef argv[], JSValueRef*)
{
    if (argc < 1) return JSValueMakeBoolean(ctx, false);
    sqlite3* db = ensureCacheDb();
    if (!db) return JSValueMakeBoolean(ctx, false);
    auto n = jsStr(ctx, argv[0]);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db, "INSERT OR IGNORE INTO cache_names(name) VALUES(?);", -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, n.c_str(), static_cast<int>(n.size()), SQLITE_TRANSIENT);
        sqlite3_step(st);
        sqlite3_finalize(st);
    }
    return JSValueMakeBoolean(ctx, true);
}

static JSValueRef cbCachePut(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t argc, const JSValueRef argv[], JSValueRef*)
{
    if (argc < 5) return JSValueMakeBoolean(ctx, false);
    sqlite3* db = ensureCacheDb();
    if (!db) return JSValueMakeBoolean(ctx, false);
    auto cn = jsStr(ctx, argv[0]);
    auto url = jsStr(ctx, argv[1]);
    int status = static_cast<int>(JSValueToNumber(ctx, argv[2], nullptr));
    auto hdrs = jsStr(ctx, argv[3]);
    auto body = jsStr(ctx, argv[4]);
    sqlite3_stmt* st = nullptr;
    bool ok = false;
    if (sqlite3_prepare_v2(db, "INSERT OR REPLACE INTO cache_entries(cache_name,url,status,headers,body) VALUES(?,?,?,?,?);", -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, cn.c_str(), static_cast<int>(cn.size()), SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 2, url.c_str(), static_cast<int>(url.size()), SQLITE_TRANSIENT);
        sqlite3_bind_int(st, 3, status);
        sqlite3_bind_text(st, 4, hdrs.c_str(), static_cast<int>(hdrs.size()), SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 5, body.c_str(), static_cast<int>(body.size()), SQLITE_TRANSIENT);
        ok = (sqlite3_step(st) == SQLITE_DONE);
        sqlite3_finalize(st);
    }
    return JSValueMakeBoolean(ctx, ok);
}

static JSValueRef cbCacheGet(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t argc, const JSValueRef argv[], JSValueRef*)
{
    if (argc < 2) return JSValueMakeNull(ctx);
    sqlite3* db = ensureCacheDb();
    if (!db) return JSValueMakeNull(ctx);
    auto cn = jsStr(ctx, argv[0]);
    auto url = jsStr(ctx, argv[1]);
    sqlite3_stmt* st = nullptr;
    const char* sql = cn.empty()
        ? "SELECT status, headers, body, url FROM cache_entries WHERE url=? LIMIT 1;"
        : "SELECT status, headers, body, url FROM cache_entries WHERE cache_name=? AND url=? LIMIT 1;";
    JSValueRef res = JSValueMakeNull(ctx);
    if (sqlite3_prepare_v2(db, sql, -1, &st, nullptr) == SQLITE_OK) {
        if (cn.empty()) {
            sqlite3_bind_text(st, 1, url.c_str(), static_cast<int>(url.size()), SQLITE_TRANSIENT);
        } else {
            sqlite3_bind_text(st, 1, cn.c_str(), static_cast<int>(cn.size()), SQLITE_TRANSIENT);
            sqlite3_bind_text(st, 2, url.c_str(), static_cast<int>(url.size()), SQLITE_TRANSIENT);
        }
        if (sqlite3_step(st) == SQLITE_ROW) {
            JSObjectRef obj = JSObjectMake(ctx, nullptr, nullptr);
            int status = sqlite3_column_int(st, 0);
            const char* h = reinterpret_cast<const char*>(sqlite3_column_text(st, 1));
            const char* b = reinterpret_cast<const char*>(sqlite3_column_text(st, 2));
            const char* u = reinterpret_cast<const char*>(sqlite3_column_text(st, 3));
            JSStringRef ks = JSStringCreateWithUTF8CString("status");
            JSStringRef kh = JSStringCreateWithUTF8CString("headers");
            JSStringRef kb = JSStringCreateWithUTF8CString("body");
            JSStringRef ku = JSStringCreateWithUTF8CString("url");
            JSObjectSetProperty(ctx, obj, ks, JSValueMakeNumber(ctx, status), kJSPropertyAttributeNone, nullptr);
            JSObjectSetProperty(ctx, obj, kh, makeJsStr(ctx, h ? h : "{}"), kJSPropertyAttributeNone, nullptr);
            JSObjectSetProperty(ctx, obj, kb, makeJsStr(ctx, b ? b : ""), kJSPropertyAttributeNone, nullptr);
            JSObjectSetProperty(ctx, obj, ku, makeJsStr(ctx, u ? u : ""), kJSPropertyAttributeNone, nullptr);
            JSStringRelease(ks); JSStringRelease(kh); JSStringRelease(kb); JSStringRelease(ku);
            res = obj;
        }
        sqlite3_finalize(st);
    }
    return res;
}

static JSValueRef cbCacheDel(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t argc, const JSValueRef argv[], JSValueRef*)
{
    if (argc < 1) return JSValueMakeBoolean(ctx, false);
    sqlite3* db = ensureCacheDb();
    if (!db) return JSValueMakeBoolean(ctx, false);
    auto cn = jsStr(ctx, argv[0]);
    sqlite3_stmt* st = nullptr;
    if (argc >= 2 && !JSValueIsNull(ctx, argv[1]) && !JSValueIsUndefined(ctx, argv[1])) {
        auto url = jsStr(ctx, argv[1]);
        if (sqlite3_prepare_v2(db, "DELETE FROM cache_entries WHERE cache_name=? AND url=?;", -1, &st, nullptr) == SQLITE_OK) {
            sqlite3_bind_text(st, 1, cn.c_str(), static_cast<int>(cn.size()), SQLITE_TRANSIENT);
            sqlite3_bind_text(st, 2, url.c_str(), static_cast<int>(url.size()), SQLITE_TRANSIENT);
            sqlite3_step(st);
            sqlite3_finalize(st);
            return JSValueMakeBoolean(ctx, sqlite3_changes(db) > 0);
        }
        return JSValueMakeBoolean(ctx, false);
    }
    if (sqlite3_prepare_v2(db, "DELETE FROM cache_entries WHERE cache_name=?;", -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, cn.c_str(), static_cast<int>(cn.size()), SQLITE_TRANSIENT);
        sqlite3_step(st);
        sqlite3_finalize(st);
    }
    if (sqlite3_prepare_v2(db, "DELETE FROM cache_names WHERE name=?;", -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, cn.c_str(), static_cast<int>(cn.size()), SQLITE_TRANSIENT);
        sqlite3_step(st);
        sqlite3_finalize(st);
        return JSValueMakeBoolean(ctx, sqlite3_changes(db) > 0);
    }
    return JSValueMakeBoolean(ctx, false);
}

static JSValueRef cbCacheKeys(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t argc, const JSValueRef argv[], JSValueRef*)
{
    JSObjectRef arr = JSObjectMakeArray(ctx, 0, nullptr, nullptr);
    sqlite3* db = ensureCacheDb();
    if (!db) return arr;
    sqlite3_stmt* st = nullptr;
    unsigned idx = 0;
    if (argc >= 1 && !JSValueIsNull(ctx, argv[0]) && !JSValueIsUndefined(ctx, argv[0])) {
        auto cn = jsStr(ctx, argv[0]);
        if (sqlite3_prepare_v2(db, "SELECT url FROM cache_entries WHERE cache_name=?;", -1, &st, nullptr) == SQLITE_OK) {
            sqlite3_bind_text(st, 1, cn.c_str(), static_cast<int>(cn.size()), SQLITE_TRANSIENT);
            while (sqlite3_step(st) == SQLITE_ROW) {
                const char* u = reinterpret_cast<const char*>(sqlite3_column_text(st, 0));
                JSObjectSetPropertyAtIndex(ctx, arr, idx++, makeJsStr(ctx, u ? u : ""), nullptr);
            }
            sqlite3_finalize(st);
        }
    } else {
        if (sqlite3_prepare_v2(db, "SELECT name FROM cache_names;", -1, &st, nullptr) == SQLITE_OK) {
            while (sqlite3_step(st) == SQLITE_ROW) {
                const char* n = reinterpret_cast<const char*>(sqlite3_column_text(st, 0));
                JSObjectSetPropertyAtIndex(ctx, arr, idx++, makeJsStr(ctx, n ? n : ""), nullptr);
            }
            sqlite3_finalize(st);
        }
    }
    return arr;
}

static void bindFn(JSContextRef ctx, JSObjectRef global, const char* name, JSObjectCallAsFunctionCallback cb)
{
    JSStringRef nm = JSStringCreateWithUTF8CString(name);
    JSObjectRef fn = JSObjectMakeFunctionWithCallback(ctx, nm, cb);
    JSObjectSetProperty(ctx, global, nm, fn, kJSPropertyAttributeNone, nullptr);
    JSStringRelease(nm);
}

static const char kSwCacheJs[] = R"JS(
(function(){
  if (window.__xcSwCacheInstalled) return;
  window.__xcSwCacheInstalled = true;

  function normUrl(req) {
    var u = (typeof req === 'string') ? req : (req && req.url ? req.url : String(req));
    try { return new URL(u, location.href).href; } catch(e) { return u; }
  }
  function makeResp(rec) {
    if (!rec) return undefined;
    var hdrs = {};
    try { hdrs = JSON.parse(rec.headers || '{}'); } catch(e) {}
    return new Response(rec.body || '', { status: rec.status || 200, headers: hdrs });
  }
  function makeCache(name) {
    return {
      put: function(req, resp) {
        var u = normUrl(req);
        var hdrs = {};
        if (resp && resp.headers && resp.headers.forEach) {
          resp.headers.forEach(function(v, k){ hdrs[k] = v; });
        }
        var status = (resp && resp.status) ? resp.status : 200;
        var p = (resp && resp.clone) ? resp.clone().text() : Promise.resolve(String(resp || ''));
        return p.then(function(body){
          __xcCachePut(name, u, status, JSON.stringify(hdrs), body);
        });
      },
      match: function(req) {
        return Promise.resolve(makeResp(__xcCacheGet(name, normUrl(req))));
      },
      matchAll: function(req) {
        if (req) {
          var r = makeResp(__xcCacheGet(name, normUrl(req)));
          return Promise.resolve(r ? [r] : []);
        }
        var ks = __xcCacheKeys(name);
        return Promise.resolve(ks.map(function(u){ return makeResp(__xcCacheGet(name, u)); }).filter(Boolean));
      },
      add: function(req) {
        var self = this;
        return fetch(req).then(function(resp){ return self.put(req, resp); });
      },
      addAll: function(list) {
        var self = this;
        return Promise.all(list.map(function(r){ return self.add(r); }));
      },
      delete: function(req) { return Promise.resolve(!!__xcCacheDel(name, normUrl(req))); },
      keys: function() { return Promise.resolve(__xcCacheKeys(name).map(function(u){ return new Request(u); })); }
    };
  }

  var cacheStorage = {
    open: function(name) {
      var n = String(name);
      __xcCacheOpen(n);
      return Promise.resolve(makeCache(n));
    },
    has: function(name) {
      return Promise.resolve(__xcCacheKeys().indexOf(String(name)) >= 0);
    },
    keys: function() { return Promise.resolve(__xcCacheKeys()); },
    delete: function(name) { return Promise.resolve(!!__xcCacheDel(String(name), null)); },
    match: function(req, opts) {
      var cn = (opts && opts.cacheName) ? String(opts.cacheName) : '';
      return Promise.resolve(makeResp(__xcCacheGet(cn, normUrl(req))));
    }
  };
  try { Object.defineProperty(window, 'caches', { value: cacheStorage, configurable: true, writable: true }); }
  catch(e) { window.caches = cacheStorage; }

  // ServiceWorkerContainer + Registration + real lifecycle & fetch interception
  var regs = [];
  var swListeners = {};
  var swContainer = {
    controller: null,
    onmessage: null,
    addEventListener: function(t, fn) { if (!swListeners[t]) swListeners[t] = []; swListeners[t].push(fn); },
    removeEventListener: function(t, fn) { var l = swListeners[t]; if (l) { var i = l.indexOf(fn); if (i >= 0) l.splice(i, 1); } },
    startMessages: function() {},
    getRegistration: function(scope) {
      if (!regs.length) return Promise.resolve(undefined);
      if (!scope) return Promise.resolve(regs[0]);
      var s = normUrl(scope);
      for (var i = 0; i < regs.length; i++) if (s.indexOf(regs[i].scope) === 0) return Promise.resolve(regs[i]);
      return Promise.resolve(undefined);
    },
    getRegistrations: function() { return Promise.resolve(regs.slice()); },
    register: function(scriptURL, opts) {
      var url = normUrl(scriptURL);
      var scope = (opts && opts.scope) ? normUrl(opts.scope) : normUrl('./');
      var workerHandlers = {};
      var workerSelf = {
        caches: cacheStorage,
        skipWaiting: function(){ return Promise.resolve(); },
        clients: {
          claim: function(){ return Promise.resolve(); },
          matchAll: function(){ return Promise.resolve([{ postMessage: function(d){
            var ev = { data: d, source: sw };
            if (typeof swContainer.onmessage === 'function') swContainer.onmessage(ev);
            var ls = swListeners['message'] || [];
            for (var i=0; i<ls.length; i++) ls[i](ev);
          }}]); }
        },
        addEventListener: function(t, fn) { if (!workerHandlers[t]) workerHandlers[t] = []; workerHandlers[t].push(fn); }
      };
      var sw = {
        scriptURL: url,
        state: 'installing',
        postMessage: function(msg) {
          var ls = workerHandlers['message'] || [];
          var ev = { data: msg, source: { postMessage: function(reply){
            var rev = { data: reply, source: sw };
            if (typeof swContainer.onmessage === 'function') swContainer.onmessage(rev);
            var cl = swListeners['message'] || [];
            for (var i=0; i<cl.length; i++) cl[i](rev);
          }}};
          Promise.resolve().then(function(){ for (var i=0; i<ls.length; i++) ls[i](ev); });
        }
      };
      var reg = {
        scope: scope,
        installing: sw,
        waiting: null,
        active: null,
        update: function(){ return Promise.resolve(reg); },
        unregister: function(){
          var idx = regs.indexOf(reg); if (idx >= 0) regs.splice(idx, 1);
          if (swContainer.controller === sw) swContainer.controller = null;
          return Promise.resolve(true);
        }
      };
      function runCode(code) {
        try {
          var fn = new Function('self', 'caches', code);
          fn.call(workerSelf, workerSelf, cacheStorage);
        } catch(e) {}
        var waitPromises = [];
        var waitEv = function(type){ return { type: type, waitUntil: function(p){ waitPromises.push(Promise.resolve(p)); } }; };
        (workerHandlers['install'] || []).forEach(function(h){ h(waitEv('install')); });
        return Promise.all(waitPromises).then(function(){
          sw.state = 'activated';
          reg.installing = null;
          reg.active = sw;
          swContainer.controller = sw;
          var actP = [];
          (workerHandlers['activate'] || []).forEach(function(h){ h({ type: 'activate', waitUntil: function(p){ actP.push(Promise.resolve(p)); } }); });
          return Promise.all(actP).then(function(){
            regs.push(reg);
            if (readyResolve) readyResolve(reg);
            return reg;
          });
        });
      }
      if (url.indexOf('blob:') === 0 || url.indexOf('data:') === 0 || url.indexOf('http') === 0) {
        return fetch(url).then(function(r){ return r.text(); }).then(runCode, function(){ return runCode(''); });
      }
      return runCode('');
    }
  };
  var readyResolve = null;
  swContainer.ready = new Promise(function(res){ readyResolve = res; });
  try { Object.defineProperty(navigator, 'serviceWorker', { value: swContainer, configurable: true, writable: true }); }
  catch(e) { navigator.serviceWorker = swContainer; }
})();
)JS";

} // namespace

void xc_install_sw_and_cache_bindings(JSGlobalContextRef ctx, JSObjectRef global)
{
    bindFn(ctx, global, "__xcCacheOpen", cbCacheOpen);
    bindFn(ctx, global, "__xcCachePut", cbCachePut);
    bindFn(ctx, global, "__xcCacheGet", cbCacheGet);
    bindFn(ctx, global, "__xcCacheDel", cbCacheDel);
    bindFn(ctx, global, "__xcCacheKeys", cbCacheKeys);
    JSStringRef s = JSStringCreateWithUTF8CString(kSwCacheJs);
    JSEvaluateScript(ctx, s, nullptr, nullptr, 0, nullptr);
    JSStringRelease(s);
}

extern "C" void xc_cache_storage_clear_all(void)
{
    if (sqlite3* db = ensureCacheDb()) {
        sqlite3_exec(db, "DELETE FROM cache_entries; DELETE FROM cache_names;", nullptr, nullptr, nullptr);
    }
}
