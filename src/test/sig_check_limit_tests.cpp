// Copyright (c) 2026-present QUIDPAY
// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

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
#include <serialize.h>
#include <test/util/setup_common.h>
#include <test/util/transaction_utils.h>

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <array>
#include <vector>

// Quidpay: the signature check cost limit. Audit findings: one input could make
// every node verify the same signature about 101 times (first found with
// SLH-DSA, then with ML-DSA-87 and Falcon-1024).

namespace {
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

/** Counts the signature checks that reach the real verifier. */
class CountingChecker : public MutableTransactionSignatureChecker
{
public:
    using MutableTransactionSignatureChecker::MutableTransactionSignatureChecker;
    mutable int calls{0};
    bool CheckPostQuantumSignature(const std::vector<unsigned char>& sig, const std::vector<unsigned char>& pubkey, const CScript& script_code, SigVersion sigversion) const override
    {
        ++calls;
        return MutableTransactionSignatureChecker::CheckPostQuantumSignature(sig, pubkey, script_code, sigversion);
    }
};

struct Result {
    bool ok;
    ScriptError err;
    int verifications;
    int64_t budget; //!< budget the input started with
};

int64_t Budget(int64_t size) { return size + SIG_CHECK_BUDGET_OFFSET; }

/** Spend a P2WSH output with the given witness script. `signers` sign (in order)
 *  against the script code after the last OP_CODESEPARATOR; extra_items go first. */
Result Spend(const CScript& witness_script, const std::vector<CKey>& signers, std::vector<std::vector<unsigned char>> extra_items = {})
{
    uint256 program;
    CSHA256().Write(witness_script.data(), witness_script.size()).Finalize(program.begin());
    const CScript script_pubkey{CScript() << OP_0 << ToByteVector(program)};
    const CMutableTransaction credit{BuildCreditingTransaction(script_pubkey, 1)};
    CMutableTransaction spend{BuildSpendingTransaction(CScript(), CScriptWitness(), CTransaction(credit))};

    CScript::const_iterator pc{witness_script.begin()}, last{witness_script.begin()};
    opcodetype op;
    while (witness_script.GetOp(pc, op)) {
        if (op == OP_CODESEPARATOR) last = pc;
    }
    const CScript script_code(last, witness_script.end());
    const uint256 sighash{SignatureHash(script_code, spend, 0, SIGHASH_ALL, credit.vout[0].nValue, SigVersion::WITNESS_V0)};

    std::vector<std::vector<unsigned char>> stack{std::move(extra_items)};
    for (const CKey& key : signers) {
        std::vector<unsigned char> sig;
        BOOST_REQUIRE(key.Sign(sighash, sig));
        sig.push_back(SIGHASH_ALL);
        stack.push_back(std::move(sig));
    }
    stack.emplace_back(witness_script.begin(), witness_script.end());
    spend.vin[0].scriptWitness.stack = stack;

    const PrecomputedTransactionData txdata{CTransaction{spend}};
    CountingChecker checker{&spend, 0, credit.vout[0].nValue, txdata, MissingDataBehavior::ASSERT_FAIL, /*allow_legacy=*/false};
    Result r;
    r.ok = VerifyScript(spend.vin[0].scriptSig, credit.vout[0].scriptPubKey, &spend.vin[0].scriptWitness,
                        SCRIPT_VERIFY_P2SH | SCRIPT_VERIFY_WITNESS | SCRIPT_VERIFY_PQ_STRICT, checker, &r.err);
    r.verifications = checker.calls;
    r.budget = Budget(static_cast<int64_t>(::GetSerializeSize(spend.vin[0].scriptWitness.stack)));
    return r;
}

CScript Push(const CKey& key)
{
    return CScript() << ToByteVector(key.GetPubKey());
}

/** <pk> (2DUP CHECKSIG DROP CODESEPARATOR) x n CHECKSIG: n+1 checks, each with a different script code. */
CScript DistinctChecks(const CKey& key, int n)
{
    CScript s{Push(key)};
    for (int i = 0; i < n; ++i) s << OP_2DUP << OP_CHECKSIG << OP_DROP << OP_CODESEPARATOR;
    s << OP_CHECKSIG;
    return s;
}

const std::array<pq::SchemeId, 6> ALL_SCHEMES{pq::SchemeId::FALCON_512, pq::SchemeId::FALCON_1024, pq::SchemeId::MLDSA_44,
                                              pq::SchemeId::MLDSA_65, pq::SchemeId::MLDSA_87, pq::SchemeId::SLHDSA_128S};
} // namespace

BOOST_FIXTURE_TEST_SUITE(sig_check_limit_tests, BasicTestingSetup)

