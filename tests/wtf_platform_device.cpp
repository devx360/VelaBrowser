#include <xtl.h>
#include <stdio.h>
#include "wtf_platform_probe.h"

extern "C" void xc_wtf_platform_log(const char* text);

static volatile LONG g_failures;

static void log_check(const char* name, bool pass)
{
    if (!pass)
        InterlockedIncrement(&g_failures);
    char line[256];
    _snprintf(line, sizeof(line) - 1, "%s pass=%u failures=%ld\r\n", name, pass ? 1u : 0u, g_failures);
    line[sizeof(line) - 1] = 0;
    xc_wtf_platform_log(line);
}

static bool probe_stack(const char* label, unsigned long expected_span)
{
    xc_wtf_stack_info info;
    ZeroMemory(&info, sizeof(info));
    const bool sane = xc_wtf_probe_stack(&info) != 0;

    char line[320];
    _snprintf(line, sizeof(line) - 1,
        "%s sp=%08lx pcr=%08lx self=%08lx thread=%08lx limit=%08lx base=%08lx span=%lu\r\n",
        label, info.stack_pointer, info.pcr_pointer, info.pcr_self, info.current_thread,
        info.stack_limit, info.stack_base,
        info.stack_base > info.stack_limit ? info.stack_base - info.stack_limit : 0);
    line[sizeof(line) - 1] = 0;
    xc_wtf_platform_log(line);

    log_check(label, sane);
    if (!sane)
        return false;

    const unsigned long span = info.stack_base - info.stack_limit;
    /* XDK rounds stacks; exact equality is intentionally not required at this gate. */
    const bool expected = !expected_span || (span >= expected_span && span <= expected_span + 64u * 1024u);
    char span_name[128];
    _snprintf(span_name, sizeof(span_name) - 1, "%s-span", label);
    span_name[sizeof(span_name) - 1] = 0;
    log_check(span_name, expected);
    return sane && expected;
}

static DWORD WINAPI worker_probe(void* context)
{
    volatile LONG* done = static_cast<volatile LONG*>(context);
    probe_stack("worker-stack", 256u * 1024u);
    InterlockedExchange(done, 1);
    return 0;
}

extern "C" unsigned long xc_wtf_platform_device_test()
{
    g_failures = 0;
    log_check("pointer-size", sizeof(void*) == 4);
    probe_stack("main-stack", 256u * 1024u);

    volatile LONG worker_done = 0;
    HANDLE worker = CreateThread(NULL, 256u * 1024u, worker_probe, const_cast<LONG*>(&worker_done), 0, NULL);
    log_check("worker-create", worker != NULL);
    if (worker) {
        DWORD wait = WaitForSingleObject(worker, 10000);
        log_check("worker-finish", wait == WAIT_OBJECT_0 && worker_done == 1);
        CloseHandle(worker);
    }

    xc_wtf_vm_result vm;
    ZeroMemory(&vm, sizeof(vm));
    const unsigned long vm_failures = xc_wtf_probe_vm(&vm);
    char vm_line[320];
    _snprintf(vm_line, sizeof(vm_line) - 1,
        "vm reserve=%08lx reserve-align=%lu small=%08lx small-align=%lu probe-failures=%lu\r\n",
        vm.reserve_address, vm.reserve_alignment, vm.small_address, vm.small_alignment, vm_failures);
    vm_line[sizeof(vm_line) - 1] = 0;
    xc_wtf_platform_log(vm_line);
    log_check("vm-reserve-commit-protect-decommit", vm_failures == 0);

    return static_cast<unsigned long>(g_failures);
}
