// Copyright (c) 2023-present The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <bip324_pq.h>
#include <chainparams.h>
#include <pq/hybrid_kem.h>
#include <pq/pq_api.h>
#include <pq/x25519/x25519.h>
#include <span.h>
#include <test/util/setup_common.h>
#include <util/strencodings.h>

#include <array>
#include <cstddef>
#include <vector>

#include <boost/test/unit_test.hpp>

namespace {

struct BIP324PQTest : BasicTestingSetup {
    BIP324PQTest() : BasicTestingSetup{} { SelectParams(ChainType::MAIN); }
};

} // namespace

BOOST_FIXTURE_TEST_SUITE(bip324_pq_tests, BIP324PQTest)

BOOST_AUTO_TEST_CASE(kem_key_lifetime)
{
    pq::MLKEMKeypair keys;
    BOOST_CHECK(!keys.IsInitialized());
    BOOST_REQUIRE(keys.Generate());
    const auto public_key = keys.PublicKey();
    const auto secret_key = keys.SecretKey();
    const std::vector<uint8_t> saved_pk(public_key.begin(), public_key.end());
    const std::vector<uint8_t> saved_sk(secret_key.begin(), secret_key.end());
    BOOST_CHECK(std::ranges::any_of(secret_key, [](uint8_t b) { return b != 0; }));
    keys.Clear();
    BOOST_CHECK(!keys.IsInitialized());
    BOOST_CHECK(std::ranges::all_of(public_key, [](uint8_t b) { return b == 0; }));
    BOOST_CHECK(std::ranges::all_of(secret_key, [](uint8_t b) { return b == 0; }));
    keys.Clear(); // Idempotent, including destruction after explicit cleanup.
    BOOST_REQUIRE(keys.Set(saved_pk, saved_sk));
    BOOST_CHECK(keys.IsInitialized());

    std::array<uint8_t, pq::MLKEM_CIPHERTEXT_BYTES> ct{};
    std::array<uint8_t, pq::MLKEM_SHARED_SECRET_BYTES> ss{}, recovered{}, coins{};
    BOOST_REQUIRE(pq::MLKEMEncaps(keys.PublicKey(), ct, ss));
    BOOST_REQUIRE(pq::MLKEMDecaps(ct, keys.SecretKey(), recovered));
    BOOST_CHECK(ss == recovered);
    BOOST_REQUIRE(pq::MLKEMEncapsDeterministic(keys.PublicKey(), coins, ct, ss));
    BOOST_REQUIRE(pq::MLKEMDecaps(ct, keys.SecretKey(), recovered));
    BOOST_CHECK(ss == recovered);
    ct[0] ^= 1;
    // Ciphertext rejection remains implicit: success with a different shared secret.
    BOOST_REQUIRE(pq::MLKEMDecaps(ct, keys.SecretKey(), recovered));
    BOOST_CHECK(ss != recovered);

    keys.Clear();
    std::array<uint8_t, pq::MLKEM_KEYPAIR_COINS_BYTES> seed{};
    BOOST_REQUIRE(keys.GenerateDeterministic(seed));
    BOOST_CHECK(keys.IsInitialized());
    BOOST_REQUIRE(pq::MLKEMEncaps(keys.PublicKey(), ct, ss));
    BOOST_REQUIRE(pq::MLKEMDecaps(ct, keys.SecretKey(), recovered));
    BOOST_CHECK(ss == recovered);
}

