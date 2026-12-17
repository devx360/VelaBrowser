#include <xtl.h>
#include <d3dx9.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include "cairo_surface_bridge.h"

static CRITICAL_SECTION g_log_lock;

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
    FILE* f = fopen("game:\\cairo-surface.log", "ab");
    if (f) {
        fputs(text, f);
        fflush(f);
        fclose(f);
    }
    LeaveCriticalSection(&g_log_lock);
}

static bool compile_shader(const char* src, const char* profile, ID3DXBuffer** out)
{
    ID3DXBuffer* errors = NULL;
    HRESULT hr = D3DXCompileShader(src, (UINT)strlen(src), NULL, NULL, "main", profile, 0, out, &errors, NULL);
    if (errors) {
        log_line((const char*)errors->GetBufferPointer());
        log_line("\r\n");
        errors->Release();
    }
    return SUCCEEDED(hr);
}

struct QuadVertex {
    float x, y, z;
    float u, v;
};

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

void __cdecl main()
{
    InitializeCriticalSection(&g_log_lock);
    FILE* clear_f = fopen("game:\\cairo-surface.log", "wb");
    if (clear_f)
        fclose(clear_f);
    log_line("START Stage 3 Cairo+FreeType CPU Surface -> D3D9 Linear Texture\r\n");

    const int kWidth = 1280;
    const int kHeight = 720;
    const int kStride = kWidth * 4;
    unsigned failures = 0;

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

    if (!api || FAILED(api->CreateDevice(0, D3DDEVTYPE_HAL, NULL, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &device))) {
        log_line("d3d-device pass=0\r\nCOMPLETE pass=0 failures=1\r\n");
        for (;;) Sleep(100);
    }
    log_line("d3d-device pass=1\r\n");

    const char* vs_src =
        "struct V { float4 pos : POSITION; float2 uv : TEXCOORD0; };"
        "V main(float3 pos : POSITION, float2 uv : TEXCOORD0) {"
        "  V o; o.pos = float4(pos, 1.0); o.uv = uv; return o;"
        "}";
    const char* ps_src =
        "sampler2D s0 : register(s0);"
        "float4 main(float2 uv : TEXCOORD0) : COLOR0 { return tex2D(s0, uv); }";

    ID3DXBuffer* code = NULL;
    IDirect3DVertexShader9* vs = NULL;
    IDirect3DPixelShader9* ps = NULL;
    IDirect3DVertexDeclaration9* decl = NULL;
    IDirect3DTexture9* tex = NULL;

    bool shaders_ok = compile_shader(vs_src, "vs_2_0", &code)
        && SUCCEEDED(device->CreateVertexShader((DWORD*)code->GetBufferPointer(), &vs));
    if (code) { code->Release(); code = NULL; }
    shaders_ok = shaders_ok && compile_shader(ps_src, "ps_2_0", &code)
        && SUCCEEDED(device->CreatePixelShader((DWORD*)code->GetBufferPointer(), &ps));
    if (code) { code->Release(); code = NULL; }

    D3DVERTEXELEMENT9 layout[] = {
        { 0, 0,  D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
        { 0, 12, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0 },
        D3DDECL_END()
    };
    shaders_ok = shaders_ok && SUCCEEDED(device->CreateVertexDeclaration(layout, &decl));
    log_line(shaders_ok ? "d3d-shaders pass=1\r\n" : "d3d-shaders pass=0\r\n");
    if (!shaders_ok)
        ++failures;

    HRESULT tex_hr = device->CreateTexture(kWidth, kHeight, 1, 0, D3DFMT_LIN_A8R8G8B8, D3DPOOL_DEFAULT, &tex, NULL);
    bool tex_ok = SUCCEEDED(tex_hr) && tex != NULL;
    log_line(tex_ok ? "d3d-linear-texture pass=1\r\n" : "d3d-linear-texture pass=0\r\n");
    if (!tex_ok)
        ++failures;

    unsigned ttf_size = 0;
    unsigned char* ttf_bytes = read_entire_file("game:\\DejaVuSans.ttf", &ttf_size);
    char line[256];
    _snprintf(line, sizeof(line) - 1, "font-load bytes=%u pass=%d\r\n", ttf_size, ttf_bytes ? 1 : 0);
    line[sizeof(line) - 1] = '\0';
    log_line(line);
    if (!ttf_bytes)
        ++failures;

    unsigned char* cpu_surface = (unsigned char*)_aligned_malloc((size_t)kStride * (size_t)kHeight, 16);
    if (!cpu_surface) {
        log_line("cpu-surface-alloc pass=0\r\n");
        ++failures;
    }

    if (failures == 0) {
        long long t0 = xc_runtime_clock_ns(1);
        unsigned render_failures = xc_cairo_render_test_frame(
            cpu_surface, kWidth, kHeight, kStride, ttf_bytes, ttf_size, log_line);
        long long t1 = xc_runtime_clock_ns(1);
        failures += render_failures;

        D3DLOCKED_RECT locked;
        HRESULT lock_hr = tex->LockRect(0, &locked, NULL, 0);
        if (SUCCEEDED(lock_hr)) {
            for (int y = 0; y < kHeight; ++y) {
                memcpy((unsigned char*)locked.pBits + (size_t)y * (size_t)locked.Pitch,
                       cpu_surface + (size_t)y * (size_t)kStride,
                       (size_t)kStride);
            }
            tex->UnlockRect(0);
            long long t2 = xc_runtime_clock_ns(1);
            _snprintf(line, sizeof(line) - 1,
                "upload pitch=%d render_ms=%.2f upload_ms=%.2f pass=1\r\n",
                locked.Pitch, (double)(t1 - t0) / 1e6, (double)(t2 - t1) / 1e6);
            line[sizeof(line) - 1] = '\0';
            log_line(line);
        } else {
            log_line("upload pass=0\r\n");
            ++failures;
        }
    }

    if (ttf_bytes) free(ttf_bytes);
    if (cpu_surface) _aligned_free(cpu_surface);

    _snprintf(line, sizeof(line) - 1, "COMPLETE pass=%u failures=%u\r\n", failures == 0 ? 1u : 0u, failures);
    line[sizeof(line) - 1] = '\0';
    log_line(line);

    const QuadVertex quad[6] = {
        { -1.0f,  1.0f, 0.0f, 0.0f, 0.0f },
        {  1.0f,  1.0f, 0.0f, 1.0f, 0.0f },
        { -1.0f, -1.0f, 0.0f, 0.0f, 1.0f },
        { -1.0f, -1.0f, 0.0f, 0.0f, 1.0f },
        {  1.0f,  1.0f, 0.0f, 1.0f, 0.0f },
        {  1.0f, -1.0f, 0.0f, 1.0f, 1.0f },
    };

    for (;;) {
        if (failures == 0 && tex && vs && ps && decl) {
            device->Clear(0, NULL, D3DCLEAR_TARGET, 0xFF000000, 1.0f, 0);
            device->SetVertexDeclaration(decl);
            device->SetVertexShader(vs);
            device->SetPixelShader(ps);
            device->SetTexture(0, tex);
            device->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
            device->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
            device->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
            device->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
            device->SetRenderState(D3DRS_ZENABLE, FALSE);
            device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
            device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
            device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, quad, sizeof(QuadVertex));
        } else {
            device->Clear(0, NULL, D3DCLEAR_TARGET, 0xFFA02020, 1.0f, 0);
        }
        device->Present(NULL, NULL, NULL, NULL);
        Sleep(16);
    }
}
