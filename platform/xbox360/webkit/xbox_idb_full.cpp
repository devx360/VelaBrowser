#include "config.h"
#include "xbox_idb_full.h"
#include "../runtime/xbox_sqlite_vfs.h"

#include <JavaScriptCore/JSContextRef.h>
#include <JavaScriptCore/JSObjectRef.h>
#include <JavaScriptCore/JSStringRef.h>
#include <JavaScriptCore/JSValueRef.h>
#include <sqlite3.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

static char g_idbFullPath[256] = "game:\\vela-idb.db";
static sqlite3* g_idbFull = nullptr;

extern "C" void xc_idb_set_path(const char* path)
{
    if (!path || !*path) return;
    if (std::strcmp(g_idbFullPath, path) == 0) return;
    if (g_idbFull) {
        sqlite3_close(g_idbFull);
        g_idbFull = nullptr;
    }
    std::snprintf(g_idbFullPath, sizeof(g_idbFullPath), "%s", path);
}

static sqlite3* ensureIdbFull()
{
    if (g_idbFull) return g_idbFull;
    xc_sqlite_register_xbox_vfs();
    if (sqlite3_open_v2(g_idbFullPath, &g_idbFull, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, "xbox360") != SQLITE_OK) {
        if (g_idbFull) { sqlite3_close(g_idbFull); g_idbFull = nullptr; }
        return nullptr;
    }
    sqlite3_exec(g_idbFull, "PRAGMA journal_mode=TRUNCATE; PRAGMA synchronous=NORMAL; PRAGMA temp_store=MEMORY; PRAGMA cache_size=-1024;", nullptr, nullptr, nullptr);
    sqlite3_exec(g_idbFull,
        "CREATE TABLE IF NOT EXISTS idb_meta (db TEXT PRIMARY KEY, version INTEGER NOT NULL, schema_json TEXT NOT NULL);"
        "CREATE TABLE IF NOT EXISTS idb_records (db TEXT NOT NULL, store TEXT NOT NULL, k TEXT NOT NULL, k_sort TEXT NOT NULL, v TEXT NOT NULL, PRIMARY KEY(db, store, k));"
        "CREATE INDEX IF NOT EXISTS idx_idb_sort ON idb_records(db, store, k_sort);",
        nullptr, nullptr, nullptr);
    return g_idbFull;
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

static JSValueRef cbMetaGet(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t argc, const JSValueRef argv[], JSValueRef*)
{
    if (argc < 1) return JSValueMakeNull(ctx);
    sqlite3* db = ensureIdbFull();
    if (!db) return JSValueMakeNull(ctx);
    auto name = jsStr(ctx, argv[0]);
    sqlite3_stmt* st = nullptr;
    JSValueRef res = JSValueMakeNull(ctx);
    if (sqlite3_prepare_v2(db, "SELECT version, schema_json FROM idb_meta WHERE db=?;", -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, name.c_str(), static_cast<int>(name.size()), SQLITE_TRANSIENT);
        if (sqlite3_step(st) == SQLITE_ROW) {
            int ver = sqlite3_column_int(st, 0);
            const char* sj = reinterpret_cast<const char*>(sqlite3_column_text(st, 1));
            char hdr[32];
            ::_snprintf(hdr, sizeof(hdr), "%d|", ver);
            res = makeJsStr(ctx, std::string(hdr) + (sj ? sj : "{}"));
        }
        sqlite3_finalize(st);
    }
    return res;
}

static JSValueRef cbMetaSet(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t argc, const JSValueRef argv[], JSValueRef*)
{
    if (argc < 3) return JSValueMakeBoolean(ctx, false);
    sqlite3* db = ensureIdbFull();
    if (!db) return JSValueMakeBoolean(ctx, false);
    auto name = jsStr(ctx, argv[0]);
    int ver = static_cast<int>(JSValueToNumber(ctx, argv[1], nullptr));
    auto sj = jsStr(ctx, argv[2]);
    sqlite3_stmt* st = nullptr;
    bool ok = false;
    if (sqlite3_prepare_v2(db, "INSERT OR REPLACE INTO idb_meta(db,version,schema_json) VALUES(?,?,?);", -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, name.c_str(), static_cast<int>(name.size()), SQLITE_TRANSIENT);
        sqlite3_bind_int(st, 2, ver);
        sqlite3_bind_text(st, 3, sj.c_str(), static_cast<int>(sj.size()), SQLITE_TRANSIENT);
        ok = (sqlite3_step(st) == SQLITE_DONE);
        sqlite3_finalize(st);
    }
    return JSValueMakeBoolean(ctx, ok);
}

static JSValueRef cbDbDelete(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t argc, const JSValueRef argv[], JSValueRef*)
{
    if (argc < 1) return JSValueMakeBoolean(ctx, false);
    sqlite3* db = ensureIdbFull();
    if (!db) return JSValueMakeBoolean(ctx, false);
    auto name = jsStr(ctx, argv[0]);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db, "DELETE FROM idb_records WHERE db=?;", -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, name.c_str(), static_cast<int>(name.size()), SQLITE_TRANSIENT);
        sqlite3_step(st);
        sqlite3_finalize(st);
    }
    if (sqlite3_prepare_v2(db, "DELETE FROM idb_meta WHERE db=?;", -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, name.c_str(), static_cast<int>(name.size()), SQLITE_TRANSIENT);
        sqlite3_step(st);
        sqlite3_finalize(st);
    }
    return JSValueMakeBoolean(ctx, true);
}

