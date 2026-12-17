#pragma once
#ifdef __cplusplus
extern "C" {
#endif
int xc_runtime_thread_cpu_ns(long long* nanoseconds);
void xc_runtime_physical_memory(unsigned long* total, unsigned long* available);
#ifdef __cplusplus
}
#endif
