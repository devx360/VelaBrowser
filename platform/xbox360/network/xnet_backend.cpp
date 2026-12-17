#include <xtl.h>
#include <winsockx.h>
#include "xam_network.h"
#include "xnet_backend.h"
#include <stdio.h>
#ifdef XC_ENABLE_BORINGSSL_HTTPS
#include "boringssl_download.h"
#include "../crypto/thread_bridge.h"
extern "C" int xc_boringssl_full_selftest(void (*trace)(const char *));
#endif
namespace {
// The worker exclusively owns its socket. The UI never closes a socket that
// another thread is using. Fields are read only after the thread is signaled.
struct ConnectJob { unsigned address,port;int result,error,policy;DWORD elapsed;XcEndpoint endpoint;
};
ConnectJob job;
#ifdef XC_ENABLE_BORINGSSL_HTTPS
XcTlsResult download;
volatile LONG cancelDownload=0;
int Cancelled(){return InterlockedCompareExchange(&cancelDownload,0,0)!=0;}
unsigned TlsNow(){return GetTickCount();}
bool SaveDownload(int* error) {
    const char* temporary="game:\\xenowebkit-last.html.tmp";
    HANDLE file=CreateFile(temporary,GENERIC_WRITE,0,NULL,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
    if(file==INVALID_HANDLE_VALUE){*error=(int)GetLastError();return false;}
    DWORD written=0;
    BOOL ok=WriteFile(file,download.body,download.length,&written,NULL);
    if(ok&&written!=download.length){ok=FALSE;SetLastError(ERROR_WRITE_FAULT);}
    if(ok)ok=FlushFileBuffers(file);
    if(!ok)*error=(int)GetLastError();
    CloseHandle(file);
    if(ok){ok=MoveFileEx(temporary,"game:\\xenowebkit-last.html",MOVEFILE_REPLACE_EXISTING);if(!ok)*error=(int)GetLastError();}
    if(!ok)DeleteFile(temporary);
    return ok!=FALSE;
}
#endif
HANDLE connectThread=NULL;
bool wanted=false,queued=false;
unsigned queuedAddress=0,queuedPort=0;
XcEndpoint queuedEndpoint;
HANDLE dnsEvent=NULL;
XNDNS* dns=NULL;
bool initialized=false;


void LogAddress(const char* phase,IN_ADDR address,unsigned port,int error) {
    const unsigned char* bytes=(const unsigned char*)&address.s_addr;
    char message[160];sprintf_s(message,sizeof(message),"Network %s ip=%u.%u.%u.%u port=%u error=%d\r\n",
        phase,(unsigned)bytes[0],(unsigned)bytes[1],(unsigned)bytes[2],(unsigned)bytes[3],port,error);
    xc_network_trace(message);
}
void LogPlatform() {
    XNADDR local;ZeroMemory(&local,sizeof(local));DWORD flags=XNetGetTitleXnAddr(&local);
    char message[128];sprintf_s(message,sizeof(message),"Network XNADDR flags=0x%08lx link=0x%08lx gateway=%u\r\n",
        flags,XNetGetEthernetLinkStatus(),(flags&XNET_GET_XNADDR_GATEWAY)?1u:0u);xc_network_trace(message);
    LogAddress("local",local.ina,0,0);
}
int Startup() {
    if(initialized)return 0;
    int result=0;
    char message[192];sprintf_s(message,sizeof(message),
        "Network backend=TITLE-BLOCKING-WORKER-v4 caller=%d sdk=0x%08lx privilege6=%d privilege45=%d\r\n",
        1,xc_xam::sdk_version,(int)XexCheckExecutablePrivilege(6),(int)XexCheckExecutablePrivilege(45));
    xc_network_trace(message);
    XNetStartupParams params;ZeroMemory(&params,sizeof(params));params.cfgSizeOfStruct=sizeof(params);
    // XboxTLS ExampleClient + the confirmed homebrew HTTP report use this
    // together with SO_MARKINSECURE. Stock-retail SDK behavior does not prove
    // it is redundant on a modified retail console. See NETWORK_10065.md.
    params.cfgFlags=XNET_STARTUP_BYPASS_SECURITY;
    // Keep the remaining defaults, as in XboxTLS ExampleClient.cpp.
    result=XNetStartup(&params);
    sprintf_s(message,sizeof(message),"Network XNetStartup flags=0x%02x result=%d\r\n",(unsigned)params.cfgFlags,result);
    xc_network_trace(message);if(result)return result;
    WSADATA data;ZeroMemory(&data,sizeof(data));result=WSAStartup(MAKEWORD(2,2),&data);
    if(result){XNetCleanup();return result;}initialized=true;return 0;
}
bool ReapConnect() {
    if(!connectThread)return true;
    if(WaitForSingleObject(connectThread,0)!=WAIT_OBJECT_0)return false;
    CloseHandle(connectThread);connectThread=NULL;
    return true;
}
void CloseSocket(){wanted=false;queued=false;
#ifdef XC_ENABLE_BORINGSSL_HTTPS
    InterlockedExchange(&cancelDownload,1);
    if(ReapConnect())xc_boringssl_download_free(&download);
#else
    ReapConnect();
#endif
}
int DnsBegin(const char* host) {
    if(dns)return WSAEINPROGRESS;
    dnsEvent=CreateEvent(NULL,TRUE,FALSE,NULL);if(!dnsEvent)return (int)GetLastError();
    int result=XNetDnsLookup(host,dnsEvent,&dns);
    if(result){if(dns){XNetDnsRelease(dns);dns=NULL;}CloseHandle(dnsEvent);dnsEvent=NULL;}
    return result;
}
int DnsPoll(unsigned* addresses,unsigned* count,int* error) {
    if(!dns){*error=WSAEINVAL;return -1;}
    DWORD wait=WaitForSingleObject(dnsEvent,0);
    // Do not release a possibly live request when the event itself failed.
    if(wait!=WAIT_OBJECT_0)return 0;
    if(dns->iStatus==WSAEINPROGRESS)return 0;
    if(dns->iStatus){*error=dns->iStatus;return -1;}
    if(dns->cina>8||dns->cina>*count){*error=WSAEFAULT;return -1;}
    *count=dns->cina;for(unsigned i=0;i<*count;++i){addresses[i]=dns->aina[i].s_addr;LogAddress("dns-result",dns->aina[i],0,0);}
    return 1;
}
void DnsRelease(){if(dns){XNetDnsRelease(dns);dns=NULL;}if(dnsEvent){CloseHandle(dnsEvent);dnsEvent=NULL;}}
DWORD WINAPI ConnectWorker(void*) {
    const DWORD started=GetTickCount();
    job.result=-1;job.error=0;job.policy=0;
#ifdef XC_ENABLE_BORINGSSL_HTTPS
    static bool cryptoChecked=false;
    if(!cryptoChecked){
        xc_network_trace("Crypto full-source EC/DRBG gate begin device=1\r\n");
        int failure=xc_boringssl_full_selftest(xc_network_trace);
        char message[144];sprintf_s(message,sizeof(message),"Crypto full-source EC/DRBG checks=1245 result=%d device=1\r\n",failure);
        xc_network_trace(message);xc_crypto_thread_cleanup();
        if(failure){job.result=-6;job.error=ERROR_INVALID_DATA;job.elapsed=GetTickCount()-started;return 0;}
        cryptoChecked=true;
    }
#endif
    SOCKET stream=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
    if(stream==INVALID_SOCKET){job.error=WSAGetLastError();job.elapsed=GetTickCount()-started;return 0;}
    // Community-documented per-socket retail transport policy. This does NOT
    // disable certificate verification. No HTTP bytes or TLS bypass are sent.
    const int markInsecure=0x5801;BOOL enabled=TRUE;
    if(setsockopt(stream,SOL_SOCKET,markInsecure,(const char*)&enabled,sizeof(enabled))==SOCKET_ERROR){
        job.error=WSAGetLastError();job.policy=1;
    }else{
    // XboxTLS uses only SO_MARKINSECURE, not SO_PRIVATE. Do not mix in
    // another project's undocumented socket policy during bring-up.
    sockaddr_in remote;ZeroMemory(&remote,sizeof(remote));remote.sin_family=AF_INET;
    remote.sin_port=htons((u_short)job.port);remote.sin_addr.s_addr=job.address;
    // Deliberately blocking: the user verified this path on real hardware.
    if(connect(stream,(sockaddr*)&remote,sizeof(remote))==0){job.result=1;
#ifdef XC_ENABLE_BORINGSSL_HTTPS
        DWORD timeout=10000;
        if(setsockopt(stream,SOL_SOCKET,SO_RCVTIMEO,(const char*)&timeout,sizeof(timeout))==SOCKET_ERROR||
           setsockopt(stream,SOL_SOCKET,SO_SNDTIMEO,(const char*)&timeout,sizeof(timeout))==SOCKET_ERROR){
            job.result=-3;job.error=WSAGetLastError();
        }else{
            XcTlsRequest request={(int)stream,job.endpoint.host,job.endpoint.path,"game:\\cacert.pem",
                job.port,xc_network_trace,TlsNow,Cancelled};
            if(xc_boringssl_download(&request,&download))job.result=2;
            else {job.result=download.failure==2?-4:-3;job.error=download.ssl_error?download.ssl_error:ERROR_INVALID_DATA;}
        }
        xc_crypto_thread_cleanup();
#endif
    }
    else job.error=WSAGetLastError();
    }
    closesocket(stream); // Worker retains exclusive socket ownership.
    job.elapsed=GetTickCount()-started;
    return 0;
}
int StartConnect(int* error) {
#ifdef XC_ENABLE_BORINGSSL_HTTPS
    xc_boringssl_download_free(&download);
    InterlockedExchange(&cancelDownload,0);
#endif
    job.address=queuedAddress;job.port=queuedPort;queued=false;
    job.endpoint=queuedEndpoint;
    LogPlatform();IN_ADDR address;address.s_addr=job.address;
    LogAddress("connect-begin-blocking-worker",address,job.port,0);
    connectThread=CreateThread(NULL,256*1024,ConnectWorker,NULL,CREATE_SUSPENDED,NULL);
    if(!connectThread){*error=(int)GetLastError();wanted=false;return -1;}
    XSetThreadProcessor(connectThread, 4); /* Core 2 HW 4: dedicated network thread */
    ResumeThread(connectThread);
    return 0;
}
int ConnectBegin(unsigned address,const XcEndpoint* endpoint,int* error,int* policy) {
    *error=0;*policy=0;CloseSocket();
    queuedAddress=address;queuedPort=endpoint->port;queuedEndpoint=*endpoint;queued=true;wanted=true;
    if(connectThread){xc_network_trace("Network waiting for cancelled blocking worker\r\n");return 0;}
    return StartConnect(error);
}
int ConnectPoll(int* error) {
    if(!wanted){*error=WSAENOTCONN;return -1;}
    if(!ReapConnect())return 0;
    // A cancelled job's result must not satisfy a newly queued request.
    if(queued)return StartConnect(error);
#ifdef XC_ENABLE_BORINGSSL_HTTPS
    if(job.result==2){
        if(!SaveDownload(&job.error))job.result=-5;
        else xc_network_trace("HTTPS verified HTML saved: game:\\xenowebkit-last.html\r\n");
    }
    xc_boringssl_download_free(&download);
#endif
    IN_ADDR address;address.s_addr=job.address;
    LogAddress("connect-result-blocking-worker",address,job.port,job.error);
    char message[160];sprintf_s(message,sizeof(message),"Network worker result=%d policy=%d elapsed_ms=%lu\r\n",
        job.result,job.policy,job.elapsed);xc_network_trace(message);
    wanted=false;*error=job.error;
    return job.policy?-2:job.result;
}
unsigned Now(){return GetTickCount();}
}
void xc_xnet_ops(XcNetOps* ops) {
    ops->startup=Startup;ops->dns_begin=DnsBegin;ops->dns_poll=DnsPoll;ops->dns_release=DnsRelease;
    ops->connect_begin=ConnectBegin;ops->connect_poll=ConnectPoll;ops->socket_close=CloseSocket;ops->now_ms=Now;
    ops->total_timeout_ms=ops->address_timeout_ms=0;
#ifdef XC_ENABLE_BORINGSSL_HTTPS
    ops->total_timeout_ms=120000;ops->address_timeout_ms=105000;
#endif
}
int xc_xnet_shutdown() {
    CloseSocket();
    // Never tear down Winsock or overwrite job storage while connect is live.
    // Both are process-lifetime static; title exit reclaims a pending worker.
    if(connectThread)return 0;
    if(dns&&WaitForSingleObject(dnsEvent,0)!=WAIT_OBJECT_0)return 0;
    DnsRelease();if(initialized){WSACleanup();XNetCleanup();initialized=false;}return 1;
}
