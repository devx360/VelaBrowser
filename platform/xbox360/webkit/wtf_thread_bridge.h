#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef struct xc_wtf_thread_result {
    unsigned long mutex_counter;
    unsigned long tls_destructors;
    unsigned long workers_ready;
    unsigned long worker_failures;
    unsigned long trylock_busy;
    unsigned long expired_timed_wait;
    unsigned long stack_bounds_ok;
} xc_wtf_thread_result;

/* Runs real WTF::Mutex/ThreadCondition/TLS APIs over the Xbox runtime bridge. */
int xc_wtf_thread_primitives_test(xc_wtf_thread_result* out_result);

#ifdef __cplusplus
}
#endif
