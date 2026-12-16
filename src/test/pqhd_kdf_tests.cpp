#include <pq/pqhd_kdf.h>
#include <pq/pqhd_params.h>

#include <crypto/hex_base.h>
#include <util/strencodings.h>

#include <boost/test/unit_test.hpp>

#include <array>
#include <set>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <type_traits>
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

} // namespace

BOOST_AUTO_TEST_SUITE(pqhd_kdf_tests)

BOOST_AUTO_TEST_CASE(secret_lifetime_and_moves)
{
    static_assert(!std::is_copy_constructible_v<pqhd::KeygenStreamBlock64>);
    static_assert(std::is_nothrow_move_constructible_v<pqhd::Node>);
    std::array<unsigned char, 32> bytes;
    bytes.fill(0x42);
    try {
        const ScopedMemoryCleanse guard{bytes.data(), bytes.size()};
        throw std::runtime_error("exception exit");
    } catch (const std::runtime_error&) {}
    BOOST_CHECK(std::ranges::all_of(bytes, [](auto b) { return b == 0; }));
    pqhd::Node original;
    original.node_secret.fill(0x42);
    original.chain_code.fill(0x24);
    pqhd::Node copy = original;
    pqhd::Node moved = std::move(original);
    // Node's move operation guarantees that the source is cleared.
    // NOLINTNEXTLINE(bugprone-use-after-move)
    BOOST_CHECK(std::ranges::all_of(original.node_secret, [](auto b) { return b == 0; }));
    BOOST_CHECK(std::ranges::all_of(original.chain_code, [](auto b) { return b == 0; }));
    BOOST_CHECK(copy.node_secret == moved.node_secret);
    BOOST_CHECK(copy.chain_code == moved.chain_code);
    original = std::move(moved);
    BOOST_CHECK(original.node_secret == copy.node_secret);
    // Check the same clearing guarantee after move assignment.
    // NOLINTNEXTLINE(bugprone-use-after-move)
    BOOST_CHECK(std::ranges::all_of(moved.node_secret, [](auto b) { return b == 0; }));
    original.Clear();
    BOOST_CHECK(std::ranges::all_of(original.chain_code, [](auto b) { return b == 0; }));
    BOOST_CHECK_EQUAL(copy.node_secret[0], 0x42);
    pqhd::KeygenStreamKey64 key;
    std::ranges::fill(key.MutableSpan(), 0x99);
    auto block = pqhd::DeriveKeygenStreamBlock(key.Span(), 0);
    const auto expected = HexStr(block.Span());
    auto moved_block = std::move(block);
    BOOST_CHECK_EQUAL(HexStr(moved_block.Span()), expected);
    // KeygenStreamBlock64 also guarantees that a moved-from source is cleared.
    // NOLINTNEXTLINE(bugprone-use-after-move)
    BOOST_CHECK(std::ranges::all_of(block.Span(), [](auto b) { return b == 0; }));
}

BOOST_AUTO_TEST_CASE(vectors_master_seed_0)
{
    const auto master_seed = ParseHexArray<32>("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");

    const auto seedid = pqhd::ComputeSeedID32(std::span<const uint8_t, 32>(master_seed));
    BOOST_CHECK_EQUAL(HexStr(std::span<const uint8_t, 32>(seedid)),
                      "ffdf1a895c51bf6599c3455a5dd4e4142517584c0d837f4b9b5c2a5cb4288ed3");

    const auto master = pqhd::MakeMasterNode(std::span<const uint8_t, 32>(master_seed));
    BOOST_CHECK_EQUAL(HexStr(std::span<const uint8_t, 32>(master.node_secret)),
                      "014ffd4453ed64abc9ed4e380424ebb8289b9aceedc37b4750952e5d711b66ba");
    BOOST_CHECK_EQUAL(HexStr(std::span<const uint8_t, 32>(master.chain_code)),
                      "f339fbb1e08b0995e3d029dd525b5f4f7aac93544bf9772c400af77c4687d407");
}

