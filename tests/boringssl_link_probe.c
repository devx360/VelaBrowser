/* Link-only integration entry. No network or certificate-success claim. */
#include <openssl/ssl.h>
#include <openssl/rand.h>
int xc_boringssl_link_probe(void) {
  SSL_CTX *ctx = SSL_CTX_new(TLS_client_method());
  if (!ctx) return 1;
  SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, NULL);
  SSL *ssl = SSL_new(ctx);
  if (!ssl) { SSL_CTX_free(ctx); return 2; }
  SSL_set_connect_state(ssl);
  SSL_free(ssl);
  SSL_CTX_free(ctx);
  return 0;
}
