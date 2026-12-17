// Xbox APIs stay on the XDK side of the C boundary. No XDK source is vendored.
#include <xtl.h>
#include <d3dx9.h>
#include <stdlib.h>
#include <string.h>
#include "../../shell/browser_ui/shell_abi.h"
#include "network/xnet_backend.h"
#include <stdio.h>

typedef char CheckInputSize[sizeof(XcInput)==40?1:-1];
typedef char CheckCommandSize[sizeof(XcCommand)==152?1:-1];
extern "C" void* xc_platform_alloc(XcU32 bytes) { return malloc(bytes); }
extern "C" void xc_platform_free(void* ptr) { free(ptr); }

namespace {
struct Vertex { float x,y,z; DWORD color; };
const unsigned kBatch=3072;
Vertex vertices[kBatch];
unsigned vertexCount=0;
IDirect3D9* api=NULL;
IDirect3DDevice9* device=NULL;
IDirect3DVertexShader9* vs=NULL;
IDirect3DPixelShader9* ps=NULL;
IDirect3DVertexDeclaration9* declaration=NULL;
XcFrame frame;
XcTransport transport;
XOVERLAPPED keyboard;
WCHAR keyboardDefault[XC_URL_LIMIT],keyboardResult[XC_URL_LIMIT];
bool keyboardPending=false;
bool suppressInput=false;
DWORD owner=0;
WORD previousButtons=0;
CRITICAL_SECTION traceLock;

void Trace(const char* message) {
    EnterCriticalSection(&traceLock);
    OutputDebugStringA(message);
    // Best effort: game: can be read-only depending on the launch device.
    HANDLE file=CreateFileA("game:\\xenowebkit-shell.log",GENERIC_WRITE,FILE_SHARE_READ,
        NULL,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
    if(file!=INVALID_HANDLE_VALUE) {
        SetFilePointer(file,0,NULL,FILE_END);DWORD written=0;
        WriteFile(file,message,(DWORD)strlen(message),&written,NULL);CloseHandle(file);
    }
    LeaveCriticalSection(&traceLock);
}
void ShutdownGraphics() {
    if(declaration){declaration->Release();declaration=NULL;}
    if(ps){ps->Release();ps=NULL;}if(vs){vs->Release();vs=NULL;}
    if(device){device->Release();device=NULL;}if(api){api->Release();api=NULL;}
}
bool CompileShader(const char* source,const char* profile,ID3DXBuffer** code) {
    ID3DXBuffer* errors=NULL;
    HRESULT result=D3DXCompileShader(source,(UINT)strlen(source),NULL,NULL,"main",profile,0,code,&errors,NULL);
    if(errors){OutputDebugStringA((const char*)errors->GetBufferPointer());errors->Release();}
    return SUCCEEDED(result);
}
bool InitializeGraphics() {
    api=Direct3DCreate9(D3D_SDK_VERSION);if(!api)return false;
    D3DPRESENT_PARAMETERS params;ZeroMemory(&params,sizeof(params));
    params.BackBufferWidth=1280;params.BackBufferHeight=720;params.BackBufferCount=1;
    params.BackBufferFormat=D3DFMT_A8R8G8B8;params.FrontBufferFormat=D3DFMT_LE_X8R8G8B8;
    params.SwapEffect=D3DSWAPEFFECT_DISCARD;params.PresentationInterval=D3DPRESENT_INTERVAL_ONE;
    if(FAILED(api->CreateDevice(0,D3DDEVTYPE_HAL,NULL,D3DCREATE_HARDWARE_VERTEXPROCESSING,&params,&device)))return false;
    const char* vertexSource="struct V { float4 position : POSITION; float4 color : COLOR0; }; V main(float3 position : POSITION, float4 color : COLOR0) { V v; v.position=float4(position,1.0); v.color=color; return v; }";
    const char* pixelSource="float4 main(float4 color : COLOR0) : COLOR0 { return color; }";
    ID3DXBuffer* code=NULL;
    if(!CompileShader(vertexSource,"vs_2_0",&code))return false;
    HRESULT hr=device->CreateVertexShader((DWORD*)code->GetBufferPointer(),&vs);code->Release();code=NULL;
    if(FAILED(hr))return false;
    if(!CompileShader(pixelSource,"ps_2_0",&code))return false;
    hr=device->CreatePixelShader((DWORD*)code->GetBufferPointer(),&ps);code->Release();
    if(FAILED(hr))return false;
    D3DVERTEXELEMENT9 layout[]={
        {0,0,D3DDECLTYPE_FLOAT3,D3DDECLMETHOD_DEFAULT,D3DDECLUSAGE_POSITION,0},
        {0,12,D3DDECLTYPE_D3DCOLOR,D3DDECLMETHOD_DEFAULT,D3DDECLUSAGE_COLOR,0},D3DDECL_END()};
    return SUCCEEDED(device->CreateVertexDeclaration(layout,&declaration));
}
bool drawFailed=false;
void Flush() {
    if(vertexCount&&FAILED(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,vertexCount/3,vertices,sizeof(Vertex))))drawFailed=true;
    vertexCount=0;
}
void Rect(float x,float y,float w,float h,DWORD color) {
    if(w<=0||h<=0)return;
    if(vertexCount+6>kBatch)Flush();
    const float left=x/640.f-1.f,right=(x+w)/640.f-1.f,top=1.f-y/360.f,bottom=1.f-(y+h)/360.f;
    Vertex quad[6]={{left,top,0,color},{right,top,0,color},{left,bottom,0,color},
        {left,bottom,0,color},{right,top,0,color},{right,bottom,0,color}};
    memcpy(vertices+vertexCount,quad,sizeof(quad));vertexCount+=6;
}
// Original compact 5x7 UI glyph definitions. Lowercase is displayed as uppercase;
// this is a shell font, not web text shaping or a downloaded font asset.
const char alphabet[]="ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789:./<>-+_!? ";
const char* glyphs[]={
 "01110100011000111111100011000110001", "11110100011000111110100011000111110",
 "01111100001000010000100001000001111", "11110100011000110001100011000111110",
 "11111100001000011110100001000011111", "11111100001000011110100001000010000",
 "01111100001000010111100011000101111", "10001100011000111111100011000110001",
 "11111001000010000100001000010011111", "00111000100001000010100101001001100",
 "10001100101010011000101001001010001", "10000100001000010000100001000011111",
 "10001110111010110101100011000110001", "10001110011010110011100011000110001",
 "01110100011000110001100011000101110", "11110100011000111110100001000010000",
 "01110100011000110001101011001001101", "11110100011000111110101001001010001",
 "01111100001000001110000010000111110", "11111001000010000100001000010000100",
 "10001100011000110001100011000101110", "10001100011000110001100010101000100",
 "10001100011000110101101011010101010", "10001100010101000100010101000110001",
 "10001100010101000100001000010000100", "11111000010001000100010001000011111",
 "01110100011001110101110011000101110", "00100011000010000100001000010001110",
 "01110100010000100010001000100011111", "11110000010000101110000010000111110",
 "00010001100101010010111110001000010", "11111100001000011110000010000111110",
 "01110100001000011110100011000101110", "11111000010001000100010000100001000",
 "01110100011000101110100011000101110", "01110100011000101111000010000101110",
 "00000001000010000000001000010000000", "00000000000000000000000000011000110",
 "00001000100001000100010000100010000", "00010001000100010000010000010000010",
 "01000001000001000001000100010001000", "00000000000000011111000000000000000",
 "00000001000010011111001000010000000", "00000000000000000000000000000011111",
 "00100001000010000100001000000000100", "01110100010000100010001000000000100",
 "00000000000000000000000000000000000"
};
void Text(const XcCommand& cmd) {
    for(unsigned i=0;i<sizeof(cmd.text)&&cmd.text[i];++i) {
        char c=cmd.text[i];if(c>='a'&&c<='z')c-=32;
        const char* found=strchr(alphabet,c);if(!found)found=strchr(alphabet,'?');
        const char* glyph=glyphs[found-alphabet];
        for(unsigned row=0;row<7;++row)for(unsigned col=0;col<5;++col)
            if(glyph[row*5+col]=='1')Rect(cmd.x+(i*6+col)*cmd.w,cmd.y+row*cmd.w,cmd.w,cmd.w,cmd.color);
    }
}
bool Draw(const XcFrame& commands) {
    if(commands.count>XC_COMMAND_LIMIT||commands.overflow)return false;
    drawFailed=false;
    device->SetVertexDeclaration(declaration);device->SetVertexShader(vs);device->SetPixelShader(ps);
    device->SetRenderState(D3DRS_ZENABLE,FALSE);device->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);
    device->SetRenderState(D3DRS_ALPHABLENDENABLE,FALSE);
    for(unsigned i=0;i<commands.count;++i) {
        const XcCommand& cmd=commands.commands[i];
        if(cmd.kind==0)Rect(cmd.x,cmd.y,cmd.w,cmd.h,cmd.color);else if(cmd.kind==1)Text(cmd);
        else return false;
    }
    Flush();return !drawFailed&&SUCCEEDED(device->Present(NULL,NULL,NULL,NULL));
}
XcInput Poll() {
    XcInput input;ZeroMemory(&input,sizeof(input));input.now_ms=GetTickCount();
    XINPUT_STATE state;ZeroMemory(&state,sizeof(state));
    if(XInputGetState(owner,&state)!=ERROR_SUCCESS) {
        previousButtons=0;
        for(DWORD i=0;i<4;++i)if(XInputGetState(i,&state)==ERROR_SUCCESS){owner=i;input.connected=1;break;}
    } else input.connected=1;
    if(!input.connected)ZeroMemory(&state,sizeof(state));
    const WORD buttons=state.Gamepad.wButtons;
    WORD pressed=buttons&~previousButtons;previousButtons=buttons;
    input.stick_x=state.Gamepad.sThumbLX;input.stick_y=state.Gamepad.sThumbLY;
    if(suppressInput) {
        if(!buttons&&abs(input.stick_x)<7849&&abs(input.stick_y)<7849)suppressInput=false;
        pressed=0;input.stick_x=input.stick_y=0;
    }
    if(pressed&XINPUT_GAMEPAD_A)input.pressed|=XC_CLICK;
    if(pressed&XINPUT_GAMEPAD_B)input.pressed|=XC_BACK;
    if(pressed&XINPUT_GAMEPAD_X)input.pressed|=XC_RELOAD;
    if(pressed&XINPUT_GAMEPAD_Y)input.pressed|=XC_ADDRESS;
    if(pressed&XINPUT_GAMEPAD_DPAD_LEFT)input.pressed|=XC_LEFT;
    if(pressed&XINPUT_GAMEPAD_DPAD_RIGHT)input.pressed|=XC_RIGHT;
    if(pressed&XINPUT_GAMEPAD_DPAD_UP)input.pressed|=XC_UP;
    if(pressed&XINPUT_GAMEPAD_DPAD_DOWN)input.pressed|=XC_DOWN;
    if(pressed&XINPUT_GAMEPAD_START)input.pressed|=XC_HOME;
    const WORD exitButtons=XINPUT_GAMEPAD_START|XINPUT_GAMEPAD_BACK;
    if((buttons&exitButtons)==exitButtons&&(pressed&exitButtons))input.pressed=XC_EXIT;
    MEMORYSTATUS memory;ZeroMemory(&memory,sizeof(memory));memory.dwLength=sizeof(memory);
    GlobalMemoryStatus(&memory);input.free_bytes=memory.dwAvailPhys;
    return input;
}
void FinishKeyboard(XcShell* shell,DWORD result) {
    keyboardPending=false;suppressInput=true;
    if(result==ERROR_SUCCESS) {
        keyboardResult[XC_URL_LIMIT-1]=0;char address[XC_URL_LIMIT];
        if(WideCharToMultiByte(CP_UTF8,0,keyboardResult,-1,address,sizeof(address),NULL,NULL))xc_shell_set_address(shell,address);
        else xc_shell_notice(shell,"ADDRESS IS TOO LONG OR CANNOT BE CONVERTED");
    } else if(result!=ERROR_CANCELLED)xc_shell_notice(shell,"KEYBOARD COULD NOT BE OPENED OR COMPLETED");
}
void StartKeyboard(XcShell* shell) {
    ZeroMemory(&keyboard,sizeof(keyboard));ZeroMemory(keyboardResult,sizeof(keyboardResult));
    if(!MultiByteToWideChar(CP_UTF8,0,xc_shell_address(shell),-1,keyboardDefault,XC_URL_LIMIT))return;
    DWORD result=XShowKeyboardUI(owner,0,keyboardDefault,L"Web address",L"Enter an http:// or https:// address.",keyboardResult,XC_URL_LIMIT,&keyboard);
    if(result==ERROR_IO_PENDING)keyboardPending=true;else FinishKeyboard(shell,result);
}
}

