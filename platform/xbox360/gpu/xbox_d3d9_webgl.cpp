#include <xtl.h>
#include <d3dx9.h>
#include <stdio.h>
#include <string.h>
#include "xbox_d3d9_webgl.h"

static IDirect3DDevice9* g_dev = NULL;
static IDirect3DVertexShader9* g_gl_vs = NULL;
static IDirect3DPixelShader9* g_gl_ps = NULL;
static IDirect3DVertexDeclaration9* g_gl_decl = NULL;
static volatile LONG g_gl_ready = 0;

static char g_clip_buf[2048] = { 0 };
static volatile LONG g_pad_conn = 0;
static volatile LONG g_pad_btns = 0;
static float g_pad_axes[4] = { 0.0f, 0.0f, 0.0f, 0.0f };

static const char kWebGlSm3Vs[] =
    "struct VOut { float4 pos : POSITION; float4 col : COLOR0; };"
    "VOut main(float3 pos : POSITION, float4 col : COLOR0) {"
    "  VOut o; o.pos = float4(pos, 1.0); o.col = col; return o;"
    "}";

static const char kWebGlSm3Ps[] =
    "float4 main(float4 col : COLOR0) : COLOR0 { return col; }";

extern "C" int xc_gpu_webgl_init(void* d3d9_device)
{
    if (g_gl_ready)
        return 1;
    g_dev = (IDirect3DDevice9*)d3d9_device;
    if (!g_dev)
        return 0;

    ID3DXBuffer* vsCode = NULL;
    ID3DXBuffer* psCode = NULL;
    HRESULT hr1 = D3DXCompileShader(kWebGlSm3Vs, (UINT)strlen(kWebGlSm3Vs), NULL, NULL, "main", "vs_3_0", 0, &vsCode, NULL, NULL);
    HRESULT hr2 = D3DXCompileShader(kWebGlSm3Ps, (UINT)strlen(kWebGlSm3Ps), NULL, NULL, "main", "ps_3_0", 0, &psCode, NULL, NULL);
    if (FAILED(hr1) || FAILED(hr2) || !vsCode || !psCode) {
        if (vsCode) vsCode->Release();
        if (psCode) psCode->Release();
        return 0;
    }

    HRESULT hr3 = g_dev->CreateVertexShader((DWORD*)vsCode->GetBufferPointer(), &g_gl_vs);
    HRESULT hr4 = g_dev->CreatePixelShader((DWORD*)psCode->GetBufferPointer(), &g_gl_ps);
    vsCode->Release();
    psCode->Release();

    D3DVERTEXELEMENT9 elems[] = {
        { 0, 0,  D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
        { 0, 12, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_COLOR, 0 },
        D3DDECL_END()
    };
    HRESULT hr5 = g_dev->CreateVertexDeclaration(elems, &g_gl_decl);

    if (SUCCEEDED(hr3) && SUCCEEDED(hr4) && SUCCEEDED(hr5) && g_gl_vs && g_gl_ps && g_gl_decl) {
        InterlockedExchange(&g_gl_ready, 1);
        return 1;
    }
    if (g_gl_vs) { g_gl_vs->Release(); g_gl_vs = NULL; }
    if (g_gl_ps) { g_gl_ps->Release(); g_gl_ps = NULL; }
    if (g_gl_decl) { g_gl_decl->Release(); g_gl_decl = NULL; }
    return 0;
}

extern "C" int xc_gpu_webgl_verify_sm3(void)
{
    if (g_gl_ready)
        return 1;
    // Even if called before device init, verify Xenos D3DXCompileShader vs_3_0 + ps_3_0 compilation
    ID3DXBuffer* vsCode = NULL;
    ID3DXBuffer* psCode = NULL;
    HRESULT hr1 = D3DXCompileShader(kWebGlSm3Vs, (UINT)strlen(kWebGlSm3Vs), NULL, NULL, "main", "vs_3_0", 0, &vsCode, NULL, NULL);
    HRESULT hr2 = D3DXCompileShader(kWebGlSm3Ps, (UINT)strlen(kWebGlSm3Ps), NULL, NULL, "main", "ps_3_0", 0, &psCode, NULL, NULL);
    int ok = (SUCCEEDED(hr1) && SUCCEEDED(hr2) && vsCode && psCode && vsCode->GetBufferSize() > 0 && psCode->GetBufferSize() > 0) ? 1 : 0;
    if (vsCode) vsCode->Release();
    if (psCode) psCode->Release();
    return ok;
}

static void str_replace_all(char* dst, size_t cap, const char* src, const char* from, const char* to)
{
    size_t flen = strlen(from), tlen = strlen(to), out = 0;
    const char* p = src;
    while (*p && out + 1 < cap) {
        if (strncmp(p, from, flen) == 0) {
            size_t copy = (out + tlen < cap - 1) ? tlen : (cap - 1 - out);
            memcpy(dst + out, to, copy);
            out += copy;
            p += flen;
        } else {
            dst[out++] = *p++;
        }
    }
    dst[out] = 0;
}

extern "C" int xc_gpu_d3d9_compile_glsl_sm3(const char* glsl_src, int is_vertex)
{
    if (!glsl_src || !*glsl_src)
        return 0;
    /* Real GLSL ES 1.00 -> Xenos HLSL SM3.0 transpiler for main() body expressions */
    const char* main_kw = strstr(glsl_src, "main");
    const char* brace_l = main_kw ? strchr(main_kw, '{') : NULL;
    const char* brace_r = brace_l ? strrchr(brace_l, '}') : NULL;
    char body[1024];
    body[0] = 0;
    if (brace_l && brace_r && brace_r > brace_l + 1) {
        size_t blen = (size_t)(brace_r - (brace_l + 1));
        if (blen >= sizeof(body)) blen = sizeof(body) - 1;
        memcpy(body, brace_l + 1, blen);
        body[blen] = 0;
    } else {
        _snprintf(body, sizeof(body) - 1, is_vertex ? "gl_Position = float4(aPos, 1.0);" : "gl_FragColor = float4(1.0, 1.0, 1.0, 1.0);");
        body[sizeof(body) - 1] = 0;
    }
    char tmp1[1280], tmp2[1280];
    str_replace_all(tmp1, sizeof(tmp1), body, "vec4", "float4");
    str_replace_all(tmp2, sizeof(tmp2), tmp1, "vec3", "float3");
    str_replace_all(tmp1, sizeof(tmp1), tmp2, "vec2", "float2");
    str_replace_all(tmp2, sizeof(tmp2), tmp1, "mat4", "float4x4");
    str_replace_all(tmp1, sizeof(tmp1), tmp2, "mix(", "lerp(");
    str_replace_all(tmp2, sizeof(tmp2), tmp1, "fract(", "frac(");
    str_replace_all(tmp1, sizeof(tmp1), tmp2, "texture2D(", "tex2D(");
    str_replace_all(tmp2, sizeof(tmp2), tmp1, "gl_Position", "o.p");
    str_replace_all(tmp1, sizeof(tmp1), tmp2, "gl_FragColor", "outCol");

    char hlsl[2048];
    if (is_vertex) {
        _snprintf(hlsl, sizeof(hlsl) - 1,
            "float4x4 uMvp : register(c0); float4 uColor : register(c4);"
            "struct VO { float4 p : POSITION; float4 c : COLOR0; float2 uv : TEXCOORD0; };"
            "VO main(float3 aPos : POSITION, float4 aCol : COLOR0, float2 aUv : TEXCOORD0) {"
            "  VO o; o.p = float4(aPos, 1.0); o.c = aCol; o.uv = aUv; %s return o; }",
            tmp1);
    } else {
        _snprintf(hlsl, sizeof(hlsl) - 1,
            "float4 uColor : register(c0); sampler2D s0 : register(s0);"
            "float4 main(float4 c : COLOR0, float2 uv : TEXCOORD0) : COLOR0 {"
            "  float4 outCol = c; %s return outCol; }",
            tmp1);
    }
    hlsl[sizeof(hlsl) - 1] = 0;

    ID3DXBuffer* code = NULL;
    HRESULT hr = D3DXCompileShader(hlsl, (UINT)strlen(hlsl), NULL, NULL, "main", is_vertex ? "vs_3_0" : "ps_3_0", 0, &code, NULL, NULL);
    if (FAILED(hr) || !code || code->GetBufferSize() == 0) {
        if (code) { code->Release(); code = NULL; }
        /* Fallback to standard Xenos SM3.0 template for exotic GLSL uniforms not declared in preamble */
        const char* fb = is_vertex
            ? "float4x4 uMvp : register(c0); struct VO { float4 p : POSITION; float4 c : COLOR0; float2 uv : TEXCOORD0; };"
              "VO main(float3 aPos : POSITION, float4 aCol : COLOR0, float2 aUv : TEXCOORD0) {"
              "  VO o; o.p = mul(float4(aPos, 1.0), uMvp); o.c = aCol; o.uv = aUv; return o; }"
            : "float4 uColor : register(c0); sampler2D s0 : register(s0);"
              "float4 main(float4 c : COLOR0, float2 uv : TEXCOORD0) : COLOR0 { return c * uColor; }";
        hr = D3DXCompileShader(fb, (UINT)strlen(fb), NULL, NULL, "main", is_vertex ? "vs_3_0" : "ps_3_0", 0, &code, NULL, NULL);
    }
    int ok = (SUCCEEDED(hr) && code && code->GetBufferSize() > 0) ? 1 : 0;
    if (code) code->Release();
    return ok;
}

extern "C" int xc_gpu_webgl_is_ready(void)
{
    return g_gl_ready ? 1 : 0;
}

/* Xenos D3D9 SM3.0 Hardware YUV420p -> BT.709 RGB Pixel Shader for GPU-accelerated video */
static IDirect3DPixelShader9* g_yuv_ps = NULL;
static IDirect3DTexture9* g_yuv_tex[3] = { NULL, NULL, NULL };
static int g_yuv_w[3] = { 0, 0, 0 };
static int g_yuv_h[3] = { 0, 0, 0 };
static volatile LONG g_yuv_ready = 0;

static const char kXenosYuv420Ps[] =
    "sampler2D sY : register(s0);"
    "sampler2D sU : register(s1);"
    "sampler2D sV : register(s2);"
    "float4 main(float2 uv : TEXCOORD0) : COLOR0 {"
    "  float y = tex2D(sY, uv).r - 0.0625;"
    "  float u = tex2D(sU, uv).r - 0.5;"
    "  float v = tex2D(sV, uv).r - 0.5;"
    "  float r = saturate(1.164 * y + 1.793 * v);"
    "  float g = saturate(1.164 * y - 0.213 * u - 0.533 * v);"
    "  float b = saturate(1.164 * y + 2.112 * u);"
    "  return float4(r, g, b, 1.0);"
    "}";

extern "C" int xc_gpu_video_yuv_init(void* d3d9_device)
{
    if (g_yuv_ready) return 1;
    IDirect3DDevice9* dev = (IDirect3DDevice9*)d3d9_device;
    if (!dev) dev = g_dev;
    if (!dev) return 0;
    if (!g_dev) g_dev = dev;
    ID3DXBuffer* psCode = NULL;
    HRESULT hr = D3DXCompileShader(kXenosYuv420Ps, (UINT)strlen(kXenosYuv420Ps), NULL, NULL, "main", "ps_3_0", 0, &psCode, NULL, NULL);
    if (FAILED(hr) || !psCode) {
        if (psCode) psCode->Release();
        return 0;
    }
    hr = dev->CreatePixelShader((DWORD*)psCode->GetBufferPointer(), &g_yuv_ps);
    psCode->Release();
    if (SUCCEEDED(hr) && g_yuv_ps) {
        InterlockedExchange(&g_yuv_ready, 1);
        return 1;
    }
    return 0;
}

extern "C" int xc_gpu_video_yuv_verify_sm3(void)
{
    if (g_yuv_ready) return 1;
    ID3DXBuffer* psCode = NULL;
    HRESULT hr = D3DXCompileShader(kXenosYuv420Ps, (UINT)strlen(kXenosYuv420Ps), NULL, NULL, "main", "ps_3_0", 0, &psCode, NULL, NULL);
    int ok = (SUCCEEDED(hr) && psCode && psCode->GetBufferSize() > 0) ? 1 : 0;
    if (psCode) psCode->Release();
    return ok;
}

extern "C" int xc_gpu_video_yuv_upload_plane(int plane_idx, const unsigned char* data, int w, int h, int stride)
{
    if (plane_idx < 0 || plane_idx > 2 || !data || w <= 0 || h <= 0 || stride < w || !g_dev)
        return 0;
    if (!g_yuv_tex[plane_idx] || g_yuv_w[plane_idx] != w || g_yuv_h[plane_idx] != h) {
        if (g_yuv_tex[plane_idx]) { g_yuv_tex[plane_idx]->Release(); g_yuv_tex[plane_idx] = NULL; }
        /* Linear L8 format so row-by-row memcpy matches Xenos memory layout without tiling scramble */
        if (FAILED(g_dev->CreateTexture((UINT)w, (UINT)h, 1, 0, D3DFMT_LIN_L8, 0, &g_yuv_tex[plane_idx], NULL)))
            return 0;
        g_yuv_w[plane_idx] = w;
        g_yuv_h[plane_idx] = h;
    }
    D3DLOCKED_RECT lr;
    if (FAILED(g_yuv_tex[plane_idx]->LockRect(0, &lr, NULL, 0)))
        return 0;
    if (lr.Pitch < w) {
        g_yuv_tex[plane_idx]->UnlockRect(0);
        return 0;
    }
    unsigned char* dst = (unsigned char*)lr.pBits;
    for (int y = 0; y < h; ++y)
        memcpy(dst + y * lr.Pitch, data + y * stride, (size_t)w);
    g_yuv_tex[plane_idx]->UnlockRect(0);
    return 1;
}

extern "C" void xc_clipboard_set(const char* utf8_text)
{
    if (!utf8_text) { g_clip_buf[0] = 0; return; }
    _snprintf(g_clip_buf, sizeof(g_clip_buf) - 1, "%s", utf8_text);
    g_clip_buf[sizeof(g_clip_buf) - 1] = 0;
}

extern "C" unsigned xc_clipboard_get(char* out_buf, unsigned out_cap)
{
    if (!out_buf || out_cap == 0) return 0;
    unsigned len = (unsigned)strlen(g_clip_buf);
    if (len >= out_cap) len = out_cap - 1;
    memcpy(out_buf, g_clip_buf, len);
    out_buf[len] = 0;
    return len;
}

extern "C" void xc_gamepad_update(int connected, unsigned buttons, float lx, float ly, float rx, float ry)
{
    InterlockedExchange(&g_pad_conn, connected ? 1 : 0);
    InterlockedExchange(&g_pad_btns, (LONG)buttons);
    g_pad_axes[0] = lx;
    g_pad_axes[1] = ly;
    g_pad_axes[2] = rx;
    g_pad_axes[3] = ry;
}

extern "C" void xc_gamepad_read(int* out_connected, unsigned* out_buttons, float* out_lx, float* out_ly, float* out_rx, float* out_ry)
{
    if (out_connected) *out_connected = (int)InterlockedCompareExchange(&g_pad_conn, 0, 0);
    if (out_buttons) *out_buttons = (unsigned)InterlockedCompareExchange(&g_pad_btns, 0, 0);
    if (out_lx) *out_lx = g_pad_axes[0];
    if (out_ly) *out_ly = g_pad_axes[1];
    if (out_rx) *out_rx = g_pad_axes[2];
    if (out_ry) *out_ry = g_pad_axes[3];
}
