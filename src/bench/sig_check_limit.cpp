// Copyright (c) 2026-present QQUID
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <bench/bench.h>
#include <consensus/validation.h>
#include <crypto/sha256.h>
#include <crypto/sha512.h>
#include <key.h>
#include <pq/pq_api.h>
#include <pq/pq_scheme.h>
#include <primitives/transaction.h>
#include <pubkey.h>
#include <script/interpreter.h>
#include <script/script.h>
#include <test/util/transaction_utils.h>

#include <array>
#include <cassert>
#include <cstdio>
#include <optional>
#include <vector>

// Worst-case signature verification cost for one transaction input, for each
// signature scheme. Each benchmark prints the input's weight and sigop count
// once, so the time for a block full of such inputs can be worked out:
//   inputs = min(block weight limit / weight, 80,000 / sigops)
//   block time = inputs * time per input (one CPU core)

namespace {
CKey MakeKey(pq::SchemeId scheme)
{
    std::array<unsigned char, 64> material{};
    CSHA512().Write(reinterpret_cast<const unsigned char*>("qquid-bench"), 11).Finalize(material.data());
    std::vector<unsigned char> pk;
    pq::SecureKeyBytes sk;
    const bool ok{pq::KeyGenFromSeed(1, scheme, material, pk, sk)};
    assert(ok);
    CKey key;
    key.Set(sk.begin(), sk.end());
    assert(key.IsValid());
    return key;
}

enum class Shape { SINGLE, REPEATED, DISTINCT };

CScript AttackScript(const CKey& key, Shape shape)
{
    CScript s{CScript() << ToByteVector(key.GetPubKey())};
    if (shape == Shape::REPEATED) {
        // The same signature checked 101 times.
        for (int i = 0; i < 100; ++i) s << OP_2DUP << OP_CHECKSIGVERIFY;
    } else if (shape == Shape::DISTINCT) {
        // 51 checks, each hashing a different script code; a result cache cannot help.
        for (int i = 0; i < 50; ++i) s << OP_2DUP << OP_CHECKSIG << OP_DROP << OP_CODESEPARATOR;
    }
    s << OP_CHECKSIG;
    return s;
}

void Run(benchmark::Bench& bench, pq::SchemeId scheme, Shape shape)
{
    const CKey key{MakeKey(scheme)};
    const CScript witness_script{AttackScript(key, shape)};
    uint256 program;
    CSHA256().Write(witness_script.data(), witness_script.size()).Finalize(program.begin());
    const CScript script_pubkey{CScript() << OP_0 << ToByteVector(program)};
    const CMutableTransaction credit{BuildCreditingTransaction(script_pubkey, 1)};
    CMutableTransaction spend{BuildSpendingTransaction(CScript(), CScriptWitness(), CTransaction(credit))};

    // Sign for the script code after the last OP_CODESEPARATOR, so the final check succeeds.
    CScript::const_iterator pc{witness_script.begin()}, last{witness_script.begin()};
    opcodetype op;
    while (witness_script.GetOp(pc, op)) {
        if (op == OP_CODESEPARATOR) last = pc;
    }
    const CScript script_code(last, witness_script.end());
    std::vector<unsigned char> sig;
    const bool signed_ok{key.Sign(SignatureHash(script_code, spend, 0, SIGHASH_ALL, credit.vout[0].nValue, SigVersion::WITNESS_V0), sig)};
    assert(signed_ok);
    sig.push_back(static_cast<unsigned char>(SIGHASH_ALL));
    spend.vin[0].scriptWitness.stack = {sig, std::vector<unsigned char>(witness_script.begin(), witness_script.end())};

    static bool printed[8][3]{};
    bool& p{printed[static_cast<int>(scheme) & 7][static_cast<int>(shape)]};
    if (!p) {
        p = true;
        std::fprintf(stderr, "input weight %lld, sigops %u\n", static_cast<long long>(GetTransactionInputWeight(spend.vin[0])),
                     witness_script.GetSigOpCount(true));
    }

    const unsigned int flags{SCRIPT_VERIFY_P2SH | SCRIPT_VERIFY_WITNESS | SCRIPT_VERIFY_PQ_STRICT};
    const PrecomputedTransactionData txdata{CTransaction{spend}};
    bench.run([&] {
        ScriptError err;
        const bool ok{VerifyScript(spend.vin[0].scriptSig, credit.vout[0].scriptPubKey, &spend.vin[0].scriptWitness, flags,
                                   MutableTransactionSignatureChecker(&spend, 0, credit.vout[0].nValue, txdata, MissingDataBehavior::ASSERT_FAIL, /*allow_legacy=*/false),
                                   &err)};
        // The distinct-checks script fails once the cost limit is reached.
        assert(ok || shape == Shape::DISTINCT);
    });
}
} // namespace

#define SIG_CHECK_BENCHES(NAME, ID)                                                                       \
    static void SigCheck##NAME##Single(benchmark::Bench& b) { Run(b, pq::SchemeId::ID, Shape::SINGLE); }     \
    static void SigCheck##NAME##Repeated(benchmark::Bench& b) { Run(b, pq::SchemeId::ID, Shape::REPEATED); } \
    static void SigCheck##NAME##Distinct(benchmark::Bench& b) { Run(b, pq::SchemeId::ID, Shape::DISTINCT); } \
    BENCHMARK(SigCheck##NAME##Single, benchmark::PriorityLevel::HIGH);                                     \
    BENCHMARK(SigCheck##NAME##Repeated, benchmark::PriorityLevel::HIGH);                                   \
    BENCHMARK(SigCheck##NAME##Distinct, benchmark::PriorityLevel::HIGH);

SIG_CHECK_BENCHES(Falcon512, FALCON_512)
SIG_CHECK_BENCHES(Falcon1024, FALCON_1024)
SIG_CHECK_BENCHES(MLDSA44, MLDSA_44)
SIG_CHECK_BENCHES(MLDSA65, MLDSA_65)
SIG_CHECK_BENCHES(MLDSA87, MLDSA_87)
SIG_CHECK_BENCHES(SLHDSA128S, SLHDSA_128S)