BOOST_AUTO_TEST_CASE(kem_encapsulation_key_validation)
{
    std::array<uint8_t, pq::MLKEM_PUBLICKEY_BYTES> pk{};
    std::array<uint8_t, pq::MLKEM_SHARED_SECRET_BYTES> coins{}, ss{};
    std::array<uint8_t, pq::MLKEM_CIPHERTEXT_BYTES> ct{};
    const auto check = [&](std::span<const uint8_t> key, bool valid) {
        ct.fill(0xa5);
        ss.fill(0x5a);
        const auto previous_ct = ct;
        const auto previous_ss = ss;
        BOOST_CHECK_EQUAL(pq::MLKEMEncaps(key, ct, ss), valid);
        if (!valid) {
            BOOST_CHECK(ct == previous_ct);
            BOOST_CHECK(ss == previous_ss);
        }
        BOOST_CHECK_EQUAL(pq::MLKEMEncapsDeterministic(key, coins, ct, ss), valid);
        if (!valid) {
            BOOST_CHECK(ct == previous_ct);
            BOOST_CHECK(ss == previous_ss);
        }
    };
    const auto set_coefficient = [&](size_t index, uint16_t value) {
        const size_t offset = (index / 2) * 3;
        if (index % 2 == 0) {
            pk[offset] = value & 0xff;
            pk[offset + 1] = (pk[offset + 1] & 0xf0) | (value >> 8);
        } else {
            pk[offset + 1] = (pk[offset + 1] & 0x0f) | ((value & 0xf) << 4);
            pk[offset + 2] = value >> 4;
        }
    };

    check(pk, true); // Canonical encoding need not prove the key was generated.
    for (size_t index = 0; index < 512; ++index) {
        for (uint16_t value : {3328, 3329, 4095}) {
            set_coefficient(index, value);
            check(pk, value < 3329);
        }
        set_coefficient(index, 0);
    }
    // Every out-of-range encoding, in each half of a packed pair.
    for (uint16_t value = 3329; value < 4096; ++value) {
        for (size_t index : {0, 1}) {
            set_coefficient(index, value);
            check(pk, false);
            set_coefficient(index, 0);
        }
    }
    std::fill(pk.end() - 32, pk.end(), 0xff); // Public seed has no modulus restriction.
    check(pk, true);
    check(std::span{pk}.first(pk.size() - 1), false);
    std::vector<uint8_t> oversized(pk.size() + 1);
    check(oversized, false);
}

BOOST_AUTO_TEST_CASE(x25519_known_answers)
{
    // RFC 7748, section 5.2.
    const auto check = [](const char* scalar, const char* point, const char* expected) {
        std::array<uint8_t, 32> out{};
        quidpay_x25519(out.data(), ParseHex(scalar).data(), ParseHex(point).data());
        BOOST_CHECK_EQUAL(HexStr(out), expected);
    };
    check("a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4",
          "e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c",
          "c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552");
    check("4b66e9d4d1b4673c5ad22691957d6af5c11b6421e0ea01d42ca4169e7918ba0d",
          "e5210f12786811d3f4b7959d0538ae2c31dbe7106fc03c3efc4cd549c715a493",
          "95cbde9476e8907d7aade45cb4b873f88b595a68799fa152e6f8f7647aac7957");
    // One iteration of the section 5.2 loop, which starts from the base point.
    std::array<uint8_t, 32> base{9}, pub{}, out{};
    quidpay_x25519_public_key(pub.data(), base.data());
    BOOST_CHECK_EQUAL(HexStr(pub), "422c8e7a6227d7bca1350b3e2bb7279f7897b87bb6854b783c60e80311ae3079");
    quidpay_x25519(out.data(), base.data(), base.data());
    BOOST_CHECK(out == pub);
}

