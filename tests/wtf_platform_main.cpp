#include <xtl.h>
#include <stdio.h>

extern "C" unsigned long xc_wtf_platform_device_test();

static CRITICAL_SECTION g_log_lock;
static volatile LONG g_state;

extern "C" void xc_wtf_platform_log(const char* text)
{
    EnterCriticalSection(&g_log_lock);
    OutputDebugStringA(text);
    FILE* file = fopen("game:\\wtf-platform.log", "ab");
    if (file) {
        fputs(text, file);
        fflush(file);
        fclose(file);
    }
    LeaveCriticalSection(&g_log_lock);
}

static DWORD WINAPI run_test(void*)
{
    const unsigned long failures = xc_wtf_platform_device_test();
    char line[128];
    _snprintf(line, sizeof(line) - 1, "COMPLETE pass=%u failures=%lu\r\n", failures == 0 ? 1u : 0u, failures);
    line[sizeof(line) - 1] = 0;
    xc_wtf_platform_log(line);
    InterlockedExchange(&g_state, failures ? 2 : 1);
    return 0;
}

void __cdecl main()
{
    InitializeCriticalSection(&g_log_lock);
    FILE* file = fopen("game:\\wtf-platform.log", "wb");
    if (file)
        fclose(file);
    xc_wtf_platform_log("START WTF platform capability test\r\n");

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

    HANDLE worker = CreateThread(NULL, 256u * 1024u, run_test, NULL, 0, NULL);
    if (!worker) {
        xc_wtf_platform_log("test-worker-create-failed\r\n");
        InterlockedExchange(&g_state, 2);
    } else
        CloseHandle(worker);

    const DWORD start = GetTickCount();
    bool warned = false;
    for (;;) {
        const LONG state = InterlockedCompareExchange(&g_state, 0, 0);
        if (!state && GetTickCount() - start > 30000 && !warned) {
            warned = true;
            xc_wtf_platform_log("TIMEOUT test did not finish in 30s\r\n");
        }
        const DWORD color = state == 1 ? 0xff208040 : (state == 2 || warned ? 0xffa02020 : 0xffb08020);
        if (device) {
            device->Clear(0, NULL, D3DCLEAR_TARGET, color, 1, 0);
            device->Present(NULL, NULL, NULL, NULL);
        }
        Sleep(16);
    }
}
