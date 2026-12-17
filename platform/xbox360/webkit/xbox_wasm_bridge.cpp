#include "config.h"
#include "xbox_wasm_bridge.h"

#include <JavaScriptCore/JSContextRef.h>
#include <JavaScriptCore/JSObjectRef.h>
#include <JavaScriptCore/JSStringRef.h>
#include <JavaScriptCore/JSTypedArray.h>
#include <JavaScriptCore/JSValueRef.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

extern "C" {
#define M3_BIG_ENDIAN 1
#define M3_HAS_TAIL_CALL 0
#define d_m3HasWin32Host 0
#define d_m3HasPosixHost 0
#define d_m3HasFloat 1
#define d_m3HasWASI 0
#define d_m3LogOutput 0
#include "wasm3.h"
#include "m3_env.h"
}

namespace {

static std::string jsToStr(JSContextRef ctx, JSValueRef v)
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

static bool extractBytes(JSContextRef ctx, JSValueRef val, std::vector<uint8_t>& out)
{
    if (!val || !JSValueIsObject(ctx, val))
        return false;
    JSObjectRef obj = JSValueToObject(ctx, val, nullptr);
    if (!obj)
        return false;
    JSTypedArrayType t = JSValueGetTypedArrayType(ctx, val, nullptr);
    if (t == kJSTypedArrayTypeArrayBuffer) {
        size_t len = JSObjectGetArrayBufferByteLength(ctx, obj, nullptr);
        void* ptr = JSObjectGetArrayBufferBytesPtr(ctx, obj, nullptr);
        if (!ptr && len > 0) return false;
        out.assign(static_cast<const uint8_t*>(ptr), static_cast<const uint8_t*>(ptr) + len);
        return true;
    }
    if (t != kJSTypedArrayTypeNone) {
        size_t len = JSObjectGetTypedArrayByteLength(ctx, obj, nullptr);
        size_t off = JSObjectGetTypedArrayByteOffset(ctx, obj, nullptr);
        void* ptr = JSObjectGetTypedArrayBytesPtr(ctx, obj, nullptr);
        if (!ptr && len > 0) return false;
        const uint8_t* p = static_cast<const uint8_t*>(ptr) + off;
        out.assign(p, p + len);
        return true;
    }
    // Fallback: JS Array of numbers
    JSStringRef lenKey = JSStringCreateWithUTF8CString("length");
    JSValueRef lenVal = JSObjectGetProperty(ctx, obj, lenKey, nullptr);
    JSStringRelease(lenKey);
    if (!JSValueIsNumber(ctx, lenVal))
        return false;
    size_t len = static_cast<size_t>(JSValueToNumber(ctx, lenVal, nullptr));
    out.resize(len);
    for (size_t i = 0; i < len; ++i) {
        JSValueRef el = JSObjectGetPropertyAtIndex(ctx, obj, static_cast<unsigned>(i), nullptr);
        out[i] = static_cast<uint8_t>(static_cast<unsigned>(JSValueToNumber(ctx, el, nullptr)) & 0xFFu);
    }
    return true;
}

struct HostImportClosure {
    JSGlobalContextRef ctx;
    JSObjectRef jsFn;
    std::string sig;
};

struct WasmInstanceState {
    uint32_t id = 0;
    IM3Environment env = nullptr;
    IM3Runtime rt = nullptr;
    IM3Module mod = nullptr;
    std::vector<uint8_t> wasmBytes;
    std::vector<std::unique_ptr<HostImportClosure>> hostClosures;
    JSGlobalContextRef jsCtx = nullptr;
    JSObjectRef jsMemArrayBuf = nullptr;

