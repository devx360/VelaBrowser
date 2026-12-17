/* Host regression for the complete-source EC port, not device validation. */
#include <openssl/ec.h>
#include <openssl/ec_key.h>
#include <openssl/ecdsa.h>
#include <openssl/err.h>
#include <openssl/nid.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include "full_ec_vectors.h"
#include "crypto/fipsmodule/rand/internal.h"
#include "full_drbg_vectors.h"

static int hex(unsigned char *out, const char *s) {
  int n = 0;
  while (*s) {
    unsigned v;
    if (sscanf(s, "%2x", &v) != 1) return -1;
    out[n++] = (unsigned char)v;
    s += 2;
  }
  return n;
}

static void (*gate_trace)(const char *);
static void gate_log(const char *format, ...) {
  char message[768];va_list args;va_start(args,format);
  vsprintf(message,format,args);va_end(args);
  if(gate_trace)gate_trace(message);else fputs(message,stdout);
}
static int run_gate(void) {
  unsigned checks = 0, failures = 0;
  const char *phase="EC";
  unsigned i;
  for (i = 0; i < sizeof(vectors) / sizeof(vectors[0]); ++i) {
    unsigned char pub[160], digest[64], sig[160], changed[160];
    int pn = hex(pub, vectors[i].pub), dn = hex(digest, vectors[i].digest);
    int sn = hex(sig, vectors[i].sig);
    EC_KEY *key = EC_KEY_new_by_curve_name(vectors[i].nid);
    const EC_GROUP *group = key ? EC_KEY_get0_group(key) : NULL;
    EC_POINT *point = group ? EC_POINT_new(group) : NULL;
    if (!point || !EC_POINT_oct2point(group, point, pub, pn, NULL) ||
        !EC_KEY_set_public_key(key, point)) {
      gate_log("Crypto gate EC setup failed vector=%u nid=%d\r\n", i, vectors[i].nid);
      return 2;
    }
#define CHECK(expr) do { ++checks; if (!(expr)) { ++failures; \
    if(failures<=16)gate_log("Crypto gate failure phase=%s vector=%u check=%u line=%d expr=%s\r\n",phase,i,checks,__LINE__,#expr); } } while (0)
    CHECK(ECDSA_verify(0, digest, dn, sig, sn, key) == 1);
    memcpy(changed, sig, sn); changed[sn - 1] ^= 1;
    CHECK(ECDSA_verify(0, digest, dn, changed, sn, key) == 0);
    memcpy(changed, digest, dn); changed[0] ^= 1;
    CHECK(ECDSA_verify(0, changed, dn, sig, sn, key) == 0);
    CHECK(ECDSA_verify(0, digest, dn, sig, sn - 1, key) == 0);
    CHECK(EC_POINT_point2oct(group, point, POINT_CONVERSION_UNCOMPRESSED,
                            changed, sizeof(changed), NULL) == (size_t)pn &&
          memcmp(changed, pub, pn) == 0);
    EC_POINT_free(point);
    EC_KEY_free(key);
    ERR_clear_error();
  }
  gate_log("Crypto gate EC checks=%u failures=%u\r\n",checks,failures);
  {
    unsigned ec_checks = checks;
    unsigned ec_failures=failures;phase="CTR-DRBG";
    for (i = 0; i < sizeof(drbg_vectors) / sizeof(drbg_vectors[0]); ++i) {
      unsigned char values[7][256], out[256];
      int lengths[7];
      unsigned j;
      CTR_DRBG_STATE drbg;
      for (j = 0; j < 7; ++j) {
        if (strlen(drbg_vectors[i][j]) > sizeof(values[j]) * 2) return 3;
        lengths[j] = hex(values[j], drbg_vectors[i][j]);
      }
      if (lengths[0] != 48 || lengths[2] != 48) return 4;
      CHECK(CTR_DRBG_init(&drbg, values[0], values[1], lengths[1]) == 1);
      CHECK(CTR_DRBG_reseed(&drbg, values[2], values[3], lengths[3]) == 1);
      CHECK(CTR_DRBG_generate(&drbg, out, lengths[6], values[4], lengths[4]) == 1);
      CHECK(CTR_DRBG_generate(&drbg, out, lengths[6], values[5], lengths[5]) == 1);
      CHECK(memcmp(out, values[6], lengths[6]) == 0);
      CTR_DRBG_clear(&drbg);
    }
    gate_log("Crypto gate CTR-DRBG vectors=%u checks=%u failures=%u total_failures=%u\r\n",
           i, checks-ec_checks, failures-ec_failures,failures);
  }
  return failures != 0;
}
#ifdef XC_FULL_DEVICE_GATE
int xc_boringssl_full_selftest(void (*trace)(const char *)) {
  gate_trace=trace;return run_gate();
}
#else
int main(void) { return run_gate(); }
#endif
