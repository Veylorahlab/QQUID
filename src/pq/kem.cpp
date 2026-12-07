#include <pq/pq_api.h>

#include <support/cleanse.h>

namespace pq {

namespace {

bool IsValidEncapsulationKey(std::span<const uint8_t> pk)
{
    if (pk.size() != MLKEM_PUBLICKEY_BYTES) return false;

    // FIPS 203, section 7.2: the first 1536 bytes encode 1024 coefficients
    // (ML-KEM-1024, k=4), two per three bytes. The final 32-byte public seed
    // is unrestricted.
    constexpr size_t ENCODED_COEFFICIENT_BYTES{1536};
    static_assert(ENCODED_COEFFICIENT_BYTES + 32 == MLKEM_PUBLICKEY_BYTES);
    for (size_t i = 0; i < ENCODED_COEFFICIENT_BYTES; i += 3) {
        const uint16_t a = pk[i] | ((pk[i + 1] & 0x0f) << 8);
        const uint16_t b = (pk[i + 1] >> 4) | (pk[i + 2] << 4);
        if (a >= 3329 || b >= 3329) return false;
    }
    return true;
}

} // namespace

MLKEMKeypair::~MLKEMKeypair()
{
    Clear();
}

void MLKEMKeypair::Clear() noexcept
{
    memory_cleanse(m_pk.data(), m_pk.size());
    memory_cleanse(m_sk.data(), m_sk.size());
    m_initialized = false;
}

bool MLKEMKeypair::Generate()
{
    if (PQCLEAN_MLKEM1024_CLEAN_crypto_kem_keypair(m_pk.data(), m_sk.data()) != 0) {
        return false;
    }
    m_initialized = true;
    return true;
}

bool MLKEMKeypair::GenerateDeterministic(std::span<const uint8_t> coins)
{
    if (coins.size() != MLKEM_KEYPAIR_COINS_BYTES) {
        return false;
    }
    if (PQCLEAN_MLKEM1024_CLEAN_crypto_kem_keypair_derand(m_pk.data(), m_sk.data(), coins.data()) != 0) {
        return false;
    }
    m_initialized = true;
    return true;
}

bool MLKEMKeypair::Set(std::span<const uint8_t> pk, std::span<const uint8_t> sk)
{
    if (pk.size() != m_pk.size() || sk.size() != m_sk.size()) {
        return false;
    }
    std::copy(pk.begin(), pk.end(), m_pk.begin());
    std::copy(sk.begin(), sk.end(), m_sk.begin());
    m_initialized = true;
    return true;
}

bool MLKEMEncaps(std::span<const uint8_t> pk,
                    std::span<uint8_t> ct,
                    std::span<uint8_t> ss)
{
    if (!IsValidEncapsulationKey(pk) ||
        ct.size() != MLKEM_CIPHERTEXT_BYTES ||
        ss.size() != MLKEM_SHARED_SECRET_BYTES) {
        return false;
    }
    return PQCLEAN_MLKEM1024_CLEAN_crypto_kem_enc(ct.data(), ss.data(), pk.data()) == 0;
}

bool MLKEMEncapsDeterministic(std::span<const uint8_t> pk,
                                 std::span<const uint8_t> coins,
                                 std::span<uint8_t> ct,
                                 std::span<uint8_t> ss)
{
    if (!IsValidEncapsulationKey(pk) ||
        coins.size() != MLKEM_SHARED_SECRET_BYTES ||
        ct.size() != MLKEM_CIPHERTEXT_BYTES ||
        ss.size() != MLKEM_SHARED_SECRET_BYTES) {
        return false;
    }
    return PQCLEAN_MLKEM1024_CLEAN_crypto_kem_enc_derand(ct.data(), ss.data(), pk.data(), coins.data()) == 0;
}

bool MLKEMDecaps(std::span<const uint8_t> ct,
                    std::span<const uint8_t> sk,
                    std::span<uint8_t> ss)
{
    if (ct.size() != MLKEM_CIPHERTEXT_BYTES ||
        sk.size() != MLKEM_SECRETKEY_BYTES ||
        ss.size() != MLKEM_SHARED_SECRET_BYTES) {
        return false;
    }
    return PQCLEAN_MLKEM1024_CLEAN_crypto_kem_dec(ss.data(), ct.data(), sk.data()) == 0;
}

} // namespace pq
