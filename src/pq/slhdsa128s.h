// Copyright (c) 2026-present QUIDPAY
// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_PQ_SLHDSA128S_H
#define BITCOIN_PQ_SLHDSA128S_H

#include <stddef.h>
#include <stdint.h>

/* SLH-DSA-SHAKE-128s (NIST FIPS 205), pure mode, empty context string.
 * Hash-based: security rests only on SHAKE256, not on lattice problems. */
#define QUIDPAY_SLHDSA128S_PUBLICKEYBYTES 32
#define QUIDPAY_SLHDSA128S_SECRETKEYBYTES 64
#define QUIDPAY_SLHDSA128S_BYTES 7856
#define QUIDPAY_SLHDSA128S_SEEDBYTES 48 /* SK.seed || SK.prf || PK.seed */

#ifdef __cplusplus
extern "C" {
#endif

/* All functions return 0 on success, non-zero on failure. */
int quidpay_slhdsa128s_keypair(uint8_t *pk, uint8_t *sk);
int quidpay_slhdsa128s_keypair_from_seed(uint8_t *pk, uint8_t *sk, const uint8_t *seed, size_t seed_len);
/* Hedged signing: fresh 16-byte randomness is mixed in (FIPS 205 addrnd). */
int quidpay_slhdsa128s_sign(uint8_t *sig, size_t *sig_len, const uint8_t *m, size_t m_len, const uint8_t *sk);
int quidpay_slhdsa128s_verify(const uint8_t *sig, size_t sig_len, const uint8_t *m, size_t m_len, const uint8_t *pk);
/* Recompute the public key held inside an encoded secret key, and check that
 * the secret key's PK.root matches a fresh derivation. */
int quidpay_slhdsa128s_pk_from_sk(uint8_t *pk, const uint8_t *sk);

#ifdef __cplusplus
}
#endif

#endif // BITCOIN_PQ_SLHDSA128S_H
