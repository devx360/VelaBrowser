#include "http_download.h"
#include <string.h>

typedef struct { XcHttpRead read; void *context; unsigned char buf[4096];
  unsigned pos, size, total; int error; } Reader;
static int byte(Reader *r) {
  if (r->pos == r->size) {
    int n = r->read(r->context, r->buf, sizeof(r->buf));
    if (n <= 0) { r->error = n < 0 ? n : XC_HTTP_TRUNCATED; return -1; }
    if ((unsigned)n > sizeof(r->buf) || r->total + (unsigned)n > 4*1024*1024) {
      r->error = XC_HTTP_LIMIT; return -1;
    }
    r->total += (unsigned)n; r->pos=0; r->size=(unsigned)n;
  }
  return r->buf[r->pos++];
}
static int line(Reader *r, char *out, unsigned cap, unsigned *budget) {
  unsigned n=0;
  for (;;) {
    int c=byte(r);
    if (c<0) return 0;
    if (!*budget) { r->error=XC_HTTP_LIMIT; return 0; }
    --*budget;
    if (c=='\r') {
      if (!*budget || byte(r)!='\n') { r->error=XC_HTTP_FORMAT; return 0; }
      --*budget; out[n]=0; return 1;
    }
    if (!c || c=='\n' || (c<32 && c!='\t') || n+1>=cap) {
      r->error=XC_HTTP_FORMAT; return 0;
    }
    out[n++]=(char)c;
  }
}
static int eq(const char *a, const char *b) {
  for (; *a && *b; ++a,++b) {
    int x=*a; if(x>='A'&&x<='Z')x+=32;
    if(x!=*b)return 0;
  }
  return *a==*b;
}
static int number(const char *s, unsigned base, unsigned *out) {
  unsigned n=0,count=0;
  while(*s) {
    unsigned c=(unsigned char)*s++;
    if(c>='0'&&c<='9')c-='0';
    else if(base==16&&c>='a'&&c<='f')c=c-'a'+10;
    else if(base==16&&c>='A'&&c<='F')c=c-'A'+10;
    else return 0;
    if(c>=base||n>(0xffffffffu-c)/base)return 0;
    n=n*base+c;++count;
  }
  if(!count)return 0;*out=n;return 1;
}
static int copy(Reader *r,unsigned char *out,unsigned n) {
  for(unsigned i=0;i<n;++i) { int c=byte(r);if(c<0)return 0;out[i]=(unsigned char)c; }
  return 1;
}
int xc_http_body(XcHttpRead read,void *context,unsigned char *body,
                unsigned capacity,unsigned *length,unsigned *status) {
  Reader r; char text[4096]; unsigned budget=16384,n=0;
  int has_length=0,chunked=0,has_type=0;
  memset(&r,0,sizeof(r));r.read=read;r.context=context;*length=0;*status=0;
  if(!line(&r,text,sizeof(text),&budget))return r.error;
  if(strlen(text)<12||(memcmp(text,"HTTP/1.1 ",9)&&memcmp(text,"HTTP/1.0 ",9)))return XC_HTTP_FORMAT;
  for(unsigned i=9;i<12;++i) {if(text[i]<'0'||text[i]>'9')return XC_HTTP_FORMAT;*status=*status*10+text[i]-'0';}
  if(text[12]&&text[12]!=' ')return XC_HTTP_FORMAT;
  while(1) {
    if(!line(&r,text,sizeof(text),&budget))return r.error;
    if(!*text)break;
    char *colon=strchr(text,':');if(!colon||colon==text)return XC_HTTP_FORMAT;
    *colon++=0;while(*colon==' '||*colon=='\t')++colon;
    char *end=colon+strlen(colon);while(end>colon&&(end[-1]==' '||end[-1]=='\t'))*--end=0;
    if(eq(text,"content-length")) {
      if(has_length++||!number(colon,10,&n))return XC_HTTP_FORMAT;
    } else if(eq(text,"transfer-encoding")) {
      if(chunked||!eq(colon,"chunked"))return XC_HTTP_ENCODING;chunked=1;
    } else if(eq(text,"content-encoding")) {
      if(!eq(colon,"identity"))return XC_HTTP_ENCODING;
    } else if(eq(text,"content-type")) {
      char *semi=strchr(colon,';');if(semi)*semi=0;
      if(!eq(colon,"text/html")&&!eq(colon,"application/xhtml+xml"))return XC_HTTP_TYPE;
      has_type=1;
    }
  }
  if(*status!=200)return (int)*status;
  if(!has_type)return XC_HTTP_TYPE;
  if(chunked&&has_length)return XC_HTTP_FORMAT;
  if(has_length) {
    if(n>capacity)return XC_HTTP_LIMIT;
    if(!copy(&r,body,n))return r.error;
    *length=n;return 0;
  }
  if(chunked) {
    for(;;) {
      budget=256;
      if(!line(&r,text,sizeof(text),&budget))return r.error;
      char *semi=strchr(text,';');if(semi)*semi=0;
      if(!number(text,16,&n))return XC_HTTP_FORMAT;
      if(!n) {
        budget=16384;
        do {if(!line(&r,text,sizeof(text),&budget))return r.error;}while(*text);
        return 0;
      }
      if(n>capacity-*length)return XC_HTTP_LIMIT;
      if(!copy(&r,body+*length,n))return r.error;
      *length+=n;
      if(byte(&r)!='\r'||byte(&r)!='\n')return XC_HTTP_FORMAT;
    }
  }
  // Close-delimited responses require a TLS close_notify (callback returns 0).
  for(;;) {
    if(r.pos<r.size) {
      n=r.size-r.pos;if(n>capacity-*length)return XC_HTTP_LIMIT;
      memcpy(body+*length,r.buf+r.pos,n);*length+=n;r.pos=r.size;
    }
    int got=read(context,r.buf,sizeof(r.buf));
    if(got==0)return 0;if(got<0)return got;
    if((unsigned)got>sizeof(r.buf))return XC_HTTP_FORMAT;
    r.pos=0;r.size=(unsigned)got;
  }
}
