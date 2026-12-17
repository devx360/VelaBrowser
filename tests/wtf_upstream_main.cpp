#include <xtl.h>
#include <stdio.h>
#include "wtf_upstream_bridge.h"

static CRITICAL_SECTION g_log_lock;
static volatile LONG g_state;
static volatile LONG g_failures;

static void log_line(const char* text)
{
    EnterCriticalSection(&g_log_lock);
    OutputDebugStringA(text);
    FILE* file = fopen("game:\\wtf-upstream.log", "ab");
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

static bool check_bounds(const char* label)
{
    xc_wtf_upstream_stack_info info;
    ZeroMemory(&info, sizeof(info));
    const bool pass = xc_wtf_upstream_stack_bounds(&info) != 0;

    char line[320];
    _snprintf(line, sizeof(line) - 1,
        "%s sp=%08lx origin=%08lx end=%08lx size=%lu contains=%lu\r\n",
        label, info.stack_pointer, info.origin, info.end, info.size, info.contains_stack_pointer);
    line[sizeof(line) - 1] = 0;
    log_line(line);
    log_check(label, pass);
    return pass;
}

static DWORD WINAPI worker_test(void*)
{
    check_bounds("wtf-worker-stackbounds");
    InterlockedExchange(&g_state, g_failures ? 2 : 1);
    return 0;
}

void __cdecl main()
{
    InitializeCriticalSection(&g_log_lock);
    FILE* file = fopen("game:\\wtf-upstream.log", "wb");
    if (file)
        fclose(file);
    log_line("START upstream WTF StackBounds Xbox 360 test\r\n");

    log_check("pointer-size", sizeof(void*) == 4);
    check_bounds("wtf-main-stackbounds");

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

    HANDLE worker = CreateThread(NULL, 256u * 1024u, worker_test, NULL, 0, NULL);
    if (!worker) {
        log_check("worker-create", false);
        InterlockedExchange(&g_state, 2);
    } else {
        log_check("worker-create", true);
        CloseHandle(worker);
    }

    const DWORD start = GetTickCount();
    bool warned = false;
    for (;;) {
        const LONG state = InterlockedCompareExchange(&g_state, 0, 0);
        if (!state && GetTickCount() - start > 30000 && !warned) {
            warned = true;
            log_line("TIMEOUT upstream WTF test did not finish in 30s\r\n");
        }
        if (state) {
            static bool completedLogged = false;
            if (!completedLogged) {
                completedLogged = true;
                char line[128];
                _snprintf(line, sizeof(line) - 1, "COMPLETE pass=%u failures=%ld\r\n", state == 1 ? 1u : 0u, g_failures);
                line[sizeof(line) - 1] = 0;
                log_line(line);
            }
        }
        const DWORD color = state == 1 ? 0xff208040 : (state == 2 || warned ? 0xffa02020 : 0xffb08020);
        if (device) {
            device->Clear(0, NULL, D3DCLEAR_TARGET, color, 1, 0);
            device->Present(NULL, NULL, NULL, NULL);
        }
        Sleep(16);
    }
}
