#ifndef XC_BSSL_SOCKET_BRIDGE_H
#define XC_BSSL_SOCKET_BRIDGE_H
#ifdef __cplusplus
extern "C" {
#endif
int xc_bssl_recv(int socket, char *out, int length, int flags);
int xc_bssl_send(int socket, const char *in, int length, int flags);
int xc_bssl_close(int socket);
int xc_bssl_socket_retry(int result);
void xc_bssl_clear_socket_error(void);
#ifdef __cplusplus
}
#endif
#endif
