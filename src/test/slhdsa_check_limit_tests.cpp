// Copyright (c) 2026-present QQUID
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <hash.h>
#include <key.h>
#include <pq/pq_scheme.h>
#include <pq/slhdsa128s.h>
#include <primitives/transaction.h>
#include <pubkey.h>
#include <script/interpreter.h>
#include <script/script.h>
#include <script/script_error.h>
#include <serialize.h>
#include <test/util/setup_common.h>
#include <test/util/transaction_utils.h>

#include <boost/test/unit_test.hpp>

#include <array>
#include <vector>

// QQuid: the SLH-DSA cost limit (audit finding: one input could make every node
// verify the same SLH-DSA signature about 101 times).

namespace {
CKey SlhKey(uint8_t salt)
{
    std::array<uint8_t, QQUID_SLHDSA128S_SEEDBYTES> seed{};
    for (size_t i = 0; i < seed.size(); ++i) seed[i] = static_cast<uint8_t>(i + salt);
    std::array<uint8_t, QQUID_SLHDSA128S_PUBLICKEYBYTES> pk{};
    std::array<uint8_t, 1 + QQUID_SLHDSA128S_SECRETKEYBYTES> sk{};
    sk[0] = pq::kSchemePrefixSLHDSA128S;
    BOOST_REQUIRE_EQUAL(qquid_slhdsa128s_keypair_from_seed(pk.data(), sk.data() + 1, seed.data(), seed.size()), 0);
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
    int64_t budget; //!< SLH-DSA budget the input started with
};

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
    r.budget = SLHDSA_BUDGET_OFFSET + static_cast<int64_t>(::GetSerializeSize(spend.vin[0].scriptWitness.stack));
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
} // namespace

BOOST_FIXTURE_TEST_SUITE(slhdsa_check_limit_tests, BasicTestingSetup)

BOOST_AUTO_TEST_CASE(honest_single_signature)
{
    const CKey key{SlhKey(1)};
    const Result r{Spend(Push(key) << OP_CHECKSIG, {key})};
    BOOST_CHECK(r.ok);
    BOOST_CHECK_EQUAL(r.err, SCRIPT_ERR_OK);
    BOOST_CHECK_EQUAL(r.verifications, 1);
}

BOOST_AUTO_TEST_CASE(repeated_check_verifies_once)
{
    // The audit's case: the same signature checked 101 times in one input.
    const CKey key{SlhKey(2)};
    CScript s{Push(key)};
    for (int i = 0; i < 100; ++i) s << OP_2DUP << OP_CHECKSIGVERIFY;
    s << OP_CHECKSIG;
    const Result r{Spend(s, {key})};
    BOOST_CHECK(r.ok);
    BOOST_CHECK_EQUAL(r.err, SCRIPT_ERR_OK);
    BOOST_CHECK_EQUAL(r.verifications, 1);
}

BOOST_AUTO_TEST_CASE(repeated_failing_check_verifies_once)
{
    // A wrong signature repeated with OP_CHECKSIG OP_DROP is also verified once.
    const CKey key{SlhKey(3)}, other{SlhKey(4)};
    CScript s{Push(key)};
    for (int i = 0; i < 60; ++i) s << OP_2DUP << OP_CHECKSIG << OP_DROP;
    s << OP_2DROP << OP_TRUE;
    const Result r{Spend(s, {other})};
    BOOST_CHECK(r.ok);
    BOOST_CHECK_EQUAL(r.verifications, 1);
}

