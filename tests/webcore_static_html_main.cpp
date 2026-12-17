#include <xtl.h>
#include <d3dx9.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include "webcore_static_html_bridge.h"
#include "thread_api.h"
#include "process_api.h"

static volatile LONG g_state;
static volatile LONG g_failures;
static CRITICAL_SECTION g_log_lock;
static unsigned char* g_surface_pixels = NULL;

extern "C" void* xc_runtime_aligned_alloc(unsigned n, unsigned a) { return _aligned_malloc(n ? n : 1, a); }
extern "C" void xc_runtime_aligned_free(void* p) { _aligned_free(p); }
extern "C" long long xc_runtime_clock_ns(int steady)
{
    if (steady) {
        LARGE_INTEGER value, freq;
        QueryPerformanceCounter(&value);
        QueryPerformanceFrequency(&freq);
        return (value.QuadPart / freq.QuadPart) * 1000000000LL
            + (value.QuadPart % freq.QuadPart) * 1000000000LL / freq.QuadPart;
    }
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    unsigned __int64 ticks = ((unsigned __int64)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    return ((long long)ticks - 116444736000000000LL) * 100;
}

static void log_line(const char* text)
{
    EnterCriticalSection(&g_log_lock);
    OutputDebugStringA(text);
    FILE* f = fopen("game:\\webcore-static-html.log", "ab");
    if (f) {
        fputs(text, f);
        fflush(f);
        fclose(f);
    }
    LeaveCriticalSection(&g_log_lock);
}

extern "C" void xc_runtime_log(const char* name, unsigned pass, unsigned failures)
{
    char line[256];
    _snprintf(line, sizeof(line) - 1, "runtime-%s pass=%u failures=%u\r\n", name ? name : "?", pass, failures);
    line[sizeof(line) - 1] = 0;
    log_line(line);
}

static unsigned char* read_entire_file(const char* path, unsigned* out_size)
{
    FILE* f = fopen(path, "rb");
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 16 * 1024 * 1024) {
        fclose(f);
        return NULL;
    }
    unsigned char* buf = (unsigned char*)malloc((size_t)sz);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    *out_size = (unsigned)got;
    return buf;
}

static const int kWidth = 1280;
static const int kHeight = 720;
static const int kStride = kWidth * 4;

