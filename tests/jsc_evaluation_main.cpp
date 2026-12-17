#include <xtl.h>
#include <stdio.h>
#include <stdlib.h>
#include <malloc.h>
#include "jsc_evaluation_bridge.h"
#include "thread_api.h"
#include "process_api.h"

static volatile LONG g_state;
static volatile LONG g_failures;
static CRITICAL_SECTION g_log_lock;

extern "C" void* xc_runtime_aligned_alloc(unsigned n, unsigned a) { return _aligned_malloc(n ? n : 1, a); }
extern "C" void xc_runtime_aligned_free(void* p) { _aligned_free(p); }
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
    FILE* file = fopen("game:\\jsc-evaluation.log", "ab");
    if (file) {
        fputs(text, file);
        fflush(file);
        fclose(file);
    }
    LeaveCriticalSection(&g_log_lock);
}

extern "C" void xc_runtime_log(const char* name, unsigned pass, unsigned failures)
{
    char line[256];
    _snprintf(line, sizeof(line) - 1, "runtime-%s pass=%u failures=%u\r\n", name ? name : "?", pass, failures);
    line[sizeof(line) - 1] = 0;
    log_line(line);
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
    unsigned long total, available;
    xc_runtime_physical_memory(&total, &available);
    char memoryLine[160];
    _snprintf(memoryLine, sizeof(memoryLine) - 1, "memory-before total=%lu available=%lu\r\n", total, available);
    memoryLine[sizeof(memoryLine) - 1] = 0;
    log_line(memoryLine);
    // XNet supplies the real cryptographic entropy used by JSC/WTF.
    XNetStartupParams params;
    ZeroMemory(&params, sizeof(params));
    params.cfgSizeOfStruct = sizeof(params);
    int startup = XNetStartup(&params);
    log_check("entropy-xnet-startup", startup == 0);
    if (!startup) {
        unsigned failures = xc_jsc_evaluate_tests(log_line);
        InterlockedExchangeAdd(&g_failures, (LONG)failures);
        // This external worker owns the TLS destructor pass after context release.
        xc_rt_thread_cleanup();
        // Keep XNet active: JSC process-lifetime helper threads may still use entropy.
    }
    xc_runtime_physical_memory(&total, &available);
    _snprintf(memoryLine, sizeof(memoryLine) - 1, "memory-after total=%lu available=%lu\r\n", total, available);
    memoryLine[sizeof(memoryLine) - 1] = 0;
    log_line(memoryLine);

    InterlockedExchange(&g_state, g_failures ? 2 : 1);
    return 0;
}

void __cdecl main()
{
    InitializeCriticalSection(&g_log_lock);
    FILE* file = fopen("game:\\jsc-evaluation.log", "wb");
    if (file)
        fclose(file);
    log_line("START real JSC evaluation Xbox PPC32 BE CLoop no-JIT\r\n");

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

    HANDLE worker = CreateThread(NULL, 2u * 1024u * 1024u, test_worker, NULL, 0, NULL);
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
        if (!state && GetTickCount() - start > 120000 && !warned) {
            warned = true;
            log_line("TIMEOUT real JSC evaluation has not finished in 120s\r\n");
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
