#include <xtl.h>
#include <d3dx9.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include "webcore_dom_jsc_bridge.h"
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
    FILE* f = fopen("game:\\webcore-stage5.log", "ab");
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

static DWORD WINAPI stage5_worker(void*)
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

    unsigned failures = xc_webcore_run_stage5_dom_jsc(
        g_surface_pixels, kWidth, kHeight, kStride,
        ttf_bytes, ttf_size, log_line);
    free(ttf_bytes);

    if (g_surface_pixels) {
        FILE* pf = fopen("game:\\webcore-stage5-frame.ppm", "wb");
        if (pf) {
            fprintf(pf, "P6\n%d %d\n255\n", kWidth, kHeight);
            unsigned char row_rgb[kWidth * 3];
            for (int y = 0; y < kHeight; ++y) {
                const unsigned char* src = g_surface_pixels + (size_t)y * (size_t)kStride;
                for (int x = 0; x < kWidth; ++x) {
                    row_rgb[x * 3 + 0] = src[x * 4 + 1];
                    row_rgb[x * 3 + 1] = src[x * 4 + 2];
                    row_rgb[x * 3 + 2] = src[x * 4 + 3];
                }
                fwrite(row_rgb, 1, sizeof(row_rgb), pf);
            }
            fclose(pf);
            log_line("frame-dump path=game:\\webcore-stage5-frame.ppm pass=1\r\n");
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
    FILE* clear_f = fopen("game:\\webcore-stage5.log", "wb");
    if (clear_f) fclose(clear_f);
    log_line("START Stage 5 Real WebCore CSS + DOM/JSC Binding -> Cairo -> D3D9\r\n");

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

    HANDLE worker = CreateThread(NULL, 2u * 1024u * 1024u, stage5_worker, NULL, 0, NULL);
    if (worker) CloseHandle(worker);

    const QuadVertex quad[6] = {
        { -1.0f,  1.0f, 0.0f, 0.0f, 0.0f }, {  1.0f,  1.0f, 0.0f, 1.0f, 0.0f }, { -1.0f, -1.0f, 0.0f, 0.0f, 1.0f },
        { -1.0f, -1.0f, 0.0f, 0.0f, 1.0f }, {  1.0f,  1.0f, 0.0f, 1.0f, 0.0f }, {  1.0f, -1.0f, 0.0f, 1.0f, 1.0f },
    };

    bool uploaded = false;
    bool logged = false;
    for (;;) {
        LONG state = InterlockedCompareExchange(&g_state, 0, 0);
        if (state && !uploaded && tex && g_surface_pixels) {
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
