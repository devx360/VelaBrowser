#ifndef XC_HTTP_DOWNLOAD_H
#define XC_HTTP_DOWNLOAD_H
#ifdef __cplusplus
extern "C" {
#endif
typedef int (*XcHttpRead)(void *, unsigned char *, unsigned);
/* Callback: >0 bytes, 0 authenticated EOF, <0 error. Buffer bound 2 MiB. */
enum { XC_HTTP_FORMAT=20001, XC_HTTP_LIMIT=20002, XC_HTTP_ENCODING=20003,
       XC_HTTP_TRUNCATED=20004, XC_HTTP_TYPE=20005 };
int xc_http_body(XcHttpRead read, void *context, unsigned char *body,
                 unsigned capacity, unsigned *length, unsigned *status);
#ifdef __cplusplus
}
#endif
#endif
