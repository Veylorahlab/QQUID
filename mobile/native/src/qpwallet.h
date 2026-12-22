// Copyright (c) 2026-present The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

#ifndef QUIDPAY_MOBILE_QPWALLET_H
#define QUIDPAY_MOBILE_QPWALLET_H

/**
 * C interface for the Quidpay mobile wallet.
 *
 * Every function here is a thin call into the node's own code in src/pq
 * (PQHD key derivation, deterministic key generation, signing, verification).
 * The mobile app does not carry a second implementation of any of it.
 *
 * All functions return 1 on success and 0 on failure. Buffers that receive
 * secret data are the caller's to wipe with qpw_wipe().
 */

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32)
#define QPW_EXPORT __declspec(dllexport)
#else
#define QPW_EXPORT __attribute__((visibility("default"))) __attribute__((used))
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** Sizes for a scheme prefix byte (0x0B = ML-DSA-87, 0x0A = ML-DSA-65, 0x0C = SLH-DSA-SHAKE-128s, ...).
 *  pubkey_len includes the leading scheme prefix byte. sig_max excludes the sighash byte. */
QPW_EXPORT int qpw_scheme_sizes(uint8_t scheme_prefix, size_t* pubkey_len, size_t* seckey_len, size_t* sig_max);

/** SeedID32 of a 32-byte PQHD master seed, in canonical (display) byte order. */
QPW_EXPORT int qpw_seed_id(const uint8_t seed32[32], uint8_t seed_id_out[32]);

/**
 * Derive the key pair at a PQHD v1 leaf path of six hardened elements:
 * purpose, coin type, scheme, account, change, index (bit 31 set on each).
 * pubkey_out receives prefix || public key. Buffers must be at least the sizes
 * reported by qpw_scheme_sizes() for the scheme in path[2].
 */
QPW_EXPORT int qpw_derive_keypair(const uint8_t seed32[32], const uint32_t path[6],
                                  uint8_t* pubkey_out, size_t pubkey_cap, size_t* pubkey_len,
                                  uint8_t* seckey_out, size_t seckey_cap, size_t* seckey_len);

/** Sign a 64-byte witness v1 signature hash. sig_out receives the bare signature (no sighash byte). */
QPW_EXPORT int qpw_sign64(uint8_t scheme_prefix, const uint8_t* seckey, size_t seckey_len,
                          const uint8_t msg64[64], uint8_t* sig_out, size_t sig_cap, size_t* sig_len);

/** Verify a bare signature over a 64-byte hash with a prefixed public key, using the strict rules. */
QPW_EXPORT int qpw_verify64(const uint8_t* pubkey, size_t pubkey_len, const uint8_t msg64[64],
                            const uint8_t* sig, size_t sig_len);

/** Overwrite a buffer in a way the compiler will not remove. */
QPW_EXPORT void qpw_wipe(void* ptr, size_t len);

#ifdef __cplusplus
}
#endif

#endif // QUIDPAY_MOBILE_QPWALLET_H
