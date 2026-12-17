#include <openssl/bio.h>
/* Shared controls apply to the socket BIO too. Unix fd BIO is not built. */
int BIO_set_fd(BIO *bio, int fd, int close_flag) {
  return BIO_int_ctrl(bio, BIO_C_SET_FD, close_flag, fd);
}
int BIO_get_fd(BIO *bio, int *out_fd) {
  return (int)BIO_ctrl(bio, BIO_C_GET_FD, 0, out_fd);
}
