#include "boringssl_download.h"
#include "http_download.h"
#include <openssl/ssl.h>
#include <openssl/x509v3.h>
#include <openssl/err.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct { const XcTlsRequest *request; XcTlsResult *result; SSL *ssl; unsigned started; } ReadContext;
static int stopped(ReadContext *c) {
  return c->request->cancelled() || c->request->now_ms()-c->started>=90000;
}
static int tls_read(void *p,unsigned char *out,unsigned size) {
  ReadContext *c=(ReadContext *)p;
  for (;;) {
    if(stopped(c)){c->result->failure=3;return -1;}
    int n=SSL_read(c->ssl,out,(int)size);
    if(n>0)return n;
    int error=SSL_get_error(c->ssl,n);
    if(error==SSL_ERROR_ZERO_RETURN)return 0;
    if(error==SSL_ERROR_WANT_READ||error==SSL_ERROR_WANT_WRITE)continue;
    c->result->ssl_error=error;c->result->crypto_error=ERR_peek_last_error();
    c->result->failure=1;return -1;
  }
}
int xc_boringssl_download(const XcTlsRequest *request,XcTlsResult *result) {
  SSL_CTX *ctx=NULL;SSL *ssl=NULL;int ok=0;
  ReadContext reader;char message[512],http[1024];
  memset(result,0,sizeof(*result));result->failure=1;
  reader.request=request;reader.result=result;reader.ssl=NULL;reader.started=request->now_ms();
  ERR_clear_error();
  time_t now=time(NULL);
  if(strlen(request->host)>253||strlen(request->path)>255||
     strpbrk(request->host,"\r\n")||strpbrk(request->path,"\r\n"))goto done;
#ifdef OPENSSL_XBOX360
  sprintf(message,"TLS begin host=%s unix_time=%I64d\r\n",request->host,(long long)now);
#else
  sprintf(message,"TLS begin host=%s unix_time=%lld\r\n",request->host,(long long)now);
#endif
  request->trace(message);
  if(now<(time_t)1704067200){request->trace("TLS clock invalid: set console date/time\r\n");goto done;}
  ctx=SSL_CTX_new(TLS_client_method());if(!ctx)goto done;
  SSL_CTX_set_verify(ctx,SSL_VERIFY_PEER,NULL);
  if(!SSL_CTX_set_min_proto_version(ctx,TLS1_2_VERSION))goto done;
  if(!SSL_CTX_load_verify_locations(ctx,request->ca_path,NULL)) {
    request->trace("TLS CA bundle load failed: cacert.pem must accompany XEX\r\n");goto done;
  }
  request->trace("TLS CA bundle loaded\r\n");
  ssl=SSL_new(ctx);if(!ssl)goto done;reader.ssl=ssl;
  if(!SSL_set_tlsext_host_name(ssl,request->host)||
     !X509_VERIFY_PARAM_set1_host(SSL_get0_param(ssl),request->host,strlen(request->host))||
     !SSL_set_fd(ssl,request->socket))goto done;
  {
    const unsigned char alpn[]={8,'h','t','t','p','/','1','.','1'};
    if(SSL_set_alpn_protos(ssl,alpn,sizeof(alpn))!=0)goto done;
  }
  SSL_set_connect_state(ssl);
  for(;;) {
    if(stopped(&reader)){result->failure=3;goto done;}
    int n=SSL_connect(ssl);if(n==1)break;
    result->ssl_error=SSL_get_error(ssl,n);
    if(result->ssl_error!=SSL_ERROR_WANT_READ&&result->ssl_error!=SSL_ERROR_WANT_WRITE)goto done;
  }
  result->verify_error=SSL_get_verify_result(ssl);if(result->verify_error!=X509_V_OK)goto done;
  {
    const unsigned char *alpn;unsigned n;
    SSL_get0_alpn_selected(ssl,&alpn,&n);
    if(n&&(n!=8||memcmp(alpn,"http/1.1",8)))goto done;
  }
  sprintf(message,"TLS verified version=%s cipher=%s\r\n",SSL_get_version(ssl),SSL_get_cipher_name(ssl));
  request->trace(message);
  // Endpoint parser bounds host/path and rejects CR/LF; request fits 1024.
  sprintf(http,"GET %s HTTP/1.1\r\nHost: %s:%u\r\nUser-Agent: XenoWebKit/0.1\r\nAccept: text/html,application/xhtml+xml\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n",
    request->path,request->host,request->port);
  {
    unsigned sent=0,total=(unsigned)strlen(http);
    while(sent<total) {
      if(stopped(&reader)){result->failure=3;goto done;}
      int n=SSL_write(ssl,http+sent,(int)(total-sent));
      if(n>0){sent+=(unsigned)n;continue;}
      result->ssl_error=SSL_get_error(ssl,n);
      if(result->ssl_error!=SSL_ERROR_WANT_READ&&result->ssl_error!=SSL_ERROR_WANT_WRITE)goto done;
    }
  }
  result->body=(unsigned char *)malloc(2*1024*1024);if(!result->body)goto done;
  result->failure=0;
  {
    int error=xc_http_body(tls_read,&reader,result->body,2*1024*1024,&result->length,&result->status);
    if(error) {if(!result->failure){result->failure=2;result->ssl_error=error;}goto done;}
  }
  result->failure=0;result->ssl_error=0;ok=1;
done:
  if(!ok) {
    if(ssl)result->verify_error=SSL_get_verify_result(ssl);
    result->crypto_error=ERR_peek_last_error();
    if(!result->failure)result->failure=1;
  }
  sprintf(message,"TLS result ok=%d failure=%d ssl=%d verify=%ld crypto=%08x http=%u bytes=%u\r\n",
    ok,result->failure,result->ssl_error,result->verify_error,result->crypto_error,result->status,result->length);
  request->trace(message);
  SSL_free(ssl);SSL_CTX_free(ctx);
  return ok;
}
void xc_boringssl_download_free(XcTlsResult *result) { free(result->body);result->body=NULL; }