BOOST_AUTO_TEST_CASE(check_weights)
{
    for (const auto scheme : ALL_SCHEMES) {
        const CKey key{MakeKey(scheme, 0)};
        const CPubKey pub{key.GetPubKey()};
        const pq::SchemeInfo* info{pq::SchemeFromId(scheme)};
        BOOST_REQUIRE(info);
        const int64_t expected{scheme == pq::SchemeId::SLHDSA_128S ? SLHDSA_CHECK_WEIGHT : static_cast<int64_t>(info->pubkey_bytes)};
        BOOST_CHECK_EQUAL(SigCheckWeight(std::span{pub.data(), pub.size()}), expected);
        // A key of the wrong length or with an unknown prefix costs nothing (it fails at once).
        std::vector<unsigned char> bad(pub.begin(), pub.end());
        bad.pop_back();
        BOOST_CHECK_EQUAL(SigCheckWeight(bad), 0);
    }
    BOOST_CHECK_EQUAL(SigCheckWeight(std::vector<unsigned char>{}), 0);
    BOOST_CHECK_EQUAL(SigCheckWeight(std::vector<unsigned char>(33, 0xff)), 0);
}

BOOST_AUTO_TEST_CASE(honest_single_signature)
{
    for (const auto scheme : ALL_SCHEMES) {
        const CKey key{MakeKey(scheme, 1)};
        const Result r{Spend(Push(key) << OP_CHECKSIG, {key})};
        BOOST_CHECK_MESSAGE(r.ok, pq::SchemeFromId(scheme)->name);
        BOOST_CHECK_EQUAL(r.err, SCRIPT_ERR_OK);
        BOOST_CHECK_EQUAL(r.verifications, 1);
    }
}

BOOST_AUTO_TEST_CASE(repeated_check_verifies_once)
{
    // The audit's case: the same signature checked 101 times in one input.
    for (const auto scheme : ALL_SCHEMES) {
        const CKey key{MakeKey(scheme, 2)};
        CScript s{Push(key)};
        for (int i = 0; i < 100; ++i) s << OP_2DUP << OP_CHECKSIGVERIFY;
        s << OP_CHECKSIG;
        const Result r{Spend(s, {key})};
        BOOST_CHECK_MESSAGE(r.ok, pq::SchemeFromId(scheme)->name);
        BOOST_CHECK_EQUAL(r.err, SCRIPT_ERR_OK);
        BOOST_CHECK_EQUAL(r.verifications, 1);
    }
}

BOOST_AUTO_TEST_CASE(repeated_failing_check_verifies_once)
{
    // A wrong signature repeated with OP_CHECKSIG OP_DROP is also verified once.
    for (const auto scheme : ALL_SCHEMES) {
        const CKey key{MakeKey(scheme, 3)}, other{MakeKey(scheme, 4)};
        CScript s{Push(key)};
        for (int i = 0; i < 60; ++i) s << OP_2DUP << OP_CHECKSIG << OP_DROP;
        s << OP_2DROP << OP_TRUE;
        const Result r{Spend(s, {other})};
        BOOST_CHECK_MESSAGE(r.ok, pq::SchemeFromId(scheme)->name);
        BOOST_CHECK_EQUAL(r.verifications, 1);
    }
}

BOOST_AUTO_TEST_CASE(distinct_checks_hit_the_limit)
{
    for (const auto scheme : ALL_SCHEMES) {
        BOOST_TEST_MESSAGE(pq::SchemeFromId(scheme)->name);
        const CKey key{MakeKey(scheme, 5)};
        const CPubKey pub{key.GetPubKey()};
        const int64_t weight{SigCheckWeight(std::span{pub.data(), pub.size()})};
        // 50 distinct checks (the most the opcode limit allows this way): the
        // number verified is exactly what the budget allows, then the script fails.
        const Result many{Spend(DistinctChecks(key, 50), {key})};
        const int64_t allowed{many.budget / weight};
        BOOST_REQUIRE(allowed < 51);
        BOOST_CHECK(!many.ok);
        BOOST_CHECK_EQUAL(many.err, SCRIPT_ERR_SIG_CHECK_LIMIT);
        BOOST_CHECK_EQUAL(many.verifications, allowed);
    }
}

BOOST_AUTO_TEST_CASE(slhdsa_one_signature_allows_three_checks)
{
    const CKey key{MakeKey(pq::SchemeId::SLHDSA_128S, 6)};
    const Result probe{Spend(DistinctChecks(key, 0), {key})};
    BOOST_REQUIRE(probe.ok);
    BOOST_CHECK_EQUAL(probe.budget / SLHDSA_CHECK_WEIGHT, 3);
    const Result at_limit{Spend(DistinctChecks(key, 2), {key})};
    BOOST_CHECK(at_limit.ok);
    BOOST_CHECK_EQUAL(at_limit.verifications, 3);
    const Result over{Spend(DistinctChecks(key, 3), {key})};
    BOOST_CHECK(!over.ok);
    BOOST_CHECK_EQUAL(over.err, SCRIPT_ERR_SIG_CHECK_LIMIT);
    BOOST_CHECK_EQUAL(over.verifications, 3);
}

