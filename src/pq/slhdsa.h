// Copyright (c) 2026-present QUIDPAY
// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_PQ_SLHDSA_H
#define BITCOIN_PQ_SLHDSA_H

#include <stddef.h>
#include <stdint.h>

/* SLH-DSA-SHAKE-128s, -192s and -256s (NIST FIPS 205, security categories 1, 3
 * and 5), pure mode, empty context string.
 * Hash-based: security rests only on SHAKE256, not on lattice problems. */
#define QUIDPAY_SLHDSA128S_PUBLICKEYBYTES 32
#define QUIDPAY_SLHDSA128S_SECRETKEYBYTES 64
#define QUIDPAY_SLHDSA128S_BYTES 7856
#define QUIDPAY_SLHDSA128S_SEEDBYTES 48 /* SK.seed || SK.prf || PK.seed */

#define QUIDPAY_SLHDSA192S_PUBLICKEYBYTES 48
#define QUIDPAY_SLHDSA192S_SECRETKEYBYTES 96
#define QUIDPAY_SLHDSA192S_BYTES 16224
#define QUIDPAY_SLHDSA192S_SEEDBYTES 72

#define QUIDPAY_SLHDSA256S_PUBLICKEYBYTES 64
#define QUIDPAY_SLHDSA256S_SECRETKEYBYTES 128
#define QUIDPAY_SLHDSA256S_BYTES 29792
#define QUIDPAY_SLHDSA256S_SEEDBYTES 96

#ifdef __cplusplus
extern "C" {
#endif

/* All functions return 0 on success, non-zero on failure.
 *
 * sign: hedged signing; fresh randomness is mixed in (FIPS 205 addrnd).
 * pk_from_sk: recompute the public key held inside an encoded secret key, and
 * check that the secret key's PK.root matches a fresh derivation. */
#define QUIDPAY_SLHDSA_DECLARE(set) \
    int quidpay_slhdsa##set##_keypair(uint8_t *pk, uint8_t *sk); \
    int quidpay_slhdsa##set##_keypair_from_seed(uint8_t *pk, uint8_t *sk, const uint8_t *seed, size_t seed_len); \
    int quidpay_slhdsa##set##_sign(uint8_t *sig, size_t *sig_len, const uint8_t *m, size_t m_len, const uint8_t *sk); \
    int quidpay_slhdsa##set##_verify(const uint8_t *sig, size_t sig_len, const uint8_t *m, size_t m_len, const uint8_t *pk); \
    int quidpay_slhdsa##set##_pk_from_sk(uint8_t *pk, const uint8_t *sk)

QUIDPAY_SLHDSA_DECLARE(128s);
QUIDPAY_SLHDSA_DECLARE(192s);
QUIDPAY_SLHDSA_DECLARE(256s);

#undef QUIDPAY_SLHDSA_DECLARE

#ifdef __cplusplus
}
#endif

#endif // BITCOIN_PQ_SLHDSA_H
