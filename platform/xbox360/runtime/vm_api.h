#pragma once

#ifdef __cplusplus
extern "C" {
#endif

unsigned long xc_rt_vm_page_size(void);
unsigned long xc_rt_vm_allocation_granularity(void);
void* xc_rt_vm_reserve(unsigned long size);
int xc_rt_vm_release(void* address);
int xc_rt_vm_commit(void* address, unsigned long size);
int xc_rt_vm_decommit(void* address, unsigned long size);
int xc_rt_vm_protect_none(void* address, unsigned long size);
int xc_rt_vm_try_protect(void* address, unsigned long size, int readable, int writable);
int xc_rt_vm_zero_and_purge(void* address, unsigned long size);

/* Dynamic JIT executable memory (RWX) and PowerPC Xenon icache flush */
void* xc_rt_vm_reserve_rwx(unsigned long size);
int xc_rt_vm_commit_rwx(void* address, unsigned long size);
void* xc_rt_vm_alloc_rwx(unsigned long size);
int xc_rt_vm_protect_rwx(void* address, unsigned long size);
int xc_rt_vm_free_rwx(void* address);
void xc_rt_vm_flush_icache(void* address, unsigned long size);

/* CRT / Process heap compaction & available physical RAM query (MB) */
unsigned long xc_rt_heap_compact(void);
unsigned long xc_rt_avail_phys_mb(void);
int xc_rt_mkdir(const char* path);

#ifdef __cplusplus
}
#endif