BOOST_AUTO_TEST_CASE(distinct_checks_hit_the_limit)
{
    const CKey key{SlhKey(5)};
    // Work out how many distinct checks the budget allows for this input size.
    const Result probe{Spend(DistinctChecks(key, 0), {key})};
    BOOST_REQUIRE(probe.ok);
    const int64_t allowed{probe.budget / SLHDSA_CHECK_WEIGHT};
    BOOST_CHECK_EQUAL(allowed, 3); // one signature leaves room for three checks

    // The scripts below are a few bytes longer, but not by enough to change that.
    const Result at_limit{Spend(DistinctChecks(key, allowed - 1), {key})};
    BOOST_CHECK_EQUAL(at_limit.budget / SLHDSA_CHECK_WEIGHT, allowed);
    BOOST_CHECK(at_limit.ok);
    BOOST_CHECK_EQUAL(at_limit.verifications, allowed);

    const Result over{Spend(DistinctChecks(key, allowed), {key})};
    BOOST_CHECK_EQUAL(over.budget / SLHDSA_CHECK_WEIGHT, allowed);
    BOOST_CHECK(!over.ok);
    BOOST_CHECK_EQUAL(over.err, SCRIPT_ERR_SLHDSA_CHECK_LIMIT);
    BOOST_CHECK_EQUAL(over.verifications, allowed);

    // 50 distinct checks (the most the opcode limit allows this way) stop at the limit.
    const Result many{Spend(DistinctChecks(key, 50), {key})};
    BOOST_CHECK(!many.ok);
    BOOST_CHECK_EQUAL(many.err, SCRIPT_ERR_SLHDSA_CHECK_LIMIT);
    BOOST_CHECK(many.verifications <= many.budget / SLHDSA_CHECK_WEIGHT);
}

BOOST_AUTO_TEST_CASE(padding_does_not_buy_more_than_its_size)
{
    // Extra witness bytes raise the budget one check per SLHDSA_CHECK_WEIGHT bytes,
    // so checks always cost block space.
    const CKey key{SlhKey(6)};
    const std::vector<unsigned char> pad(2 * SLHDSA_CHECK_WEIGHT, 0x00);
    CScript s{Push(key)};
    for (int i = 0; i < 4; ++i) s << OP_2DUP << OP_CHECKSIG << OP_DROP << OP_CODESEPARATOR;
    s << OP_CHECKSIG << OP_NIP; // drop the padding below the result
    const Result r{Spend(s, {key}, {pad})};
    BOOST_CHECK_EQUAL(r.budget / SLHDSA_CHECK_WEIGHT, 5);
    BOOST_CHECK(r.ok);
    BOOST_CHECK_EQUAL(r.verifications, 5);
}

BOOST_AUTO_TEST_CASE(multisig_trying_keys_fits)
{
    // OP_CHECKMULTISIG tries keys from the last one pushed. 1-of-3 where the
    // signer is the first key pushed: three checks.
    const CKey a{SlhKey(7)}, b{SlhKey(8)}, c{SlhKey(9)};
    const CScript s{CScript() << OP_1 << ToByteVector(a.GetPubKey()) << ToByteVector(b.GetPubKey()) << ToByteVector(c.GetPubKey()) << OP_3 << OP_CHECKMULTISIG};
    const Result r{Spend(s, {a}, {{}})};
    BOOST_CHECK(r.ok);
    BOOST_CHECK_EQUAL(r.err, SCRIPT_ERR_OK);
    BOOST_CHECK_EQUAL(r.verifications, 3);

    // 2-of-5 signed by the first two keys pushed: five checks, within 2m+1.
    const CKey d{SlhKey(10)}, e{SlhKey(11)};
    const CScript s2{CScript() << OP_2 << ToByteVector(a.GetPubKey()) << ToByteVector(b.GetPubKey()) << ToByteVector(c.GetPubKey())
                               << ToByteVector(d.GetPubKey()) << ToByteVector(e.GetPubKey()) << OP_5 << OP_CHECKMULTISIG};
    const Result r2{Spend(s2, {a, b}, {{}})};
    BOOST_CHECK(r2.ok);
    BOOST_CHECK_EQUAL(r2.verifications, 5);
}

BOOST_AUTO_TEST_CASE(other_schemes_unaffected)
{
    // Wrong-size "signatures" never reach SLH-DSA verification and are not counted.
    const CKey key{SlhKey(12)};
    CScript s{Push(key)};
    for (int i = 0; i < 40; ++i) s << OP_2DUP << OP_CHECKSIG << OP_DROP << OP_CODESEPARATOR;
    s << OP_2DROP << OP_TRUE;
    const Result r{Spend(s, {}, {std::vector<unsigned char>(100, 0x01)})};
    BOOST_CHECK(r.ok);
    BOOST_CHECK_EQUAL(r.verifications, 40);
}

BOOST_AUTO_TEST_SUITE_END()