BOOST_AUTO_TEST_CASE(padding_buys_checks_only_byte_for_byte)
{
    // Extra witness bytes add budget one-for-one, so every extra check costs
    // its full weight in block space.
    const CKey key{MakeKey(pq::SchemeId::SLHDSA_128S, 7)};
    CScript s{Push(key)};
    for (int i = 0; i < 4; ++i) s << OP_2DUP << OP_CHECKSIG << OP_DROP << OP_CODESEPARATOR;
    s << OP_CHECKSIG << OP_NIP; // drop the padding below the result
    int64_t prev_budget{0};
    for (const size_t pad_size : {size_t{0}, size_t{2000}, size_t{4200}}) {
        const Result r{Spend(s, {key}, {std::vector<unsigned char>(pad_size, 0x00)})};
        if (prev_budget != 0) BOOST_CHECK(r.budget - prev_budget <= static_cast<int64_t>(pad_size) + 3);
        prev_budget = r.budget;
        const int64_t allowed{r.budget / SLHDSA_CHECK_WEIGHT};
        BOOST_CHECK_EQUAL(r.ok, allowed >= 5);
        BOOST_CHECK_EQUAL(r.verifications, std::min<int64_t>(allowed, 5));
        if (!r.ok) BOOST_CHECK_EQUAL(r.err, SCRIPT_ERR_SIG_CHECK_LIMIT);
    }
    // No padding: three checks fit. 4,200 bytes of padding: all five do.
    BOOST_CHECK_EQUAL(Spend(s, {key}, {{}}).verifications, 3);
    BOOST_CHECK(Spend(s, {key}, {std::vector<unsigned char>(4200, 0x00)}).ok);
}

BOOST_AUTO_TEST_CASE(multisig_trying_every_key_fits)
{
    // OP_CHECKMULTISIG tries keys from the last one pushed. Sign with the first
    // keys pushed, so every key is tried.
    for (const auto scheme : ALL_SCHEMES) {
        BOOST_TEST_MESSAGE(pq::SchemeFromId(scheme)->name);
        const int n{scheme == pq::SchemeId::SLHDSA_128S ? 3 : 5};
        std::vector<CKey> keys;
        CScript s{CScript() << OP_1};
        for (int i = 0; i < n; ++i) {
            keys.push_back(MakeKey(scheme, static_cast<uint8_t>(10 + i)));
            s << ToByteVector(keys.back().GetPubKey());
        }
        s << n << OP_CHECKMULTISIG;
        const Result r{Spend(s, {keys[0]}, {{}})};
        BOOST_CHECK(r.ok);
        BOOST_CHECK_EQUAL(r.err, SCRIPT_ERR_OK);
        BOOST_CHECK_EQUAL(r.verifications, n);
    }
    // 2-of-5 SLH-DSA signed by the first two keys pushed: five checks, within 2m+1.
    std::vector<CKey> k;
    CScript s{CScript() << OP_2};
    for (int i = 0; i < 5; ++i) {
        k.push_back(MakeKey(pq::SchemeId::SLHDSA_128S, static_cast<uint8_t>(20 + i)));
        s << ToByteVector(k.back().GetPubKey());
    }
    s << OP_5 << OP_CHECKMULTISIG;
    const Result r2{Spend(s, {k[0], k[1]}, {{}})};
    BOOST_CHECK(r2.ok);
    BOOST_CHECK_EQUAL(r2.verifications, 5);
}

BOOST_AUTO_TEST_CASE(empty_signatures_and_unknown_keys_cost_nothing)
{
    // Checks that fail at once (an empty signature, or a key of no known scheme)
    // use no budget, so they are never limited.
    CScript s{CScript() << std::vector<unsigned char>(33, 0xff)};
    for (int i = 0; i < 40; ++i) s << OP_2DUP << OP_CHECKSIG << OP_DROP << OP_CODESEPARATOR;
    s << OP_2DROP << OP_TRUE;
    const Result r{Spend(s, {}, {std::vector<unsigned char>(100, 0x01)})};
    BOOST_CHECK(r.ok);
    BOOST_CHECK_EQUAL(r.verifications, 40);

    const CKey key{MakeKey(pq::SchemeId::MLDSA_87, 30)};
    CScript s2{Push(key)};
    for (int i = 0; i < 40; ++i) s2 << OP_2DUP << OP_CHECKSIG << OP_DROP << OP_CODESEPARATOR;
    s2 << OP_2DROP << OP_TRUE;
    const Result r2{Spend(s2, {}, {{}})};
    BOOST_CHECK(r2.ok);
    BOOST_CHECK_EQUAL(r2.verifications, 40);
}

BOOST_AUTO_TEST_SUITE_END()
