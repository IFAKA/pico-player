/* The Pico SDK's altcp_tls_mbedtls.c is written for mbedTLS 3; with these names it fits 4.1 as it is:
   since 4.0 the library asks one place for every random number (stream.c), so its own generator is gone */
#pragma once
#include "psa/crypto.h"
#include "mbedtls/ssl.h"
#include "mbedtls/pk.h"
typedef struct { char none; } mbedtls_entropy_context, mbedtls_ctr_drbg_context;
#define mbedtls_entropy_func 0
#define mbedtls_entropy_init(e) ((void)(e))
#define mbedtls_entropy_free(e) ((void)(e))
#define mbedtls_ctr_drbg_init(c) ((void)(c))
#define mbedtls_ctr_drbg_free(c) ((void)(c))
#define mbedtls_ctr_drbg_seed(c, f, e, p, n) ((int)psa_crypto_init()) /* the first call of all, for each configuration */
/* what is offered is all that is taken: the library's own list also holds RSA-PSS, which it takes without offering it.
   picoos has the same list (link.c); here it goes where the random numbers were set, once for each configuration */
static const uint16_t tls_signs[] = {0x0603, 0x0601, 0x0503, 0x0501, 0x0403, 0x0401, 0};
#define mbedtls_ssl_conf_rng(conf, f, c) mbedtls_ssl_conf_sig_algs(conf, tls_signs)
#define mbedtls_pk_parse_key(k, d, n, p, m, f, c) mbedtls_pk_parse_key(k, d, n, p, m)
