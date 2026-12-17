#include <xtl.h>
#include <stdio.h>
#include "icu_abi_bridge.h"

static volatile LONG g_state;
static volatile LONG g_failures;
static CRITICAL_SECTION g_log_lock;

static void log_line(const char* text)
{
    EnterCriticalSection(&g_log_lock);
    OutputDebugStringA(text);
    FILE* file = fopen("game:\\icu-abi.log", "ab");
    if (file) {
        fputs(text, file);
        fflush(file);
        fclose(file);
    }
    LeaveCriticalSection(&g_log_lock);
}

static void log_check(const char* name, bool pass)
{
    if (!pass)
        InterlockedIncrement(&g_failures);
    char line[192];
    _snprintf(line, sizeof(line) - 1, "%s pass=%u failures=%ld\r\n", name, pass ? 1u : 0u, g_failures);
    line[sizeof(line) - 1] = 0;
    log_line(line);
}

static DWORD WINAPI test_worker(void*)
{
    xc_icu_abi_result result;
    ZeroMemory(&result, sizeof(result));
    const bool overall = xc_icu_abi_test(&result) != 0;

    char line[384];
    _snprintf(line, sizeof(line) - 1,
        "icu-abi version=%lu.%lu ptr=%lu wchar=%lu uchar=%lu uchar32=%lu macro-be=%lu runtime-be=%lu ascii=%lu utf8-default=%lu utf8-decode=%lu utf16-roundtrip=%lu\r\n",
        result.icu_major, result.icu_minor, result.pointer_size, result.wchar_size,
        result.uchar_size, result.uchar32_size, result.macro_big_endian, result.runtime_big_endian,
        result.charset_ascii, result.charset_utf8, result.utf8_decode_ok, result.utf16_roundtrip_ok);
    line[sizeof(line) - 1] = 0;
    log_line(line);

    log_check("icu-version-74", result.icu_major == 74);
    log_check("icu-ppc32-data-model", result.pointer_size == 4 && result.wchar_size == 2 && result.uchar_size == 2 && result.uchar32_size == 4);
    log_check("icu-big-endian-contract", result.macro_big_endian == 1 && result.runtime_big_endian == 1);
    log_check("icu-charset-contract", result.charset_ascii == 1 && result.charset_utf8 == 1);
    log_check("icu-utf8-macros", result.utf8_decode_ok == 1);
    log_check("icu-utf16-macros", result.utf16_roundtrip_ok == 1);
    log_check("icu-abi-overall", overall);

    InterlockedExchange(&g_state, g_failures ? 2 : 1);
    return 0;
}

void __cdecl main()
{
    InitializeCriticalSection(&g_log_lock);
    FILE* file = fopen("game:\\icu-abi.log", "wb");
    if (file)
        fclose(file);
    log_line("START ICU 74.2 Xbox 360 ABI/header test\r\n");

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
        log_check("test-worker-create", false);
        InterlockedExchange(&g_state, 2);
    } else {
        log_check("test-worker-create", true);
        CloseHandle(worker);
    }

    const DWORD start = GetTickCount();
    bool warned = false;
    bool completedLogged = false;
    for (;;) {
        const LONG state = InterlockedCompareExchange(&g_state, 0, 0);
        if (!state && GetTickCount() - start > 30000 && !warned) {
            warned = true;
            log_line("TIMEOUT ICU ABI test did not finish in 30s\r\n");
        }
        if (state && !completedLogged) {
            completedLogged = true;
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
