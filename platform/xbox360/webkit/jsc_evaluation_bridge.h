#pragma once
#ifdef __cplusplus
extern "C" {
#endif
typedef void (*xc_jsc_evaluation_log)(const char*);
/* Returns the number of failed real JSC evaluation checks; zero means pass. */
unsigned xc_jsc_evaluate_tests(xc_jsc_evaluation_log);
#ifdef __cplusplus
}
#endif