static const char kStage4Html[] =
    "<!doctype html><html><head><meta charset=\"utf-8\"><style>"
    "* { box-sizing: border-box; margin: 0; padding: 0; }"
    "body {"
    "  width: 1280px; height: 720px; overflow: hidden;"
    "  background: linear-gradient(135deg, #0b1120 0%, #111827 50%, #1e1b4b 100%);"
    "  color: #f8fafc; font-family: sans-serif; padding: 28px 40px;"
    "}"
    ".nav {"
    "  display: flex; align-items: center; justify-content: space-between;"
    "  background: rgba(30, 41, 59, 0.85); border: 1px solid rgba(148, 163, 184, 0.2);"
    "  border-radius: 16px; padding: 14px 24px; box-shadow: 0 10px 25px rgba(0,0,0,0.35);"
    "}"
    ".brand { display: flex; align-items: center; gap: 12px; font-size: 22px; font-weight: bold; }"
    ".logo {"
    "  width: 34px; height: 34px; border-radius: 10px;"
    "  background: linear-gradient(135deg, #22c55e, #06b6d4);"
    "  display: flex; align-items: center; justify-content: center; color: #052e16; font-weight: bold; font-size: 18px;"
    "}"
    ".nav-links { display: flex; gap: 22px; font-size: 16px; color: #cbd5e1; }"
    ".pill {"
    "  display: inline-block; padding: 6px 14px; border-radius: 999px;"
    "  background: rgba(56, 189, 248, 0.16); border: 1px solid rgba(56, 189, 248, 0.45);"
    "  color: #7dd3fc; font-size: 14px; font-weight: bold;"
    "}"
    ".hero {"
    "  margin-top: 26px; padding: 30px 34px; border-radius: 22px;"
    "  background: linear-gradient(120deg, rgba(30,41,59,0.92), rgba(49,46,129,0.78));"
    "  border: 1px solid rgba(129, 140, 248, 0.35);"
    "  box-shadow: 0 18px 40px rgba(0, 0, 0, 0.45);"
    "  display: flex; justify-content: space-between; align-items: center;"
    "}"
    ".hero-left { max-width: 760px; }"
    "h1 { font-size: 46px; line-height: 1.12; margin-top: 12px; color: #ffffff; }"
    ".accent { color: #38bdf8; }"
    ".sub { font-size: 19px; color: #cbd5e1; margin-top: 12px; line-height: 1.45; }"
    ".actions { display: flex; gap: 14px; margin-top: 22px; }"
    ".btn {"
    "  display: inline-block; padding: 13px 26px; border-radius: 12px;"
    "  font-size: 17px; font-weight: bold; border: none;"
    "}"
    ".btn-primary {"
    "  background: linear-gradient(90deg, #0ea5e9, #6366f1); color: #ffffff;"
    "  box-shadow: 0 8px 20px rgba(56, 189, 248, 0.35);"
    "}"
    ".btn-secondary {"
    "  background: rgba(15, 23, 42, 0.65); color: #e2e8f0;"
    "  border: 1px solid rgba(148, 163, 184, 0.4);"
    "}"
    ".hero-stat {"
    "  background: rgba(15, 23, 42, 0.72); border: 1px solid rgba(56, 189, 248, 0.3);"
    "  border-radius: 18px; padding: 20px 26px; text-align: center; min-width: 240px;"
    "}"
    ".stat-num { font-size: 40px; font-weight: bold; color: #4ade80; }"
    ".stat-lbl { font-size: 14px; color: #94a3b8; margin-top: 4px; }"
    ".grid {"
    "  display: grid; grid-template-columns: repeat(3, 1fr); gap: 20px; margin-top: 24px;"
    "}"
    ".card {"
    "  background: rgba(30, 41, 59, 0.85); border: 1px solid rgba(148, 163, 184, 0.2);"
    "  border-radius: 18px; padding: 22px; box-shadow: 0 12px 26px rgba(0, 0, 0, 0.35);"
    "}"
    ".card-hdr { display: flex; align-items: center; justify-content: space-between; margin-bottom: 12px; }"
    ".card-title { font-size: 20px; font-weight: bold; color: #f1f5f9; }"
    ".badge-ok { padding: 4px 10px; border-radius: 999px; font-size: 12px; font-weight: bold; background: rgba(34,197,94,0.2); color: #4ade80; border: 1px solid rgba(34,197,94,0.45); }"
    ".badge-blue { padding: 4px 10px; border-radius: 999px; font-size: 12px; font-weight: bold; background: rgba(56,189,248,0.2); color: #38bdf8; border: 1px solid rgba(56,189,248,0.45); }"
    ".card-desc { font-size: 15px; color: #94a3b8; line-height: 1.45; }"
    ".bar-bg { height: 10px; border-radius: 999px; background: #0f172a; margin-top: 16px; overflow: hidden; }"
    ".bar-fill-1 { width: 100%; height: 100%; border-radius: 999px; background: linear-gradient(90deg, #22c55e, #06b6d4); }"
    ".bar-fill-2 { width: 92%; height: 100%; border-radius: 999px; background: linear-gradient(90deg, #38bdf8, #818cf8); }"
    ".bar-fill-3 { width: 85%; height: 100%; border-radius: 999px; background: linear-gradient(90deg, #f59e0b, #ec4899); }"
    "</style></head><body>"
    "<div class=\"nav\">"
    "  <div class=\"brand\"><div class=\"logo\">X</div><span>XenoWebKit</span></div>"
    "  <div class=\"nav-links\"><span>Dashboard</span><span>WebCore 2.54</span><span>Cairo 2D</span><span>JSC CLoop</span></div>"
    "  <div class=\"pill\">Xbox 360 PPC32BE</div>"
    "</div>"
    "<div class=\"hero\">"
    "  <div class=\"hero-left\">"
    "    <span class=\"pill\">WPE WebKit 2.54.0 &bull; Native Retail XEX</span>"
    "    <h1>Hello <span class=\"accent\">Xbox 360</span></h1>"
    "    <p class=\"sub\">Real upstream WebCore HTML5 + CSS3 Flexbox, Grid, gradients, rounded corners &amp; shadows rendered natively on PowerPC.</p>"
    "    <div class=\"actions\">"
    "      <span class=\"btn btn-primary\">Launch Browser</span>"
    "      <span class=\"btn btn-secondary\">View Benchmarks</span>"
    "    </div>"
    "  </div>"
    "  <div class=\"hero-stat\">"
    "    <div class=\"stat-num\">1280&times;720</div>"
    "    <div class=\"stat-lbl\">Zero-Swizzle ARGB32 &bull; 32bpp</div>"
    "  </div>"
    "</div>"
    "<div class=\"grid\">"
    "  <div class=\"card\">"
    "    <div class=\"card-hdr\"><span class=\"card-title\">HTML5 &amp; CSS3</span><span class=\"badge-ok\">ACTIVE</span></div>"
    "    <p class=\"card-desc\">Upstream StyleResolver, Flexbox, CSS Grid, border-radius, linear-gradient &amp; box-shadow.</p>"
    "    <div class=\"bar-bg\"><div class=\"bar-fill-1\"></div></div>"
    "  </div>"
    "  <div class=\"card\">"
    "    <div class=\"card-hdr\"><span class=\"card-title\">Font &amp; Text</span><span class=\"badge-blue\">HARFBUZZ</span></div>"
    "    <p class=\"card-desc\">FreeType + HarfBuzz text shaping with Cairo anti-aliased glyph rasterization.</p>"
    "    <div class=\"bar-bg\"><div class=\"bar-fill-2\"></div></div>"
    "  </div>"
    "  <div class=\"card\">"
    "    <div class=\"card-hdr\"><span class=\"card-title\">JS Engine</span><span class=\"badge-ok\">39/39 PASS</span></div>"
    "    <p class=\"card-desc\">JavaScriptCore CLoop interpreter + 1,733 generated WebCore DOM bindings ready for Stage 5.</p>"
    "    <div class=\"bar-bg\"><div class=\"bar-fill-3\"></div></div>"
    "  </div>"
    "</div>"
    "</body></html>";

