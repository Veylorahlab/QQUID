// Copyright (c) 2026-present QUIDPAY
// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <crypto/sha256.h>
#include <pq/pq_api.h>
#include <pq/pq_scheme.h>
#include <pq/slhdsa128s.h>
#include <util/strencodings.h>

extern "C" {
#include <pq/slh-dsa/slh_dsa.h>
}

#include <test/util/setup_common.h>

#include <boost/test/unit_test.hpp>

#include <array>
#include <vector>

BOOST_FIXTURE_TEST_SUITE(slhdsa_tests, BasicTestingSetup)

namespace {
std::array<uint8_t, 48> CountingSeed()
{
    std::array<uint8_t, 48> seed{};
    for (size_t i = 0; i < seed.size(); ++i) seed[i] = static_cast<uint8_t>(i);
    return seed;
}
} // namespace

// Known-answer test against the FIPS 205 Python reference (fips205.py, shipped
// with slhdsa-c's test suite): SK.seed || SK.prf || PK.seed = 00 01 .. 2f.
BOOST_AUTO_TEST_CASE(slhdsa128s_keygen_kat)
{
    const auto seed{CountingSeed()};
    std::array<uint8_t, QUIDPAY_SLHDSA128S_PUBLICKEYBYTES> pk{};
    std::array<uint8_t, QUIDPAY_SLHDSA128S_SECRETKEYBYTES> sk{};
    BOOST_REQUIRE_EQUAL(quidpay_slhdsa128s_keypair_from_seed(pk.data(), sk.data(), seed.data(), seed.size()), 0);
    BOOST_CHECK_EQUAL(HexStr(pk), "202122232425262728292a2b2c2d2e2f89fd81fdbb5b94129b14761bdc6bf682");
    BOOST_CHECK_EQUAL(HexStr(sk), "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f"
                                  "202122232425262728292a2b2c2d2e2f89fd81fdbb5b94129b14761bdc6bf682");

    // Deterministic (addrnd = PK.seed) pure signature over 32 bytes of 0x51.
    const std::vector<uint8_t> msg(32, 0x51);
    std::vector<uint8_t> sig(QUIDPAY_SLHDSA128S_BYTES);
    BOOST_REQUIRE_EQUAL(slh_sign(sig.data(), msg.data(), msg.size(), nullptr, 0, sk.data(), nullptr, &slh_dsa_shake_128s), size_t{QUIDPAY_SLHDSA128S_BYTES});
    std::array<uint8_t, 32> digest{};
    CSHA256().Write(sig.data(), sig.size()).Finalize(digest.data());
    BOOST_CHECK_EQUAL(HexStr(digest), "50eebdec63c389a69ff457d2cdc369ff3556c38447180fc973d7d97236e15a2d");
    BOOST_CHECK_EQUAL(quidpay_slhdsa128s_verify(sig.data(), sig.size(), msg.data(), msg.size(), pk.data()), 0);
}

BOOST_AUTO_TEST_CASE(slhdsa128s_sign_verify_and_reject)
{
    const auto& info{pq::kSLHDSA128SInfo};
    BOOST_CHECK_EQUAL(info.prefix, 0x0C);
    BOOST_CHECK_EQUAL(info.sig_bytes_max, 7856U);
    BOOST_CHECK(pq::SchemeFromPrefix(0x0C) == &info);

    std::vector<uint8_t> pk(info.pubkey_bytes);
    std::vector<uint8_t> sk(info.seckey_bytes);
    BOOST_REQUIRE(pq::GenerateKeyPair(info, pk, sk));

    std::vector<uint8_t> pk2(info.pubkey_bytes);
    BOOST_CHECK(pq::ComputePublicKeyFromSecret(info, sk, pk2));
    BOOST_CHECK(pk == pk2);

    const std::vector<uint8_t> msg32(32, 0xab);
    const std::vector<uint8_t> msg64(64, 0xcd);
    std::vector<uint8_t> sig;
    BOOST_REQUIRE(pq::Sign(info, msg32, sk, sig, /*legacy_mode=*/false));
    BOOST_CHECK_EQUAL(sig.size(), info.sig_bytes_max);
    BOOST_CHECK(pq::Verify(info, msg32, sig, pk, false));

    // Hedged signing: two signatures over the same message differ, both verify.
    std::vector<uint8_t> sig_b;
    BOOST_REQUIRE(pq::Sign(info, msg32, sk, sig_b, false));
    BOOST_CHECK(sig != sig_b);
    BOOST_CHECK(pq::Verify(info, msg32, sig_b, pk, false));

    // Wrong message, flipped bit, truncated signature, wrong key all fail.
    std::vector<uint8_t> other_msg(msg32);
    other_msg[0] ^= 1;
    BOOST_CHECK(!pq::Verify(info, other_msg, sig, pk, false));
    for (const size_t pos : {size_t{0}, size_t{100}, sig.size() - 1}) {
        auto bad{sig};
        bad[pos] ^= 0x01;
        BOOST_CHECK(!pq::Verify(info, msg32, bad, pk, false));
    }
    BOOST_CHECK(!pq::Verify(info, msg32, std::span{sig}.first(sig.size() - 1), pk, false));
    std::vector<uint8_t> pk_other(info.pubkey_bytes), sk_other(info.seckey_bytes);
    BOOST_REQUIRE(pq::GenerateKeyPair(info, pk_other, sk_other));
    BOOST_CHECK(!pq::Verify(info, msg32, sig, pk_other, false));

    // 64-byte message path (used with SHA-512 sighashes).
    std::vector<uint8_t> sig64;
    BOOST_REQUIRE(pq::Sign64(info, msg64, sk, sig64, false));
    BOOST_CHECK(pq::Verify64(info, msg64, sig64, pk, false));
    BOOST_CHECK(!pq::Verify(info, msg32, sig64, pk, false));

    // A secret key whose embedded PK.root does not match is rejected.
    auto bad_sk{sk};
    bad_sk[63] ^= 0x01;
    BOOST_CHECK(!pq::ComputePublicKeyFromSecret(info, bad_sk, pk2));
}

BOOST_AUTO_TEST_CASE(slhdsa128s_pqhd_deterministic)
{
    std::array<uint8_t, 64> material{};
    for (size_t i = 0; i < material.size(); ++i) material[i] = static_cast<uint8_t>(0xa0 ^ i);
    std::vector<uint8_t> pk_a, pk_b;
    pq::SecureKeyBytes sk_a, sk_b;
    BOOST_REQUIRE(pq::KeyGenFromSeed(1, pq::SchemeId::SLHDSA_128S, material, pk_a, sk_a));
    BOOST_REQUIRE(pq::KeyGenFromSeed(1, pq::SchemeId::SLHDSA_128S, material, pk_b, sk_b));
    BOOST_CHECK(pk_a == pk_b);
    BOOST_CHECK(std::equal(sk_a.begin(), sk_a.end(), sk_b.begin(), sk_b.end()));
    material[0] ^= 1;
    BOOST_REQUIRE(pq::KeyGenFromSeed(1, pq::SchemeId::SLHDSA_128S, material, pk_b, sk_b));
    BOOST_CHECK(pk_a != pk_b);
}

BOOST_AUTO_TEST_SUITE_END()
