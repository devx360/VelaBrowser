#include <xtl.h>
#include <errno.h>
#include "socket_bridge.h"
typedef char SocketMustFitInt[(sizeof(SOCKET) == sizeof(int)) ? 1 : -1];
int xc_bssl_recv(int socket, char *out, int length, int flags) {
  int result = recv((SOCKET)(unsigned int)socket, out, length, flags);
  if (result == SOCKET_ERROR) errno = EIO;
  return result;
}
int xc_bssl_send(int socket, const char *in, int length, int flags) {
  int result = send((SOCKET)(unsigned int)socket, in, length, flags);
  if (result == SOCKET_ERROR) errno = EIO;
  return result;
}
int xc_bssl_close(int socket) { return closesocket((SOCKET)(unsigned int)socket); }
int xc_bssl_socket_retry(int result) {
  if (result != SOCKET_ERROR) return 0;
  int error = WSAGetLastError();
  return error == WSAEWOULDBLOCK || error == WSAEINTR;
}
void xc_bssl_clear_socket_error(void) { WSASetLastError(0); errno = 0; }
// No socket-mode changes: the confirmed worker owns a blocking socket.