static DWORD WINAPI webcore_worker(void*)
{
    XNetStartupParams params;
    ZeroMemory(&params, sizeof(params));
    params.cfgSizeOfStruct = sizeof(params);
    XNetStartup(&params);

    unsigned ttf_size = 0;
    unsigned char* ttf_bytes = read_entire_file("game:\\DejaVuSans.ttf", &ttf_size);
    if (!ttf_bytes) {
        log_line("font-load pass=0\r\n");
        InterlockedIncrement(&g_failures);
        InterlockedExchange(&g_state, 2);
        return 0;
    }

    unsigned failures = xc_webcore_render_static_html(
        g_surface_pixels, kWidth, kHeight, kStride,
        kStage4Html, (unsigned)(sizeof(kStage4Html) - 1),
        ttf_bytes, ttf_size, log_line);
    free(ttf_bytes);

    if (failures == 0 && g_surface_pixels) {
        FILE* pf = fopen("game:\\webcore-frame.ppm", "wb");
        if (pf) {
            fprintf(pf, "P6\n%d %d\n255\n", kWidth, kHeight);
            unsigned char row_rgb[kWidth * 3];
            for (int y = 0; y < kHeight; ++y) {
                const unsigned char* src = g_surface_pixels + (size_t)y * (size_t)kStride;
                for (int x = 0; x < kWidth; ++x) {
                    row_rgb[x * 3 + 0] = src[x * 4 + 1]; // R (big-endian ARGB32)
                    row_rgb[x * 3 + 1] = src[x * 4 + 2]; // G
                    row_rgb[x * 3 + 2] = src[x * 4 + 3]; // B
                }
                fwrite(row_rgb, 1, sizeof(row_rgb), pf);
            }
            fclose(pf);
            log_line("frame-dump path=game:\\webcore-frame.ppm pass=1\r\n");
        }
    }

    InterlockedExchangeAdd(&g_failures, (LONG)failures);
    InterlockedExchange(&g_state, g_failures ? 2 : 1);
    return 0;
}

static bool compile_shader(const char* src, const char* profile, ID3DXBuffer** out)
{
    ID3DXBuffer* errors = NULL;
    HRESULT hr = D3DXCompileShader(src, (UINT)strlen(src), NULL, NULL, "main", profile, 0, out, &errors, NULL);
    if (errors) {
        log_line((const char*)errors->GetBufferPointer());
        errors->Release();
    }
    return SUCCEEDED(hr);
}

struct QuadVertex { float x, y, z, u, v; };

