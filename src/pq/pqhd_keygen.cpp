#include <pq/pq_api.h>

#include <pq/pqhd_kdf.h>

#include <support/cleanse.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>

namespace pq {
namespace {

constexpr uint32_t PQHD_VERSION_V1 = 1;
constexpr size_t KEYGEN_STREAM_BLOCK_SIZE = 64;

void WipeAndResetSecret(pq::SecureKeyBytes& sk)
{
    if (sk.data() != nullptr && sk.capacity() > 0) {
        memory_cleanse(sk.data(), sk.capacity());
    }
    pq::SecureKeyBytes{}.swap(sk);
}

} // namespace

bool KeyGenFromSeed(uint32_t pqhd_version,
                    SchemeId scheme_id,
                    std::span<const uint8_t, 64> key_material,
                    std::vector<uint8_t>& pk_out,
                    SecureKeyBytes& sk_out)
{
    pk_out.clear();
    WipeAndResetSecret(sk_out);

    if (pqhd_version != PQHD_VERSION_V1) {
        return false;
    }

    const SchemeInfo* info = SchemeFromId(scheme_id);
    if (!info) {
        return false;
    }

    std::vector<uint8_t> pk_local(info->pubkey_bytes);
    SecureKeyBytes sk_local(info->seckey_bytes);

    size_t seed_len{0};
    switch (scheme_id) {
    case SchemeId::FALCON_512:
    case SchemeId::FALCON_1024:
        seed_len = 48;
        break;
    case SchemeId::MLDSA_44:
    case SchemeId::MLDSA_65:
    case SchemeId::MLDSA_87:
        seed_len = 32;
        break;
    case SchemeId::SLHDSA_128S:
        seed_len = QUIDPAY_SLHDSA128S_SEEDBYTES; // 48
        break;
    case SchemeId::SLHDSA_192S:
        seed_len = QUIDPAY_SLHDSA192S_SEEDBYTES; // 72
        break;
    case SchemeId::SLHDSA_256S:
        seed_len = QUIDPAY_SLHDSA256S_SEEDBYTES; // 96
        break;
    default:
        memory_cleanse(sk_local.data(), sk_local.size());
        return false;
    }

    // Deterministic keypair generation can fail if the internal encoding does not fit in the
    // fixed-size secret key buffers (rare). To make PQHD key generation total and stable,
    // retry deterministically with subsequent stream blocks.
    //
    // This does not change outputs for inputs that already succeeded on the first try.
    int rc = -1;
    for (uint32_t ctr = 0; ctr < kDeterministicKeyGenMaxAttempts; ++ctr) {
        // Seed is the first seed_len bytes of the stream. An attempt uses one
        // 64-byte stream block, or two for the schemes with a longer seed.
        std::array<uint8_t, 2 * KEYGEN_STREAM_BLOCK_SIZE> seed{};
        const ScopedMemoryCleanse cleanse_seed{seed.data(), seed.size()};
        assert(seed_len <= seed.size());
        const uint32_t blocks{seed_len > KEYGEN_STREAM_BLOCK_SIZE ? 2U : 1U};
        for (uint32_t i = 0; i < blocks; ++i) {
            pqhd::KeygenStreamBlock64 block = pqhd::DeriveKeygenStreamBlock(key_material, ctr * blocks + i);
            std::copy(block.begin(), block.end(), seed.begin() + i * KEYGEN_STREAM_BLOCK_SIZE);
            memory_cleanse(block.data(), block.size());
        }
        const uint8_t* const seed_ptr{seed.data()};

        if (ConsumeDeterministicKeyGenTestFail()) {
            rc = -1;
        } else {
            switch (scheme_id) {
            case SchemeId::FALCON_512:
                rc = PQCLEAN_FALCON512_CLEAN_crypto_sign_keypair_deterministic(
                    pk_local.data(), sk_local.data(), seed_ptr, seed_len);
                break;
            case SchemeId::FALCON_1024:
                rc = PQCLEAN_FALCON1024_CLEAN_crypto_sign_keypair_deterministic(
                    pk_local.data(), sk_local.data(), seed_ptr, seed_len);
                break;
            case SchemeId::MLDSA_44:
                rc = PQCLEAN_MLDSA44_CLEAN_crypto_sign_keypair_deterministic(
                    pk_local.data(), sk_local.data(), seed_ptr, seed_len);
                break;
            case SchemeId::MLDSA_65:
                rc = PQCLEAN_MLDSA65_CLEAN_crypto_sign_keypair_deterministic(
                    pk_local.data(), sk_local.data(), seed_ptr, seed_len);
                break;
            case SchemeId::MLDSA_87:
                rc = PQCLEAN_MLDSA87_CLEAN_crypto_sign_keypair_deterministic(
                    pk_local.data(), sk_local.data(), seed_ptr, seed_len);
                break;
            case SchemeId::SLHDSA_128S:
                rc = quidpay_slhdsa128s_keypair_from_seed(
                    pk_local.data(), sk_local.data(), seed_ptr, seed_len);
                break;
            case SchemeId::SLHDSA_192S:
                rc = quidpay_slhdsa192s_keypair_from_seed(
                    pk_local.data(), sk_local.data(), seed_ptr, seed_len);
                break;
            case SchemeId::SLHDSA_256S:
                rc = quidpay_slhdsa256s_keypair_from_seed(
                    pk_local.data(), sk_local.data(), seed_ptr, seed_len);
                break;
            default:
                rc = -1;
                break;
            }
        }

        if (rc == 0) break;
    }
    if (rc != 0) {
        memory_cleanse(sk_local.data(), sk_local.size());
        return false;
    }

    pk_out = std::move(pk_local);
    sk_out = std::move(sk_local);
    return true;
}

bool KeyGenFromSeedBytes(uint32_t pqhd_version,
                         SchemeId scheme_id,
                         std::span<const uint8_t> key_material,
                         std::vector<uint8_t>& pk_out,
                         SecureKeyBytes& sk_out)
{
    pk_out.clear();
    WipeAndResetSecret(sk_out);
    if (key_material.size() != 64) {
        return false;
    }
    return KeyGenFromSeed(pqhd_version,
                          scheme_id,
                          std::span<const uint8_t, 64>(key_material.data(), 64),
                          pk_out,
                          sk_out);
}

bool KeyGenFromLeafMaterial(uint32_t pqhd_version,
                            const pqhd::LeafMaterialV1& leaf_material,
                            std::vector<uint8_t>& pk_out,
                            SecureKeyBytes& sk_out)
{
    return KeyGenFromSeed(pqhd_version,
                          leaf_material.scheme_id,
                          leaf_material.stream_key.Span(),
                          pk_out,
                          sk_out);
}

std::vector<uint8_t> SLHDSAPubKeySeedFromLeafMaterial(const pqhd::LeafMaterialV1& leaf_material)
{
    if (!IsSLHDSA(leaf_material.scheme_id)) return {};
    // The keypair seed is SK.seed || SK.prf || PK.seed, n bytes each, and the
    // public key is PK.seed || PK.root. SLH-DSA key generation never needs a
    // second attempt, so the seed is at the start of the stream.
    const size_t n{SchemeFromId(leaf_material.scheme_id)->pubkey_bytes / 2};
    std::vector<uint8_t> out;
    out.reserve(n);
    for (uint32_t block_index = 0; out.size() < n; ++block_index) {
        const pqhd::KeygenStreamBlock64 block{pqhd::DeriveKeygenStreamBlock(leaf_material.stream_key.Span(), block_index)};
        for (size_t i = 0; i < KEYGEN_STREAM_BLOCK_SIZE; ++i) {
            const size_t pos{block_index * KEYGEN_STREAM_BLOCK_SIZE + i};
            if (pos >= 2 * n && pos < 3 * n) out.push_back(block.Span()[i]);
        }
    }
    return out;
}

} // namespace pq
