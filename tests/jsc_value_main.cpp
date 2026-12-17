#include <xtl.h>
#include <stdio.h>
#include "jsc_value_bridge.h"

static CRITICAL_SECTION g_log_lock;
static volatile LONG g_state;
static volatile LONG g_failures;

static void log_line(const char* text)
{
    EnterCriticalSection(&g_log_lock);
    OutputDebugStringA(text);
    FILE* file = fopen("game:\\jsc-value.log", "ab");
    if (file) {
        fputs(text, file);
        fflush(file);
        fclose(file);
    }
    LeaveCriticalSection(&g_log_lock);
}

static void log_check(const char* label, bool pass)
{
    if (!pass)
        InterlockedIncrement(&g_failures);
    char line[192];
    _snprintf(line, sizeof(line) - 1, "%s pass=%u failures=%ld\r\n",
        label, pass ? 1u : 0u, g_failures);
    line[sizeof(line) - 1] = 0;
    log_line(line);
}

static DWORD WINAPI test_worker(void*)
{
    xc_jsc_value_result result;
    ZeroMemory(&result, sizeof(result));
    const bool overall = xc_jsc_value_test(&result) != 0;
    char line[320];
    _snprintf(line, sizeof(line) - 1,
        "jsc-value encoded=%lu descriptor=%lu value=%lu tag-offset=%lu payload-offset=%lu\r\n",
        result.encoded_size, result.descriptor_size, result.value_size,
        result.tag_offset, result.payload_offset);
    line[sizeof(line) - 1] = 0;
    log_line(line);

    log_check("jsc-value-ppc32-layout", result.encoded_size == 8 && result.descriptor_size == 8
        && result.value_size == 8 && result.tag_offset == 0 && result.payload_offset == 4);
    log_check("jsc-value-big-endian-bytes", result.endian_bytes_ok == 1);
    log_check("jsc-value-integer", result.int32_ok == 1 && result.negative_int32_ok == 1);
    log_check("jsc-value-encoded-roundtrip", result.encoded_int32_ok == 1);
    log_check("jsc-value-boolean", result.boolean_ok == 1);
    log_check("jsc-value-null-undefined", result.null_undefined_ok == 1);
    log_check("jsc-value-double", result.double_ok == 1);
    log_check("jsc-value-negative-zero", result.negative_zero_ok == 1);
    log_check("jsc-value-pure-nan", result.nan_purification_ok == 1);
    log_check("jsc-value-overall", overall);

    InterlockedExchange(&g_state, g_failures ? 2 : 1);
    return 0;
}

void __cdecl main()
{
    InitializeCriticalSection(&g_log_lock);
    FILE* file = fopen("game:\\jsc-value.log", "wb");
    if (file)
        fclose(file);
    log_line("START upstream JavaScriptCore JSValue PPC32 CLoop layout gate\r\n");

    IDirect3D9* api = Direct3DCreate9(D3D_SDK_VERSION);
    IDirect3DDevice9* device = NULL;
    D3DPRESENT_PARAMETERS params;
    ZeroMemory(&params, sizeof(params));
    params.BackBufferWidth = 1280;
    params.BackBufferHeight = 720;
    params.BackBufferCount = 1;
    params.BackBufferFormat = D3DFMT_A8R8G8B8;
    params.FrontBufferFormat = D3DFMT_LE_X8R8G8B8;
    params.SwapEffect = D3DSWAPEFFECT_DISCARD;
    params.PresentationInterval = D3DPRESENT_INTERVAL_ONE;
    if (api)
        api->CreateDevice(0, D3DDEVTYPE_HAL, NULL, D3DCREATE_HARDWARE_VERTEXPROCESSING, &params, &device);

    HANDLE worker = CreateThread(NULL, 512u * 1024u, test_worker, NULL, 0, NULL);
    if (!worker) {
        log_check("jsc-value-worker", false);
        InterlockedExchange(&g_state, 2);
    } else {
        log_check("jsc-value-worker", true);
        CloseHandle(worker);
    }
    const DWORD start = GetTickCount();
    bool warned = false;
    bool logged = false;
    for (;;) {
        const LONG state = InterlockedCompareExchange(&g_state, 0, 0);
        if (!state && GetTickCount() - start > 30000 && !warned) {
            warned = true;
            log_line("TIMEOUT JSValue tests did not finish in 30s\r\n");
        }
        if (state && !logged) {
            logged = true;
            char line[128];
            _snprintf(line, sizeof(line) - 1, "COMPLETE pass=%u failures=%ld\r\n", state == 1 ? 1u : 0u, g_failures);
            line[sizeof(line) - 1] = 0;
            log_line(line);
        }
        const DWORD color = state == 1 ? 0xff208040 : (state == 2 || warned ? 0xffa02020 : 0xffb08020);
        if (device) {
            device->Clear(0, NULL, D3DCLEAR_TARGET, color, 1, 0);
            device->Present(NULL, NULL, NULL, NULL);
        }
        Sleep(16);
    }
}
