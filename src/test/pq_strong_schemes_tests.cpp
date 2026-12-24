// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <chainparams.h>
#include <common/args.h>
#include <crypto/sha256.h>
#include <crypto/sha512.h>
#include <key.h>
#include <pq/pq_api.h>
#include <pq/pq_scheme.h>
#include <primitives/transaction.h>
#include <pubkey.h>
#include <script/interpreter.h>
#include <script/script.h>
#include <script/script_error.h>
#include <test/util/setup_common.h>
#include <test/util/transaction_utils.h>
#include <util/chaintype.h>

#include <boost/test/unit_test.hpp>

#include <array>
#include <vector>

// Quidpay: networks that set fPQStrongSchemesOnly accept no signature for a
// Falcon-512, Falcon-1024 or ML-DSA-44 key (SCRIPT_VERIFY_PQ_STRONG_SCHEMES).

namespace {
constexpr unsigned int BASE_FLAGS{SCRIPT_VERIFY_P2SH | SCRIPT_VERIFY_WITNESS | SCRIPT_VERIFY_PQ_STRICT};
constexpr unsigned int STRONG_FLAGS{BASE_FLAGS | SCRIPT_VERIFY_PQ_STRONG_SCHEMES};

constexpr std::array ALL_SCHEMES{
    pq::SchemeId::FALCON_512, pq::SchemeId::FALCON_1024, pq::SchemeId::MLDSA_44,
    pq::SchemeId::MLDSA_65, pq::SchemeId::MLDSA_87, pq::SchemeId::SLHDSA_128S,
};

bool IsWeak(pq::SchemeId scheme)
{
    return scheme == pq::SchemeId::FALCON_512 || scheme == pq::SchemeId::FALCON_1024 ||
           scheme == pq::SchemeId::MLDSA_44;
}

CKey MakeKey(pq::SchemeId scheme, uint8_t salt)
{
    std::array<unsigned char, 64> material{};
    const std::array<unsigned char, 2> in{static_cast<unsigned char>(scheme), salt};
    CSHA512().Write(in.data(), in.size()).Finalize(material.data());
    std::vector<unsigned char> pk;
    pq::SecureKeyBytes sk;
    BOOST_REQUIRE(pq::KeyGenFromSeed(1, scheme, material, pk, sk));
    CKey key;
    key.Set(sk.begin(), sk.end());
    BOOST_REQUIRE(key.IsValid());
    return key;
}

struct Result {
    bool ok;
    ScriptError err;
};

/** Spend a P2WSH output with the given witness script. Each signer signs, or
 *  leaves an empty signature when `sign` is false. */
Result Spend(const CScript& witness_script, const std::vector<CKey>& signers, unsigned int flags, bool sign = true)
{
    uint256 program;
    CSHA256().Write(witness_script.data(), witness_script.size()).Finalize(program.begin());
    const CScript script_pubkey{CScript() << OP_0 << ToByteVector(program)};
    const CMutableTransaction credit{BuildCreditingTransaction(script_pubkey, 1)};
    CMutableTransaction spend{BuildSpendingTransaction(CScript(), CScriptWitness(), CTransaction(credit))};
    const uint256 sighash{SignatureHash(witness_script, spend, 0, SIGHASH_ALL, credit.vout[0].nValue, SigVersion::WITNESS_V0)};

    std::vector<std::vector<unsigned char>> stack;
    for (const CKey& key : signers) {
        std::vector<unsigned char> sig;
        if (sign) {
            BOOST_REQUIRE(key.Sign(sighash, sig));
            sig.push_back(SIGHASH_ALL);
        }
        stack.push_back(std::move(sig));
    }
    stack.emplace_back(witness_script.begin(), witness_script.end());
    spend.vin[0].scriptWitness.stack = stack;

    const PrecomputedTransactionData txdata{CTransaction{spend}};
    const MutableTransactionSignatureChecker checker{&spend, 0, credit.vout[0].nValue, txdata, MissingDataBehavior::ASSERT_FAIL, /*allow_legacy=*/false};
    Result r;
    r.ok = VerifyScript(spend.vin[0].scriptSig, credit.vout[0].scriptPubKey, &spend.vin[0].scriptWitness, flags, checker, &r.err);
    return r;
}
} // namespace

BOOST_FIXTURE_TEST_SUITE(pq_strong_schemes_tests, BasicTestingSetup)

// Without the flag every scheme spends. With it, Falcon-512, Falcon-1024 and
// ML-DSA-44 keys fail the script and the other three schemes still spend.
BOOST_AUTO_TEST_CASE(single_key_spend)
{
    for (const pq::SchemeId scheme : ALL_SCHEMES) {
        const CKey key{MakeKey(scheme, 1)};
        const CScript script{CScript() << ToByteVector(key.GetPubKey()) << OP_CHECKSIG};

        const Result plain{Spend(script, {key}, BASE_FLAGS)};
        BOOST_CHECK_MESSAGE(plain.ok, "scheme " << int(scheme) << " without the flag: " << ScriptErrorString(plain.err));

        const Result strong{Spend(script, {key}, STRONG_FLAGS)};
        if (IsWeak(scheme)) {
            BOOST_CHECK(!strong.ok);
            BOOST_CHECK_EQUAL(strong.err, SCRIPT_ERR_PUBKEYTYPE);
        } else {
            BOOST_CHECK_MESSAGE(strong.ok, "scheme " << int(scheme) << " with the flag: " << ScriptErrorString(strong.err));
        }
    }
}

