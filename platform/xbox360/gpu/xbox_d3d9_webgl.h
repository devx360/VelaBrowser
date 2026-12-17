#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Initialize Xenos D3D9 Shader Model 3.0 GPU / WebGL pipeline on the active IDirect3DDevice9 */
int xc_gpu_webgl_init(void* d3d9_device);

/* Compile & verify a real Xenos vs_3_0 + ps_3_0 shader pair. Returns 1 on success. */
int xc_gpu_webgl_verify_sm3(void);

/* Transpile GLSL ES vertex/fragment shader to HLSL SM3.0 and compile with D3DXCompileShader */
int xc_gpu_d3d9_compile_glsl_sm3(const char* glsl_src, int is_vertex);

/* Query whether Xenos SM3.0 GPU pipeline is initialized and verified */
int xc_gpu_webgl_is_ready(void);

/* Xenos D3D9 SM3.0 hardware YUV420 -> BT.709 RGB GPU video acceleration */
int xc_gpu_video_yuv_init(void* d3d9_device);
int xc_gpu_video_yuv_verify_sm3(void);
int xc_gpu_video_yuv_upload_plane(int plane_idx, const unsigned char* data, int w, int h, int stride);

/* Shared in-memory UTF-8 Clipboard (Pasteboard + navigator.clipboard) */
void xc_clipboard_set(const char* utf8_text);
unsigned xc_clipboard_get(char* out_buf, unsigned out_cap);

/* Live Xbox 360 XInput Gamepad snapshot for navigator.getGamepads() */
void xc_gamepad_update(int connected, unsigned buttons, float lx, float ly, float rx, float ry);
void xc_gamepad_read(int* out_connected, unsigned* out_buttons, float* out_lx, float* out_ly, float* out_rx, float* out_ry);

#ifdef __cplusplus
}
#endif
