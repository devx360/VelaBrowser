#include "shell_abi.h"

static_assert(sizeof(XcU32)==4, "32-bit ABI word required");
static_assert(sizeof(XcInput)==40, "input layout changed");
static_assert(sizeof(XcCommand)==152, "command layout changed");
struct XcShell {
    char history[8][XC_URL_LIMIT];
    char notice[128];
    int position, length, focus;
    float cursor_x, cursor_y;
    XcU32 previous_ms;
    XcU32 generation;
};
namespace {
constexpr XcU32 background=0xff101820, panel=0xff192733, ink=0xffedf4f5;
constexpr XcU32 muted=0xff9db1bf, accent=0xff69dbb4, highlight=0xff304a59;
struct Box { float x,y,w,h; };
constexpr Box controls[] = {{48,48,76,48},{132,48,76,48},{216,48,106,48},
    {330,48,88,48},{430,48,802,48},{80,380,500,70},{600,380,600,70}};
void copy(char* dst,const char* src,unsigned capacity) {
    unsigned n=0; if(src) while(n+1<capacity&&src[n]) { dst[n]=src[n]; ++n; } dst[n]=0;
}
bool equal(const char* a,const char* b) { while(*a&&*a==*b) { ++a; ++b; } return *a==*b; }
bool prefix(const char* text,const char* pattern) { while(*pattern) if(*text++!=*pattern++) return false; return true; }
void rect(XcFrame* f,Box b,XcU32 c) {
    if(f->count==XC_COMMAND_LIMIT) { f->overflow=1; return; }
    auto& cmd=f->commands[f->count++]; cmd.kind=0; cmd.color=c;
    cmd.x=b.x;cmd.y=b.y;cmd.w=b.w;cmd.h=b.h;cmd.text[0]=0;
}
void text(XcFrame* f,float x,float y,const char* s,XcU32 c=ink,float scale=2.5f) {
    if(f->count==XC_COMMAND_LIMIT) { f->overflow=1; return; }
    auto& cmd=f->commands[f->count++]; cmd.kind=1;cmd.color=c;
    cmd.x=x;cmd.y=y;cmd.w=scale;cmd.h=0;copy(cmd.text,s,sizeof(cmd.text));
}
bool home(const XcShell* s) { return equal(s->history[s->position],"about:home"); }
void focus(XcShell* s,int index) {
    s->focus=index; const auto& b=controls[index]; s->cursor_x=b.x+b.w/2;s->cursor_y=b.y+b.h/2;
}
void back(XcShell* s) { if(s->position>0) { --s->position; ++s->generation; } s->notice[0]=0; }
void activate(XcShell* s,XcFrame* f,int index) {
    switch(index) {
    case 0: back(s); break;
    case 1: if(s->position+1<s->length) { ++s->position; ++s->generation; } s->notice[0]=0; break;
    case 2: ++s->generation; s->notice[0]=0; break;
    case 3: xc_shell_set_address(s,"about:home"); break;
    case 4: f->action=XC_ACTION_KEYBOARD; break;
    case 5: xc_shell_set_address(s,"https://example.com"); break;
    case 6: xc_shell_set_address(s,"https://www.wikipedia.org"); break;
    }
}
float axis(int value) {
    constexpr int dead=7849;
    if(value>dead) return float(value-dead)/float(32767-dead);
    if(value<-dead) return float(value+dead)/float(32768-dead);
    return 0;
}
void memory_text(char* out,XcU32 bytes) {
    copy(out,"FREE MEMORY: ",32); unsigned n=13,value=bytes/(1024*1024);
    char digits[10];unsigned count=0;
    do { digits[count++]=char('0'+value%10);value/=10; } while(value);
    while(count) out[n++]=digits[--count];copy(out+n," MB",32-n);
}
}
extern "C" XcU32 xc_shell_abi() { return XC_ABI_VERSION; }
extern "C" XcShell* xc_shell_create() {
    auto* s=static_cast<XcShell*>(xc_platform_alloc(sizeof(XcShell)));
    if(!s) return nullptr;
    auto* bytes=reinterpret_cast<unsigned char*>(s);
    for(unsigned n=0;n<sizeof(XcShell);++n) bytes[n]=0;
    copy(s->history[0],"about:home",XC_URL_LIMIT); s->length=1;s->generation=1;
    focus(s,4); return s;
}
extern "C" void xc_shell_destroy(XcShell* s) { xc_platform_free(s); }
extern "C" const char* xc_shell_address(const XcShell* s) { return s->history[s->position]; }
extern "C" XcU32 xc_shell_generation(const XcShell* s) { return s->generation; }
extern "C" void xc_shell_notice(XcShell* s,const char* message) { copy(s->notice,message,sizeof(s->notice)); }
extern "C" void xc_shell_set_address(XcShell* s,const char* value) {
    if(!value||!*value) return;
    unsigned n=0;
    for(;value[n]&&n<XC_URL_LIMIT;++n) if(value[n]<33||value[n]>126) {
        xc_shell_notice(s,"USE AN ASCII ADDRESS WITHOUT SPACES"); return;
    }
    if(n>=XC_URL_LIMIT) { xc_shell_notice(s,"ADDRESS IS TOO LONG"); return; }
    if(!equal(value,"about:home")&&!prefix(value,"https://")&&!prefix(value,"http://")) {
        xc_shell_notice(s,"START THE ADDRESS WITH HTTPS:// OR HTTP://"); return;
    }
    if(equal(value,s->history[s->position])) { s->notice[0]=0; ++s->generation; return; }
    // A local copy also makes navigation safe when value aliases history.
    char address[XC_URL_LIMIT];copy(address,value,sizeof(address));
    if(s->position==7) {
        for(int i=1;i<8;++i) copy(s->history[i-1],s->history[i],XC_URL_LIMIT);
        --s->position;
    }
    ++s->position;s->length=s->position+1;copy(s->history[s->position],address,XC_URL_LIMIT);s->notice[0]=0;++s->generation;
}
extern "C" void xc_shell_update(XcShell* s,const XcInput* in,XcFrame* f) {
    f->count=0;f->action=XC_ACTION_NONE;f->overflow=0;
    XcU32 elapsed=in->now_ms-s->previous_ms;s->previous_ms=in->now_ms;
    if(elapsed>50) elapsed=50;
    const float dx=axis(in->stick_x),dy=axis(in->stick_y);
    s->cursor_x+=dx*float(elapsed)*0.7f;s->cursor_y-=dy*float(elapsed)*0.7f;
    if(s->cursor_x<40)s->cursor_x=40;if(s->cursor_x>1236)s->cursor_x=1236;
    if(s->cursor_y<36)s->cursor_y=36;if(s->cursor_y>674)s->cursor_y=674;
    const int total=home(s)?7:5;
    if(s->focus>=total)s->focus=4;
    if(dx||dy) {
        s->focus=-1;
        for(int i=0;i<total;++i) {const auto& b=controls[i];
            if(s->cursor_x>=b.x&&s->cursor_x<=b.x+b.w&&s->cursor_y>=b.y&&s->cursor_y<=b.y+b.h)s->focus=i;
        }
    }
    if(in->pressed&(XC_LEFT|XC_UP)) focus(s,s->focus<=0?total-1:s->focus-1);
    if(in->pressed&(XC_RIGHT|XC_DOWN)) focus(s,(s->focus+1)%total);
    if(in->pressed&XC_EXIT)f->action=XC_ACTION_EXIT;
    else if(in->pressed&XC_ADDRESS) f->action=XC_ACTION_KEYBOARD;
    else if(in->pressed&XC_HOME)activate(s,f,3);
    else if(in->pressed&XC_BACK)back(s);
    else if(in->pressed&XC_RELOAD)activate(s,f,2);
    else if(in->pressed&XC_CLICK)activate(s,f,s->focus);

    rect(f,{0,0,1280,720},background);
    for(int i=0;i<5;++i)rect(f,controls[i],s->focus==i?highlight:panel);
    text(f,68,62,"<",s->position?ink:muted,3);
    text(f,152,62,">",s->position+1<s->length?ink:muted,3);
    text(f,230,65,"RELOAD",ink,2);text(f,346,65,"HOME",ink,2);
    // Fit the address into its field; the edit dialog contains the complete URL.
    char address[62];copy(address,xc_shell_address(s),sizeof(address));
    text(f,448,65,address,accent,2);
    rect(f,{48,116,1184,478},panel);
    if(home(s)) {
        text(f,80,164,"XENOWEBKIT",accent,5);
        text(f,80,238,"WELCOME TO YOUR XBOX BROWSER SHELL",ink,2.5f);
        text(f,80,294,"NETWORK BRING-UP: DNS AND TCP CONNECTION.",muted,2.3f);
        text(f,80,330,"PRESS Y TO ENTER AN ADDRESS.",muted,2.3f);
        for(int i=5;i<7;++i)rect(f,controls[i],s->focus==i?highlight:background);
        text(f,108,407,"EXAMPLE.COM",ink,2.5f);text(f,628,407,"WIKIPEDIA",ink,2.5f);
    } else {
        const bool current=in->network.generation==s->generation;
        const unsigned stage=current?in->network.stage:XC_NET_IDLE;
        const char* title="PREPARING CONNECTION";
        if(stage==XC_NET_WAIT_DNS)title="WAITING FOR PREVIOUS DNS";
        if(stage==XC_NET_RESOLVING)title="RESOLVING HOST";
        if(stage==XC_NET_CONNECTING)title="CONNECTING";
        if(stage==XC_NET_TLS_REQUIRED)title="TCP CONNECTION CONFIRMED";
        if(stage==XC_NET_HTTPS_DONE)title="HTTPS HTML DOWNLOADED";
        if(stage==XC_NET_ERROR)title="CONNECTION FAILED";
        text(f,80,170,title,accent,3.5f);
        const char* detail="BORINGSSL PORT IN PROGRESS. NO HTML DOWNLOAD.";
        if(stage==XC_NET_TLS_REQUIRED)detail="TCP PROBE ONLY. THIS BUILD HAS NO HTTPS CLIENT.";
        if(stage==XC_NET_HTTPS_DONE)detail="CERTIFICATE VERIFIED. SAVED: XENOWEBKIT-LAST.HTML";
        if(stage==XC_NET_ERROR) {
            switch(in->network.failure) {
            case XC_NET_URL:detail="USE HTTPS AND AN ASCII HOSTNAME / IPV4 ADDRESS.";break;
            case XC_NET_STARTUP:detail="XBOX NETWORK INITIALIZATION FAILED.";break;
            case XC_NET_DNS:detail="DNS LOOKUP FAILED.";break;
            case XC_NET_DNS_TIMEOUT:detail="DNS LOOKUP TIMED OUT.";break;
            case XC_NET_SOCKET_POLICY:detail="RETAIL SOCKET POLICY WAS REJECTED.";break;
            case XC_NET_PRIVATE_POLICY:detail="RETAIL PRIVATE-SOCKET POLICY WAS REJECTED.";break;
            case XC_NET_CONNECT:detail=in->network.native_error==10065?"HOST UNREACHABLE. TCP CONNECT FAILED.":"CONNECTION TO THE RESOLVED ADDRESSES FAILED.";break;
            case XC_NET_CONNECT_TIMEOUT:detail="NETWORK OPERATION TIMED OUT.";break;
            case XC_NET_TLS:detail="TLS FAILED. CHECK CERTIFICATE, CLOCK AND LOG.";break;
            case XC_NET_CRYPTO:detail="CRYPTO SELF-TEST FAILED. SEE LOG. TLS NOT STARTED.";break;
            case XC_NET_HTTP:detail="HTTP STATUS, FORMAT OR SIZE IS UNSUPPORTED.";break;
            case XC_NET_SAVE:detail="HTML RECEIVED BUT FILE WRITE FAILED.";break;
            }
        }
        text(f,80,252,detail,ink,2.1f);
        text(f,80,300,"PAGE RENDERING IS NOT INCLUDED IN THIS BUILD.",muted,2.3f);
        text(f,80,350,"X RETRY   B CANCEL / BACK   START HOME",muted,2.3f);
        if(current&&in->network.native_error) {
            char value[40];copy(value,"PLATFORM ERROR: ",sizeof(value));
            unsigned n=16,v=(unsigned)in->network.native_error;char digits[10];unsigned count=0;
            do{digits[count++]=char('0'+v%10);v/=10;}while(v);
            while(count)value[n++]=digits[--count];value[n]=0;text(f,80,410,value,muted,2);
        }
    }
    if(s->notice[0])text(f,80,536,s->notice,accent,1.7f);
    char memory[32];memory_text(memory,in->free_bytes);text(f,48,614,memory,muted,1.8f);
    text(f,750,614,in->connected?"CONTROLLER CONNECTED":"CONNECT A CONTROLLER",muted,1.8f);
    text(f,48,656,"A SELECT   B BACK   X RELOAD   Y ADDRESS   START HOME",ink,1.8f);
    text(f,960,656,"BACK+START EXIT",muted,1.5f);
    rect(f,{s->cursor_x-7,s->cursor_y-1,15,3},accent);
    rect(f,{s->cursor_x-1,s->cursor_y-7,3,15},accent);
}
