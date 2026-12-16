// Copyright (c) 2026-present QUIDPAY
// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "slhdsa128s.h"

#include "randombytes.h"
#include "slh-dsa/slh_dsa.h"

#include <string.h>

#define N 16

static void wipe(void *p, size_t n)
{
    volatile uint8_t *v = (volatile uint8_t *)p;
    while (n--) *v++ = 0;
}

int quidpay_slhdsa128s_keypair_from_seed(uint8_t *pk, uint8_t *sk, const uint8_t *seed, size_t seed_len)
{
    if (seed_len != QUIDPAY_SLHDSA128S_SEEDBYTES) return -1;
    if (slh_pk_sz(&slh_dsa_shake_128s) != QUIDPAY_SLHDSA128S_PUBLICKEYBYTES ||
        slh_sk_sz(&slh_dsa_shake_128s) != QUIDPAY_SLHDSA128S_SECRETKEYBYTES) {
        return -1;
    }
    /* FIPS 205 Algorithm 18: SK.seed, SK.prf, PK.seed are each n bytes. */
    return slh_keygen_internal(sk, pk, seed, seed + N, seed + 2 * N, &slh_dsa_shake_128s) == 0 ? 0 : -1;
}

int quidpay_slhdsa128s_keypair(uint8_t *pk, uint8_t *sk)
{
    uint8_t seed[QUIDPAY_SLHDSA128S_SEEDBYTES];
    int rc = -1;
    if (randombytes(seed, sizeof(seed)) == 0) {
        rc = quidpay_slhdsa128s_keypair_from_seed(pk, sk, seed, sizeof(seed));
    }
    wipe(seed, sizeof(seed));
    return rc;
}

int quidpay_slhdsa128s_sign(uint8_t *sig, size_t *sig_len, const uint8_t *m, size_t m_len, const uint8_t *sk)
{
    uint8_t addrnd[N];
    size_t len;
    *sig_len = 0;
    if (randombytes(addrnd, sizeof(addrnd)) != 0) return -1;
    len = slh_sign(sig, m, m_len, NULL, 0, sk, addrnd, &slh_dsa_shake_128s);
    wipe(addrnd, sizeof(addrnd));
    if (len != QUIDPAY_SLHDSA128S_BYTES) return -1;
    *sig_len = len;
    return 0;
}

int quidpay_slhdsa128s_verify(const uint8_t *sig, size_t sig_len, const uint8_t *m, size_t m_len, const uint8_t *pk)
{
    if (sig_len != QUIDPAY_SLHDSA128S_BYTES) return -1;
    return slh_verify(m, m_len, sig, sig_len, NULL, 0, pk, &slh_dsa_shake_128s) == 1 ? 0 : -1;
}

int quidpay_slhdsa128s_pk_from_sk(uint8_t *pk, const uint8_t *sk)
{
    uint8_t sk2[QUIDPAY_SLHDSA128S_SECRETKEYBYTES];
    uint8_t pk2[QUIDPAY_SLHDSA128S_PUBLICKEYBYTES];
    int rc;
    /* sk = SK.seed || SK.prf || PK.seed || PK.root */
    rc = slh_keygen_internal(sk2, pk2, sk, sk + N, sk + 2 * N, &slh_dsa_shake_128s);
    if (rc == 0 && memcmp(pk2 + N, sk + 3 * N, N) == 0) {
        memcpy(pk, pk2, sizeof(pk2));
    } else {
        rc = -1;
    }
    wipe(sk2, sizeof(sk2));
    return rc == 0 ? 0 : -1;
}
