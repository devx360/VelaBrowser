#include "jsc_evaluation_bridge.h"
#include <JavaScriptCore/JavaScript.h>
#include <JavaScriptCore/InitializeThreading.h>
#include <JavaScriptCore/Options.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <typeinfo>
#include <cstdint>

extern "C" int xc_jsc_initialize_icu(xc_jsc_evaluation_log);
extern "C" void xc_runtime_physical_memory(unsigned long* total, unsigned long* available);

#if !defined(_LIBCPP_ABI_ITANIUM)
#error Xbox JSC/libc++abi requires the compiler's actual Itanium C++ object model
#endif
static_assert(sizeof(void*) == 4 && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__);
static_assert(sizeof(long double) == 8 && sizeof(wchar_t) == 2);
static_assert(sizeof(std::type_info) == 2 * sizeof(void*));

namespace {

void log_js_value(xc_jsc_evaluation_log log, JSContextRef ctx, const char* prefix, JSValueRef val)
{
    if (!val) {
        log(prefix);
        log("<null>\r\n");
        return;
    }
    JSValueRef convExc = nullptr;
    JSStringRef str = JSValueToStringCopy(ctx, val, &convExc);
    if (!str || convExc) {
        if (str)
            JSStringRelease(str);
        log(prefix);
        log("<unprintable>\r\n");
        return;
    }
    char buf[384];
    std::size_t n = JSStringGetUTF8CString(str, buf, sizeof(buf));
    JSStringRelease(str);
    if (n == 0)
        buf[0] = '\0';
    else
        buf[sizeof(buf) - 1] = '\0';
    log(prefix);
    log(buf);
    log("\r\n");
}

JSValueRef xbox_host_add_callback(JSContextRef ctx, JSObjectRef, JSObjectRef,
    std::size_t argumentCount, const JSValueRef arguments[], JSValueRef* exception)
{
    if (argumentCount < 2)
        return JSValueMakeNumber(ctx, -1);
    double a = JSValueToNumber(ctx, arguments[0], exception);
    if (exception && *exception)
        return JSValueMakeUndefined(ctx);
    double b = JSValueToNumber(ctx, arguments[1], exception);
    if (exception && *exception)
        return JSValueMakeUndefined(ctx);
    return JSValueMakeNumber(ctx, a + b);
}

void log_memory_checkpoint(xc_jsc_evaluation_log log, const char* tag)
{
    unsigned long total = 0, available = 0;
    xc_runtime_physical_memory(&total, &available);
    char line[192];
    ::_snprintf(line, sizeof(line) - 1, "memory-%s total=%lu available=%lu\r\n", tag, total, available);
    line[sizeof(line) - 1] = '\0';
    log(line);
}

void run_optional_user_script(xc_jsc_evaluation_log log, JSGlobalContextRef context)
{
    std::FILE* f = std::fopen("game:\\user-test.js", "rb");
    if (!f) {
        log("user-script skipped (game:\\user-test.js not present)\r\n");
        return;
    }
    std::fseek(f, 0, SEEK_END);
    long sz = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 2 * 1024 * 1024) {
        std::fclose(f);
        log("user-script skipped (invalid size)\r\n");
        return;
    }
    char* buf = static_cast<char*>(std::malloc(static_cast<std::size_t>(sz) + 1));
    if (!buf) {
        std::fclose(f);
        log("user-script failed (oom)\r\n");
        return;
    }
    std::size_t got = std::fread(buf, 1, static_cast<std::size_t>(sz), f);
    std::fclose(f);
    buf[got] = '\0';
    log("phase user-script begin\r\n");
    JSStringRef source = JSStringCreateWithUTF8CString(buf);
    std::free(buf);
    JSValueRef exception = nullptr;
    JSValueRef result = JSEvaluateScript(context, source, nullptr, nullptr, 1, &exception);
    JSStringRelease(source);
    if (exception) {
        log_js_value(log, context, "user-script exception: ", exception);
    } else {
        log_js_value(log, context, "user-script result: ", result);
    }
    log("phase user-script end\r\n");
}

} // namespace

