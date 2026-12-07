// Copyright (c) 2026-present The QQuid developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <addresstype.h>
#include <primitives/transaction.h>
#include <test/util/setup_common.h>
#include <wallet/stealth.h>

#include <boost/test/unit_test.hpp>

#include <array>

namespace wallet {
BOOST_FIXTURE_TEST_SUITE(stealth_tests, BasicTestingSetup)

static std::array<uint8_t, 32> Seed(uint8_t fill)
{
    std::array<uint8_t, 32> s{};
    s.fill(fill);
    return s;
}

BOOST_AUTO_TEST_CASE(stealth_address_roundtrip_and_determinism)
{
    stealth::StealthKeys a, b, c;
    BOOST_REQUIRE(stealth::DeriveKeys(Seed(1), 0, a));
    BOOST_REQUIRE(stealth::DeriveKeys(Seed(1), 0, b));
    BOOST_REQUIRE(stealth::DeriveKeys(Seed(1), 1, c));
    BOOST_CHECK(a.address.ek == b.address.ek);
    BOOST_CHECK(a.address.spend_pubkey == b.address.spend_pubkey);
    BOOST_CHECK(a.address.ek != c.address.ek);
    BOOST_CHECK_EQUAL(a.address.spend_pubkey.size(), stealth::SPEND_PUBKEY_BYTES);
    BOOST_CHECK_EQUAL(a.address.spend_pubkey[0], 0x0C); // SLH-DSA spend key

    const std::string enc{stealth::EncodeAddress(a.address, ChainType::MAIN)};
    BOOST_CHECK(enc.starts_with("qqs1"));
    const auto dec{stealth::DecodeAddress(enc, ChainType::MAIN)};
    BOOST_REQUIRE(dec);
    BOOST_CHECK(dec->ek == a.address.ek);
    BOOST_CHECK(dec->spend_pubkey == a.address.spend_pubkey);
    // Wrong network, corrupted checksum.
    BOOST_CHECK(!stealth::DecodeAddress(enc, ChainType::TESTNET));
    std::string bad{enc};
    bad[50] = bad[50] == 'q' ? 'p' : 'q';
    BOOST_CHECK(!stealth::DecodeAddress(bad, ChainType::MAIN));
}

BOOST_AUTO_TEST_CASE(stealth_payment_found_only_by_recipient)
{
    stealth::StealthKeys bob, eve;
    BOOST_REQUIRE(stealth::DeriveKeys(Seed(2), 0, bob));
    BOOST_REQUIRE(stealth::DeriveKeys(Seed(3), 0, eve));

    std::array<uint8_t, 32> coins1{}, coins2{};
    coins1.fill(0x11);
    coins2.fill(0x22);
    const auto p1{stealth::MakePaymentDeterministic(bob.address, coins1)};
    const auto p2{stealth::MakePaymentDeterministic(bob.address, coins2)};
    BOOST_REQUIRE(p1 && p2);
    // Two payments to the same address use unrelated output scripts.
    BOOST_CHECK(p1->output_script != p2->output_script);
    BOOST_CHECK(stealth::ParseAnnouncement(p1->announce_script));

    CMutableTransaction mtx;
    mtx.vout.emplace_back(5 * COIN, GetScriptForDestination(WitnessV1ScriptHash512{CScript() << OP_TRUE}));
    mtx.vout.emplace_back(7 * COIN, p1->output_script);
    mtx.vout.emplace_back(0, p1->announce_script);
    const CTransaction tx{mtx};

    const auto found{stealth::ScanTransaction(tx, bob)};
    BOOST_REQUIRE_EQUAL(found.size(), 1U);
    BOOST_CHECK_EQUAL(found[0].vout, 1U);
    BOOST_CHECK_EQUAL(found[0].amount, 7 * COIN);
    BOOST_CHECK(found[0].witness_script == p1->witness_script);

    BOOST_CHECK(stealth::ScanTransaction(tx, eve).empty());

    // An announcement whose ciphertext was altered finds nothing.
    CMutableTransaction mtx2{mtx};
    auto ct{*stealth::ParseAnnouncement(p1->announce_script)};
    ct[0] ^= 1;
    std::vector<uint8_t> data(stealth::ANNOUNCE_MAGIC.begin(), stealth::ANNOUNCE_MAGIC.end());
    data.insert(data.end(), ct.begin(), ct.end());
    mtx2.vout[2].scriptPubKey = CScript() << OP_RETURN << data;
    BOOST_CHECK(stealth::ScanTransaction(CTransaction{mtx2}, bob).empty());
}

BOOST_AUTO_TEST_SUITE_END()
} // namespace wallet
