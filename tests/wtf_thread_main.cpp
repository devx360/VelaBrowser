#include <xtl.h>
#include <stdio.h>
#include "wtf_thread_bridge.h"

static CRITICAL_SECTION g_log_lock;
static volatile LONG g_state;
static volatile LONG g_failures;

static void log_line(const char* text)
{
    EnterCriticalSection(&g_log_lock);
    OutputDebugStringA(text);
    FILE* file = fopen("game:\\wtf-thread.log", "ab");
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
    xc_wtf_thread_result result;
    ZeroMemory(&result, sizeof(result));
    const bool overall = xc_wtf_thread_primitives_test(&result) != 0;

    char line[320];
    _snprintf(line, sizeof(line) - 1,
        "wtf-thread counter=%lu tls-dtors=%lu ready=%lu worker-failures=%lu trylock-busy=%lu expired-timeout=%lu stackbounds=%lu\r\n",
        result.mutex_counter, result.tls_destructors, result.workers_ready, result.worker_failures,
        result.trylock_busy, result.expired_timed_wait, result.stack_bounds_ok);
    line[sizeof(line) - 1] = 0;
    log_line(line);

    log_check("wtf-mutex-counter", result.mutex_counter == 20000);
    log_check("wtf-condition-workers", result.workers_ready == 4 && result.worker_failures == 0);
    log_check("wtf-tls-destructors", result.tls_destructors == 4);
    log_check("wtf-trylock-nonrecursive", result.trylock_busy == 1);
    log_check("wtf-condition-expired-timeout", result.expired_timed_wait == 1);
    log_check("wtf-stackbounds-regression", result.stack_bounds_ok == 1);
    log_check("wtf-thread-primitives-overall", overall);

    InterlockedExchange(&g_state, g_failures ? 2 : 1);
    return 0;
}

void __cdecl main()
{
    InitializeCriticalSection(&g_log_lock);
    FILE* file = fopen("game:\\wtf-thread.log", "wb");
    if (file)
        fclose(file);
    log_line("START upstream WTF threading/TLS Xbox 360 test\r\n");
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
            log_line("TIMEOUT WTF threading/TLS test did not finish in 30s\r\n");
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
