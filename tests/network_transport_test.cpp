#include "../platform/xbox360/network/transport.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
namespace {
unsigned now,count,releaseCount,closeCount,dnsBeginCount,connectCount,pollCount;
int startupResult,dnsBeginResult,dnsResult,dnsError,connectResult,connectError,policy,pollResult;
int startup(){return startupResult;}
int dns_begin(const char*){++dnsBeginCount;return dnsBeginResult;}
int dns_poll(unsigned* addresses,unsigned* n,int* error){*n=count;for(unsigned i=0;i<count&&i<8;++i)addresses[i]=i+1;*error=dnsError;return dnsResult;}
void release(){++releaseCount;}
int connect_begin(unsigned,const XcEndpoint* endpoint,int* error,int* p){assert(endpoint->port==443);++connectCount;*error=connectError;*p=policy;return connectResult;}
int connect_poll(int* error){++pollCount;*error=connectError;return pollResult;}
void close_socket(){++closeCount;}
unsigned clock_ms(){return now;}
XcNetOps ops={startup,dns_begin,dns_poll,release,connect_begin,connect_poll,close_socket,clock_ms};
XcTransport t;
void reset(){now=0;count=1;releaseCount=closeCount=dnsBeginCount=connectCount=pollCount=0;
    startupResult=dnsBeginResult=dnsResult=dnsError=connectResult=connectError=policy=pollResult=0;xc_transport_init(&t,&ops);}
void resolve(){dnsResult=1;xc_transport_poll(&t);}
}
int main(){
    XcEndpoint endpoint={};
    const char* good[]={"https://example.com","https://EXAMPLE.com/a?q=x#fragment","https://127.0.0.1:443/","https://a-b.test:65535"};
    for(unsigned i=0;i<sizeof(good)/sizeof(*good);++i)assert(xc_parse_https_endpoint(good[i],&endpoint));
    assert(endpoint.port==65535);
    assert(xc_parse_https_endpoint("https://example.com/a?q=x#fragment",&endpoint));
    assert(!strcmp(endpoint.path,"/a?q=x"));
    assert(xc_parse_https_endpoint("https://example.com?q=x",&endpoint));
    assert(!strcmp(endpoint.path,"/?q=x"));
    reset();t.ops.total_timeout_ms=120000;t.ops.address_timeout_ms=60000;
    xc_transport_navigate(&t,"https://example.com",1);resolve();now=13000;
    xc_transport_poll(&t);assert(t.result.stage==XC_NET_CONNECTING);
    pollResult=2;xc_transport_poll(&t);assert(t.result.stage==XC_NET_HTTPS_DONE);
    for(int failure=-3;failure>=-5;--failure){
        reset();xc_transport_navigate(&t,"https://example.com",1);resolve();
        pollResult=failure;connectError=42;xc_transport_poll(&t);
        assert(t.result.stage==XC_NET_ERROR&&t.result.native_error==42&&connectCount==1);
        assert(t.result.failure==(failure==-3?XC_NET_TLS:failure==-4?XC_NET_HTTP:XC_NET_SAVE));
    }
    const char* bad[]={"http://example.com","https://","https://user@host","https://[::1]", "https://a:0", "https://a:65536", "https://a:999999999999", "https://a:","https://a:443x", "https://a..b", "https://-a", "https://a-", "https://a.","https://a/\r\nINJECT","https://a\\b","https://a/ x"};
    for(unsigned i=0;i<sizeof(bad)/sizeof(*bad);++i)assert(!xc_parse_https_endpoint(bad[i],&endpoint));
    char longLabel[90]="https://";memset(longLabel+8,'a',64);longLabel[72]=0;assert(!xc_parse_https_endpoint(longLabel,&endpoint));
    reset();xc_transport_navigate(&t,"about:home",1);assert(t.result.stage==XC_NET_IDLE&&!dnsBeginCount);
    xc_transport_navigate(&t,"http://example.com",2);assert(t.result.failure==XC_NET_URL&&!dnsBeginCount);
    reset();startupResult=50;xc_transport_navigate(&t,"https://example.com",1);assert(t.result.failure==XC_NET_STARTUP&&t.result.native_error==50);
    reset();dnsBeginResult=60;xc_transport_navigate(&t,"https://example.com",1);assert(t.result.failure==XC_NET_DNS&&!t.dns_live);
    reset();xc_transport_navigate(&t,"https://example.com",7);assert(t.result.stage==XC_NET_RESOLVING);
    resolve();assert(t.result.stage==XC_NET_CONNECTING&&releaseCount==1);
    pollResult=1;xc_transport_poll(&t);assert(t.result.stage==XC_NET_TLS_REQUIRED&&t.result.generation==7&&closeCount);
    reset();connectResult=1;xc_transport_navigate(&t,"https://example.com",1);resolve();assert(t.result.stage==XC_NET_TLS_REQUIRED);
    reset();xc_transport_navigate(&t,"https://example.com",1);dnsResult=-1;dnsError=11001;xc_transport_poll(&t);assert(t.result.failure==XC_NET_DNS&&releaseCount==1);
    reset();xc_transport_navigate(&t,"https://example.com",1);count=0;resolve();assert(t.result.failure==XC_NET_DNS);
    reset();xc_transport_navigate(&t,"https://example.com",1);count=9;resolve();assert(t.result.failure==XC_NET_DNS);
    reset();xc_transport_navigate(&t,"https://example.com",1);now=10001;xc_transport_poll(&t);
    assert(t.result.failure==XC_NET_DNS_TIMEOUT&&releaseCount==0&&t.dns_live);
    xc_transport_navigate(&t,"https://other.test",2);assert(t.result.stage==XC_NET_WAIT_DNS&&dnsBeginCount==1);
    dnsResult=1;xc_transport_poll(&t);assert(releaseCount==1&&dnsBeginCount==2&&t.result.stage==XC_NET_RESOLVING);
    reset();xc_transport_navigate(&t,"https://example.com",1);xc_transport_cancel(&t);assert(releaseCount==0&&t.dns_live);
    resolve();assert(releaseCount==1&&!t.dns_live&&t.result.stage==XC_NET_IDLE&&!connectCount);
    reset();xc_transport_navigate(&t,"https://example.com",1);policy=1;connectError=10013;connectResult=-1;resolve();assert(t.result.failure==XC_NET_SOCKET_POLICY&&t.result.native_error==10013);
    reset();xc_transport_navigate(&t,"https://example.com",1);policy=2;connectError=10013;connectResult=-1;resolve();assert(t.result.failure==XC_NET_PRIVATE_POLICY);
    reset();xc_transport_navigate(&t,"https://example.com",1);xc_transport_navigate(&t,"https://other.test",2);
    now=10001;xc_transport_poll(&t);assert(t.result.failure==XC_NET_DNS_TIMEOUT&&!t.queued&&releaseCount==0);
    resolve();assert(releaseCount==1&&dnsBeginCount==1&&t.result.stage==XC_NET_ERROR);
    reset();xc_transport_navigate(&t,"https://example.com",1);count=2;connectResult=-1;connectError=10061;resolve();
    pollResult=-1;connectResult=1;xc_transport_poll(&t);assert(connectCount==2&&t.result.stage==XC_NET_TLS_REQUIRED);
    assert(pollCount==0); // A failed/closed socket must never be polled.
    reset();count=2;connectResult=-1;connectError=10065;
    xc_transport_navigate(&t,"https://example.com",1);resolve();
    pollResult=1;xc_transport_poll(&t); // Even a bogus successful poll cannot win.
    assert(connectCount==2&&pollCount==0&&t.result.failure==XC_NET_CONNECT&&t.result.native_error==10065);
    // Socket policy now runs on a worker and can fail after begin returned.
    reset();xc_transport_navigate(&t,"https://example.com",1);resolve();
    pollResult=-2;connectError=10013;xc_transport_poll(&t);
    assert(t.result.failure==XC_NET_SOCKET_POLICY&&t.result.native_error==10013&&connectCount==1);
    // A late worker completion cannot resurrect a timed-out or cancelled URL.
    reset();xc_transport_navigate(&t,"https://example.com",1);resolve();
    now=4001;xc_transport_poll(&t);assert(t.result.failure==XC_NET_CONNECT_TIMEOUT);
    unsigned calls=pollCount;pollResult=1;xc_transport_poll(&t);
    assert(pollCount==calls&&t.result.stage==XC_NET_ERROR);
    reset();xc_transport_navigate(&t,"https://example.com",1);resolve();
    xc_transport_navigate(&t,"about:home",2);pollResult=1;xc_transport_poll(&t);
    assert(t.result.stage==XC_NET_IDLE&&t.result.generation==2&&pollCount==0);
    reset();xc_transport_navigate(&t,"https://example.com",1);resolve();now=4001;xc_transport_poll(&t);assert(t.result.failure==XC_NET_CONNECT_TIMEOUT);
    reset();now=0xfffffff0u;xc_transport_navigate(&t,"https://example.com",1);now+=10001;xc_transport_poll(&t);assert(t.result.failure==XC_NET_DNS_TIMEOUT);
    reset();xc_transport_navigate(&t,"https://example.com",1);count=8;resolve();now=12001;xc_transport_poll(&t);assert(t.result.failure==XC_NET_CONNECT_TIMEOUT);
    puts("Network state/parser tests passed (mock platform, not live Xbox networking).");
}
