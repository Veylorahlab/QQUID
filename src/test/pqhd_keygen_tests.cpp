#include <pq/pq_api.h>
#include <pq/pqhd_kdf.h>
#include <pq/pqhd_params.h>

#include <crypto/hex_base.h>
#include <crypto/sha256.h>
#include <util/strencodings.h>

#include <boost/test/unit_test.hpp>

#include <array>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace {

template <size_t N>
std::array<uint8_t, N> ParseHexArray(std::string_view hex)
{
    const auto v = ParseHex<uint8_t>(hex);
    BOOST_REQUIRE_EQUAL(v.size(), N);
    std::array<uint8_t, N> out{};
    std::copy(v.begin(), v.end(), out.begin());
    return out;
}

std::string Sha256Hex(std::span<const uint8_t> data)
{
    std::array<uint8_t, 32> out{};
    CSHA256().Write(data.data(), data.size()).Finalize(out.data());
    return HexStr(std::span<const uint8_t, 32>(out));
}

constexpr uint32_t HARDENED = 0x80000000U;

bool DirectFalconDeterministicKeypair(pq::SchemeId scheme_id,
                                      std::span<const uint8_t> seed,
                                      std::vector<uint8_t>& pk_out,
                                      pq::SecureKeyBytes& sk_out)
{
    const pq::SchemeInfo* info = pq::SchemeFromId(scheme_id);
    if (!info) return false;
    pk_out.assign(info->pubkey_bytes, 0);
    sk_out.assign(info->seckey_bytes, 0);
    int rc = -1;
    switch (scheme_id) {
    case pq::SchemeId::FALCON_512:
        rc = PQCLEAN_FALCON512_CLEAN_crypto_sign_keypair_deterministic(
            pk_out.data(), sk_out.data(), seed.data(), seed.size());
        break;
    case pq::SchemeId::FALCON_1024:
        rc = PQCLEAN_FALCON1024_CLEAN_crypto_sign_keypair_deterministic(
            pk_out.data(), sk_out.data(), seed.data(), seed.size());
        break;
    default:
        return false;
    }
    return rc == 0;
}

} // namespace

BOOST_AUTO_TEST_SUITE(pqhd_keygen_tests)

BOOST_AUTO_TEST_CASE(rejects_unsupported_version)
{
    const std::array<uint8_t, 64> key_material{};
    std::vector<uint8_t> pk{1, 2, 3};
    pq::SecureKeyBytes sk{4, 5, 6};
    BOOST_CHECK(!pq::KeyGenFromSeed(/*pqhd_version=*/0, pq::SchemeId::FALCON_512, std::span<const uint8_t, 64>(key_material), pk, sk));
    BOOST_CHECK(pk.empty());
    BOOST_CHECK(sk.empty());
}

BOOST_AUTO_TEST_CASE(rejects_wrong_key_material_length)
{
    const std::array<uint8_t, 63> key_material{};
    std::vector<uint8_t> pk{1, 2, 3};
    pq::SecureKeyBytes sk{4, 5, 6};
    BOOST_CHECK(!pq::KeyGenFromSeedBytes(/*pqhd_version=*/1, pq::SchemeId::FALCON_512, key_material, pk, sk));
    BOOST_CHECK(pk.empty());
    BOOST_CHECK(sk.empty());
}

