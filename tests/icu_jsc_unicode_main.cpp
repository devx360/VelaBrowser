#include <xtl.h>
#include <stdio.h>
#include <stdlib.h>
#include <malloc.h>
#include "icu_jsc_unicode_bridge.h"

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
    FILE* file = fopen("game:\\icu-jsc-unicode.log", "ab");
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
    xc_icu_jsc_unicode_result result;
    ZeroMemory(&result, sizeof(result));
    const bool overall = xc_icu_jsc_unicode_test(&result) != 0;

    char line[512];
    _snprintf(line, sizeof(line) - 1,
        "icu-jsc-unicode version=%lu prop=%lu id=%lu simple-case=%lu fold=%lu nfc=%lu nfd=%lu nfc-norm=%lu nfd-norm=%lu norm-check=%lu\r\n",
        result.unicode_version_ok, result.property_ok, result.identifier_property_ok,
        result.simple_case_ok, result.full_casefold_ok, result.nfc_instance_ok,
        result.nfd_instance_ok, result.nfc_normalize_ok, result.nfd_normalize_ok,
        result.normalization_check_ok);
    line[sizeof(line) - 1] = 0;
    log_line(line);

    log_check("icu-unicode-version", result.unicode_version_ok == 1);
    log_check("icu-unicode-properties", result.property_ok == 1);
    log_check("icu-jsc-id-properties", result.identifier_property_ok == 1);
    log_check("icu-simple-case", result.simple_case_ok == 1);
    log_check("icu-full-casefold", result.full_casefold_ok == 1);
    log_check("icu-nfc-instance", result.nfc_instance_ok == 1);
    log_check("icu-nfd-instance", result.nfd_instance_ok == 1);
    log_check("icu-nfc-normalize", result.nfc_normalize_ok == 1);
    log_check("icu-nfd-normalize", result.nfd_normalize_ok == 1);
    log_check("icu-normalization-check", result.normalization_check_ok == 1);
    log_check("icu-jsc-unicode-overall", overall);

    InterlockedExchange(&g_state, g_failures ? 2 : 1);
    return 0;
}

void __cdecl main()
{
    InitializeCriticalSection(&g_log_lock);
    FILE* file = fopen("game:\\icu-jsc-unicode.log", "wb");
    if (file)
        fclose(file);
    log_line("START ICU 74.2 JSC Unicode core Xbox 360 test\r\n");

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
            log_line("TIMEOUT ICU JSC Unicode test did not finish in 30s\r\n");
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
