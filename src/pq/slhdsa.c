// Copyright (c) 2026-present QUIDPAY
// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "slhdsa.h"

#include "randombytes.h"
#include "slh-dsa/slh_dsa.h"

#include <string.h>

/* The security parameter n in bytes is a quarter of the secret key size:
 * sk = SK.seed || SK.prf || PK.seed || PK.root, pk = PK.seed || PK.root. */
#define MAX_N 32

static void wipe(void *p, size_t n)
{
    volatile uint8_t *v = (volatile uint8_t *)p;
    while (n--) *v++ = 0;
}

static int keypair_from_seed(uint8_t *pk, uint8_t *sk, const uint8_t *seed, size_t seed_len, size_t n, const slh_param_t *prm)
{
    if (seed_len != 3 * n) return -1;
    if (slh_pk_sz(prm) != 2 * n || slh_sk_sz(prm) != 4 * n) return -1;
    /* FIPS 205 Algorithm 18: SK.seed, SK.prf, PK.seed are each n bytes. */
    return slh_keygen_internal(sk, pk, seed, seed + n, seed + 2 * n, prm) == 0 ? 0 : -1;
}

static int keypair(uint8_t *pk, uint8_t *sk, size_t n, const slh_param_t *prm)
{
    uint8_t seed[3 * MAX_N];
    int rc = -1;
    if (randombytes(seed, 3 * n) == 0) {
        rc = keypair_from_seed(pk, sk, seed, 3 * n, n, prm);
    }
    wipe(seed, sizeof(seed));
    return rc;
}

static int sign(uint8_t *sig, size_t *sig_len, const uint8_t *m, size_t m_len, const uint8_t *sk, size_t sig_bytes, size_t n, const slh_param_t *prm)
{
    uint8_t addrnd[MAX_N];
    size_t len;
    *sig_len = 0;
    if (slh_sig_sz(prm) != sig_bytes) return -1;
    if (randombytes(addrnd, n) != 0) return -1;
    len = slh_sign(sig, m, m_len, NULL, 0, sk, addrnd, prm);
    wipe(addrnd, sizeof(addrnd));
    if (len != sig_bytes) return -1;
    *sig_len = len;
    return 0;
}

static int verify(const uint8_t *sig, size_t sig_len, const uint8_t *m, size_t m_len, const uint8_t *pk, size_t sig_bytes, const slh_param_t *prm)
{
    if (sig_len != sig_bytes) return -1;
    return slh_verify(m, m_len, sig, sig_len, NULL, 0, pk, prm) == 1 ? 0 : -1;
}

static int pk_from_sk(uint8_t *pk, const uint8_t *sk, size_t n, const slh_param_t *prm)
{
    uint8_t sk2[4 * MAX_N];
    uint8_t pk2[2 * MAX_N];
    int rc;
    rc = slh_keygen_internal(sk2, pk2, sk, sk + n, sk + 2 * n, prm);
    if (rc == 0 && memcmp(pk2 + n, sk + 3 * n, n) == 0) {
        memcpy(pk, pk2, 2 * n);
    } else {
        rc = -1;
    }
    wipe(sk2, sizeof(sk2));
    return rc == 0 ? 0 : -1;
}

#define QUIDPAY_SLHDSA_DEFINE(set, SET, n) \
    int quidpay_slhdsa##set##_keypair(uint8_t *pk, uint8_t *sk) \
    { \
        return keypair(pk, sk, n, &slh_dsa_shake_##set); \
    } \
    int quidpay_slhdsa##set##_keypair_from_seed(uint8_t *pk, uint8_t *sk, const uint8_t *seed, size_t seed_len) \
    { \
        return keypair_from_seed(pk, sk, seed, seed_len, n, &slh_dsa_shake_##set); \
    } \
    int quidpay_slhdsa##set##_sign(uint8_t *sig, size_t *sig_len, const uint8_t *m, size_t m_len, const uint8_t *sk) \
    { \
        return sign(sig, sig_len, m, m_len, sk, QUIDPAY_SLHDSA##SET##_BYTES, n, &slh_dsa_shake_##set); \
    } \
    int quidpay_slhdsa##set##_verify(const uint8_t *sig, size_t sig_len, const uint8_t *m, size_t m_len, const uint8_t *pk) \
    { \
        return verify(sig, sig_len, m, m_len, pk, QUIDPAY_SLHDSA##SET##_BYTES, &slh_dsa_shake_##set); \
    } \
    int quidpay_slhdsa##set##_pk_from_sk(uint8_t *pk, const uint8_t *sk) \
    { \
        return pk_from_sk(pk, sk, n, &slh_dsa_shake_##set); \
    }

QUIDPAY_SLHDSA_DEFINE(128s, 128S, 16)
QUIDPAY_SLHDSA_DEFINE(192s, 192S, 24)
QUIDPAY_SLHDSA_DEFINE(256s, 256S, 32)