BOOST_AUTO_TEST_CASE(v1_vectors_master_seed_0_all_schemes_hashes)
{
    const auto master_seed = ParseHexArray<32>("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
    const auto master = pqhd::MakeMasterNode(std::span<const uint8_t, 32>(master_seed));

    auto run = [&](pq::SchemeId scheme_id,
                   std::array<uint32_t, 6> path,
                   std::string_view expected_pk_sha256,
                   std::string_view expected_sk_sha256) {
        const auto leaf = pqhd::DerivePath(master, path);
        BOOST_REQUIRE(leaf);
        const auto stream_key = pqhd::DeriveKeygenStreamKey(std::span<const uint8_t, 32>(leaf->node_secret),
                                                            std::span<const uint32_t>(path));
        BOOST_REQUIRE(stream_key);
        std::vector<uint8_t> pk;
        pq::SecureKeyBytes sk;
        BOOST_REQUIRE(pq::KeyGenFromSeed(/*pqhd_version=*/1, scheme_id, stream_key->Span(), pk, sk));
        BOOST_CHECK_EQUAL(Sha256Hex(pk), expected_pk_sha256);
        BOOST_CHECK_EQUAL(Sha256Hex(sk), expected_sk_sha256);
        std::vector<unsigned char> prefixed;
        BOOST_REQUIRE(pq::EncodePubKey(scheme_id, pk, prefixed));
        BOOST_CHECK(pq::IsValidPubKey(prefixed));
    };

    // purpose' and coin_type' are centralized in `src/pq/pqhd_params.h` (see `doc/design/pqhd.md`).
    run(pq::SchemeId::FALCON_512,
        {HARDENED | pqhd::PURPOSE_GENERIC, HARDENED | pqhd::COIN_TYPE_MAIN, HARDENED | 7U, HARDENED | 0U, HARDENED | 0U, HARDENED | 0U},
        "0d5473cdba3486a986de5a00839bd4497b9d22f7e4d5b8ed9e7deee48a9680a4",
        "d6c6c415e05659d194bca2e3608626efcd7f17a3980fec1bc0d4ca4f79f3afe7");

    run(pq::SchemeId::FALCON_1024,
        {HARDENED | pqhd::PURPOSE_GENERIC, HARDENED | pqhd::COIN_TYPE_MAIN, HARDENED | 8U, HARDENED | 0U, HARDENED | 0U, HARDENED | 0U},
        "e815447856eba6c2e46ee34cecb4577023e3ed4a5317c443956c318b2e355674",
        "6059cf571bb96974a450b717ed676d2a4629682f4fd7049004930ad2a5b9cd6d");

    run(pq::SchemeId::MLDSA_44,
        {HARDENED | pqhd::PURPOSE_GENERIC, HARDENED | pqhd::COIN_TYPE_MAIN, HARDENED | 9U, HARDENED | 0U, HARDENED | 0U, HARDENED | 0U},
        "eddbe43603076bd8a85de2a3978dcd2f9e1150913f85b31740718e89085ac9c3",
        "44b599e016c026abfaea234e50c33e50b3064d5be36b3c28610ddee8e075e4d6");

    run(pq::SchemeId::MLDSA_65,
        {HARDENED | pqhd::PURPOSE_GENERIC, HARDENED | pqhd::COIN_TYPE_MAIN, HARDENED | 10U, HARDENED | 2U, HARDENED | 1U, HARDENED | 5U},
        "24035188033d544537de7c242baf4160d659c2c37a8906203978bb7198ab2195",
        "d1e9a433eebd175687c0cf32970f31d8f33500f7812afb752b813a29c25d9fc3");

    run(pq::SchemeId::MLDSA_87,
        {HARDENED | pqhd::PURPOSE_GENERIC, HARDENED | pqhd::COIN_TYPE_MAIN, HARDENED | 11U, HARDENED | 0U, HARDENED | 0U, HARDENED | 0U},
        "6823c4b338e438603c032175f7928d01249c197275655917e37decc64ca06a6d",
        "55be1a1865e87eb307b23c593d67ec98eec5b65d6661053dae641c4b71760033");
}

BOOST_AUTO_TEST_CASE(v1_branch_domain_separation_receive_vs_change)
{
    const auto master_seed = ParseHexArray<32>("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
    const auto master = pqhd::MakeMasterNode(std::span<const uint8_t, 32>(master_seed));

    const auto derive_keypair = [&](const std::array<uint32_t, 6>& path) {
        const auto leaf = pqhd::DerivePath(master, path);
        BOOST_REQUIRE(leaf);
        const auto stream_key = pqhd::DeriveKeygenStreamKey(std::span<const uint8_t, 32>(leaf->node_secret),
                                                            std::span<const uint32_t>(path));
        BOOST_REQUIRE(stream_key);
        std::vector<uint8_t> pk;
        pq::SecureKeyBytes sk;
        BOOST_REQUIRE(pq::KeyGenFromSeed(/*pqhd_version=*/1, pq::SchemeId::FALCON_512, stream_key->Span(), pk, sk));
        return std::pair<std::string, std::string>{Sha256Hex(pk), Sha256Hex(sk)};
    };

    const std::array<uint32_t, 6> receive_path{
        HARDENED | pqhd::PURPOSE_GENERIC,
        HARDENED | pqhd::COIN_TYPE_MAIN,
        HARDENED | static_cast<uint32_t>(static_cast<uint8_t>(pq::SchemeId::FALCON_512)),
        HARDENED | 0U,
        HARDENED | 0U,
        HARDENED | 7U,
    };
    auto change_path = receive_path;
    change_path[4] = HARDENED | 1U;

    const auto [receive_pk_sha, receive_sk_sha] = derive_keypair(receive_path);
    const auto [change_pk_sha, change_sk_sha] = derive_keypair(change_path);

    // Branches must be domain-separated: same scheme/account/index but different change branch.
    BOOST_CHECK(receive_pk_sha != change_pk_sha);
    BOOST_CHECK(receive_sk_sha != change_sk_sha);

    // Deterministic regeneration within each branch.
    BOOST_CHECK_EQUAL(receive_pk_sha, derive_keypair(receive_path).first);
    BOOST_CHECK_EQUAL(receive_sk_sha, derive_keypair(receive_path).second);
    BOOST_CHECK_EQUAL(change_pk_sha, derive_keypair(change_path).first);
    BOOST_CHECK_EQUAL(change_sk_sha, derive_keypair(change_path).second);
}

BOOST_AUTO_TEST_CASE(deterministic_keypair_rejects_wrong_seed_length)
{
    {
        std::array<uint8_t, PQCLEAN_FALCON512_CLEAN_CRYPTO_PUBLICKEYBYTES> pk{};
        std::array<uint8_t, PQCLEAN_FALCON512_CLEAN_CRYPTO_SECRETKEYBYTES> sk{};
        std::array<uint8_t, 47> seed{};
        BOOST_CHECK_EQUAL(PQCLEAN_FALCON512_CLEAN_crypto_sign_keypair_deterministic(pk.data(), sk.data(),
                                                                                   seed.data(), seed.size()),
                          -1);
    }
    {
        std::array<uint8_t, PQCLEAN_FALCON1024_CLEAN_CRYPTO_PUBLICKEYBYTES> pk{};
        std::array<uint8_t, PQCLEAN_FALCON1024_CLEAN_CRYPTO_SECRETKEYBYTES> sk{};
        std::array<uint8_t, 49> seed{};
        BOOST_CHECK_EQUAL(PQCLEAN_FALCON1024_CLEAN_crypto_sign_keypair_deterministic(pk.data(), sk.data(),
                                                                                    seed.data(), seed.size()),
                          -1);
    }
    {
        std::array<uint8_t, PQCLEAN_MLDSA44_CLEAN_CRYPTO_PUBLICKEYBYTES> pk{};
        std::array<uint8_t, PQCLEAN_MLDSA44_CLEAN_CRYPTO_SECRETKEYBYTES> sk{};
        std::array<uint8_t, 31> seed{};
        BOOST_CHECK_EQUAL(PQCLEAN_MLDSA44_CLEAN_crypto_sign_keypair_deterministic(pk.data(), sk.data(),
                                                                                 seed.data(), seed.size()),
                          -1);
    }
    {
        std::array<uint8_t, PQCLEAN_MLDSA65_CLEAN_CRYPTO_PUBLICKEYBYTES> pk{};
        std::array<uint8_t, PQCLEAN_MLDSA65_CLEAN_CRYPTO_SECRETKEYBYTES> sk{};
        std::array<uint8_t, 33> seed{};
        BOOST_CHECK_EQUAL(PQCLEAN_MLDSA65_CLEAN_crypto_sign_keypair_deterministic(pk.data(), sk.data(),
                                                                                  seed.data(), seed.size()),
                          -1);
    }
    {
        std::array<uint8_t, PQCLEAN_MLDSA87_CLEAN_CRYPTO_PUBLICKEYBYTES> pk{};
        std::array<uint8_t, PQCLEAN_MLDSA87_CLEAN_CRYPTO_SECRETKEYBYTES> sk{};
        std::array<uint8_t, 33> seed{};
        BOOST_CHECK_EQUAL(PQCLEAN_MLDSA87_CLEAN_crypto_sign_keypair_deterministic(pk.data(), sk.data(),
                                                                                  seed.data(), seed.size()),
                          -1);
    }
}

BOOST_AUTO_TEST_CASE(deterministic_keygen_retry_uses_next_stream_block)
{
    const auto master_seed = ParseHexArray<32>("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
    const auto master = pqhd::MakeMasterNode(std::span<const uint8_t, 32>(master_seed));

    const std::array<std::pair<pq::SchemeId, std::array<uint32_t, 6>>, 2> cases{{
        {pq::SchemeId::FALCON_512, {HARDENED | pqhd::PURPOSE_GENERIC, HARDENED | pqhd::COIN_TYPE_MAIN, HARDENED | 7U, HARDENED | 0U, HARDENED | 0U, HARDENED | 0U}},
        {pq::SchemeId::FALCON_1024, {HARDENED | pqhd::PURPOSE_GENERIC, HARDENED | pqhd::COIN_TYPE_MAIN, HARDENED | 8U, HARDENED | 0U, HARDENED | 0U, HARDENED | 0U}},
    }};

    for (const auto& [scheme_id, path] : cases) {
        const auto leaf = pqhd::DerivePath(master, path);
        BOOST_REQUIRE(leaf);
        const auto stream_key = pqhd::DeriveKeygenStreamKey(std::span<const uint8_t, 32>(leaf->node_secret),
                                                            std::span<const uint32_t>(path));
        BOOST_REQUIRE(stream_key);

        const auto block0 = pqhd::DeriveKeygenStreamBlock(stream_key->Span(), /*ctr=*/0);
        const auto block1 = pqhd::DeriveKeygenStreamBlock(stream_key->Span(), /*ctr=*/1);

        std::vector<uint8_t> expected_pk0;
        pq::SecureKeyBytes expected_sk0;
        std::vector<uint8_t> expected_pk1;
        pq::SecureKeyBytes expected_sk1;
        BOOST_REQUIRE(DirectFalconDeterministicKeypair(scheme_id,
                                                       std::span<const uint8_t>(block0.data(), 48),
                                                       expected_pk0,
                                                       expected_sk0));
        BOOST_REQUIRE(DirectFalconDeterministicKeypair(scheme_id,
                                                       std::span<const uint8_t>(block1.data(), 48),
                                                       expected_pk1,
                                                       expected_sk1));

        std::vector<uint8_t> pk;
        pq::SecureKeyBytes sk;
        BOOST_REQUIRE(pq::KeyGenFromSeed(/*pqhd_version=*/1, scheme_id, stream_key->Span(), pk, sk));
        BOOST_CHECK(pk == expected_pk0);
        BOOST_CHECK(std::equal(sk.begin(), sk.end(), expected_sk0.begin(), expected_sk0.end()));

        pq::SetDeterministicKeyGenTestFailCount(1);
        std::vector<uint8_t> retry_pk;
        pq::SecureKeyBytes retry_sk;
        BOOST_REQUIRE(pq::KeyGenFromSeed(/*pqhd_version=*/1, scheme_id, stream_key->Span(), retry_pk, retry_sk));
        BOOST_CHECK_EQUAL(pq::GetDeterministicKeyGenTestFailCount(), 0);
        BOOST_CHECK(retry_pk == expected_pk1);
        BOOST_CHECK(std::equal(retry_sk.begin(), retry_sk.end(), expected_sk1.begin(), expected_sk1.end()));
        pq::SetDeterministicKeyGenTestFailCount(0);
    }
}

BOOST_AUTO_TEST_CASE(slhdsa_public_key_seed_matches_full_key)
{
    for (const auto scheme : {pq::SchemeId::SLHDSA_128S, pq::SchemeId::SLHDSA_192S, pq::SchemeId::SLHDSA_256S, pq::SchemeId::MLDSA_65}) {
        pqhd::LeafMaterialV1 material{.scheme_id = scheme, .stream_key = {}};
        for (size_t i = 0; i < 64; ++i) material.stream_key.MutableSpan()[i] = static_cast<uint8_t>(i * 7 + 3);
        const auto pk_seed{pq::SLHDSAPubKeySeedFromLeafMaterial(material)};
        if (!pq::IsSLHDSA(scheme)) {
            BOOST_CHECK(pk_seed.empty());
            continue;
        }
        std::vector<uint8_t> pk;
        pq::SecureKeyBytes sk;
        BOOST_REQUIRE(pq::KeyGenFromLeafMaterial(/*pqhd_version=*/1, material, pk, sk));
        BOOST_REQUIRE_EQUAL(pk_seed.size() * 2, pk.size());
        BOOST_CHECK_EQUAL_COLLECTIONS(pk_seed.begin(), pk_seed.end(), pk.begin(), pk.begin() + pk_seed.size());
    }
}

BOOST_AUTO_TEST_CASE(deterministic_keygen_retry_exhausts_failures)
{
    const auto master_seed = ParseHexArray<32>("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
    const auto master = pqhd::MakeMasterNode(std::span<const uint8_t, 32>(master_seed));
    const std::array<uint32_t, 6> path{
        HARDENED | pqhd::PURPOSE_GENERIC,
        HARDENED | pqhd::COIN_TYPE_MAIN,
        HARDENED | 7U,
        HARDENED | 0U,
        HARDENED | 0U,
        HARDENED | 0U,
    };

    const auto leaf = pqhd::DerivePath(master, path);
    BOOST_REQUIRE(leaf);
    const auto stream_key = pqhd::DeriveKeygenStreamKey(std::span<const uint8_t, 32>(leaf->node_secret),
                                                        std::span<const uint32_t>(path));
    BOOST_REQUIRE(stream_key);

    pq::SetDeterministicKeyGenTestFailCount(static_cast<int>(pq::kDeterministicKeyGenMaxAttempts));
    std::vector<uint8_t> pk;
    pq::SecureKeyBytes sk;
    BOOST_CHECK(!pq::KeyGenFromSeed(/*pqhd_version=*/1, pq::SchemeId::FALCON_512, stream_key->Span(), pk, sk));
    BOOST_CHECK(pk.empty());
    BOOST_CHECK(sk.empty());
    BOOST_CHECK_EQUAL(pq::GetDeterministicKeyGenTestFailCount(), 0);
    pq::SetDeterministicKeyGenTestFailCount(0);
}

BOOST_AUTO_TEST_SUITE_END()
