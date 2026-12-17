#ifndef XC_BORINGSSL_DOWNLOAD_H
#define XC_BORINGSSL_DOWNLOAD_H
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
  int socket;
  const char *host,*path,*ca_path;
  unsigned port;
  void (*trace)(const char *);
  unsigned (*now_ms)(void);
  int (*cancelled)(void);
} XcTlsRequest;
typedef struct {
  unsigned char *body;
  unsigned length,status;
  int failure,ssl_error;
  long verify_error;
  unsigned crypto_error;
} XcTlsResult;
/* failure: 0 success, 1 TLS/config, 2 HTTP, 3 cancelled/deadline. */
int xc_boringssl_download(const XcTlsRequest *,XcTlsResult *);
void xc_boringssl_download_free(XcTlsResult *);
#ifdef __cplusplus
}
#endif
#endif
