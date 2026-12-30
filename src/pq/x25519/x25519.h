// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_PQ_X25519_X25519_H
#define BITCOIN_PQ_X25519_X25519_H

#include <stdint.h>

/* X25519 (RFC 7748). Used only as the classical half of the hybrid key exchange
 * between nodes (see hybrid_kem.h), never for coins or addresses.
 *
 * The code runs in constant time. An all-zero shared secret (from a peer key of
 * low order) is returned as is: the caller must refuse it. */
#define QUIDPAY_X25519_BYTES 32

#ifdef __cplusplus
extern "C" {
#endif

void quidpay_x25519(uint8_t raw_shared_secret[32], const uint8_t your_secret_key[32], const uint8_t their_public_key[32]);
void quidpay_x25519_public_key(uint8_t public_key[32], const uint8_t secret_key[32]);

#ifdef __cplusplus
}
#endif

#endif // BITCOIN_PQ_X25519_X25519_H
