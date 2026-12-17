#include <xtl.h>
#include <stdio.h>
#include <stdlib.h>
#include <malloc.h>
extern "C" void *xc_runtime_aligned_alloc(unsigned n,unsigned a) { return _aligned_malloc(n,a); }
extern "C" void xc_runtime_aligned_free(void *p) { _aligned_free(p); }
extern "C" unsigned xc_runtime_device_test();
static CRITICAL_SECTION log_lock;
static volatile LONG test_state;
extern "C" void xc_runtime_log(const char *name,unsigned pass,unsigned failures) {
  EnterCriticalSection(&log_lock);
  char text[256]; _snprintf(text,sizeof(text)-1,"%s pass=%u failures=%u\r\n",name,pass,failures);
  text[sizeof(text)-1]=0; OutputDebugStringA(text);
  FILE *f=fopen("game:\\wpe-runtime.log","ab");
  if(f) { fputs(text,f); fflush(f); fclose(f); }
  LeaveCriticalSection(&log_lock);
}
extern "C" long long xc_runtime_clock_ns(int steady) {
  if(steady) { LARGE_INTEGER value,freq; QueryPerformanceCounter(&value); QueryPerformanceFrequency(&freq);
    return (value.QuadPart/freq.QuadPart)*1000000000LL+(value.QuadPart%freq.QuadPart)*1000000000LL/freq.QuadPart; }
  FILETIME ft; GetSystemTimeAsFileTime(&ft);
  unsigned __int64 ticks=((unsigned __int64)ft.dwHighDateTime<<32)|ft.dwLowDateTime;
  return ((long long)ticks-116444736000000000LL)*100;
}
static DWORD WINAPI run_test(void*) {
  unsigned failures=xc_runtime_device_test();
  xc_runtime_log("COMPLETE",failures==0,failures);
  InterlockedExchange(&test_state,failures?2:1);
  return 0;
}
void __cdecl main() {
  InitializeCriticalSection(&log_lock);
  FILE *f=fopen("game:\\wpe-runtime.log","wb"); if(f) fclose(f);
  xc_runtime_log("START WPE runtime test",1,0);
  IDirect3D9 *api=Direct3DCreate9(D3D_SDK_VERSION); IDirect3DDevice9 *device=NULL;
  D3DPRESENT_PARAMETERS p; ZeroMemory(&p,sizeof(p));
  p.BackBufferWidth=1280;p.BackBufferHeight=720;p.BackBufferCount=1;
  p.BackBufferFormat=D3DFMT_A8R8G8B8;p.FrontBufferFormat=D3DFMT_LE_X8R8G8B8;
  p.SwapEffect=D3DSWAPEFFECT_DISCARD;p.PresentationInterval=D3DPRESENT_INTERVAL_ONE;
  if(api) api->CreateDevice(0,D3DDEVTYPE_HAL,NULL,D3DCREATE_HARDWARE_VERTEXPROCESSING,&p,&device);
  HANDLE worker=CreateThread(NULL,262144,run_test,NULL,0,NULL);
  if(!worker) { xc_runtime_log("worker-create-failed",0,1); InterlockedExchange(&test_state,2); }
  else CloseHandle(worker);
  DWORD start=GetTickCount(); bool warned=false;
  for(;;) {
    LONG state=InterlockedCompareExchange(&test_state,0,0);
    if(!state && GetTickCount()-start>30000 && !warned) { warned=true;xc_runtime_log("TIMEOUT test did not finish in 30s",0,1); }
    DWORD color=state==1?0xff208040:state==2 || warned?0xffa02020:0xffb08020;
    if(device) { device->Clear(0,NULL,D3DCLEAR_TARGET,color,1,0);device->Present(NULL,NULL,NULL,NULL); }
    Sleep(16);
  }
}
