// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <pq/hybrid_kem.h>

#include <crypto/sha3.h>
#include <pq/randombytes.h>
#include <pq/x25519/x25519.h>
#include <span.h>
#include <support/cleanse.h>

#include <algorithm>
#include <string_view>

namespace pq {

namespace {

static_assert(X25519_KEY_BYTES == QUIDPAY_X25519_BYTES);

constexpr std::string_view HYBRID_LABEL{"Quidpay-MLKEM1024-X25519-v1"};

/** Compute the X25519 shared secret. False when it is all zero, which happens
 *  only for a peer key of low order (RFC 7748, section 6.1). */
bool X25519Shared(std::span<uint8_t, X25519_KEY_BYTES> out, const uint8_t* secret, const uint8_t* peer)
{
    quidpay_x25519(out.data(), secret, peer);
    uint8_t acc{0};
    for (const uint8_t b : out) acc |= b;
    return acc != 0;
}

void Combine(std::span<const uint8_t> ss_mlkem, std::span<const uint8_t> ss_x25519,
             std::span<const uint8_t> ct, std::span<const uint8_t> pk, std::span<uint8_t> ss)
{
    SHA3_256 hasher;
    hasher.Write(MakeUCharSpan(HYBRID_LABEL)).Write(ss_mlkem).Write(ss_x25519).Write(ct).Write(pk).Finalize(ss);
    // The hash state held both secrets.
    memory_cleanse(&hasher, sizeof(hasher));
}

} // namespace

HybridKeypair::~HybridKeypair()
{
    Clear();
}

void HybridKeypair::Clear() noexcept
{
    m_mlkem.Clear();
    memory_cleanse(m_x25519_sk.data(), m_x25519_sk.size());
    memory_cleanse(m_pk.data(), m_pk.size());
}

bool HybridKeypair::Generate()
{
    std::array<uint8_t, HYBRID_KEYPAIR_COINS_BYTES> coins;
    const ScopedMemoryCleanse cleanse_coins{coins.data(), coins.size()};
    return randombytes(coins.data(), coins.size()) == 0 && GenerateDeterministic(coins);
}

bool HybridKeypair::GenerateDeterministic(std::span<const uint8_t> coins)
{
    if (coins.size() != HYBRID_KEYPAIR_COINS_BYTES) return false;
    if (!m_mlkem.GenerateDeterministic(coins.first(MLKEM_KEYPAIR_COINS_BYTES))) return false;
    std::ranges::copy(coins.last(X25519_KEY_BYTES), m_x25519_sk.begin());
    std::ranges::copy(m_mlkem.PublicKey(), m_pk.begin());
    quidpay_x25519_public_key(m_pk.data() + MLKEM_PUBLICKEY_BYTES, m_x25519_sk.data());
    return true;
}

bool HybridKeypair::Decaps(std::span<const uint8_t> ct, std::span<uint8_t> ss) const
{
    if (!IsInitialized() || ct.size() != HYBRID_CIPHERTEXT_BYTES || ss.size() != HYBRID_SHARED_SECRET_BYTES) return false;
    std::array<uint8_t, MLKEM_SHARED_SECRET_BYTES> ss_mlkem;
    std::array<uint8_t, X25519_KEY_BYTES> ss_x25519;
    const ScopedMemoryCleanse cleanse_mlkem{ss_mlkem.data(), ss_mlkem.size()};
    const ScopedMemoryCleanse cleanse_x25519{ss_x25519.data(), ss_x25519.size()};
    if (!MLKEMDecaps(ct.first(MLKEM_CIPHERTEXT_BYTES), m_mlkem.SecretKey(), ss_mlkem)) return false;
    if (!X25519Shared(ss_x25519, m_x25519_sk.data(), ct.data() + MLKEM_CIPHERTEXT_BYTES)) return false;
    Combine(ss_mlkem, ss_x25519, ct, m_pk, ss);
    return true;
}

bool HybridEncaps(std::span<const uint8_t> pk, std::span<uint8_t> ct, std::span<uint8_t> ss)
{
    std::array<uint8_t, HYBRID_ENCAPS_COINS_BYTES> coins;
    const ScopedMemoryCleanse cleanse_coins{coins.data(), coins.size()};
    return randombytes(coins.data(), coins.size()) == 0 && HybridEncapsDeterministic(pk, coins, ct, ss);
}

bool HybridEncapsDeterministic(std::span<const uint8_t> pk, std::span<const uint8_t> coins, std::span<uint8_t> ct, std::span<uint8_t> ss)
{
    if (pk.size() != HYBRID_PUBLICKEY_BYTES || coins.size() != HYBRID_ENCAPS_COINS_BYTES ||
        ct.size() != HYBRID_CIPHERTEXT_BYTES || ss.size() != HYBRID_SHARED_SECRET_BYTES) {
        return false;
    }
    const uint8_t* const x25519_sk{coins.data() + MLKEM_SHARED_SECRET_BYTES};
    std::array<uint8_t, MLKEM_SHARED_SECRET_BYTES> ss_mlkem;
    std::array<uint8_t, X25519_KEY_BYTES> ss_x25519;
    const ScopedMemoryCleanse cleanse_mlkem{ss_mlkem.data(), ss_mlkem.size()};
    const ScopedMemoryCleanse cleanse_x25519{ss_x25519.data(), ss_x25519.size()};
    if (!X25519Shared(ss_x25519, x25519_sk, pk.data() + MLKEM_PUBLICKEY_BYTES)) return false;
    if (!MLKEMEncapsDeterministic(pk.first(MLKEM_PUBLICKEY_BYTES), coins.first(MLKEM_SHARED_SECRET_BYTES), ct.first(MLKEM_CIPHERTEXT_BYTES), ss_mlkem)) return false;
    quidpay_x25519_public_key(ct.data() + MLKEM_CIPHERTEXT_BYTES, x25519_sk);
    Combine(ss_mlkem, ss_x25519, ct, pk, ss);
    return true;
}

} // namespace pq