void __cdecl main()
{
    InitializeCriticalSection(&g_log_lock);
    FILE* clear_f = fopen("game:\\webcore-static-html.log", "wb");
    if (clear_f) fclose(clear_f);
    log_line("START Stage 4 Real WebCore Static HTML -> Cairo -> D3D9\r\n");

    g_surface_pixels = (unsigned char*)_aligned_malloc((size_t)kStride * (size_t)kHeight, 16);

    IDirect3D9* api = Direct3DCreate9(D3D_SDK_VERSION);
    IDirect3DDevice9* device = NULL;
    D3DPRESENT_PARAMETERS pp;
    ZeroMemory(&pp, sizeof(pp));
    pp.BackBufferWidth = kWidth;
    pp.BackBufferHeight = kHeight;
    pp.BackBufferCount = 1;
    pp.BackBufferFormat = D3DFMT_A8R8G8B8;
    pp.FrontBufferFormat = D3DFMT_LE_X8R8G8B8;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.PresentationInterval = D3DPRESENT_INTERVAL_ONE;
    if (api)
        api->CreateDevice(0, D3DDEVTYPE_HAL, NULL, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &device);

    const char* vs_src =
        "struct V { float4 pos : POSITION; float2 uv : TEXCOORD0; };"
        "V main(float3 pos : POSITION, float2 uv : TEXCOORD0) { V o; o.pos = float4(pos, 1.0); o.uv = uv; return o; }";
    const char* ps_src =
        "sampler2D s0 : register(s0); float4 main(float2 uv : TEXCOORD0) : COLOR0 { return tex2D(s0, uv); }";
    ID3DXBuffer* code = NULL;
    IDirect3DVertexShader9* vs = NULL;
    IDirect3DPixelShader9* ps = NULL;
    IDirect3DVertexDeclaration9* decl = NULL;
    IDirect3DTexture9* tex = NULL;
    if (device) {
        if (compile_shader(vs_src, "vs_2_0", &code)) { device->CreateVertexShader((DWORD*)code->GetBufferPointer(), &vs); code->Release(); code = NULL; }
        if (compile_shader(ps_src, "ps_2_0", &code)) { device->CreatePixelShader((DWORD*)code->GetBufferPointer(), &ps); code->Release(); code = NULL; }
        D3DVERTEXELEMENT9 layout[] = {
            { 0, 0,  D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
            { 0, 12, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0 },
            D3DDECL_END()
        };
        device->CreateVertexDeclaration(layout, &decl);
        device->CreateTexture(kWidth, kHeight, 1, 0, D3DFMT_LIN_A8R8G8B8, D3DPOOL_DEFAULT, &tex, NULL);
    }

    HANDLE worker = CreateThread(NULL, 2u * 1024u * 1024u, webcore_worker, NULL, 0, NULL);
    if (worker) CloseHandle(worker);

    const QuadVertex quad[6] = {
        { -1.0f,  1.0f, 0.0f, 0.0f, 0.0f }, {  1.0f,  1.0f, 0.0f, 1.0f, 0.0f }, { -1.0f, -1.0f, 0.0f, 0.0f, 1.0f },
        { -1.0f, -1.0f, 0.0f, 0.0f, 1.0f }, {  1.0f,  1.0f, 0.0f, 1.0f, 0.0f }, {  1.0f, -1.0f, 0.0f, 1.0f, 1.0f },
    };

    bool uploaded = false;
    bool logged = false;
    for (;;) {
        LONG state = InterlockedCompareExchange(&g_state, 0, 0);
        if (state == 1 && !uploaded && tex && g_surface_pixels) {
            D3DLOCKED_RECT locked;
            if (SUCCEEDED(tex->LockRect(0, &locked, NULL, 0))) {
                for (int y = 0; y < kHeight; ++y) {
                    memcpy((unsigned char*)locked.pBits + (size_t)y * (size_t)locked.Pitch,
                           g_surface_pixels + (size_t)y * (size_t)kStride, (size_t)kStride);
                }
                tex->UnlockRect(0);
                uploaded = true;
            }
        }
        if (state && !logged) {
            logged = true;
            char line[128];
            _snprintf(line, sizeof(line) - 1, "COMPLETE pass=%u failures=%ld\r\n", state == 1 ? 1u : 0u, g_failures);
            line[sizeof(line) - 1] = 0;
            log_line(line);
        }
        if (device) {
            if (uploaded && vs && ps && decl && tex) {
                device->Clear(0, NULL, D3DCLEAR_TARGET, 0xFF000000, 1.0f, 0);
                device->SetVertexDeclaration(decl);
                device->SetVertexShader(vs);
                device->SetPixelShader(ps);
                device->SetTexture(0, tex);
                device->SetRenderState(D3DRS_ZENABLE, FALSE);
                device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
                device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
                device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, quad, sizeof(QuadVertex));
            } else {
                DWORD color = state == 2 ? 0xFFA02020 : 0xFFB08020;
                device->Clear(0, NULL, D3DCLEAR_TARGET, color, 1.0f, 0);
            }
            device->Present(NULL, NULL, NULL, NULL);
        }
        Sleep(16);
    }
}