// One weak key among the keys of a multisig fails the script once a signature
// is checked against it, even if a strong key could have satisfied it.
BOOST_AUTO_TEST_CASE(multisig_with_weak_key)
{
    const CKey strong_key{MakeKey(pq::SchemeId::MLDSA_87, 2)};
    for (const pq::SchemeId weak : {pq::SchemeId::FALCON_512, pq::SchemeId::FALCON_1024, pq::SchemeId::MLDSA_44}) {
        const CKey weak_key{MakeKey(weak, 3)};
        // 1-of-2, weak key first: the weak key's signature satisfies it.
        const CScript script{CScript() << OP_1 << ToByteVector(weak_key.GetPubKey()) << ToByteVector(strong_key.GetPubKey()) << OP_2 << OP_CHECKMULTISIG};

        // CHECKMULTISIG takes an extra (empty) stack item first.
        uint256 program;
        CSHA256().Write(script.data(), script.size()).Finalize(program.begin());
        const CScript script_pubkey{CScript() << OP_0 << ToByteVector(program)};
        const CMutableTransaction credit{BuildCreditingTransaction(script_pubkey, 1)};
        CMutableTransaction spend{BuildSpendingTransaction(CScript(), CScriptWitness(), CTransaction(credit))};
        const uint256 sighash{SignatureHash(script, spend, 0, SIGHASH_ALL, credit.vout[0].nValue, SigVersion::WITNESS_V0)};
        std::vector<unsigned char> sig;
        BOOST_REQUIRE(weak_key.Sign(sighash, sig));
        sig.push_back(SIGHASH_ALL);
        spend.vin[0].scriptWitness.stack = {{}, sig, {script.begin(), script.end()}};
        const PrecomputedTransactionData txdata{CTransaction{spend}};
        const MutableTransactionSignatureChecker checker{&spend, 0, credit.vout[0].nValue, txdata, MissingDataBehavior::ASSERT_FAIL, /*allow_legacy=*/false};

        ScriptError err;
        BOOST_CHECK(VerifyScript(spend.vin[0].scriptSig, script_pubkey, &spend.vin[0].scriptWitness, BASE_FLAGS, checker, &err));
        BOOST_CHECK(!VerifyScript(spend.vin[0].scriptSig, script_pubkey, &spend.vin[0].scriptWitness, STRONG_FLAGS, checker, &err));
        BOOST_CHECK_EQUAL(err, SCRIPT_ERR_PUBKEYTYPE);
    }
}

// An empty signature is an ordinary failed check, with or without the flag:
// the rule is about signatures, not about the bytes of a key in a script.
BOOST_AUTO_TEST_CASE(empty_signature_is_a_plain_failure)
{
    const CKey weak_key{MakeKey(pq::SchemeId::FALCON_512, 4)};
    const CScript script{CScript() << ToByteVector(weak_key.GetPubKey()) << OP_CHECKSIG << OP_NOT};
    BOOST_CHECK(Spend(script, {weak_key}, BASE_FLAGS, /*sign=*/false).ok);
    BOOST_CHECK(Spend(script, {weak_key}, STRONG_FLAGS, /*sign=*/false).ok);
}

// Mainnet and testnet set the rule; regtest leaves every scheme available.
BOOST_AUTO_TEST_CASE(network_parameters)
{
    const auto main_params{CreateChainParams(*m_node.args, ChainType::MAIN)};
    const auto test_params{CreateChainParams(*m_node.args, ChainType::TESTNET)};
    const auto regtest_params{CreateChainParams(*m_node.args, ChainType::REGTEST)};
    BOOST_CHECK(main_params->GetConsensus().fPQStrongSchemesOnly);
    BOOST_CHECK(test_params->GetConsensus().fPQStrongSchemesOnly);
    BOOST_CHECK(!regtest_params->GetConsensus().fPQStrongSchemesOnly);
    BOOST_CHECK(main_params->GetConsensus().fPQAddressesOnly);
    BOOST_CHECK(test_params->GetConsensus().fPQAddressesOnly);
    BOOST_CHECK(!regtest_params->GetConsensus().fPQAddressesOnly);

    for (const pq::SchemeId scheme : ALL_SCHEMES) {
        BOOST_CHECK_EQUAL(pq::IsSchemeAllowedAtHeight(scheme, main_params->GetConsensus(), 1), !IsWeak(scheme));
        BOOST_CHECK_EQUAL(pq::IsSchemeAllowedAtHeight(scheme, test_params->GetConsensus(), 1), !IsWeak(scheme));
        BOOST_CHECK(pq::IsSchemeAllowedAtHeight(scheme, regtest_params->GetConsensus(), 1));
        BOOST_CHECK_EQUAL(pq::IsStrongSchemePrefix(static_cast<uint8_t>(scheme)), !IsWeak(scheme));
    }
}

BOOST_AUTO_TEST_SUITE_END()