BOOST_AUTO_TEST_CASE(seedid_uint256_conversion_is_canonical_and_roundtrips)
{
    const auto master_seed = ParseHexArray<32>("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
    const auto seedid_be = pqhd::ComputeSeedID32(std::span<const uint8_t, 32>(master_seed));
    const auto seed_id_u256 = pqhd::SeedID32ToUint256(seedid_be);

    // Canonical SeedID32 hex and uint256 text representation must match exactly.
    BOOST_CHECK_EQUAL(seed_id_u256.ToString(), HexStr(std::span<const uint8_t, 32>(seedid_be)));

    const auto roundtrip_seedid_be = pqhd::SeedID32FromUint256(seed_id_u256);
    BOOST_CHECK(seedid_be == roundtrip_seedid_be);

    const auto computed_u256 = pqhd::ComputeSeedID32AsUint256(std::span<const uint8_t, 32>(master_seed));
    BOOST_CHECK(seed_id_u256 == computed_u256);
}

BOOST_AUTO_TEST_CASE(vectors_leaf_falcon512_receive_0)
{
    const auto master_seed = ParseHexArray<32>("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
    const auto master = pqhd::MakeMasterNode(std::span<const uint8_t, 32>(master_seed));

    constexpr uint32_t HARDENED = 0x80000000U;
    const std::array<uint32_t, 6> path{
        HARDENED | pqhd::PURPOSE_GENERIC, // purpose'
        HARDENED | pqhd::COIN_TYPE_MAIN,  // coin_type'
        HARDENED | 7U,     // scheme' (Falcon-512)
        HARDENED | 0U,     // account'
        HARDENED | 0U,     // change' (receive)
        HARDENED | 0U,     // index'
    };

    const auto leaf = pqhd::DerivePath(master, path);
    BOOST_REQUIRE(leaf);
    BOOST_CHECK_EQUAL(HexStr(std::span<const uint8_t, 32>(leaf->node_secret)),
                      "a2f5bee9642c10c5bbb89119a96f41ff467e85a548ea7e563d1d75562ccce427");
    BOOST_CHECK_EQUAL(HexStr(std::span<const uint8_t, 32>(leaf->chain_code)),
                      "cdcdbe53cfaca13d0a73a4a971dbe63993ba1b8829a092e056ced4776503dfc2");

    const auto stream_key =
        pqhd::DeriveKeygenStreamKey(std::span<const uint8_t, 32>(leaf->node_secret),
                                    std::span<const uint32_t>(path));
    BOOST_REQUIRE(stream_key);
    BOOST_CHECK_EQUAL(
        HexStr(stream_key->Span()),
        "ceaa3305cae7bd4720225e5df1dd7a141387ee9cf821473a08f7d0efd84af6b7"
        "05c18807b2b2ece2118d79c57aaa3fc501cdcaf8b8f8aae1ff74bf5256a048d0");

    const auto block0 = pqhd::DeriveKeygenStreamBlock(stream_key->Span(), /*ctr=*/0);
    BOOST_CHECK_EQUAL(
        HexStr(std::span<const uint8_t, 64>(block0)),
        "d903ddc29562f1bd871083d1563bffcf11003c4b2c48574b3a933525d3de94c5"
        "484a77dc97edd40baf6e1ae639b9506720b771f0db5b4f753009f5ebec97d3ad");

    const auto block1 = pqhd::DeriveKeygenStreamBlock(stream_key->Span(), /*ctr=*/1);
    BOOST_CHECK_EQUAL(
        HexStr(std::span<const uint8_t, 64>(block1)),
        "24eabbe031e5b40c7ee64f15f16856542b503a33189fa809e68646f6308328cd"
        "aae11a3018a1c4da6834203bc23bde4131ff18de5d0bc6e575554d8eb7ef4dbb");
}

BOOST_AUTO_TEST_CASE(vectors_leaf_mldsa65_change_5)
{
    const auto master_seed = ParseHexArray<32>("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
    const auto master = pqhd::MakeMasterNode(std::span<const uint8_t, 32>(master_seed));

    constexpr uint32_t HARDENED = 0x80000000U;
    const std::array<uint32_t, 6> path{
        HARDENED | pqhd::PURPOSE_GENERIC, // purpose'
        HARDENED | pqhd::COIN_TYPE_MAIN,  // coin_type'
        HARDENED | 10U,    // scheme' (ML-DSA-65)
        HARDENED | 2U,     // account'
        HARDENED | 1U,     // change' (change)
        HARDENED | 5U,     // index'
    };

    const auto leaf = pqhd::DerivePath(master, path);
    BOOST_REQUIRE(leaf);
    BOOST_CHECK_EQUAL(HexStr(std::span<const uint8_t, 32>(leaf->node_secret)),
                      "cf74e9389f87b4fd34b9da38faaca2d17a7d75d9e05aa3dc97669a13a0b6cd37");
    BOOST_CHECK_EQUAL(HexStr(std::span<const uint8_t, 32>(leaf->chain_code)),
                      "729227530dc96bb6b391e48b0d521a87b761d1b29752394cafac83032bc9a4ac");

    const auto stream_key =
        pqhd::DeriveKeygenStreamKey(std::span<const uint8_t, 32>(leaf->node_secret),
                                    std::span<const uint32_t>(path));
    BOOST_REQUIRE(stream_key);
    BOOST_CHECK_EQUAL(
        HexStr(stream_key->Span()),
        "4bc1d83746c98ff6272d2065c63a9e41690a89af7a64b5738acbd594edff01f5"
        "c00528255e4060085357146cd0ceb2db5eddb8a43b0deda5918c15cb582affc9");

    const auto block0 = pqhd::DeriveKeygenStreamBlock(stream_key->Span(), /*ctr=*/0);
    BOOST_CHECK_EQUAL(
        HexStr(std::span<const uint8_t, 64>(block0)),
        "6039ad6ae17dcc84d5f422a573a6a0135583de0b467ce2ef2049d0f68a7a2ab4"
        "75002bce9383a963dc9188516a8ef65937059d5d6e24ab40d9b8cdc8b76cd909");
}

BOOST_AUTO_TEST_CASE(rejects_non_hardened_inputs)
{
    const auto master_seed = ParseHexArray<32>("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
    const auto master = pqhd::MakeMasterNode(std::span<const uint8_t, 32>(master_seed));

    // A non-hardened element must fail derivation (no silent all-zero nodes).
    const std::array<uint32_t, 1> path_not_hardened{pqhd::PURPOSE_GENERIC};
    BOOST_CHECK(!pqhd::DerivePath(master, path_not_hardened));

    // Keygen stream key derivation must also reject non-hardened paths.
    constexpr uint32_t HARDENED = 0x80000000U;
    const std::array<uint32_t, 6> path_good_stream{
        HARDENED | pqhd::PURPOSE_GENERIC,
        HARDENED | pqhd::COIN_TYPE_MAIN,
        HARDENED | 7U,
        HARDENED | 0U,
        HARDENED | 0U,
        HARDENED | 0U,
    };
    const auto leaf = pqhd::DerivePath(master, path_good_stream);
    BOOST_REQUIRE(leaf);
    auto path_bad_stream = path_good_stream;
    path_bad_stream[4] = 0U; // not hardened
    BOOST_CHECK(!pqhd::DeriveKeygenStreamKey(std::span<const uint8_t, 32>(leaf->node_secret),
                                             std::span<const uint32_t>(path_bad_stream)));
}

BOOST_AUTO_TEST_CASE(validate_v1_leaf_path_rejects_wrong_shape)
{
    constexpr uint32_t HARDENED = 0x80000000U;
    const std::array<uint32_t, 6> good{
        HARDENED | pqhd::PURPOSE_GENERIC,
        HARDENED | pqhd::COIN_TYPE_MAIN,
        HARDENED | 7U,
        HARDENED | 0U,
        HARDENED | 0U,
        HARDENED | 0U,
    };
    BOOST_CHECK(pqhd::ValidateV1LeafPath(good));

    const std::array<uint32_t, 5> bad_len{
        HARDENED | pqhd::PURPOSE_GENERIC,
        HARDENED | pqhd::COIN_TYPE_MAIN,
        HARDENED | 7U,
        HARDENED | 0U,
        HARDENED | 0U,
    };
    BOOST_CHECK(!pqhd::ValidateV1LeafPath(bad_len));

    auto bad_purpose = good;
    bad_purpose[0] = HARDENED | (pqhd::PURPOSE_GENERIC + 1U);
    BOOST_CHECK(!pqhd::ValidateV1LeafPath(bad_purpose));

    auto bad_coin = good;
    bad_coin[1] = HARDENED | (pqhd::COIN_TYPE_MAIN + 1U);
    BOOST_CHECK(!pqhd::ValidateV1LeafPath(bad_coin));

    // Bitcoin's purpose numbers are not PQHD purposes.
    auto bip44_purpose = good;
    bip44_purpose[0] = HARDENED | 44U;
    BOOST_CHECK(!pqhd::ValidateV1LeafPath(bip44_purpose));

    auto bad_change = good;
    bad_change[4] = HARDENED | 2U;
    BOOST_CHECK(!pqhd::ValidateV1LeafPath(bad_change));
}

BOOST_AUTO_TEST_CASE(rejects_scheme_element_out_of_range)
{
    const auto master_seed = ParseHexArray<32>("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
    const auto master = pqhd::MakeMasterNode(std::span<const uint8_t, 32>(master_seed));

    constexpr uint32_t HARDENED = 0x80000000U;
    // Scheme id must fit into one byte (SchemeId/prefix space). Reject anything larger.
    const std::array<uint32_t, 6> path{
        HARDENED | pqhd::PURPOSE_GENERIC, // purpose'
        HARDENED | pqhd::COIN_TYPE_MAIN,  // coin_type'
        HARDENED | 0x1FFU, // scheme' (out of range)
        HARDENED | 0U,
        HARDENED | 0U,
        HARDENED | 0U,
    };
    const auto leaf = pqhd::DerivePath(master, path);
    BOOST_REQUIRE(leaf);
    BOOST_CHECK(!pqhd::DeriveKeygenStreamKey(std::span<const uint8_t, 32>(leaf->node_secret),
                                             std::span<const uint32_t>(path)));
}

BOOST_AUTO_TEST_CASE(rejects_unknown_scheme)
{
    const auto master_seed = ParseHexArray<32>("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
    const auto master = pqhd::MakeMasterNode(std::span<const uint8_t, 32>(master_seed));

    constexpr uint32_t HARDENED = 0x80000000U;
    // Any scheme id that is not recognized by the build must be rejected at the KDF layer.
    const std::array<uint32_t, 6> path{
        HARDENED | pqhd::PURPOSE_GENERIC, // purpose'
        HARDENED | pqhd::COIN_TYPE_MAIN,  // coin_type'
        HARDENED | 0x01U, // scheme' (unknown but within 1-byte range)
        HARDENED | 0U,
        HARDENED | 0U,
        HARDENED | 0U,
    };
    const auto leaf = pqhd::DerivePath(master, path);
    BOOST_REQUIRE(leaf);
    BOOST_CHECK(!pqhd::DeriveKeygenStreamKey(std::span<const uint8_t, 32>(leaf->node_secret),
                                             std::span<const uint32_t>(path)));
}

BOOST_AUTO_TEST_CASE(rejects_change_domain_outside_receive_or_change)
{
    const auto master_seed = ParseHexArray<32>("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
    const auto master = pqhd::MakeMasterNode(std::span<const uint8_t, 32>(master_seed));

    constexpr uint32_t HARDENED = 0x80000000U;
    const std::array<uint32_t, 6> path{
        HARDENED | pqhd::PURPOSE_GENERIC, // purpose'
        HARDENED | pqhd::COIN_TYPE_MAIN,  // coin_type'
        HARDENED | 7U,     // scheme' (Falcon-512)
        HARDENED | 0U,     // account'
        HARDENED | 2U,     // invalid change'
        HARDENED | 0U,     // index'
    };
    const auto leaf = pqhd::DerivePath(master, path);
    BOOST_REQUIRE(leaf);
    BOOST_CHECK(!pqhd::DeriveKeygenStreamKey(std::span<const uint8_t, 32>(leaf->node_secret),
                                             std::span<const uint32_t>(path)));
}

BOOST_AUTO_TEST_CASE(families_and_networks_derive_distinct_keys)
{
    const auto master_seed = ParseHexArray<32>("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
    const auto master = pqhd::MakeMasterNode(std::span<const uint8_t, 32>(master_seed));

    constexpr uint32_t HARDENED = 0x80000000U;
    std::set<std::vector<uint8_t>> leaves;
    size_t paths{0};
    for (const uint32_t purpose : {pqhd::PURPOSE_GENERIC, pqhd::PURPOSE_PKH, pqhd::PURPOSE_SH_WPKH,
                                   pqhd::PURPOSE_WPKH, pqhd::PURPOSE_WSH512}) {
        for (const uint32_t coin_type : {pqhd::COIN_TYPE_MAIN, pqhd::COIN_TYPE_TEST}) {
            const std::array<uint32_t, 6> path{
                HARDENED | purpose, HARDENED | coin_type, HARDENED | 7U, HARDENED | 0U, HARDENED | 0U, HARDENED | 0U,
            };
            BOOST_CHECK(pqhd::ValidateV1LeafPath(path));
            const auto leaf = pqhd::DerivePath(master, path);
            BOOST_REQUIRE(leaf);
            leaves.emplace(leaf->node_secret.begin(), leaf->node_secret.end());
            ++paths;
        }
    }
    // Same seed, scheme and index: each family and network gets its own key.
    BOOST_CHECK_EQUAL(leaves.size(), paths);
}

BOOST_AUTO_TEST_SUITE_END()
