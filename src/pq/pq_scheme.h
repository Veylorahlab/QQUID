#ifndef QUIDPAY_PQ_PQ_SCHEME_H
#define QUIDPAY_PQ_PQ_SCHEME_H

#include <consensus/params.h>

#include <array>
#include <cstddef>
#include <cstdint>

extern "C" {
#include <pq/falcon-1024/api.h>
#include <pq/falcon-512/api.h>
#include <pq/ml-dsa-44/api.h>
#include <pq/ml-dsa-65/api.h>
#include <pq/ml-dsa-87/api.h>
#include <pq/slhdsa.h>
}

namespace pq {

// Scheme ID prefixes for serialized public keys.
constexpr uint8_t kSchemePrefixFalcon512 = 0x07;
constexpr uint8_t kSchemePrefixFalcon1024 = 0x08;
constexpr uint8_t kSchemePrefixMLDSA44 = 0x09;
constexpr uint8_t kSchemePrefixMLDSA65 = 0x0A;
constexpr uint8_t kSchemePrefixMLDSA87 = 0x0B;
//! Quidpay: SLH-DSA-SHAKE-128s (FIPS 205), hash-based backup signature family.
constexpr uint8_t kSchemePrefixSLHDSA128S = 0x0C;
//! Quidpay: the larger SLH-DSA sets, NIST security categories 3 and 5. Their
//! signatures are longer than MAX_SCRIPT_ELEMENT_SIZE, so they can be spent
//! only from bech32pq (wsh512) outputs. See IsLargeSignatureScheme().
constexpr uint8_t kSchemePrefixSLHDSA192S = 0x0D;
constexpr uint8_t kSchemePrefixSLHDSA256S = 0x0E;

//! Quidpay: scheme used for new wallet keys. ML-DSA-65 (NIST FIPS 204,
//! security category 3) is the everyday default; ML-DSA-87 (category 5) and
//! SLH-DSA can be chosen per address or as the wallet's policy.
constexpr uint8_t kDefaultWalletSchemePrefix = kSchemePrefixMLDSA65;

constexpr uint8_t kSchemePrefixExperimentalMin = 0xF0;
constexpr uint8_t kSchemePrefixExperimentalMax = 0xFF;

constexpr uint8_t kFalcon512SigHeader = 0x30 + 9;
constexpr uint8_t kFalcon1024SigHeader = 0x30 + 10;

enum class SchemeId : uint8_t {
    FALCON_512 = kSchemePrefixFalcon512,
    FALCON_1024 = kSchemePrefixFalcon1024,
    MLDSA_44 = kSchemePrefixMLDSA44,
    MLDSA_65 = kSchemePrefixMLDSA65,
    MLDSA_87 = kSchemePrefixMLDSA87,
    SLHDSA_128S = kSchemePrefixSLHDSA128S,
    SLHDSA_192S = kSchemePrefixSLHDSA192S,
    SLHDSA_256S = kSchemePrefixSLHDSA256S,
};

struct SchemeInfo {
    SchemeId id;
    uint8_t prefix;
    size_t pubkey_bytes;
    size_t seckey_bytes;
    size_t sig_bytes_max; //!< PQClean output buffer size; also used for external signing estimates.
    size_t sig_bytes_sign_max; //!< Maximum returned by the local signer, without a sighash byte.
    const char* name;
};

inline constexpr SchemeInfo kFalcon512Info{
    SchemeId::FALCON_512,
    kSchemePrefixFalcon512,
    PQCLEAN_FALCON512_CLEAN_CRYPTO_PUBLICKEYBYTES,
    PQCLEAN_FALCON512_CLEAN_CRYPTO_SECRETKEYBYTES,
    PQCLEAN_FALCON512_CLEAN_CRYPTO_BYTES,
    PQCLEAN_FALCONPADDED512_CLEAN_CRYPTO_BYTES,
    "Falcon-512",
};

inline constexpr SchemeInfo kFalcon1024Info{
    SchemeId::FALCON_1024,
    kSchemePrefixFalcon1024,
    PQCLEAN_FALCON1024_CLEAN_CRYPTO_PUBLICKEYBYTES,
    PQCLEAN_FALCON1024_CLEAN_CRYPTO_SECRETKEYBYTES,
    PQCLEAN_FALCON1024_CLEAN_CRYPTO_BYTES,
    PQCLEAN_FALCONPADDED1024_CLEAN_CRYPTO_BYTES,
    "Falcon-1024",
};

inline constexpr SchemeInfo kMLDSA44Info{
    SchemeId::MLDSA_44,
    kSchemePrefixMLDSA44,
    PQCLEAN_MLDSA44_CLEAN_CRYPTO_PUBLICKEYBYTES,
    PQCLEAN_MLDSA44_CLEAN_CRYPTO_SECRETKEYBYTES,
    PQCLEAN_MLDSA44_CLEAN_CRYPTO_BYTES,
    PQCLEAN_MLDSA44_CLEAN_CRYPTO_BYTES,
    "ML-DSA-44",
};

inline constexpr SchemeInfo kMLDSA65Info{
    SchemeId::MLDSA_65,
    kSchemePrefixMLDSA65,
    PQCLEAN_MLDSA65_CLEAN_CRYPTO_PUBLICKEYBYTES,
    PQCLEAN_MLDSA65_CLEAN_CRYPTO_SECRETKEYBYTES,
    PQCLEAN_MLDSA65_CLEAN_CRYPTO_BYTES,
    PQCLEAN_MLDSA65_CLEAN_CRYPTO_BYTES,
    "ML-DSA-65",
};

inline constexpr SchemeInfo kMLDSA87Info{
    SchemeId::MLDSA_87,
    kSchemePrefixMLDSA87,
    PQCLEAN_MLDSA87_CLEAN_CRYPTO_PUBLICKEYBYTES,
    PQCLEAN_MLDSA87_CLEAN_CRYPTO_SECRETKEYBYTES,
    PQCLEAN_MLDSA87_CLEAN_CRYPTO_BYTES,
    PQCLEAN_MLDSA87_CLEAN_CRYPTO_BYTES,
    "ML-DSA-87",
};

inline constexpr SchemeInfo kSLHDSA128SInfo{
    SchemeId::SLHDSA_128S,
    kSchemePrefixSLHDSA128S,
    QUIDPAY_SLHDSA128S_PUBLICKEYBYTES,
    QUIDPAY_SLHDSA128S_SECRETKEYBYTES,
    QUIDPAY_SLHDSA128S_BYTES,
    QUIDPAY_SLHDSA128S_BYTES,
    "SLH-DSA-SHAKE-128s",
};

inline constexpr SchemeInfo kSLHDSA192SInfo{
    SchemeId::SLHDSA_192S,
    kSchemePrefixSLHDSA192S,
    QUIDPAY_SLHDSA192S_PUBLICKEYBYTES,
    QUIDPAY_SLHDSA192S_SECRETKEYBYTES,
    QUIDPAY_SLHDSA192S_BYTES,
    QUIDPAY_SLHDSA192S_BYTES,
    "SLH-DSA-SHAKE-192s",
};

inline constexpr SchemeInfo kSLHDSA256SInfo{
    SchemeId::SLHDSA_256S,
    kSchemePrefixSLHDSA256S,
    QUIDPAY_SLHDSA256S_PUBLICKEYBYTES,
    QUIDPAY_SLHDSA256S_SECRETKEYBYTES,
    QUIDPAY_SLHDSA256S_BYTES,
    QUIDPAY_SLHDSA256S_BYTES,
    "SLH-DSA-SHAKE-256s",
};

inline constexpr std::array<const SchemeInfo*, 8> kKnownSchemes{
    &kFalcon512Info,
    &kFalcon1024Info,
    &kMLDSA44Info,
    &kMLDSA65Info,
    &kMLDSA87Info,
    &kSLHDSA128SInfo,
    &kSLHDSA192SInfo,
    &kSLHDSA256SInfo,
};

constexpr bool IsSLHDSA(SchemeId id)
{
    return id == SchemeId::SLHDSA_128S || id == SchemeId::SLHDSA_192S || id == SchemeId::SLHDSA_256S;
}

/** Schemes whose signatures do not fit the general script element limit. They
 *  work only in wsh512 scripts, where the limit is raised for their signatures. */
constexpr bool IsLargeSignatureScheme(uint8_t prefix)
{
    return prefix == kSchemePrefixSLHDSA192S || prefix == kSchemePrefixSLHDSA256S;
}

constexpr size_t MaxKnownSigBytes(bool use_max_sig)
{
    size_t max_len = 0;
    for (const auto* info : kKnownSchemes) {
        const size_t sig_len = use_max_sig ? info->sig_bytes_max : info->sig_bytes_sign_max;
        if (sig_len > max_len) max_len = sig_len;
    }
    return max_len;
}

/**
 * Quidpay: largest signature among the lattice schemes, used to size dust
 * thresholds. SLH-DSA (7,856 to 29,792-byte signatures) is a backup scheme and is left
 * out so it does not raise the dust limit for every output.
 */
constexpr size_t MaxDustReferenceSigBytesInScript()
{
    size_t max_len = 0;
    for (const auto* info : kKnownSchemes) {
        if (IsSLHDSA(info->id)) continue;
        if (info->sig_bytes_max > max_len) max_len = info->sig_bytes_max;
    }
    return max_len + 1; // +1 for sighash byte
}

constexpr size_t MaxKnownSigBytesInScript(bool use_max_sig)
{
    return MaxKnownSigBytes(use_max_sig) + 1; // +1 for sighash byte
}

constexpr size_t MaxKnownPubKeyBytes()
{
    size_t max_len = 0;
    for (const auto* info : kKnownSchemes) {
        if (info->pubkey_bytes > max_len) max_len = info->pubkey_bytes;
    }
    return max_len;
}

constexpr size_t MaxKnownPubKeyBytesInScript()
{
    return MaxKnownPubKeyBytes() + 1; // +1 for scheme prefix
}

constexpr bool IsExperimentalPrefix(uint8_t prefix)
{
    return prefix >= kSchemePrefixExperimentalMin && prefix <= kSchemePrefixExperimentalMax;
}

constexpr const SchemeInfo* SchemeFromPrefix(uint8_t prefix)
{
    switch (prefix) {
    case kSchemePrefixFalcon512:
        return &kFalcon512Info;
    case kSchemePrefixFalcon1024:
        return &kFalcon1024Info;
    case kSchemePrefixMLDSA44:
        return &kMLDSA44Info;
    case kSchemePrefixMLDSA65:
        return &kMLDSA65Info;
    case kSchemePrefixMLDSA87:
        return &kMLDSA87Info;
    case kSchemePrefixSLHDSA128S:
        return &kSLHDSA128SInfo;
    case kSchemePrefixSLHDSA192S:
        return &kSLHDSA192SInfo;
    case kSchemePrefixSLHDSA256S:
        return &kSLHDSA256SInfo;
    default:
        return nullptr;
    }
}

/** Networks that set fPQStrongSchemesOnly accept ML-DSA-65, ML-DSA-87 and
 *  SLH-DSA only. Falcon-512 and ML-DSA-44 are NIST categories 1 and 2. Falcon
 *  (both sizes) signs with floating-point arithmetic, which is hard to make
 *  constant-time on every processor, so Falcon-1024 is left out as well.
 *  Unknown prefixes are not "weak": they fail signature checks as before. */
constexpr bool IsStrongSchemePrefix(uint8_t prefix)
{
    return prefix != kSchemePrefixFalcon512 && prefix != kSchemePrefixFalcon1024 &&
           prefix != kSchemePrefixMLDSA44;
}

constexpr const SchemeInfo* SchemeFromId(SchemeId id)
{
    return SchemeFromPrefix(static_cast<uint8_t>(id));
}

inline bool IsSchemeAllowedAtHeight(SchemeId id, const Consensus::Params& params, int height)
{
    if (SchemeFromId(id) == nullptr) return false;
    if (height < params.nPQRulesStartHeight) {
        return id == SchemeId::FALCON_512;
    }
    if (params.fPQStrongSchemesOnly && !IsStrongSchemePrefix(static_cast<uint8_t>(id))) return false;
    return true;
}

} // namespace pq

#endif // QUIDPAY_PQ_PQ_SCHEME_H
