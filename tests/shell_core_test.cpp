#include "../shell/browser_ui/shell_abi.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
static bool failAllocation=false;
extern "C" void* xc_platform_alloc(XcU32 n) { return failAllocation?NULL:malloc(n); }
extern "C" void xc_platform_free(void* p) { free(p); }
static XcFrame frame;
static XcInput input;
static void snapshot(const char* name) {
    FILE* file=fopen(name,"wb");assert(file);
    assert(fwrite(&frame,1,sizeof(frame),file)==sizeof(frame));assert(!fclose(file));
}
static void step(XcShell* s,unsigned buttons=0) {
    input.now_ms+=16;input.pressed=buttons;xc_shell_update(s,&input,&frame);
    assert(frame.count<=XC_COMMAND_LIMIT&&!frame.overflow);
    for(unsigned i=0;i<frame.count;++i)assert(memchr(frame.commands[i].text,0,128));
}
int main() {
    assert(xc_shell_abi()==XC_ABI_VERSION);
    failAllocation=true;assert(!xc_shell_create());failAllocation=false;
    XcShell* s=xc_shell_create();assert(s);input.connected=1;input.free_bytes=300*1024*1024;
    assert(!strcmp(xc_shell_address(s),"about:home"));
    step(s);snapshot("home-frame.bin");
    step(s,XC_ADDRESS);assert(frame.action==XC_ACTION_KEYBOARD);
    step(s,XC_RIGHT);step(s,XC_CLICK);assert(!strcmp(xc_shell_address(s),"https://example.com"));
    snapshot("address-frame.bin");
    input.network.generation=xc_shell_generation(s);input.network.stage=XC_NET_TLS_REQUIRED;
    step(s);snapshot("tcp-frame.bin");
    input.network.stage=XC_NET_ERROR;input.network.failure=XC_NET_SOCKET_POLICY;input.network.native_error=10013;
    step(s);snapshot("network-error-frame.bin");
    unsigned previousGeneration=xc_shell_generation(s);step(s,XC_RELOAD);
    assert(xc_shell_generation(s)!=previousGeneration);
    // Old request status must never appear as success for a retry.
    for(unsigned i=0;i<frame.count;++i)assert(!strstr(frame.commands[i].text,"TCP CONNECTION CONFIRMED"));
    memset(&input.network,0,sizeof(input.network));
    step(s,XC_BACK);assert(!strcmp(xc_shell_address(s),"about:home"));
    xc_shell_set_address(s,"https://a.test");xc_shell_set_address(s,"https://b.test");
    step(s,XC_BACK);assert(!strcmp(xc_shell_address(s),"https://a.test"));
    xc_shell_set_address(s,"https://c.test");assert(!strcmp(xc_shell_address(s),"https://c.test"));
    const char* invalid[]={"javascript:alert(1)","https://a b","https://a\n", "\xc3\xa9", ""};
    for(unsigned i=0;i<sizeof(invalid)/sizeof(*invalid);++i){xc_shell_set_address(s,invalid[i]);assert(!strcmp(xc_shell_address(s),"https://c.test"));}
    char large[300];memset(large,'a',299);large[299]=0;xc_shell_set_address(s,large);assert(!strcmp(xc_shell_address(s),"https://c.test"));
    for(int i=0;i<12;++i){char url[64];snprintf(url,sizeof(url),"https://history%d.test",i);xc_shell_set_address(s,url);step(s);}
    for(int i=0;i<20;++i)step(s,XC_BACK);
    assert(!strcmp(xc_shell_address(s),"https://history4.test"));
    step(s,XC_HOME);assert(!strcmp(xc_shell_address(s),"about:home"));
    input.stick_x=32767;input.stick_y=-32768;
    for(int i=0;i<400;++i)step(s);
    assert(frame.commands[frame.count-1].x<=1236);
    input.now_ms=0xfffffff0u;step(s);step(s);
    step(s,XC_EXIT|XC_CLICK);assert(frame.action==XC_ACTION_EXIT);
    xc_shell_destroy(s);puts("Shell behavior tests passed (host; not Xbox runtime).");return 0;
}