    ~WasmInstanceState()
    {
        if (jsCtx && jsMemArrayBuf)
            JSValueUnprotect(jsCtx, jsMemArrayBuf);
        for (auto& c : hostClosures) {
            if (c && c->ctx && c->jsFn)
                JSValueUnprotect(c->ctx, c->jsFn);
        }
        if (rt) m3_FreeRuntime(rt);
        if (env) m3_FreeEnvironment(env);
    }
};

static uint32_t g_nextInstId = 1;
static std::vector<std::unique_ptr<WasmInstanceState>>* g_instances = nullptr;

static std::vector<std::unique_ptr<WasmInstanceState>>& wasmInstances()
{
    if (!g_instances) g_instances = new std::vector<std::unique_ptr<WasmInstanceState>>();
    return *g_instances;
}

static WasmInstanceState* findWasmInst(uint32_t id)
{
    for (auto& p : wasmInstances()) if (p && p->id == id) return p.get();
    return nullptr;
}

static void syncJsMemToWasm(WasmInstanceState* st)
{
    if (!st || !st->mod || !st->jsCtx || !st->jsMemArrayBuf) return;
    size_t wlen = 0;
    uint8_t* wptr = m3_GetMemory(st->mod, &wlen, 0);
    if (!wptr || !wlen) return;
    size_t jlen = JSObjectGetArrayBufferByteLength(st->jsCtx, st->jsMemArrayBuf, nullptr);
    void* jptr = JSObjectGetArrayBufferBytesPtr(st->jsCtx, st->jsMemArrayBuf, nullptr);
    if (!jptr || !jlen) return;
    size_t n = wlen < jlen ? wlen : jlen;
    std::memcpy(wptr, jptr, n);
}

static void syncWasmMemToJs(WasmInstanceState* st)
{
    if (!st || !st->mod || !st->jsCtx || !st->jsMemArrayBuf) return;
    size_t wlen = 0;
    uint8_t* wptr = m3_GetMemory(st->mod, &wlen, 0);
    if (!wptr || !wlen) return;
    size_t jlen = JSObjectGetArrayBufferByteLength(st->jsCtx, st->jsMemArrayBuf, nullptr);
    void* jptr = JSObjectGetArrayBufferBytesPtr(st->jsCtx, st->jsMemArrayBuf, nullptr);
    if (!jptr || !jlen) return;
    size_t n = wlen < jlen ? wlen : jlen;
    std::memcpy(jptr, wptr, n);
}

static const void* wasmHostTrampoline(IM3Runtime rt, IM3ImportContext ctx, uint64_t* sp, void*)
{
    auto* cl = static_cast<HostImportClosure*>(ctx->userdata);
    if (!cl || !cl->ctx || !cl->jsFn)
        return m3Err_none;

    // Sync wasm memory -> JS before calling JS host function
    auto* st = static_cast<WasmInstanceState*>(m3_GetUserData(rt));
    if (st) syncWasmMemToJs(st);

    IM3Function fn = ctx->function;
    uint32_t argc = fn ? m3_GetArgCount(fn) : 0;
    uint32_t retc = fn ? m3_GetRetCount(fn) : 0;
    uint64_t* argsSlot = sp + retc;

    std::vector<JSValueRef> jsArgs(argc);
    for (uint32_t i = 0; i < argc; ++i) {
        M3ValueType t = m3_GetArgType(fn, i);
        if (t == c_m3Type_i32) {
            int32_t v = 0;
            std::memcpy(&v, &argsSlot[i], sizeof(v));
            jsArgs[i] = JSValueMakeNumber(cl->ctx, static_cast<double>(v));
        } else if (t == c_m3Type_i64) {
            int64_t v = 0;
            std::memcpy(&v, &argsSlot[i], sizeof(v));
            jsArgs[i] = JSValueMakeNumber(cl->ctx, static_cast<double>(v));
        } else if (t == c_m3Type_f32) {
            float v = 0;
            std::memcpy(&v, &argsSlot[i], sizeof(v));
            jsArgs[i] = JSValueMakeNumber(cl->ctx, static_cast<double>(v));
        } else if (t == c_m3Type_f64) {
            double v = 0;
            std::memcpy(&v, &argsSlot[i], sizeof(v));
            jsArgs[i] = JSValueMakeNumber(cl->ctx, v);
        } else {
            jsArgs[i] = JSValueMakeUndefined(cl->ctx);
        }
    }

    JSValueRef exc = nullptr;
    JSValueRef res = JSObjectCallAsFunction(cl->ctx, cl->jsFn, nullptr, argc, argc ? jsArgs.data() : nullptr, &exc);
    if (st) syncJsMemToWasm(st);

    if (retc >= 1) {
        M3ValueType rtType = m3_GetRetType(fn, 0);
        double d = JSValueToNumber(cl->ctx, res, nullptr);
        sp[0] = 0;
        if (rtType == c_m3Type_i32) {
            int32_t v = static_cast<int32_t>(d);
            std::memcpy(&sp[0], &v, sizeof(v));
        } else if (rtType == c_m3Type_i64) {
            int64_t v = static_cast<int64_t>(d);
            std::memcpy(&sp[0], &v, sizeof(v));
        } else if (rtType == c_m3Type_f32) {
            float v = static_cast<float>(d);
            std::memcpy(&sp[0], &v, sizeof(v));
        } else if (rtType == c_m3Type_f64) {
            std::memcpy(&sp[0], &d, sizeof(d));
        }
    }
    return m3Err_none;
}

static char m3TypeChar(M3ValueType t)
{
    switch (t) {
    case c_m3Type_i32: return 'i';
    case c_m3Type_i64: return 'I';
    case c_m3Type_f32: return 'f';
    case c_m3Type_f64: return 'F';
    default: return 'i';
    }
}

static JSValueRef cbWasmValidate(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t argc, const JSValueRef argv[], JSValueRef*)
{
    if (argc < 1) return JSValueMakeBoolean(ctx, false);
    std::vector<uint8_t> bytes;
    if (!extractBytes(ctx, argv[0], bytes) || bytes.size() < 8)
        return JSValueMakeBoolean(ctx, false);
    if (bytes[0] != 0x00 || bytes[1] != 0x61 || bytes[2] != 0x73 || bytes[3] != 0x6D)
        return JSValueMakeBoolean(ctx, false);
    IM3Environment env = m3_NewEnvironment();
    if (!env) return JSValueMakeBoolean(ctx, false);
    IM3Module mod = nullptr;
    M3Result r = m3_ParseModule(env, &mod, bytes.data(), static_cast<uint32_t>(bytes.size()));
    bool ok = (r == m3Err_none && mod != nullptr);
    if (mod) m3_FreeModule(mod);
    m3_FreeEnvironment(env);
    return JSValueMakeBoolean(ctx, ok);
}

static JSValueRef cbWasmInstantiate(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t argc, const JSValueRef argv[], JSValueRef* exc)
{
    if (argc < 1) return JSValueMakeNull(ctx);
    std::vector<uint8_t> bytes;
    if (!extractBytes(ctx, argv[0], bytes) || bytes.size() < 8) {
        JSStringRef es = JSStringCreateWithUTF8CString("WebAssembly: invalid module bytes");
        if (exc) *exc = JSValueMakeString(ctx, es);
        JSStringRelease(es);
        return JSValueMakeNull(ctx);
    }

    auto st = std::make_unique<WasmInstanceState>();
    st->id = g_nextInstId++;
    st->wasmBytes = std::move(bytes);
    st->jsCtx = JSContextGetGlobalContext(ctx);
    st->env = m3_NewEnvironment();
    st->rt = m3_NewRuntime(st->env, 128 * 1024, st.get());
    M3Result r = m3_ParseModule(st->env, &st->mod, st->wasmBytes.data(), static_cast<uint32_t>(st->wasmBytes.size()));
    if (r || !st->mod) {
        JSStringRef es = JSStringCreateWithUTF8CString(r ? r : "wasm3 parse error");
        if (exc) *exc = JSValueMakeString(ctx, es);
        JSStringRelease(es);
        return JSValueMakeNull(ctx);
    }
    r = m3_LoadModule(st->rt, st->mod);
    if (r) {
        JSStringRef es = JSStringCreateWithUTF8CString(r);
        if (exc) *exc = JSValueMakeString(ctx, es);
        JSStringRelease(es);
        return JSValueMakeNull(ctx);
    }

    // Link JS importObject functions & globals if provided
    if (argc >= 2 && JSValueIsObject(ctx, argv[1])) {
        JSObjectRef impObj = JSValueToObject(ctx, argv[1], nullptr);
        if (impObj && st->mod) {
            for (uint32_t i = 0; i < st->mod->numFunctions; ++i) {
                IM3Function fn = &st->mod->functions[i];
                if (!fn->import.moduleUtf8 || !fn->import.fieldUtf8)
                    continue;
                JSStringRef mKey = JSStringCreateWithUTF8CString(fn->import.moduleUtf8);
                JSValueRef mVal = JSObjectGetProperty(ctx, impObj, mKey, nullptr);
                JSStringRelease(mKey);
                if (!JSValueIsObject(ctx, mVal))
                    continue;
                JSObjectRef ns = JSValueToObject(ctx, mVal, nullptr);
                JSStringRef fKey = JSStringCreateWithUTF8CString(fn->import.fieldUtf8);
                JSValueRef fVal = JSObjectGetProperty(ctx, ns, fKey, nullptr);
                JSStringRelease(fKey);
                if (!JSValueIsObject(ctx, fVal))
                    continue;
                JSObjectRef jsFn = JSValueToObject(ctx, fVal, nullptr);
                if (!JSObjectIsFunction(ctx, jsFn))
                    continue;

                std::string sig;
                uint32_t retc = m3_GetRetCount(fn);
                sig.push_back(retc >= 1 ? m3TypeChar(m3_GetRetType(fn, 0)) : 'v');
                sig.push_back('(');
                uint32_t ac = m3_GetArgCount(fn);
                for (uint32_t a = 0; a < ac; ++a)
                    sig.push_back(m3TypeChar(m3_GetArgType(fn, a)));
                sig.push_back(')');

                auto cl = std::make_unique<HostImportClosure>();
                cl->ctx = st->jsCtx;
                cl->jsFn = jsFn;
                cl->sig = sig;
                JSValueProtect(cl->ctx, cl->jsFn);
                m3_LinkRawFunctionEx(st->mod, fn->import.moduleUtf8, fn->import.fieldUtf8, cl->sig.c_str(), wasmHostTrampoline, cl.get());
                st->hostClosures.push_back(std::move(cl));
            }
        }
    }

    // Create synced JS ArrayBuffer for memory 0 if module has linear memory
    size_t memLen = 0;
    uint8_t* memPtr = m3_GetMemory(st->mod, &memLen, 0);
    if (memPtr && memLen > 0) {
        JSObjectRef ab = JSObjectMakeArrayBufferWithBytesNoCopy(ctx, std::malloc(memLen), memLen,
            [](void* bytes, void*) { std::free(bytes); }, nullptr, nullptr);
        if (ab) {
            void* dst = JSObjectGetArrayBufferBytesPtr(ctx, ab, nullptr);
            if (dst) std::memcpy(dst, memPtr, memLen);
            JSValueProtect(st->jsCtx, ab);
            st->jsMemArrayBuf = ab;
        }
    }

    m3_RunStart(st->mod);
    syncWasmMemToJs(st.get());

    // Return descriptor object { id, exports: [{name, kind}], memBuffer }
    JSObjectRef desc = JSObjectMake(ctx, nullptr, nullptr);
    JSStringRef kId = JSStringCreateWithUTF8CString("id");
    JSObjectSetProperty(ctx, desc, kId, JSValueMakeNumber(ctx, st->id), kJSPropertyAttributeNone, nullptr);
    JSStringRelease(kId);

    if (st->jsMemArrayBuf) {
        JSStringRef kBuf = JSStringCreateWithUTF8CString("memBuffer");
        JSObjectSetProperty(ctx, desc, kBuf, st->jsMemArrayBuf, kJSPropertyAttributeNone, nullptr);
        JSStringRelease(kBuf);
    }

    JSObjectRef expArr = JSObjectMakeArray(ctx, 0, nullptr, nullptr);
    unsigned idx = 0;
    for (uint32_t i = 0; i < st->mod->numExports; ++i) {
        const M3Export& ex = st->mod->exports[i];
        if (!ex.name) continue;
        JSObjectRef item = JSObjectMake(ctx, nullptr, nullptr);
        JSStringRef kn = JSStringCreateWithUTF8CString("name");
        JSStringRef vn = JSStringCreateWithUTF8CString(ex.name);
        JSObjectSetProperty(ctx, item, kn, JSValueMakeString(ctx, vn), kJSPropertyAttributeNone, nullptr);
        JSStringRelease(kn);
        JSStringRelease(vn);

        const char* kindStr = (ex.kind == 0) ? "function" : (ex.kind == 1) ? "table" : (ex.kind == 2) ? "memory" : "global";
        JSStringRef kk = JSStringCreateWithUTF8CString("kind");
        JSStringRef vk = JSStringCreateWithUTF8CString(kindStr);
        JSObjectSetProperty(ctx, item, kk, JSValueMakeString(ctx, vk), kJSPropertyAttributeNone, nullptr);
        JSStringRelease(kk);
        JSStringRelease(vk);

        JSObjectSetPropertyAtIndex(ctx, expArr, idx++, item, nullptr);
    }
    JSStringRef kExp = JSStringCreateWithUTF8CString("exports");
    JSObjectSetProperty(ctx, desc, kExp, expArr, kJSPropertyAttributeNone, nullptr);
    JSStringRelease(kExp);

    wasmInstances().push_back(std::move(st));
    return desc;
}

static JSValueRef cbWasmCall(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t argc, const JSValueRef argv[], JSValueRef* exc)
{
    if (argc < 2) return JSValueMakeUndefined(ctx);
    uint32_t id = static_cast<uint32_t>(JSValueToNumber(ctx, argv[0], nullptr));
    WasmInstanceState* st = findWasmInst(id);
    if (!st) return JSValueMakeUndefined(ctx);
    std::string fnName = jsToStr(ctx, argv[1]);

    IM3Function fn = nullptr;
    M3Result r = m3_FindFunctionIn(&fn, st->mod, fnName.c_str());
    if (r || !fn) return JSValueMakeUndefined(ctx);

    syncJsMemToWasm(st);

    uint32_t expectedArgs = m3_GetArgCount(fn);
    int32_t i32Args[16] = { 0 };
    int64_t i64Args[16] = { 0 };
    float f32Args[16] = { 0 };
    double f64Args[16] = { 0 };
    const void* argPtrs[16] = { nullptr };
    uint32_t n = expectedArgs > 16 ? 16 : expectedArgs;
    for (uint32_t i = 0; i < n; ++i) {
        double d = (i + 2 < argc) ? JSValueToNumber(ctx, argv[i + 2], nullptr) : 0.0;
        M3ValueType t = m3_GetArgType(fn, i);
        if (t == c_m3Type_i32) { i32Args[i] = static_cast<int32_t>(d); argPtrs[i] = &i32Args[i]; }
        else if (t == c_m3Type_i64) { i64Args[i] = static_cast<int64_t>(d); argPtrs[i] = &i64Args[i]; }
        else if (t == c_m3Type_f32) { f32Args[i] = static_cast<float>(d); argPtrs[i] = &f32Args[i]; }
        else { f64Args[i] = d; argPtrs[i] = &f64Args[i]; }
    }

    r = m3_Call(fn, n, n ? argPtrs : nullptr);
    syncWasmMemToJs(st);
    if (r) {
        JSStringRef es = JSStringCreateWithUTF8CString(r);
        if (exc) *exc = JSValueMakeString(ctx, es);
        JSStringRelease(es);
        return JSValueMakeUndefined(ctx);
    }

    uint32_t retc = m3_GetRetCount(fn);
    if (retc == 0) return JSValueMakeUndefined(ctx);
    M3ValueType rt = m3_GetRetType(fn, 0);
    if (rt == c_m3Type_i32) {
        int32_t v = 0; const void* p = &v; m3_GetResults(fn, 1, &p);
        return JSValueMakeNumber(ctx, static_cast<double>(v));
    }
    if (rt == c_m3Type_i64) {
        int64_t v = 0; const void* p = &v; m3_GetResults(fn, 1, &p);
        return JSValueMakeNumber(ctx, static_cast<double>(v));
    }
    if (rt == c_m3Type_f32) {
        float v = 0; const void* p = &v; m3_GetResults(fn, 1, &p);
        return JSValueMakeNumber(ctx, static_cast<double>(v));
    }
    double v = 0; const void* p = &v; m3_GetResults(fn, 1, &p);
    return JSValueMakeNumber(ctx, v);
}

static JSValueRef cbWasmGetGlobal(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t argc, const JSValueRef argv[], JSValueRef*)
{
    if (argc < 2) return JSValueMakeUndefined(ctx);
    uint32_t id = static_cast<uint32_t>(JSValueToNumber(ctx, argv[0], nullptr));
    WasmInstanceState* st = findWasmInst(id);
    if (!st) return JSValueMakeUndefined(ctx);
    std::string gName = jsToStr(ctx, argv[1]);
    IM3Global g = m3_FindGlobal(st->mod, gName.c_str());
    if (!g) return JSValueMakeUndefined(ctx);
    M3TaggedValue tv;
    std::memset(&tv, 0, sizeof(tv));
    if (m3_GetGlobal(g, &tv) != m3Err_none) return JSValueMakeUndefined(ctx);
    if (tv.type == c_m3Type_i32) return JSValueMakeNumber(ctx, static_cast<int32_t>(tv.value.i32));
    if (tv.type == c_m3Type_i64) return JSValueMakeNumber(ctx, static_cast<double>(static_cast<int64_t>(tv.value.i64)));
    if (tv.type == c_m3Type_f32) return JSValueMakeNumber(ctx, tv.value.f32);
    return JSValueMakeNumber(ctx, tv.value.f64);
}

static void bindFn(JSContextRef ctx, JSObjectRef global, const char* name, JSObjectCallAsFunctionCallback cb)
{
    JSStringRef nm = JSStringCreateWithUTF8CString(name);
    JSObjectRef fn = JSObjectMakeFunctionWithCallback(ctx, nm, cb);
    JSObjectSetProperty(ctx, global, nm, fn, kJSPropertyAttributeNone, nullptr);
    JSStringRelease(nm);
}

static const char kWasmJsBootstrap[] = R"JS(
(function(){
  if (window.__xcWasmInstalled) return;
  window.__xcWasmInstalled = true;

  function toU8(src) {
    if (src instanceof Uint8Array) return src;
    if (src instanceof ArrayBuffer) return new Uint8Array(src);
    if (ArrayBuffer.isView(src)) return new Uint8Array(src.buffer, src.byteOffset, src.byteLength);
    return new Uint8Array(src);
  }

  function CompileError(m){ this.name='CompileError'; this.message=String(m||''); }
  CompileError.prototype = Object.create(Error.prototype);
  function LinkError(m){ this.name='LinkError'; this.message=String(m||''); }
  LinkError.prototype = Object.create(Error.prototype);
  function RuntimeError(m){ this.name='RuntimeError'; this.message=String(m||''); }
  RuntimeError.prototype = Object.create(Error.prototype);

  function Memory(desc) {
    if (desc && desc.__existingBuffer) {
      this.buffer = desc.__existingBuffer;
      this._max = 65536;
      return;
    }
    var init = (desc && desc.initial) ? (desc.initial|0) : 1;
    this._max = (desc && desc.maximum) ? (desc.maximum|0) : 65536;
    this.buffer = new ArrayBuffer(init * 65536);
  }
  Memory.prototype.grow = function(delta) {
    var oldPages = this.buffer.byteLength >>> 16;
    var nextPages = oldPages + (delta|0);
    if (nextPages > this._max) throw new RangeError('WebAssembly.Memory.grow exceeds max');
    var nb = new ArrayBuffer(nextPages * 65536);
    new Uint8Array(nb).set(new Uint8Array(this.buffer));
    this.buffer = nb;
    return oldPages;
  };

  function Table(desc) {
    var init = (desc && desc.initial) ? (desc.initial|0) : 0;
    this._els = new Array(init);
    this.length = init;
  }
  Table.prototype.get = function(i){ return this._els[i] || null; };
  Table.prototype.set = function(i, v){ this._els[i] = v; };
  Table.prototype.grow = function(d){ var o=this.length; this.length+=d|0; return o; };

  function Global(desc, v) { this.value = v !== undefined ? v : 0; }

  function Module(bytes) {
    var u8 = toU8(bytes);
    if (!__xcWasmValidate(u8)) throw new CompileError('Invalid WebAssembly module');
    this.__bytes = u8;
  }
  Module.exports = function(mod) {
    var inst = new Instance(mod);
    return inst.__exportList.slice();
  };
  Module.imports = function() { return []; };

  function Instance(mod, imports) {
    if (!(mod instanceof Module)) throw new TypeError('Expected WebAssembly.Module');
    var desc = __xcWasmInstantiate(mod.__bytes, imports || {});
    if (!desc) throw new LinkError('WebAssembly instantiation failed');
    this.__id = desc.id;
    this.__exportList = desc.exports || [];
    var ex = {};
    var id = desc.id;
    for (var i = 0; i < this.__exportList.length; i++) {
      (function(item){
        if (item.kind === 'function') {
          ex[item.name] = function() {
            var a = [id, item.name];
            for (var j = 0; j < arguments.length; j++) a.push(arguments[j]);
            return __xcWasmCall.apply(null, a);
          };
        } else if (item.kind === 'memory') {
          ex[item.name] = new Memory({ __existingBuffer: desc.memBuffer || new ArrayBuffer(65536) });
        } else if (item.kind === 'global') {
          ex[item.name] = new Global({}, __xcWasmGetGlobal(id, item.name));
        }
      })(this.__exportList[i]);
    }
    this.exports = ex;
  }

  var WA = {
    CompileError: CompileError,
    LinkError: LinkError,
    RuntimeError: RuntimeError,
    Memory: Memory,
    Table: Table,
    Global: Global,
    Module: Module,
    Instance: Instance,
    validate: function(bytes) { try { return !!__xcWasmValidate(toU8(bytes)); } catch(e) { return false; } },
    compile: function(bytes) { return Promise.resolve().then(function(){ return new Module(bytes); }); },
    instantiate: function(src, imports) {
      return Promise.resolve().then(function(){
        if (src instanceof Module) return new Instance(src, imports);
        var mod = new Module(src);
        var inst = new Instance(mod, imports);
        return { module: mod, instance: inst };
      });
    },
    instantiateStreaming: function(respPromise, imports) {
      return Promise.resolve(respPromise).then(function(resp){
        return resp.arrayBuffer();
      }).then(function(buf){
        return WA.instantiate(buf, imports);
      });
    }
  };
  try { Object.defineProperty(window, 'WebAssembly', { value: WA, configurable: true, writable: true }); }
  catch(e) { window.WebAssembly = WA; }
})();
)JS";

} // namespace

void xc_install_wasm_bindings(JSGlobalContextRef ctx, JSObjectRef global)
{
    bindFn(ctx, global, "__xcWasmValidate", cbWasmValidate);
    bindFn(ctx, global, "__xcWasmInstantiate", cbWasmInstantiate);
    bindFn(ctx, global, "__xcWasmCall", cbWasmCall);
    bindFn(ctx, global, "__xcWasmGetGlobal", cbWasmGetGlobal);
    JSStringRef s = JSStringCreateWithUTF8CString(kWasmJsBootstrap);
    JSEvaluateScript(ctx, s, nullptr, nullptr, 0, nullptr);
    JSStringRelease(s);
}
