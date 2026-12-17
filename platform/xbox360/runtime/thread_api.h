#ifndef XC_RUNTIME_THREAD_API_H
#define XC_RUNTIME_THREAD_API_H
#ifdef __cplusplus
extern "C" {
#endif
typedef struct { void *handle; unsigned long id; } xc_rt_thread;
typedef struct { long long tv_sec; long tv_nsec; } xc_rt_timespec;
int xc_rt_mutex_lock(void **);
int xc_rt_mutex_trylock(void **);
int xc_rt_mutex_unlock(void **);
int xc_rt_mutex_destroy(void **);
int xc_rt_cond_signal(void **, int all);
int xc_rt_cond_wait(void **, void **, const xc_rt_timespec *);
int xc_rt_cond_destroy(void **);
int xc_rt_once(volatile unsigned long *, void (*)(void));
int xc_rt_thread_create(xc_rt_thread *, void *(*)(void *), void *);
/* Same runtime thread contract with an explicit Xbox/Win32 stack reservation. */
int xc_rt_thread_create_with_stack(xc_rt_thread *, void *(*)(void *), void *, unsigned long stack_size);
int xc_rt_thread_join(xc_rt_thread *);
int xc_rt_thread_detach(xc_rt_thread *);
unsigned long xc_rt_thread_id(void);
void xc_rt_yield(void);
void xc_rt_sleep_ns(long long);
int xc_rt_tls_create(unsigned long *, void (*)(void *));
int xc_rt_tls_delete(unsigned long);
void *xc_rt_tls_get(unsigned long);
int xc_rt_tls_set(unsigned long, void *);
/* Required at exit of externally owned threads which used runtime TLS. */
void xc_rt_thread_cleanup(void);
#ifdef __cplusplus
}
#endif
#endif
