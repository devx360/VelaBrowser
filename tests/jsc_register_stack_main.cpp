#include <xtl.h>
#include <stdio.h>
#include "jsc_register_stack_bridge.h"

static volatile LONG g_state;
static volatile LONG g_failures;
static CRITICAL_SECTION g_log_lock;

static void log_line(const char* text)
{
    EnterCriticalSection(&g_log_lock);
    OutputDebugStringA(text);
    FILE* file = fopen("game:\\jsc-register-stack.log", "ab");
    if (file) {
        fputs(text, file);
        fflush(file);
        fclose(file);
    }
    LeaveCriticalSection(&g_log_lock);
}

static void check(const char* label, bool ok)
{
    if (!ok)
        InterlockedIncrement(&g_failures);
    char line[200];
    _snprintf(line, sizeof(line) - 1, "%s pass=%u failures=%ld\r\n", label, ok ? 1u : 0u, g_failures);
    line[sizeof(line) - 1] = 0;
    log_line(line);
}

static DWORD WINAPI worker(void*)
{
    xc_jsc_register_stack_result r;
    ZeroMemory(&r, sizeof(r));
    const bool overall = xc_jsc_register_stack_test(&r) != 0;

    char line[384];
    _snprintf(line, sizeof(line) - 1,
        "jsc-register bytes=%lu value=%lu page=%lu capacity=%lu first-commit=%lu expanded=%lu reserve=%lu down=%lu ints=%lu scalars=%lu encoded=%lu shrink-zero=%lu bounds=%lu\r\n",
        r.register_bytes, r.value_bytes, r.page_bytes, r.capacity_bytes,
        r.initial_committed, r.expanded_committed,
        r.reserved_only_ok, r.backward_growth_ok, r.int_registers_ok,
        r.scalar_registers_ok, r.encoded_roundtrip_ok,
        r.shrink_recommit_zero_ok, r.stack_boundaries_ok);
    line[sizeof(line) - 1] = 0;
    log_line(line);

    check("jsc-register-layout", r.register_bytes == 8 && r.value_bytes == 8);
    check("jsc-register-reservation", r.reserved_only_ok == 1);
    check("jsc-register-downward-growth", r.backward_growth_ok == 1);
    check("jsc-register-int-slots", r.int_registers_ok == 1);
    check("jsc-register-scalar-slots", r.scalar_registers_ok == 1);
    check("jsc-register-encode-decode", r.encoded_roundtrip_ok == 1);
    check("jsc-register-recommit-zero", r.shrink_recommit_zero_ok == 1);
    check("jsc-register-stack-bounds", r.stack_boundaries_ok == 1);
    check("jsc-register-overall", overall);
    InterlockedExchange(&g_state, g_failures ? 2 : 1);
    return 0;
}

void __cdecl main()
{
    InitializeCriticalSection(&g_log_lock);
    FILE* file = fopen("game:\\jsc-register-stack.log", "wb");
    if (file)
        fclose(file);
    log_line("START upstream JSC Register on WTF PageReservation PPC32 gate\r\n");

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

    HANDLE thread = CreateThread(NULL, 512u * 1024u, worker, NULL, 0, NULL);
    if (!thread) {
        check("jsc-register-worker-create", false);
        InterlockedExchange(&g_state, 2);
    } else {
        check("jsc-register-worker-create", true);
        CloseHandle(thread);
    }

    const DWORD start = GetTickCount();
    bool warned = false;
    bool completed = false;
    for (;;) {
        LONG state = InterlockedCompareExchange(&g_state, 0, 0);
        if (!state && GetTickCount() - start > 30000 && !warned) {
            warned = true;
            log_line("TIMEOUT JSC register stack test did not finish in 30s\r\n");
        }
        if (state && !completed) {
            completed = true;
            char line[128];
            _snprintf(line, sizeof(line) - 1, "COMPLETE pass=%u failures=%ld\r\n", state == 1 ? 1u : 0u, g_failures);
            line[sizeof(line) - 1] = 0;
            log_line(line);
        }
        DWORD color = state == 1 ? 0xff208040 : (state == 2 || warned ? 0xffa02020 : 0xffb08020);
        if (device) {
            device->Clear(0, NULL, D3DCLEAR_TARGET, color, 1, 0);
            device->Present(NULL, NULL, NULL, NULL);
        }
        Sleep(16);
    }
}
