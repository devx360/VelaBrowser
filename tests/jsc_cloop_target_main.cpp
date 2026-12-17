#include <xtl.h>
#include <stdio.h>
#include "jsc_opcode_bridge.h"
#include "cloop-target-manifest.h"

// The JSC CLoop interpreter is compiled as a PPCBE COFF object before this
// test can link; VM/GC slow paths are not linked yet. This XEX reports that
// prerequisite honestly and retests the device-verified upstream opcode API.

static volatile LONG g_state;
static volatile LONG g_failures;
static CRITICAL_SECTION g_log_lock;

static void log_line(const char* text)
{
    EnterCriticalSection(&g_log_lock);
    OutputDebugStringA(text);
    FILE* f = fopen("game:\\jsc-cloop-target.log", "ab");
    if (f) {
        fputs(text, f);
        fflush(f);
        fclose(f);
    }
    LeaveCriticalSection(&g_log_lock);
}

static void check(const char* label, bool ok)
{
    if (!ok)
        InterlockedIncrement(&g_failures);
    char line[192];
    _snprintf(line, sizeof(line) - 1, "%s pass=%u failures=%ld\r\n", label,
        ok ? 1u : 0u, g_failures);
    line[sizeof(line) - 1] = 0;
    log_line(line);
}

static DWORD WINAPI worker(void*)
{
    xc_jsc_opcode_result result;
    ZeroMemory(&result, sizeof(result));
    bool opcodeOK = xc_jsc_opcode_test(&result) != 0;

    char line[512];
    _snprintf(line, sizeof(line) - 1,
        "cloop-target arch=PPCBE ptr=%u assembly-bytes=%lu cloop-obj-bytes=%lu "
        "bytecodes=%lu opcodes=%lu compiled-obj-sha256=%s\r\n",
        (unsigned)sizeof(void*),
        (unsigned long)XC_LLINT_ASSEMBLY_BYTES,
        (unsigned long)XC_LLINT_OBJECT_BYTES,
        result.bytecode_ids, result.total_opcode_ids,
        XC_LLINT_OBJECT_SHA256);
    line[sizeof(line) - 1] = 0;
    log_line(line);

    check("cloop-target-ppc32", sizeof(void*) == 4);
    check("cloop-target-upstream-assembly-generated", XC_LLINT_ASSEMBLY_BYTES > 100000u);
    check("cloop-target-upstream-compiler-object", XC_LLINT_OBJECT_BYTES > 65536u);
    check("cloop-target-real-jsc-opcodes", opcodeOK && result.bytecode_ids == 194
        && result.total_opcode_ids > result.bytecode_ids);
    check("cloop-target-nojit", result.cloop_no_jit_ok == 1u);
    check("cloop-target-wide-decode", result.narrow_decode_ok && result.wide16_decode_ok
        && result.wide32_decode_ok && result.stream_walk_ok);
    InterlockedExchange(&g_state, g_failures ? 2 : 1);
    return 0;
}

void __cdecl main()
{
    InitializeCriticalSection(&g_log_lock);
    FILE* file = fopen("game:\\jsc-cloop-target.log", "wb");
    if (file)
        fclose(file);
    log_line("START upstream JSC Xbox target CLoop compile gate (NOT JS execution)\r\n");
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
        api->CreateDevice(0, D3DDEVTYPE_HAL, NULL,
            D3DCREATE_HARDWARE_VERTEXPROCESSING, &params, &device);
    HANDLE thread = CreateThread(NULL, 512u * 1024u, worker, NULL, 0, NULL);
    if (!thread) {
        check("cloop-target-worker-create", false);
        InterlockedExchange(&g_state, 2);
    } else {
        check("cloop-target-worker-create", true);
        CloseHandle(thread);
    }
    const DWORD start = GetTickCount();
    bool warned = false;
    bool completed = false;
    for (;;) {
        LONG state = InterlockedCompareExchange(&g_state, 0, 0);
        if (!state && GetTickCount() - start > 30000 && !warned) {
            warned = true;
            log_line("TIMEOUT CLoop target XEX gate >30s\r\n");
        }
        if (state && !completed) {
            completed = true;
            char line[128];
            _snprintf(line, sizeof(line) - 1, "COMPLETE pass=%u failures=%ld\r\n",
                state == 1 ? 1u : 0u, g_failures);
            line[sizeof(line) - 1] = 0;
            log_line(line);
        }
        const DWORD color = state == 1 ? 0xff208040 :
            ((state == 2 || warned) ? 0xffa02020 : 0xffb08020);
        if (device) {
            device->Clear(0, NULL, D3DCLEAR_TARGET, color, 1, 0);
            device->Present(NULL, NULL, NULL, NULL);
        }
        Sleep(16);
    }
}