// Only upstream JSC API calls may satisfy these tests. This translation unit
// intentionally needs a complete linked JavaScriptCore engine to run.
extern "C" unsigned xc_jsc_evaluate_tests(xc_jsc_evaluation_log log)
{
    unsigned failures = 0;
    // Exercise the Clang-generated libcall -> native XDK 64-bit ABI before
    // letting JSC depend on it. Values above 32 bits detect truncated returns.
    alignas(8) uint64_t atomicValue = 0;
    constexpr uint64_t initial = UINT64_C(0x123456789abcdef0);
    __atomic_store_n(&atomicValue, initial, __ATOMIC_SEQ_CST);
    bool atomicOK = __atomic_load_n(&atomicValue, __ATOMIC_SEQ_CST) == initial;
    atomicOK &= __atomic_fetch_add(&atomicValue, UINT64_C(7), __ATOMIC_SEQ_CST) == initial;
    uint64_t expected = 0;
    atomicOK &= !__atomic_compare_exchange_n(&atomicValue, &expected, UINT64_C(1), false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    atomicOK &= expected == initial + 7;
    atomicOK &= __atomic_compare_exchange_n(&atomicValue, &expected, UINT64_C(3), false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    atomicOK &= __atomic_load_n(&atomicValue, __ATOMIC_SEQ_CST) == 3;
    log(atomicOK ? "atomic64-client-abi pass=1\r\n" : "atomic64-client-abi pass=0\r\n");
    if (!atomicOK) return 1;
    if (!xc_jsc_initialize_icu(log))
        return 1;
    log("phase jsc-initialize begin\r\n");
    // One JS mutator, synchronous collection and polling: the retail backend
    // does not yet implement cross-thread register capture or POSIX signals.
    JSC::initialize([] {
        JSC::Options::useConcurrentGC() = false;
        JSC::Options::numberOfGCMarkers() = 1;
        JSC::Options::usePollingTraps() = true;
    });
    log("phase context-create begin\r\n");
    JSGlobalContextRef context = JSGlobalContextCreate(nullptr);
    if (!context) {
        log("context-create pass=0\r\n");
        return 1;
    }
    log("context-create pass=1\r\n");

    // Register a real C->JS native host callback on the global object.
    {
        JSObjectRef globalObj = JSContextGetGlobalObject(context);
        JSStringRef fnName = JSStringCreateWithUTF8CString("__xboxHostAdd");
        JSObjectRef fnObj = JSObjectMakeFunctionWithCallback(context, fnName, xbox_host_add_callback);
        JSValueRef propExc = nullptr;
        JSObjectSetProperty(context, globalObj, fnName, fnObj, kJSPropertyAttributeNone, &propExc);
        JSStringRelease(fnName);
        if (propExc) {
            ++failures;
            log_js_value(log, context, "host-callback-register exception: ", propExc);
        }
    }

    struct Case { const char* name; const char* source; double expected; };
    const Case cases[] = {
        // --- Stage 0 baseline cases (preserved intact) ---
        { "addition", "1 + 2", 3 },
        { "negative-fraction", "(-7.5 + 2) * 2", -11 },
        { "variable-loop", "var sum = 0; for (var i = 0; i < 10; ++i) sum += i; sum", 45 },
        { "function-call", "function square(x) { return x * x; } square(7)", 49 },
        { "object-property", "var o = {a: 8}; o.a += 5; o.a", 13 },
        { "unicode-string", "'Xbox ' + '\\u0130' === 'Xbox \\u0130' ? 1 : 0", 1 },
        { "closure", "(function(a) { return function(b) { return a + b; }; })(12)(8)", 20 },
        { "allocation", "var a = []; for (var k = 0; k < 1000; ++k) a.push({n:k}); a[999].n", 999 },
        { "json-array", R"JS(JSON.parse('{"a":[1,2,3],"s":"Xbox"}').a[2])JS", 3 },
        { "json-unicode-escape", R"JS(JSON.parse('{"s":"\\u0130"}').s.charCodeAt(0))JS", 304 },
        { "json-backslash", R"JS(JSON.parse('{"s":"a\\\\b"}').s.charCodeAt(1))JS", 92 },
        { "json-escaped-tab", R"JS(JSON.parse('"a\\tb"').charCodeAt(1))JS", 9 },
        { "json-control-rejected", R"JS((function(){try{JSON.parse('"a'+String.fromCharCode(9)+'b"');return 0;}catch(e){return 1;}})())JS", 1 },
        { "json-wide-long-string", R"JS(JSON.parse('"'+'x'.repeat(40)+String.fromCharCode(304)+'y'.repeat(40)+'"').length)JS", 81 },
        { "json-unterminated", R"JS((function(){try{JSON.parse('"unterminated');return 0;}catch(e){return 1;}})())JS", 1 },
        { "sloppy-literal-tab", "({s:'a\tb'}).s.charCodeAt(1)", 9 },

        // --- Stage 1: ES6+ core language semantics ---
        { "es6-let-const-tdz", R"JS((function(){
            const fns = [];
            for (let i = 0; i < 5; ++i) fns.push(() => i * i);
            let tdzCaught = 0;
            try { (function(){ return x; let x = 1; })(); } catch (e) { if (e instanceof ReferenceError) tdzCaught = 1; }
            return fns[4]() + tdzCaught;
        })())JS", 17 },
        { "es6-class-inherit", R"JS((function(){
            class Base { constructor(v){ this._v = v; } get val(){ return this._v; } mul(k){ return this._v * k; } }
            class Sub extends Base { constructor(v, b){ super(v); this._b = b; } mul(k){ return super.mul(k) + this._b; } }
            const s = new Sub(6, 5);
            return (s instanceof Base && s instanceof Sub) ? s.mul(7) : -1;
        })())JS", 47 },
        { "es6-destructure-spread", R"JS((function(){
            const [a, , ...rest] = [10, 20, 30, 40];
            const { x = 5, y: z } = { y: 12 };
            const merged = [...rest, a, x, z];
            return merged.reduce((p, c) => p + c, 0);
        })())JS", 97 },
        { "es6-map-set-symbol", R"JS((function(){
            const sym = Symbol('k');
            const m = new Map([[sym, 15], ['b', 25]]);
            const s = new Set([1, 2, 2, 3, 4]);
            const wm = new WeakMap();
            const key = {};
            wm.set(key, 7);
            let sum = m.get(sym) + m.get('b') + wm.get(key);
            for (const v of s) sum += v;
            return sum;
        })())JS", 57 },
        { "es6-generator", R"JS((function(){
            function* inner(){ yield 10; yield 20; }
            function* outer(){ yield 5; yield* inner(); yield 7; }
            let sum = 0;
            for (const v of outer()) sum += v;
            return sum;
        })())JS", 42 },
        { "es6-proxy-reflect", R"JS((function(){
            const target = { a: 4, b: 9 };
            const p = new Proxy(target, {
                get(t, k, r){ return Reflect.get(t, k, r) * 2; },
                set(t, k, v, r){ return Reflect.set(t, k, v + 1, r); }
            });
            p.c = 5;
            return p.a + p.b + p.c;
        })())JS", 38 },
        { "es6-typedarray-endian", R"JS((function(){
            const buf = new ArrayBuffer(16);
            const u8 = new Uint8Array(buf);
            u8[0] = 0x12; u8[1] = 0x34; u8[2] = 0x56; u8[3] = 0x78;
            const dv = new DataView(buf);
            const be = dv.getUint32(0, false);
            const le = dv.getUint32(0, true);
            dv.setFloat64(8, -3.25, false);
            const f64be = dv.getFloat64(8, false);
            const f64 = new Float64Array(buf, 8, 1);
            f64[0] = 12.75;
            const ok = (be === 0x12345678) && (le === 0x78563412) && (f64be === -3.25) && (f64[0] === 12.75);
            return ok ? 1 : 0;
        })())JS", 1 },
        { "es6-bigint", R"JS((function(){
            const big = (1n << 64n) + 12345678901234567890n;
            const rem = big % 97n;
            return rem === 64n ? 1 : 0;
        })())JS", 1 },

        // --- Stage 1: Promise & microtask queue (JSLock drains microtasks after eval) ---
        { "promise-microtask-schedule", R"JS((function(){
            globalThis.__p1 = 0;
            globalThis.__p2 = 0;
            globalThis.__pOrder = ['sync'];
            Promise.resolve(10).then(x => {
                globalThis.__pOrder.push('t1');
                return x * 3;
            }).then(x => {
                globalThis.__pOrder.push('t2');
                globalThis.__p1 = x + 12;
            });
            (async function(){
                const a = await Promise.resolve(40);
                globalThis.__pOrder.push('a1');
                const b = await Promise.resolve(59);
                globalThis.__pOrder.push('a2');
                globalThis.__p2 = a + b;
            })();
            return 1;
        })())JS", 1 },
        { "promise-microtask-drained", R"JS((function(){
            const orderOk = globalThis.__pOrder.join(',') === 'sync,t1,a1,t2,a2';
            return (globalThis.__p1 === 42 && globalThis.__p2 === 99 && orderOk) ? 1 : 0;
        })())JS", 1 },
        { "promise-all-race-reject-schedule", R"JS((function(){
            globalThis.__pCombo = 0;
            Promise.all([Promise.resolve(7), Promise.resolve(8), Promise.resolve(9)]).then(arr => {
                globalThis.__pCombo += arr[0] + arr[1] + arr[2];
            });
            Promise.reject(new Error('boom')).catch(e => {
                if (e && e.message === 'boom') globalThis.__pCombo += 100;
            });
            Promise.race([Promise.resolve(5), Promise.resolve(99)]).then(v => {
                globalThis.__pCombo += v;
            });
            return 1;
        })())JS", 1 },
        { "promise-all-race-reject-drained", R"JS(globalThis.__pCombo)JS", 129 },

        // --- Stage 1: Unicode, ICU 74.2 & RegExp (Yarr) ---
        { "unicode-case-normalize", R"JS((function(){
            const nfc = 'e\u0301'.normalize('NFC');
            const nfd = '\u00e9'.normalize('NFD');
            const astral = Array.from('a\uD83D\uDE00b');
            const ok = (nfc === '\u00e9')
                && (nfd === 'e\u0301')
                && ('AbC\u00e9'.toUpperCase() === 'ABC\u00c9')
                && ('ABC\u00c9'.toLowerCase() === 'abc\u00e9')
                && (astral.length === 3)
                && (astral[1].codePointAt(0) === 0x1F600);
            return ok ? 1 : 0;
        })())JS", 1 },
        { "regexp-basic-groups", R"JS((function(){
            const re = /(?<word>[a-z]+)-(?<num>\d+)/i;
            const m = re.exec('Xbox-360');
            const replaced = 'a1b22c333'.replace(/\d+/g, s => '[' + s.length + ']');
            const ok = m && m.groups.word === 'Xbox' && m.groups.num === '360' && replaced === 'a[1]b[2]c[3]';
            return ok ? 1 : 0;
        })())JS", 1 },
        { "regexp-unicode-property", R"JS((function(){
            const letters = 'Xbox360\u0130stanbul'.match(/\p{L}+/gu);
            const digits = 'Xbox360\u0130stanbul'.match(/\p{Nd}+/gu);
            const ok = letters && letters.length === 2 && letters[0] === 'Xbox'
                && letters[1] === '\u0130stanbul' && digits && digits[0] === '360';
            return ok ? 1 : 0;
        })())JS", 1 },
        { "json-roundtrip-complex", R"JS((function(){
            const src = { ok: true, nil: null, neg: -42.5, arr: [1, 'a\nb', '\u0130'], nested: { k: 'v' } };
            const parsed = JSON.parse(JSON.stringify(src));
            return (parsed.ok === true && parsed.nil === null && parsed.neg === -42.5
                && parsed.arr[1] === 'a\nb' && parsed.arr[2] === '\u0130' && parsed.nested.k === 'v') ? 1 : 0;
        })())JS", 1 },

        // --- Stage 1: Date, Timezone & Intl (ICU i18n) ---
        { "date-utc-parse-iso", R"JS((function(){
            const ms = Date.UTC(2026, 9, 15, 12, 30, 45);
            const iso = new Date(ms).toISOString();
            const parsed = Date.parse('2026-10-15T12:30:45.000Z');
            const now = Date.now();
            return (iso === '2026-10-15T12:30:45.000Z' && parsed === ms && Number.isFinite(now) && now > 0) ? 1 : 0;
        })())JS", 1 },
        { "intl-number-format", R"JS((function(){
            const s = new Intl.NumberFormat('en-US', { minimumFractionDigits: 2, maximumFractionDigits: 2 }).format(1234.5);
            return s === '1,234.50' ? 1 : 0;
        })())JS", 1 },
        { "intl-collator", R"JS((function(){
            const en = new Intl.Collator('en');
            const tr = new Intl.Collator('tr');
            return (en.compare('a', 'b') < 0 && tr.compare('\u00e7', 'd') < 0 && tr.compare('c', '\u00e7') < 0) ? 1 : 0;
        })())JS", 1 },
        { "intl-datetime-format", R"JS((function(){
            const fmt = new Intl.DateTimeFormat('en-US', { timeZone: 'UTC', year: 'numeric', month: '2-digit', day: '2-digit' });
            const out = fmt.format(new Date(Date.UTC(2026, 9, 15, 12, 0, 0)));
            return out === '10/15/2026' ? 1 : 0;
        })())JS", 1 },

        // --- Stage 1: Error types, stack overflow & C<->JS native host callback ---
        { "error-types-stack", R"JS((function(){
            let score = 0;
            try { (null).foo(); } catch (e) { if (e instanceof TypeError && typeof e.stack === 'string') score += 1; }
            try { new Array(-1); } catch (e) { if (e instanceof RangeError) score += 2; }
            try { decodeURIComponent('%E0%A4%A'); } catch (e) { if (e instanceof URIError) score += 4; }
            let fin = 0;
            try { throw new Error('x'); } catch (e) { score += 8; } finally { fin = 16; }
            return score + fin;
        })())JS", 31 },
        { "recursion-stack-overflow", R"JS((function(){
            function dive(n){ return dive(n + 1) + 1; }
            try { dive(0); return 0; } catch (e) { return (e instanceof RangeError) ? 1 : 0; }
        })())JS", 1 },
        { "native-host-callback", R"JS(__xboxHostAdd(19, 23))JS", 42 },
    };

    for (const auto& test : cases) {
        log("phase evaluate begin ");
        log(test.name);
        log("\r\n");
        JSStringRef source = JSStringCreateWithUTF8CString(test.source);
        JSValueRef exception = nullptr;
        JSValueRef value = JSEvaluateScript(context, source, nullptr, nullptr, 1, &exception);
        bool ok = value && !exception && JSValueIsNumber(context, value);
        double actual = 0;
        if (ok) {
            actual = JSValueToNumber(context, value, &exception);
            ok = !exception && actual == test.expected;
        }
        if (!ok) {
            ++failures;
            if (exception)
                log_js_value(log, context, "evaluate-exception: ", exception);
        }
        char line[256];
        ::_snprintf(line, sizeof(line), "evaluate %s expected=%.17g actual=%.17g exception=%u pass=%u\r\n",
            test.name, test.expected, actual, exception ? 1u : 0u, ok ? 1u : 0u);
        line[sizeof(line) - 1] = '\0';
        log(line);
        JSStringRelease(source);
        // Exercise the real collector between cases; global properties remain roots.
        log("phase garbage-collect begin\r\n");
        JSGarbageCollect(context);
        log("phase garbage-collect end\r\n");
    }

    // --- Stage 1: Repeated GC & allocation churn stress ---
    log_memory_checkpoint(log, "before-gc-stress");
    log("phase gc-stress begin\r\n");
    {
        bool stressOK = true;
        JSStringRef initSrc = JSStringCreateWithUTF8CString(
            "globalThis.__gcRetained = []; for (let i = 0; i < 64; ++i) globalThis.__gcRetained.push({ id: i, tag: 'keep-' + i }); 1");
        JSValueRef exc = nullptr;
        JSValueRef initVal = JSEvaluateScript(context, initSrc, nullptr, nullptr, 1, &exc);
        JSStringRelease(initSrc);
        if (!initVal || exc) {
            stressOK = false;
            if (exc)
                log_js_value(log, context, "gc-stress-init exception: ", exc);
        }
        JSStringRef roundSrc = JSStringCreateWithUTF8CString(R"JS((function(){
            const trash = [];
            for (let i = 0; i < 2000; ++i) {
                trash.push({ i, s: 'xbox-' + i + '-' + 'z'.repeat(16), fn: () => i });
            }
            const ta = new Uint8Array(65536);
            ta[0] = 7; ta[65535] = 9;
            return (trash.length === 2000 && ta[0] + ta[65535] === 16 && globalThis.__gcRetained[63].tag === 'keep-63') ? 1 : 0;
        })())JS");
        for (int round = 0; round < 12 && stressOK; ++round) {
            exc = nullptr;
            JSValueRef val = JSEvaluateScript(context, roundSrc, nullptr, nullptr, 1, &exc);
            if (!val || exc || !JSValueIsNumber(context, val) || JSValueToNumber(context, val, &exc) != 1.0 || exc) {
                stressOK = false;
                if (exc)
                    log_js_value(log, context, "gc-stress-round exception: ", exc);
            }
            JSGarbageCollect(context);
        }
        JSStringRelease(roundSrc);
        if (!stressOK)
            ++failures;
        log(stressOK ? "gc-stress rounds=12 pass=1\r\n" : "gc-stress rounds=12 pass=0\r\n");
    }
    log_memory_checkpoint(log, "after-gc-stress");

    // --- Syntax error check (preserved from Stage 0) ---
    JSStringRef invalid = JSStringCreateWithUTF8CString("var = ;");
    JSValueRef exception = nullptr;
    (void)JSEvaluateScript(context, invalid, nullptr, nullptr, 1, &exception);
    bool syntaxOK = exception != nullptr;
    if (!syntaxOK)
        ++failures;
    log(syntaxOK ? "syntax-error pass=1\r\n" : "syntax-error pass=0\r\n");
    JSStringRelease(invalid);

    // --- Optional external user script: game:\user-test.js ---
    run_optional_user_script(log, context);

    log("phase context-release begin\r\n");
    JSGlobalContextRelease(context);
    log("phase context-release end\r\n");
    return failures;
}