BOOST_AUTO_TEST_CASE(hybrid_kem)
{
    BOOST_CHECK_EQUAL(pq::HYBRID_PUBLICKEY_BYTES, pq::MLKEM_PUBLICKEY_BYTES + 32);
    BOOST_CHECK_EQUAL(pq::HYBRID_CIPHERTEXT_BYTES, pq::MLKEM_CIPHERTEXT_BYTES + 32);

    pq::HybridKeypair keys;
    BOOST_CHECK(!keys.IsInitialized());
    BOOST_REQUIRE(keys.Generate());
    std::array<uint8_t, pq::HYBRID_CIPHERTEXT_BYTES> ct{};
    std::array<uint8_t, pq::HYBRID_SHARED_SECRET_BYTES> ss{}, recovered{};
    BOOST_REQUIRE(pq::HybridEncaps(keys.PublicKey(), ct, ss));
    BOOST_REQUIRE(keys.Decaps(ct, recovered));
    BOOST_CHECK(ss == recovered);

    // A change in either half of the message gives a different secret.
    for (const size_t pos : {size_t{0}, pq::MLKEM_CIPHERTEXT_BYTES - 1, pq::MLKEM_CIPHERTEXT_BYTES, pq::HYBRID_CIPHERTEXT_BYTES - 2}) {
        auto bad{ct};
        bad[pos] ^= 1;
        BOOST_CHECK(!keys.Decaps(bad, recovered) || recovered != ss);
    }
    // The secret covers the exact bytes sent: X25519 ignores the top bit of a
    // public key, but the peers no longer agree if it was changed on the way.
    auto top_bit{ct};
    top_bit.back() ^= 0x80;
    BOOST_REQUIRE(keys.Decaps(top_bit, recovered));
    BOOST_CHECK(ss != recovered);

    // A low-order X25519 point gives an all-zero secret, and is refused on both sides.
    std::vector<uint8_t> weak_pk(keys.PublicKey().begin(), keys.PublicKey().end());
    std::fill(weak_pk.end() - 32, weak_pk.end(), 0);
    std::array<uint8_t, pq::HYBRID_CIPHERTEXT_BYTES> unused_ct{};
    BOOST_CHECK(!pq::HybridEncaps(weak_pk, unused_ct, recovered));
    auto weak_ct{ct};
    std::fill(weak_ct.end() - 32, weak_ct.end(), 0);
    BOOST_CHECK(!keys.Decaps(weak_ct, recovered));

    // Wrong sizes and an ML-KEM key that is not canonical.
    BOOST_CHECK(!pq::HybridEncaps(std::span{weak_pk}.first(weak_pk.size() - 1), unused_ct, recovered));
    BOOST_CHECK(!keys.Decaps(std::span{ct}.first(ct.size() - 1), recovered));
    std::vector<uint8_t> noncanonical(keys.PublicKey().begin(), keys.PublicKey().end());
    std::fill_n(noncanonical.begin(), 3, 0xff);
    BOOST_CHECK(!pq::HybridEncaps(noncanonical, unused_ct, recovered));

    // Same coins, same keys and secret. Other coins, others.
    std::array<uint8_t, pq::HYBRID_KEYPAIR_COINS_BYTES> key_coins{};
    std::array<uint8_t, pq::HYBRID_ENCAPS_COINS_BYTES> coins{};
    pq::HybridKeypair a, b;
    BOOST_REQUIRE(a.GenerateDeterministic(key_coins));
    BOOST_REQUIRE(b.GenerateDeterministic(key_coins));
    BOOST_CHECK(std::ranges::equal(a.PublicKey(), b.PublicKey()));
    BOOST_REQUIRE(pq::HybridEncapsDeterministic(a.PublicKey(), coins, ct, ss));
    BOOST_REQUIRE(b.Decaps(ct, recovered));
    BOOST_CHECK(ss == recovered);
    key_coins.back() ^= 1;
    BOOST_REQUIRE(b.GenerateDeterministic(key_coins));
    BOOST_CHECK(!std::ranges::equal(a.PublicKey(), b.PublicKey()));

    a.Clear();
    BOOST_CHECK(!a.IsInitialized());
    BOOST_CHECK(!a.Decaps(ct, recovered));
}

BOOST_AUTO_TEST_CASE(cipher_roundtrip)
{
    std::array<std::byte, 32> shared_secret{};
    for (size_t i = 0; i < shared_secret.size(); ++i) {
        shared_secret[i] = std::byte{static_cast<unsigned char>(i)};
    }

    BIP324PQCipher initiator;
    BIP324PQCipher responder;
    initiator.InitializeFromSharedSecret(shared_secret, true);
    responder.InitializeFromSharedSecret(shared_secret, false);

    BOOST_CHECK(initiator);
    BOOST_CHECK(responder);
    BOOST_CHECK(std::ranges::equal(initiator.GetSessionID(), responder.GetSessionID()));
    BOOST_CHECK(std::ranges::equal(initiator.GetSendGarbageTerminator(), responder.GetReceiveGarbageTerminator()));
    BOOST_CHECK(std::ranges::equal(initiator.GetReceiveGarbageTerminator(), responder.GetSendGarbageTerminator()));

    const auto aad = ParseHex<std::byte>("a1b2c3");
    const auto msg = ParseHex<std::byte>("deadbeef");

    std::vector<std::byte> ciphertext(msg.size() + BIP324PQCipher::EXPANSION);
    initiator.Encrypt(msg, aad, false, ciphertext);

    uint32_t len = responder.DecryptLength(std::span{ciphertext}.first(BIP324PQCipher::LENGTH_LEN));
    BOOST_CHECK_EQUAL(len, msg.size());

    std::vector<std::byte> decoded(len);
    bool ignore{false};
    BOOST_CHECK(responder.Decrypt(std::span{ciphertext}.subspan(BIP324PQCipher::LENGTH_LEN), aad, ignore, decoded));
    BOOST_CHECK_EQUAL_COLLECTIONS(decoded.begin(), decoded.end(), msg.begin(), msg.end());
    BOOST_CHECK(!ignore);
}

BOOST_AUTO_TEST_SUITE_END()
