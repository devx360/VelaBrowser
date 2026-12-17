#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef struct xc_wtf_upstream_stack_info {
    unsigned long stack_pointer;
    unsigned long origin;
    unsigned long end;
    unsigned long size;
    unsigned long contains_stack_pointer;
} xc_wtf_upstream_stack_info;

/* Calls WebKit 2.54.0's real WTF::StackBounds implementation. */
int xc_wtf_upstream_stack_bounds(xc_wtf_upstream_stack_info* out_info);

#ifdef __cplusplus
}
#endif