void xc_network_trace(const char* message) { Trace(message); }
void __cdecl main() {
    InitializeCriticalSection(&traceLock);
    Trace("XenoWebKit shell starting\r\n");
    if(xc_shell_abi()!=XC_ABI_VERSION){Trace("ABI version mismatch\r\n");return;}
    XcShell* shell=xc_shell_create();
    if(!shell){Trace("Shell allocation failed\r\n");return;}
    if(!InitializeGraphics()){Trace("Graphics initialization failed\r\n");ShutdownGraphics();xc_shell_destroy(shell);return;}
    bool running=true;
    XcNetOps networkOps;xc_xnet_ops(&networkOps);xc_transport_init(&transport,&networkOps);
    unsigned generation=0,lastStage=0,lastFailure=0;int lastNative=0;
    while(running) {
        xc_transport_poll(&transport);
        XcInput input=Poll();
        input.network=transport.result;
        if(keyboardPending) {
            input.pressed=0;input.stick_x=input.stick_y=0;
            if(XHasOverlappedIoCompleted(&keyboard)) {
                DWORD count=0;FinishKeyboard(shell,XGetOverlappedResult(&keyboard,&count,FALSE));
            }
        }
        xc_shell_update(shell,&input,&frame);
        unsigned nextGeneration=xc_shell_generation(shell);
        if(nextGeneration!=generation){generation=nextGeneration;xc_transport_navigate(&transport,xc_shell_address(shell),generation);}
        if(transport.result.stage!=lastStage||transport.result.failure!=lastFailure||transport.result.native_error!=lastNative) {
            lastStage=transport.result.stage;lastFailure=transport.result.failure;lastNative=transport.result.native_error;
            char message[128];sprintf_s(message,sizeof(message),"Network stage=%u failure=%u native=%d\r\n",lastStage,lastFailure,lastNative);Trace(message);
        }
        if(frame.action==XC_ACTION_EXIT)running=false;
        else if(frame.action==XC_ACTION_KEYBOARD&&!keyboardPending)StartKeyboard(shell);
        if(!Draw(frame)){Trace("Frame or graphics submission failed\r\n");running=false;}
    }
    // Keep overlapped storage alive until the system no longer references it.
    if(keyboardPending){XCancelOverlapped(&keyboard);DWORD count=0;XGetOverlappedResult(&keyboard,&count,TRUE);}
    xc_transport_cancel(&transport);
    if(!xc_xnet_shutdown())Trace("Pending network work retained until title exit\r\n");
    ShutdownGraphics();xc_shell_destroy(shell);Trace("Shell stopped\r\n");XLaunchNewImage(NULL,NULL);
}
