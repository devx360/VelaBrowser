#include "transport.h"
namespace {
bool equal(const char* a,const char* b){while(*a&&*a==*b){++a;++b;}return *a==*b;}
void error(XcTransport* t,unsigned kind,int native) {
    t->ops.socket_close();t->result.stage=XC_NET_ERROR;t->result.failure=kind;t->result.native_error=native;t->queued=0;
}
void begin_dns(XcTransport* t) {
    t->queued=0;t->discard_dns=0;t->started=t->ops.now_ms();
    int result=t->ops.dns_begin(t->endpoint.host);
    if(result){error(t,XC_NET_DNS,result);return;}
    t->dns_live=1;t->result.stage=XC_NET_RESOLVING;
}
void try_address(XcTransport* t) {
    t->connect_pending=0;
    t->ops.socket_close();
    if(t->address_index>=t->address_count){error(t,XC_NET_CONNECT,t->result.native_error);return;}
    int native=0,policy=0;
    int result=t->ops.connect_begin(t->addresses[t->address_index++],&t->endpoint,&native,&policy);
    t->address_started=t->ops.now_ms();
    t->result.native_error=native;
    if(policy){error(t,policy==2?XC_NET_PRIVATE_POLICY:XC_NET_SOCKET_POLICY,native);return;}
    if(result==1){t->result.stage=XC_NET_TLS_REQUIRED;t->result.native_error=0;t->ops.socket_close();}
    else if(result==0){t->connect_pending=1;t->result.stage=XC_NET_CONNECTING;}
    else if(t->address_index<t->address_count)t->result.stage=XC_NET_CONNECTING;
    else error(t,XC_NET_CONNECT,native);
}
}
extern "C" int xc_parse_https_endpoint(const char* url,XcEndpoint* out) {
    const char* scheme="https://";if(!url||!out)return 0;
    while(*scheme)if(*url++!=*scheme++)return 0;
    unsigned n=0,label=0;char last=0;
    while(*url&&*url!='/'&&*url!='?'&&*url!='#'&&*url!=':') {
        char c=*url++;
        if(c>='A'&&c<='Z')c+=32;
        if(n>=253)return 0;
        if(c=='.'){if(!label||last=='-')return 0;label=0;}
        else {
            if(!((c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='-'))return 0;
            if((!label&&c=='-')||++label>63)return 0;
        }
        out->host[n++]=c;last=c;
    }
    if(!n||!label||last=='-')return 0;
    out->host[n]=0;out->port=443;
    if(*url==':') {
        ++url;unsigned port=0,count=0;
        while(*url>='0'&&*url<='9'){port=port*10+unsigned(*url++-'0');if(++count>5||port>65535)return 0;}
        if(!count||!port)return 0;out->port=port;
        if(*url&&*url!='/'&&*url!='?'&&*url!='#')return 0;
    }
    unsigned path_n=0;bool fragment=false;
    if(*url!='/')out->path[path_n++]='/';
    while(*url){unsigned char c=(unsigned char)*url++;if(c<=32||c>=127||c=='\\')return 0;
        if(c=='#')fragment=true;
        if(!fragment){if(path_n>=sizeof(out->path)-1)return 0;out->path[path_n++]=(char)c;}}
    out->path[path_n]=0;
    return 1;
}
extern "C" void xc_transport_init(XcTransport* t,const XcNetOps* ops) {
    unsigned char* bytes=(unsigned char*)t;for(unsigned i=0;i<sizeof(*t);++i)bytes[i]=0;t->ops=*ops;
}
extern "C" void xc_transport_cancel(XcTransport* t) {
    t->ops.socket_close();t->queued=0;t->discard_dns=t->dns_live;
    t->result.stage=XC_NET_IDLE;t->result.failure=0;t->result.native_error=0;
}
extern "C" void xc_transport_navigate(XcTransport* t,const char* url,unsigned generation) {
    xc_transport_cancel(t);t->result.generation=generation;
    if(equal(url,"about:home"))return;
    if(!xc_parse_https_endpoint(url,&t->endpoint)){error(t,XC_NET_URL,0);return;}
    if(!t->initialized){int result=t->ops.startup();if(result){error(t,XC_NET_STARTUP,result);return;}t->initialized=1;}
    if(t->dns_live){t->queued=1;t->started=t->ops.now_ms();t->result.stage=XC_NET_WAIT_DNS;return;}
    begin_dns(t);
}
extern "C" void xc_transport_poll(XcTransport* t) {
    unsigned now=t->ops.now_ms();
    if(t->dns_live) {
        int native=0;unsigned count=8;
        int result=t->ops.dns_poll(t->addresses,&count,&native);
        if(result) {
            t->ops.dns_release();t->dns_live=0;
            if(t->discard_dns){t->discard_dns=0;if(t->queued)begin_dns(t);return;}
            if(result<0||!count||count>8){error(t,XC_NET_DNS,native);return;}
            t->address_count=count;t->address_index=0;t->started=now;try_address(t);return;
        }
        if(!t->discard_dns&&now-t->started>=10000){t->discard_dns=1;error(t,XC_NET_DNS_TIMEOUT,0);}
        else if(t->discard_dns&&t->queued&&now-t->started>=10000)error(t,XC_NET_DNS_TIMEOUT,0);
        return;
    }
    if(t->result.stage==XC_NET_CONNECTING) {
        if(now-t->started>=(t->ops.total_timeout_ms?t->ops.total_timeout_ms:12000)){error(t,XC_NET_CONNECT_TIMEOUT,0);return;}
        // A synchronous connect failure has already closed the socket. Move
        // to the next address without polling it and overwriting its error.
        if(!t->connect_pending){try_address(t);return;}
        int native=0;int result=t->ops.connect_poll(&native);
        if(result==1){t->result.stage=XC_NET_TLS_REQUIRED;t->result.native_error=0;t->ops.socket_close();}
        else if(result==2){t->result.stage=XC_NET_HTTPS_DONE;t->result.native_error=0;t->ops.socket_close();}
        else if(result==-3){error(t,XC_NET_TLS,native);}
        else if(result==-4){error(t,XC_NET_HTTP,native);}
        else if(result==-5){error(t,XC_NET_SAVE,native);}
        else if(result==-6){error(t,XC_NET_CRYPTO,native);}
        else if(result==-2){error(t,XC_NET_SOCKET_POLICY,native);}
        else if(result<0){t->result.native_error=native;try_address(t);}
        else if(now-t->address_started>=(t->ops.address_timeout_ms?t->ops.address_timeout_ms:4000)){
            if(t->address_index>=t->address_count)error(t,XC_NET_CONNECT_TIMEOUT,0);
            else try_address(t);
        }
    }
}
