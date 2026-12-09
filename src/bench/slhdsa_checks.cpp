// Copyright (c) 2026-present QQUID
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <bench/bench.h>
#include <hash.h>
#include <key.h>
#include <pq/pq_scheme.h>
#include <pq/slhdsa128s.h>
#include <primitives/transaction.h>
#include <pubkey.h>
#include <script/interpreter.h>
#include <script/script.h>
#include <test/util/transaction_utils.h>

#include <array>
#include <optional>
#include <cassert>
#include <vector>

// Worst-case SLH-DSA verification cost for one transaction input.
//
// SLH-DSA-SHAKE-128s is by far the slowest signature check QQuid allows, so
// these benchmarks time the scripts an attacker would use to make a block slow
// to validate. Multiply the time per input by the number of such inputs that
// fit in a block (about 8,300 weight units each) for the block-level cost.

namespace {
CKey SlhKey()
{
    std::array<uint8_t, QQUID_SLHDSA128S_SEEDBYTES> seed{};
    for (size_t i = 0; i < seed.size(); ++i) seed[i] = static_cast<uint8_t>(i + 1);
    std::array<uint8_t, QQUID_SLHDSA128S_PUBLICKEYBYTES> pk{};
    std::array<uint8_t, 1 + QQUID_SLHDSA128S_SECRETKEYBYTES> sk{};
    sk[0] = pq::kSchemePrefixSLHDSA128S;
    const int rc{qquid_slhdsa128s_keypair_from_seed(pk.data(), sk.data() + 1, seed.data(), seed.size())};
    assert(rc == 0);
    CKey key;
    key.Set(sk.begin(), sk.end());
    assert(key.IsValid());
    return key;
}

void RunWitnessScript(benchmark::Bench& bench, const CScript& witness_script, std::optional<bool> expect_success)
{
    const CKey key{SlhKey()};
    const CScript script_pubkey{CScript() << OP_0 << ToByteVector(uint256{[&] {
        uint256 h;
        CSHA256().Write(witness_script.data(), witness_script.size()).Finalize(h.begin());
        return h;
    }()})};
    const CMutableTransaction credit{BuildCreditingTransaction(script_pubkey, 1)};
    CMutableTransaction spend{BuildSpendingTransaction(CScript(), CScriptWitness(), CTransaction(credit))};

    // Sign against the part of the script after the last OP_CODESEPARATOR, so the
    // final OP_CHECKSIG succeeds; the earlier checks are the attacker's padding.
    CScript script_code{witness_script};
    {
        CScript::const_iterator pc{witness_script.begin()}, last{witness_script.begin()};
        opcodetype op;
        while (witness_script.GetOp(pc, op)) {
            if (op == OP_CODESEPARATOR) last = pc;
        }
        script_code = CScript(last, witness_script.end());
    }
    std::vector<unsigned char> sig;
    const bool signed_ok{key.Sign(SignatureHash(script_code, spend, 0, SIGHASH_ALL, credit.vout[0].nValue, SigVersion::WITNESS_V0), sig)};
    assert(signed_ok);
    sig.push_back(static_cast<unsigned char>(SIGHASH_ALL));
    spend.vin[0].scriptWitness.stack = {sig, std::vector<unsigned char>(witness_script.begin(), witness_script.end())};

    const unsigned int flags{SCRIPT_VERIFY_P2SH | SCRIPT_VERIFY_WITNESS | SCRIPT_VERIFY_PQ_STRICT};
    const PrecomputedTransactionData txdata{CTransaction{spend}};
    bench.run([&] {
        ScriptError err;
        const bool ok{VerifyScript(spend.vin[0].scriptSig, credit.vout[0].scriptPubKey, &spend.vin[0].scriptWitness, flags,
                                   MutableTransactionSignatureChecker(&spend, 0, credit.vout[0].nValue, txdata, MissingDataBehavior::ASSERT_FAIL, /*allow_legacy=*/false),
                                   &err)};
        assert(!expect_success || ok == *expect_success);
    });
}

CScript PubKeyPush()
{
    const CPubKey pub{SlhKey().GetPubKey()};
    return CScript() << ToByteVector(pub);
}
} // namespace

/** One honest SLH-DSA signature check: <pk> OP_CHECKSIG. */
static void SLHDSASingleCheck(benchmark::Bench& bench)
{
    RunWitnessScript(bench, PubKeyPush() << OP_CHECKSIG, /*expect_success=*/true);
}

/** The same signature checked 101 times: <pk> (OP_2DUP OP_CHECKSIGVERIFY)x100 OP_CHECKSIG. */
static void SLHDSARepeatedCheck(benchmark::Bench& bench)
{
    CScript s{PubKeyPush()};
    for (int i = 0; i < 100; ++i) s << OP_2DUP << OP_CHECKSIGVERIFY;
    s << OP_CHECKSIG;
    RunWitnessScript(bench, s, /*expect_success=*/true);
}

/** 50 checks that each hash a different script code: <pk> (OP_2DUP OP_CHECKSIG OP_DROP OP_CODESEPARATOR)x50 OP_CHECKSIG.
 *  A per-input result cache cannot help here; only a cost limit can. */
static void SLHDSACodeSeparatorChecks(benchmark::Bench& bench)
{
    CScript s{PubKeyPush()};
    for (int i = 0; i < 50; ++i) s << OP_2DUP << OP_CHECKSIG << OP_DROP << OP_CODESEPARATOR;
    s << OP_CHECKSIG;
    // Succeeds without a cost limit (the padding results are dropped); fails with one.
    RunWitnessScript(bench, s, /*expect_success=*/std::nullopt);
}

BENCHMARK(SLHDSASingleCheck, benchmark::PriorityLevel::HIGH);
BENCHMARK(SLHDSARepeatedCheck, benchmark::PriorityLevel::HIGH);
BENCHMARK(SLHDSACodeSeparatorChecks, benchmark::PriorityLevel::HIGH);
