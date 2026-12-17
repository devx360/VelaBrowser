#ifndef XENOWEBKIT_SHELL_ABI_H
#define XENOWEBKIT_SHELL_ABI_H
#include "../../platform/xbox360/network/transport.h"

// Fixed-width POD and C functions only; no SDK, STL or C++ ownership crosses here.
typedef unsigned int XcU32;
enum { XC_ABI_VERSION = 2, XC_COMMAND_LIMIT = 96, XC_URL_LIMIT = 256 };
enum XcButton { XC_CLICK=1, XC_BACK=2, XC_RELOAD=4, XC_ADDRESS=8,
    XC_LEFT=16, XC_RIGHT=32, XC_UP=64, XC_DOWN=128, XC_HOME=256, XC_EXIT=512 };
enum XcAction { XC_ACTION_NONE=0, XC_ACTION_KEYBOARD=1, XC_ACTION_EXIT=2 };
struct XcInput { XcU32 now_ms, pressed, connected; int stick_x, stick_y; XcU32 free_bytes; XcNetSnapshot network; };
struct XcCommand { XcU32 kind, color; float x,y,w,h; char text[128]; };
struct XcFrame { XcU32 count, action, overflow; XcCommand commands[XC_COMMAND_LIMIT]; };
struct XcShell;
#ifdef __cplusplus
extern "C" {
#endif
XcU32 xc_shell_abi(void);
XcShell* xc_shell_create(void);
void xc_shell_destroy(XcShell* shell);
void xc_shell_update(XcShell* shell, const XcInput* input, XcFrame* frame);
const char* xc_shell_address(const XcShell* shell);
XcU32 xc_shell_generation(const XcShell* shell);
void xc_shell_set_address(XcShell* shell, const char* address);
void xc_shell_notice(XcShell* shell, const char* text);
// Platform allocations always return to the same allocator.
void* xc_platform_alloc(XcU32 bytes);
void xc_platform_free(void* allocation);
#ifdef __cplusplus
}
#endif
#endif
