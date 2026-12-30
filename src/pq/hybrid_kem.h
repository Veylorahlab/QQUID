// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef QUIDPAY_PQ_HYBRID_KEM_H
#define QUIDPAY_PQ_HYBRID_KEM_H

#include <pq/pq_api.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace pq {

/**
 * Hybrid key exchange for connections between nodes: ML-KEM-1024 together with
 * X25519. An attacker has to break both to read a recorded connection, so a flaw
 * found in ML-KEM (or its implementation) does not expose traffic to anyone
 * without a large quantum computer.
 *
 * Every encoding is the ML-KEM-1024 value followed by the 32-byte X25519 value:
 *   public key: ML-KEM encapsulation key || initiator X25519 public key
 *   ciphertext: ML-KEM ciphertext        || responder X25519 public key
 *
 * The 32-byte shared secret is
 *   SHA3-256(label || ss_mlkem || ss_x25519 || ciphertext || public key)
 * where every field has a fixed length. It binds the whole exchange.
 */
constexpr size_t X25519_KEY_BYTES = 32;
constexpr size_t HYBRID_PUBLICKEY_BYTES = MLKEM_PUBLICKEY_BYTES + X25519_KEY_BYTES;
constexpr size_t HYBRID_CIPHERTEXT_BYTES = MLKEM_CIPHERTEXT_BYTES + X25519_KEY_BYTES;
constexpr size_t HYBRID_SHARED_SECRET_BYTES = 32;
constexpr size_t HYBRID_KEYPAIR_COINS_BYTES = MLKEM_KEYPAIR_COINS_BYTES + X25519_KEY_BYTES;
constexpr size_t HYBRID_ENCAPS_COINS_BYTES = MLKEM_SHARED_SECRET_BYTES + X25519_KEY_BYTES;

class HybridKeypair
{
public:
    HybridKeypair() = default;
    ~HybridKeypair();
    HybridKeypair(const HybridKeypair&) = delete;
    HybridKeypair& operator=(const HybridKeypair&) = delete;

    bool Generate();
    bool GenerateDeterministic(std::span<const uint8_t> coins);

    /** Erase the keypair and return to the uninitialized state. */
    void Clear() noexcept;

    bool IsInitialized() const noexcept { return m_mlkem.IsInitialized(); }
    std::span<const uint8_t> PublicKey() const noexcept { return m_pk; }

    /** Recover the shared secret. Fails on a wrong size or a low order X25519 key.
     *  A damaged ML-KEM ciphertext gives a different secret, not a failure. */
    bool Decaps(std::span<const uint8_t> ct, std::span<uint8_t> ss) const;

private:
    MLKEMKeypair m_mlkem;
    std::array<uint8_t, X25519_KEY_BYTES> m_x25519_sk{};
    std::array<uint8_t, HYBRID_PUBLICKEY_BYTES> m_pk{};
};

/** Encapsulate to a hybrid public key. Outputs are only written on success. */
bool HybridEncaps(std::span<const uint8_t> pk, std::span<uint8_t> ct, std::span<uint8_t> ss);
bool HybridEncapsDeterministic(std::span<const uint8_t> pk, std::span<const uint8_t> coins, std::span<uint8_t> ct, std::span<uint8_t> ss);

} // namespace pq

#endif // QUIDPAY_PQ_HYBRID_KEM_H
