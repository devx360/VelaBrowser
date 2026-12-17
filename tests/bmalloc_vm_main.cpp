#include <xtl.h>
#include <stdio.h>
#include "bmalloc_vm_bridge.h"

static CRITICAL_SECTION g_log_lock;
static volatile LONG g_state;
static volatile LONG g_failures;

static void log_line(const char* text)
{
    EnterCriticalSection(&g_log_lock);
    OutputDebugStringA(text);
    FILE* file = fopen("game:\\bmalloc-vm.log", "ab");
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
    xc_bmalloc_vm_result result;
    ZeroMemory(&result, sizeof(result));
    const bool overall = xc_bmalloc_vm_test(&result) != 0;

    char line[384];
    _snprintf(line, sizeof(line) - 1,
        "bmalloc-vm page=%lu physical-page=%lu granularity=%lu reserve=%08lx aligned=%08lx commit-zero=%lu recommit-zero=%lu purge-zero=%lu revoke=%lu aligned-ok=%lu\r\n",
        result.page_size, result.physical_page_size, result.allocation_granularity,
        result.reservation_address, result.aligned_address,
        result.reserve_commit_zero_ok, result.decommit_recommit_zero_ok,
        result.zero_and_purge_ok, result.revoke_ok, result.aligned_reservation_ok);
    line[sizeof(line) - 1] = 0;
    log_line(line);

    log_check("bmalloc-vm-page-info", result.page_size && result.physical_page_size && result.allocation_granularity);
    log_check("bmalloc-vm-reserve-commit-zero", result.reserve_commit_zero_ok == 1);
    log_check("bmalloc-vm-decommit-recommit-zero", result.decommit_recommit_zero_ok == 1);
    log_check("bmalloc-vm-zero-and-purge", result.zero_and_purge_ok == 1);
    log_check("bmalloc-vm-revoke", result.revoke_ok == 1);
    log_check("bmalloc-vm-aligned-reservation", result.aligned_reservation_ok == 1);
    log_check("bmalloc-vm-overall", overall);

    InterlockedExchange(&g_state, g_failures ? 2 : 1);
    return 0;
}

void __cdecl main()
{
    InitializeCriticalSection(&g_log_lock);
    FILE* file = fopen("game:\\bmalloc-vm.log", "wb");
    if (file)
        fclose(file);
    log_line("START upstream bmalloc VMAllocate Xbox 360 test\r\n");
    log_check("pointer-size", sizeof(void*) == 4);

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
            log_line("TIMEOUT bmalloc VM test did not finish in 30s\r\n");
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