static JSValueRef cbDbList(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t, const JSValueRef[], JSValueRef*)
{
    sqlite3* db = ensureIdbFull();
    JSObjectRef arr = JSObjectMakeArray(ctx, 0, nullptr, nullptr);
    if (!db) return arr;
    sqlite3_stmt* st = nullptr;
    unsigned idx = 0;
    if (sqlite3_prepare_v2(db, "SELECT db, version FROM idb_meta;", -1, &st, nullptr) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW) {
            const char* n = reinterpret_cast<const char*>(sqlite3_column_text(st, 0));
            int v = sqlite3_column_int(st, 1);
            JSObjectRef item = JSObjectMake(ctx, nullptr, nullptr);
            JSStringRef kn = JSStringCreateWithUTF8CString("name");
            JSStringRef kv = JSStringCreateWithUTF8CString("version");
            JSObjectSetProperty(ctx, item, kn, makeJsStr(ctx, n ? n : ""), kJSPropertyAttributeNone, nullptr);
            JSObjectSetProperty(ctx, item, kv, JSValueMakeNumber(ctx, v), kJSPropertyAttributeNone, nullptr);
            JSStringRelease(kn);
            JSStringRelease(kv);
            JSObjectSetPropertyAtIndex(ctx, arr, idx++, item, nullptr);
        }
        sqlite3_finalize(st);
    }
    return arr;
}

static JSValueRef cbRecPut(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t argc, const JSValueRef argv[], JSValueRef*)
{
    if (argc < 5) return JSValueMakeBoolean(ctx, false);
    sqlite3* db = ensureIdbFull();
    if (!db) return JSValueMakeBoolean(ctx, false);
    auto d = jsStr(ctx, argv[0]);
    auto s = jsStr(ctx, argv[1]);
    auto k = jsStr(ctx, argv[2]);
    auto ks = jsStr(ctx, argv[3]);
    auto v = jsStr(ctx, argv[4]);
    sqlite3_stmt* st = nullptr;
    bool ok = false;
    if (sqlite3_prepare_v2(db, "INSERT OR REPLACE INTO idb_records(db,store,k,k_sort,v) VALUES(?,?,?,?,?);", -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, d.c_str(), static_cast<int>(d.size()), SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 2, s.c_str(), static_cast<int>(s.size()), SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 3, k.c_str(), static_cast<int>(k.size()), SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 4, ks.c_str(), static_cast<int>(ks.size()), SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 5, v.c_str(), static_cast<int>(v.size()), SQLITE_TRANSIENT);
        ok = (sqlite3_step(st) == SQLITE_DONE);
        sqlite3_finalize(st);
    }
    return JSValueMakeBoolean(ctx, ok);
}

static JSValueRef cbRecDel(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t argc, const JSValueRef argv[], JSValueRef*)
{
    if (argc < 3) return JSValueMakeBoolean(ctx, false);
    sqlite3* db = ensureIdbFull();
    if (!db) return JSValueMakeBoolean(ctx, false);
    auto d = jsStr(ctx, argv[0]);
    auto s = jsStr(ctx, argv[1]);
    auto k = jsStr(ctx, argv[2]);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db, "DELETE FROM idb_records WHERE db=? AND store=? AND k=?;", -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, d.c_str(), static_cast<int>(d.size()), SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 2, s.c_str(), static_cast<int>(s.size()), SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 3, k.c_str(), static_cast<int>(k.size()), SQLITE_TRANSIENT);
        sqlite3_step(st);
        sqlite3_finalize(st);
    }
    return JSValueMakeBoolean(ctx, true);
}

