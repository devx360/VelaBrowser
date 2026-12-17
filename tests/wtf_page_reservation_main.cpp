#include <xtl.h>
#include <stdio.h>
#include "wtf_page_reservation_bridge.h"

static CRITICAL_SECTION g_log_lock;
static volatile LONG g_state;
static volatile LONG g_failures;

static void log_line(const char* text)
{
    EnterCriticalSection(&g_log_lock);
    OutputDebugStringA(text);
    FILE* file = fopen("game:\\wtf-page-reservation.log", "ab");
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
    xc_wtf_page_reservation_result result;
    ZeroMemory(&result, sizeof(result));
    const bool overall = xc_wtf_page_reservation_test(&result) != 0;
    char line[320];
    _snprintf(line, sizeof(line) - 1,
        "wtf-page page=%lu granularity=%lu bytes=%lu reserve=%lu commit=%lu partial=%lu recommit=%lu protect=%lu guard=%lu aligned=%lu\r\n",
        result.page_size, result.granularity, result.reservation_bytes,
        result.reserved_only_ok, result.commit_zero_ok, result.partial_commit_ok,
        result.recommit_zero_ok, result.protect_ok, result.guard_pages_ok,
        result.aligned_reserve_ok);
    line[sizeof(line) - 1] = 0;
    log_line(line);

    log_check("wtf-page-page-size", result.page_size == 4096 && result.granularity == 65536);
    log_check("wtf-page-uncommitted-reserve", result.reserved_only_ok == 1);
    log_check("wtf-page-commit-zero", result.commit_zero_ok == 1);
    log_check("wtf-page-partial-commit", result.partial_commit_ok == 1);
    log_check("wtf-page-recommit-zero", result.recommit_zero_ok == 1);
    log_check("wtf-page-protect", result.protect_ok == 1);
    log_check("wtf-page-guard-pages", result.guard_pages_ok == 1);
    log_check("wtf-page-aligned-reserve", result.aligned_reserve_ok == 1);
    log_check("wtf-page-overall", overall);

    InterlockedExchange(&g_state, g_failures ? 2 : 1);
    return 0;
}

void __cdecl main()
{
    InitializeCriticalSection(&g_log_lock);
    FILE* file = fopen("game:\\wtf-page-reservation.log", "wb");
    if (file)
        fclose(file);
    log_line("START upstream WTF PageReservation CLoop stack VM gate\r\n");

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
        log_check("wtf-page-worker", false);
        InterlockedExchange(&g_state, 2);
    } else {
        log_check("wtf-page-worker", true);
        CloseHandle(worker);
    }
    const DWORD start = GetTickCount();
    bool warned = false;
    bool logged = false;
    for (;;) {
        const LONG state = InterlockedCompareExchange(&g_state, 0, 0);
        if (!state && GetTickCount() - start > 30000 && !warned) {
            warned = true;
            log_line("TIMEOUT PageReservation tests did not finish in 30s\r\n");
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