static JSValueRef cbRecClear(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t argc, const JSValueRef argv[], JSValueRef*)
{
    if (argc < 2) return JSValueMakeBoolean(ctx, false);
    sqlite3* db = ensureIdbFull();
    if (!db) return JSValueMakeBoolean(ctx, false);
    auto d = jsStr(ctx, argv[0]);
    auto s = jsStr(ctx, argv[1]);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db, "DELETE FROM idb_records WHERE db=? AND store=?;", -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, d.c_str(), static_cast<int>(d.size()), SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 2, s.c_str(), static_cast<int>(s.size()), SQLITE_TRANSIENT);
        sqlite3_step(st);
        sqlite3_finalize(st);
    }
    return JSValueMakeBoolean(ctx, true);
}

static JSValueRef cbRecAll(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t argc, const JSValueRef argv[], JSValueRef*)
{
    JSObjectRef arr = JSObjectMakeArray(ctx, 0, nullptr, nullptr);
    if (argc < 2) return arr;
    sqlite3* db = ensureIdbFull();
    if (!db) return arr;
    auto d = jsStr(ctx, argv[0]);
    auto s = jsStr(ctx, argv[1]);
    sqlite3_stmt* st = nullptr;
    unsigned idx = 0;
    if (sqlite3_prepare_v2(db, "SELECT k, v FROM idb_records WHERE db=? AND store=? ORDER BY k_sort ASC;", -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, d.c_str(), static_cast<int>(d.size()), SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 2, s.c_str(), static_cast<int>(s.size()), SQLITE_TRANSIENT);
        while (sqlite3_step(st) == SQLITE_ROW) {
            const char* k = reinterpret_cast<const char*>(sqlite3_column_text(st, 0));
            const char* v = reinterpret_cast<const char*>(sqlite3_column_text(st, 1));
            JSObjectRef pair = JSObjectMakeArray(ctx, 0, nullptr, nullptr);
            JSObjectSetPropertyAtIndex(ctx, pair, 0, makeJsStr(ctx, k ? k : ""), nullptr);
            JSObjectSetPropertyAtIndex(ctx, pair, 1, makeJsStr(ctx, v ? v : ""), nullptr);
            JSObjectSetPropertyAtIndex(ctx, arr, idx++, pair, nullptr);
        }
        sqlite3_finalize(st);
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

static const char kIdbFullJs[] = R"JS(
(function(){
  if (window.__xcIdbFullInstalled) return;
  window.__xcIdbFullInstalled = true;

  // Structured clone serializer supporting Objects, Arrays, Date, RegExp, Map, Set, ArrayBuffer, TypedArrays, NaN, Infinity, undefined
  function serVal(v) {
    if (v === undefined) return { __t: 'undef' };
    if (v === null || typeof v === 'boolean' || typeof v === 'string') return v;
    if (typeof v === 'number') {
      if (isNaN(v)) return { __t: 'nan' };
      if (v === Infinity) return { __t: 'inf' };
      if (v === -Infinity) return { __t: 'ninf' };
      return v;
    }
    if (v instanceof Date) return { __t: 'date', v: v.getTime() };
    if (v instanceof RegExp) return { __t: 're', s: v.source, f: v.flags };
    if (v instanceof ArrayBuffer) return { __t: 'ab', b: Array.from(new Uint8Array(v)) };
    if (ArrayBuffer.isView(v)) return { __t: 'ta', c: v.constructor.name, b: Array.from(new Uint8Array(v.buffer, v.byteOffset, v.byteLength)) };
    if (v instanceof Map) { var a=[]; v.forEach(function(val,k){ a.push([serVal(k), serVal(val)]); }); return { __t: 'map', v: a }; }
    if (v instanceof Set) { var a=[]; v.forEach(function(val){ a.push(serVal(val)); }); return { __t: 'set', v: a }; }
    if (Array.isArray(v)) return v.map(serVal);
    if (typeof v === 'object') {
      var o = {};
      var ks = Object.keys(v);
      for (var i = 0; i < ks.length; i++) o[ks[i]] = serVal(v[ks[i]]);
      return o;
    }
    return null;
  }
  function deserVal(v) {
    if (v === null || typeof v !== 'object') return v;
    if (Array.isArray(v)) return v.map(deserVal);
    if (v.__t === 'undef') return undefined;
    if (v.__t === 'nan') return NaN;
    if (v.__t === 'inf') return Infinity;
    if (v.__t === 'ninf') return -Infinity;
    if (v.__t === 'date') return new Date(v.v);
    if (v.__t === 're') return new RegExp(v.s, v.f);
    if (v.__t === 'ab') return new Uint8Array(v.b).buffer;
    if (v.__t === 'ta') {
      var u8 = new Uint8Array(v.b);
      var C = window[v.c] || Uint8Array;
      return new C(u8.buffer);
    }
    if (v.__t === 'map') { var m = new Map(); for (var i=0;i<v.v.length;i++) m.set(deserVal(v.v[i][0]), deserVal(v.v[i][1])); return m; }
    if (v.__t === 'set') { var s = new Set(); for (var i=0;i<v.v.length;i++) s.add(deserVal(v.v[i])); return s; }
    var o = {};
    var ks = Object.keys(v);
    for (var i = 0; i < ks.length; i++) o[ks[i]] = deserVal(v[ks[i]]);
    return o;
  }
  function encodeVal(v){ return JSON.stringify(serVal(v)); }
  function decodeVal(s){ try { return deserVal(JSON.parse(s)); } catch(e){ return undefined; } }

  // W3C IndexedDB Key ordering: number < Date < string < binary < Array
  function keyTypeRank(k) {
    if (typeof k === 'number') return 1;
    if (k instanceof Date) return 2;
    if (typeof k === 'string') return 3;
    if (ArrayBuffer.isView(k) || k instanceof ArrayBuffer) return 4;
    if (Array.isArray(k)) return 5;
    return 6;
  }
  function cmpKeys(a, b) {
    var ra = keyTypeRank(a), rb = keyTypeRank(b);
    if (ra !== rb) return ra < rb ? -1 : 1;
    if (ra === 1) return a < b ? -1 : (a > b ? 1 : 0);
    if (ra === 2) { var ta=a.getTime(), tb=b.getTime(); return ta < tb ? -1 : (ta > tb ? 1 : 0); }
    if (ra === 3) return a < b ? -1 : (a > b ? 1 : 0);
    if (ra === 5) {
      var m = Math.min(a.length, b.length);
      for (var i = 0; i < m; i++) { var c = cmpKeys(a[i], b[i]); if (c !== 0) return c; }
      return a.length - b.length;
    }
    return 0;
  }
  function sortKeyStr(k) {
    var r = keyTypeRank(k);
    if (r === 1) {
      var neg = k < 0 ? '0' : '1';
      var n = Math.abs(k);
      var s = n.toFixed(6).padStart(22, '0');
      return '1:' + neg + ':' + s;
    }
    if (r === 2) return '2:' + String(k.getTime()).padStart(20, '0');
    if (r === 3) return '3:' + k;
    return String(r) + ':' + encodeVal(k);
  }

  function IDBKeyRange(lower, upper, lowerOpen, upperOpen) {
    this.lower = lower;
    this.upper = upper;
    this.lowerOpen = !!lowerOpen;
    this.upperOpen = !!upperOpen;
  }
  IDBKeyRange.only = function(v){ return new IDBKeyRange(v, v, false, false); };
  IDBKeyRange.lowerBound = function(l, o){ return new IDBKeyRange(l, undefined, !!o, true); };
  IDBKeyRange.upperBound = function(u, o){ return new IDBKeyRange(undefined, u, true, !!o); };
  IDBKeyRange.bound = function(l, u, lo, uo){ return new IDBKeyRange(l, u, !!lo, !!uo); };
  IDBKeyRange.prototype.includes = function(k) {
    if (this.lower !== undefined) {
      var cl = cmpKeys(k, this.lower);
      if (cl < 0 || (cl === 0 && this.lowerOpen)) return false;
    }
    if (this.upper !== undefined) {
      var cu = cmpKeys(k, this.upper);
      if (cu > 0 || (cu === 0 && this.upperOpen)) return false;
    }
    return true;
  };
  window.IDBKeyRange = IDBKeyRange;

  function makeEventTarget(obj) {
    obj._listeners = {};
    obj.addEventListener = function(t, fn) {
      if (!this._listeners[t]) this._listeners[t] = [];
      this._listeners[t].push(fn);
    };
    obj.removeEventListener = function(t, fn) {
      var l = this._listeners[t]; if (!l) return;
      var i = l.indexOf(fn); if (i >= 0) l.splice(i, 1);
    };
    obj.dispatchEvent = function(ev) {
      var h = this['on' + ev.type];
      if (typeof h === 'function') h.call(this, ev);
      var l = this._listeners[ev.type];
      if (l) for (var i = 0; i < l.length; i++) l[i].call(this, ev);
      return true;
    };
    return obj;
  }

  function makeDomStringList(arr) {
    var list = arr.slice();
    list.contains = function(s){ return list.indexOf(s) >= 0; };
    list.item = function(i){ return list[i] || null; };
    return list;
  }

  function extractKeyPath(obj, kp) {
    if (Array.isArray(kp)) return kp.map(function(p){ return extractKeyPath(obj, p); });
    if (typeof kp !== 'string' || !kp) return undefined;
    var parts = kp.split('.');
    var cur = obj;
    for (var i = 0; i < parts.length; i++) {
      if (cur == null || typeof cur !== 'object') return undefined;
      cur = cur[parts[i]];
    }
    return cur;
  }
  function setKeyPath(obj, kp, val) {
    if (typeof kp !== 'string' || !kp || obj == null || typeof obj !== 'object') return;
    var parts = kp.split('.');
    var cur = obj;
    for (var i = 0; i < parts.length - 1; i++) {
      if (!cur[parts[i]] || typeof cur[parts[i]] !== 'object') cur[parts[i]] = {};
      cur = cur[parts[i]];
    }
    cur[parts[parts.length - 1]] = val;
  }

  function matchQuery(k, q) {
    if (q === undefined || q === null) return true;
    if (q instanceof IDBKeyRange) return q.includes(k);
    return cmpKeys(k, q) === 0;
  }

  function fireReq(req, ok, result, err) {
    req.readyState = 'done';
    req.result = result;
    req.error = err || null;
    Promise.resolve().then(function(){
      req.dispatchEvent({ type: ok ? 'success' : 'error', target: req, currentTarget: req });
    });
  }

  function makeStoreObj(db, storeName, tx) {
    var schema = db._schema.stores[storeName];
    function loadAllRows() {
      var raw = __xcIdbRecAll(db.name, storeName);
      var rows = [];
      for (var i = 0; i < raw.length; i++) {
        rows.push({ key: decodeVal(raw[i][0]), rawKey: raw[i][0], value: decodeVal(raw[i][1]) });
      }
      rows.sort(function(a, b){ return cmpKeys(a.key, b.key); });
      return rows;
    }

    function openCursorInternal(entries, direction, keyOnly, storeRef) {
      var req = makeEventTarget({ readyState: 'pending', result: null, error: null, source: storeRef, transaction: tx });
      var dir = direction || 'next';
      var list = entries.slice();
      if (dir === 'prev' || dir === 'prevunique') list.reverse();
      if (dir === 'nextunique' || dir === 'prevunique') {
        var uniq = [];
        for (var i = 0; i < list.length; i++) {
          if (uniq.length === 0 || cmpKeys(uniq[uniq.length - 1].key, list[i].key) !== 0) uniq.push(list[i]);
        }
        list = uniq;
      }
      var idx = 0;
      function emit() {
        if (idx >= list.length) {
          fireReq(req, true, null);
          return;
        }
        var cur = list[idx];
        var cursor = {
          source: storeRef,
          direction: dir,
          key: cur.key,
          primaryKey: cur.primaryKey !== undefined ? cur.primaryKey : cur.key,
          continue: function(nextKey) {
            idx++;
            if (nextKey !== undefined) {
              while (idx < list.length) {
                var c = cmpKeys(list[idx].key, nextKey);
                if ((dir.indexOf('prev') === 0 ? c <= 0 : c >= 0)) break;
                idx++;
              }
            }
            emit();
          },
          advance: function(count) { idx += (count|0); emit(); },
          update: function(val) { return storeObj.put(val, cursor.primaryKey); },
          delete: function() { return storeObj.delete(cursor.primaryKey); }
        };
        if (!keyOnly) cursor.value = cur.value;
        fireReq(req, true, cursor);
      }
      emit();
      return req;
    }

    var storeObj = {
      name: storeName,
      keyPath: schema.keyPath !== undefined ? schema.keyPath : null,
      autoIncrement: !!schema.autoIncrement,
      transaction: tx,
      get indexNames() { return makeDomStringList(Object.keys(schema.indexes || {})); },
      createIndex: function(name, keyPath, opts) {
        if (!schema.indexes) schema.indexes = {};
        schema.indexes[name] = { keyPath: keyPath, unique: !!(opts && opts.unique), multiEntry: !!(opts && opts.multiEntry) };
        db._saveMeta();
        return this.index(name);
      },
      deleteIndex: function(name) {
        if (schema.indexes) delete schema.indexes[name];
        db._saveMeta();
      },
      index: function(indexName) {
        var idxDef = schema.indexes && schema.indexes[indexName];
        if (!idxDef) throw new Error('Index not found: ' + indexName);
        function buildIndexRows() {
          var rows = loadAllRows();
          var out = [];
          for (var i = 0; i < rows.length; i++) {
            var ik = extractKeyPath(rows[i].value, idxDef.keyPath);
            if (ik === undefined) continue;
            if (idxDef.multiEntry && Array.isArray(ik)) {
              for (var j = 0; j < ik.length; j++) out.push({ key: ik[j], primaryKey: rows[i].key, value: rows[i].value });
            } else {
              out.push({ key: ik, primaryKey: rows[i].key, value: rows[i].value });
            }
          }
          out.sort(function(a, b){ var c = cmpKeys(a.key, b.key); return c !== 0 ? c : cmpKeys(a.primaryKey, b.primaryKey); });
          return out;
        }
        var idxObj = {
          name: indexName,
          objectStore: storeObj,
          keyPath: idxDef.keyPath,
          unique: idxDef.unique,
          multiEntry: idxDef.multiEntry,
          get: function(q) {
            var req = makeEventTarget({ readyState: 'pending', result: undefined, error: null, source: idxObj, transaction: tx });
            var rows = buildIndexRows();
            var found = undefined;
            for (var i = 0; i < rows.length; i++) if (matchQuery(rows[i].key, q)) { found = rows[i].value; break; }
            fireReq(req, true, found);
            return req;
          },
          getKey: function(q) {
            var req = makeEventTarget({ readyState: 'pending', result: undefined, error: null, source: idxObj, transaction: tx });
            var rows = buildIndexRows();
            var found = undefined;
            for (var i = 0; i < rows.length; i++) if (matchQuery(rows[i].key, q)) { found = rows[i].primaryKey; break; }
            fireReq(req, true, found);
            return req;
          },
          getAll: function(q, count) {
            var req = makeEventTarget({ readyState: 'pending', result: [], error: null, source: idxObj, transaction: tx });
            var rows = buildIndexRows().filter(function(r){ return matchQuery(r.key, q); }).map(function(r){ return r.value; });
            if (count !== undefined && count > 0) rows = rows.slice(0, count);
            fireReq(req, true, rows);
            return req;
          },
          getAllKeys: function(q, count) {
            var req = makeEventTarget({ readyState: 'pending', result: [], error: null, source: idxObj, transaction: tx });
            var rows = buildIndexRows().filter(function(r){ return matchQuery(r.key, q); }).map(function(r){ return r.primaryKey; });
            if (count !== undefined && count > 0) rows = rows.slice(0, count);
            fireReq(req, true, rows);
            return req;
          },
          count: function(q) {
            var req = makeEventTarget({ readyState: 'pending', result: 0, error: null, source: idxObj, transaction: tx });
            var c = buildIndexRows().filter(function(r){ return matchQuery(r.key, q); }).length;
            fireReq(req, true, c);
            return req;
          },
          openCursor: function(q, dir) {
            var rows = buildIndexRows().filter(function(r){ return matchQuery(r.key, q); });
            return openCursorInternal(rows, dir, false, idxObj);
          },
          openKeyCursor: function(q, dir) {
            var rows = buildIndexRows().filter(function(r){ return matchQuery(r.key, q); });
            return openCursorInternal(rows, dir, true, idxObj);
          }
        };
        return idxObj;
      },
      _putInternal: function(val, key, noOverwrite) {
        var req = makeEventTarget({ readyState: 'pending', result: undefined, error: null, source: storeObj, transaction: tx });
        var cloned = deserVal(serVal(val));
        var k = key;
        if (k === undefined && schema.keyPath) k = extractKeyPath(cloned, schema.keyPath);
        if (k === undefined && schema.autoIncrement) {
          schema.nextAuto = (schema.nextAuto || 1);
          k = schema.nextAuto++;
          if (schema.keyPath) setKeyPath(cloned, schema.keyPath, k);
          db._saveMeta();
        }
        if (k === undefined) { fireReq(req, false, undefined, new Error('DataError: missing key')); return req; }
        var rk = encodeVal(k);
        if (noOverwrite) {
          var existing = loadAllRows();
          for (var i = 0; i < existing.length; i++) {
            if (existing[i].rawKey === rk) {
              fireReq(req, false, undefined, new Error('ConstraintError: key exists'));
              return req;
            }
          }
        }
        // Check unique indexes
        var idxs = schema.indexes || {};
        var idxNames = Object.keys(idxs);
        if (idxNames.length > 0) {
          var allRows = loadAllRows();
          for (var ii = 0; ii < idxNames.length; ii++) {
            var idf = idxs[idxNames[ii]];
            if (!idf.unique) continue;
            var newIk = extractKeyPath(cloned, idf.keyPath);
            if (newIk === undefined) continue;
            for (var r = 0; r < allRows.length; r++) {
              if (allRows[r].rawKey === rk) continue;
              var oldIk = extractKeyPath(allRows[r].value, idf.keyPath);
              if (oldIk !== undefined && cmpKeys(oldIk, newIk) === 0) {
                fireReq(req, false, undefined, new Error('ConstraintError: unique index violation'));
                return req;
              }
            }
          }
        }
        var ok = __xcIdbRecPut(db.name, storeName, rk, sortKeyStr(k), encodeVal(cloned));
        fireReq(req, ok, k, ok ? null : new Error('UnknownError'));
        return req;
      },
      put: function(val, key) { return this._putInternal(val, key, false); },
      add: function(val, key) { return this._putInternal(val, key, true); },
      get: function(q) {
        var req = makeEventTarget({ readyState: 'pending', result: undefined, error: null, source: storeObj, transaction: tx });
        var rows = loadAllRows();
        var found = undefined;
        for (var i = 0; i < rows.length; i++) if (matchQuery(rows[i].key, q)) { found = rows[i].value; break; }
        fireReq(req, true, found);
        return req;
      },
      getKey: function(q) {
        var req = makeEventTarget({ readyState: 'pending', result: undefined, error: null, source: storeObj, transaction: tx });
        var rows = loadAllRows();
        var found = undefined;
        for (var i = 0; i < rows.length; i++) if (matchQuery(rows[i].key, q)) { found = rows[i].key; break; }
        fireReq(req, true, found);
        return req;
      },
      getAll: function(q, count) {
        var req = makeEventTarget({ readyState: 'pending', result: [], error: null, source: storeObj, transaction: tx });
        var rows = loadAllRows().filter(function(r){ return matchQuery(r.key, q); }).map(function(r){ return r.value; });
        if (count !== undefined && count > 0) rows = rows.slice(0, count);
        fireReq(req, true, rows);
        return req;
      },
      getAllKeys: function(q, count) {
        var req = makeEventTarget({ readyState: 'pending', result: [], error: null, source: storeObj, transaction: tx });
        var rows = loadAllRows().filter(function(r){ return matchQuery(r.key, q); }).map(function(r){ return r.key; });
        if (count !== undefined && count > 0) rows = rows.slice(0, count);
        fireReq(req, true, rows);
        return req;
      },
      delete: function(q) {
        var req = makeEventTarget({ readyState: 'pending', result: undefined, error: null, source: storeObj, transaction: tx });
        var rows = loadAllRows();
        for (var i = 0; i < rows.length; i++) {
          if (matchQuery(rows[i].key, q)) __xcIdbRecDel(db.name, storeName, rows[i].rawKey);
        }
        fireReq(req, true, undefined);
        return req;
      },
      clear: function() {
        var req = makeEventTarget({ readyState: 'pending', result: undefined, error: null, source: storeObj, transaction: tx });
        __xcIdbRecClear(db.name, storeName);
        fireReq(req, true, undefined);
        return req;
      },
      count: function(q) {
        var req = makeEventTarget({ readyState: 'pending', result: 0, error: null, source: storeObj, transaction: tx });
        var c = loadAllRows().filter(function(r){ return matchQuery(r.key, q); }).length;
        fireReq(req, true, c);
        return req;
      },
      openCursor: function(q, dir) {
        var rows = loadAllRows().filter(function(r){ return matchQuery(r.key, q); });
        return openCursorInternal(rows, dir, false, storeObj);
      },
      openKeyCursor: function(q, dir) {
        var rows = loadAllRows().filter(function(r){ return matchQuery(r.key, q); });
        return openCursorInternal(rows, dir, true, storeObj);
      }
    };
    return storeObj;
  }

  function makeTx(db, storeNames, mode) {
    var names = Array.isArray(storeNames) ? storeNames : [String(storeNames)];
    var tx = makeEventTarget({
      db: db,
      mode: mode || 'readonly',
      objectStoreNames: makeDomStringList(names),
      error: null,
      objectStore: function(n) { return makeStoreObj(db, n, tx); },
      abort: function() { Promise.resolve().then(function(){ tx.dispatchEvent({ type: 'abort', target: tx }); }); },
      commit: function() { Promise.resolve().then(function(){ tx.dispatchEvent({ type: 'complete', target: tx }); }); }
    });
    Promise.resolve().then(function(){
      Promise.resolve().then(function(){
        tx.dispatchEvent({ type: 'complete', target: tx });
      });
    });
    return tx;
  }

  var idbFactory = {
    cmp: cmpKeys,
    databases: function() { return Promise.resolve(__xcIdbDbList()); },
    deleteDatabase: function(name) {
      var req = makeEventTarget({ readyState: 'pending', result: undefined, error: null });
      __xcIdbDbDelete(String(name));
      fireReq(req, true, undefined);
      return req;
    },
    open: function(name, version) {
      var dbName = String(name || 'default');
      var req = makeEventTarget({ readyState: 'pending', result: null, error: null, transaction: null });
      var metaRaw = __xcIdbMetaGet(dbName);
      var oldVer = 0;
      var schema = { stores: {} };
      if (metaRaw) {
        var sep = metaRaw.indexOf('|');
        oldVer = parseInt(metaRaw.slice(0, sep), 10) || 0;
        try { schema = JSON.parse(metaRaw.slice(sep + 1)) || { stores: {} }; } catch(e) { schema = { stores: {} }; }
        if (!schema.stores) schema.stores = {};
      }
      var newVer = version !== undefined ? (version|0) : (oldVer > 0 ? oldVer : 1);
      var db = makeEventTarget({
        name: dbName,
        version: newVer,
        _schema: schema,
        _saveMeta: function() { __xcIdbMetaSet(dbName, this.version, JSON.stringify(this._schema)); },
        get objectStoreNames() { return makeDomStringList(Object.keys(this._schema.stores)); },
        createObjectStore: function(storeName, opts) {
          var sName = String(storeName);
          this._schema.stores[sName] = {
            keyPath: (opts && opts.keyPath !== undefined) ? opts.keyPath : null,
            autoIncrement: !!(opts && opts.autoIncrement),
            nextAuto: 1,
            indexes: {}
          };
          this._saveMeta();
          return makeStoreObj(this, sName, req.transaction);
        },
        deleteObjectStore: function(storeName) {
          delete this._schema.stores[String(storeName)];
          __xcIdbRecClear(dbName, String(storeName));
          this._saveMeta();
        },
        transaction: function(stores, mode) { return makeTx(this, stores, mode); },
        close: function() {}
      });
      req.result = db;
      Promise.resolve().then(function(){
        if (newVer > oldVer) {
          req.transaction = makeTx(db, Object.keys(db._schema.stores), 'versionchange');
          db._saveMeta();
          req.dispatchEvent({ type: 'upgradeneeded', target: req, oldVersion: oldVer, newVersion: newVer });
          req.transaction = null;
        }
        req.readyState = 'done';
        req.dispatchEvent({ type: 'success', target: req });
      });
      return req;
    }
  };

  try { Object.defineProperty(window, 'indexedDB', { value: idbFactory, configurable: true, writable: true }); }
  catch(e) { window.indexedDB = idbFactory; }
})();
)JS";

} // namespace

void xc_install_full_indexeddb(JSGlobalContextRef ctx, JSObjectRef global)
{
    bindFn(ctx, global, "__xcIdbMetaGet", cbMetaGet);
    bindFn(ctx, global, "__xcIdbMetaSet", cbMetaSet);
    bindFn(ctx, global, "__xcIdbDbDelete", cbDbDelete);
    bindFn(ctx, global, "__xcIdbDbList", cbDbList);
    bindFn(ctx, global, "__xcIdbRecPut", cbRecPut);
    bindFn(ctx, global, "__xcIdbRecDel", cbRecDel);
    bindFn(ctx, global, "__xcIdbRecClear", cbRecClear);
    bindFn(ctx, global, "__xcIdbRecAll", cbRecAll);
    JSStringRef s = JSStringCreateWithUTF8CString(kIdbFullJs);
    JSEvaluateScript(ctx, s, nullptr, nullptr, 0, nullptr);
    JSStringRelease(s);
}

extern "C" void xc_idb_full_clear_all(void)
{
    if (sqlite3* db = ensureIdbFull()) {
        sqlite3_exec(db, "DELETE FROM idb_records; DELETE FROM idb_meta;", nullptr, nullptr, nullptr);
    }
}
