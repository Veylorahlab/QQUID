// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <policy/policy.h>
#include <primitives/transaction.h>
#include <script/interpreter.h>
#include <script/script.h>
#include <script/script_error.h>
#include <test/util/setup_common.h>
#include <test/util/transaction_utils.h>

#include <boost/test/unit_test.hpp>

#include <utility>
#include <vector>

// Quidpay: witness programs other than the ones in use are reserved for later
// soft forks (new signature schemes, aggregated spends). Consensus accepts a
// spend of such an output whatever its witness holds; relay policy refuses it
// until a rule for it exists. Reserved programs may be 64 bytes long for
// versions 1 to 16, so a later output type can commit with a 512-bit hash.

namespace {
// The script rules of a mainnet block.
constexpr unsigned int BLOCK_FLAGS{SCRIPT_VERIFY_P2SH | SCRIPT_VERIFY_WITNESS | SCRIPT_VERIFY_PQ_STRICT |
                                   SCRIPT_VERIFY_WITNESS_V1_512 | SCRIPT_VERIFY_SHA512 | SCRIPT_VERIFY_PQ_STRONG_SCHEMES |
                                   SCRIPT_VERIFY_SIGPUSHONLY | SCRIPT_VERIFY_MINIMALDATA | SCRIPT_VERIFY_CLEANSTACK};

bool SpendReserved(int version, size_t program_size, unsigned int flags, ScriptError& err)
{
    const std::vector<unsigned char> program(program_size, 0x42);
    const CScript script_pubkey{CScript() << CScript::EncodeOP_N(version) << program};
    const CMutableTransaction credit{BuildCreditingTransaction(script_pubkey, 1)};
    CScriptWitness witness;
    witness.stack = {{0x01, 0x02, 0x03}};
    CMutableTransaction spend{BuildSpendingTransaction(CScript(), witness, CTransaction(credit))};
    const PrecomputedTransactionData txdata{CTransaction{spend}};
    const MutableTransactionSignatureChecker checker{&spend, 0, credit.vout[0].nValue, txdata, MissingDataBehavior::ASSERT_FAIL, /*allow_legacy=*/false};
    return VerifyScript(spend.vin[0].scriptSig, script_pubkey, &spend.vin[0].scriptWitness, flags, checker, &err);
}
} // namespace

BOOST_FIXTURE_TEST_SUITE(pq_upgrade_path_tests, BasicTestingSetup)

BOOST_AUTO_TEST_CASE(reserved_witness_programs)
{
    // The relay rules include the flag that refuses reserved programs.
    BOOST_CHECK(STANDARD_SCRIPT_VERIFY_FLAGS & SCRIPT_VERIFY_DISCOURAGE_UPGRADABLE_WITNESS_PROGRAM);
    BOOST_CHECK(!(BLOCK_FLAGS & SCRIPT_VERIFY_DISCOURAGE_UPGRADABLE_WITNESS_PROGRAM));

    for (int version = 1; version <= 16; ++version) {
        for (const size_t size : {size_t{2}, size_t{20}, size_t{32}, size_t{40}, size_t{64}}) {
            // Version 1 with a 64-byte program is the bech32pq address type, in use.
            if (version == 1 && size == 64) continue;
            ScriptError err{SCRIPT_ERR_UNKNOWN_ERROR};
            BOOST_CHECK_MESSAGE(SpendReserved(version, size, BLOCK_FLAGS, err),
                                "version " << version << " size " << size << ": " << ScriptErrorString(err));
            BOOST_CHECK(!SpendReserved(version, size, BLOCK_FLAGS | SCRIPT_VERIFY_DISCOURAGE_UPGRADABLE_WITNESS_PROGRAM, err));
            BOOST_CHECK_EQUAL(err, SCRIPT_ERR_DISCOURAGE_UPGRADABLE_WITNESS_PROGRAM);
        }
    }

    // The type in use is not reserved: a witness that does not match fails.
    ScriptError err{SCRIPT_ERR_UNKNOWN_ERROR};
    BOOST_CHECK(!SpendReserved(1, 64, BLOCK_FLAGS, err));
    BOOST_CHECK_EQUAL(err, SCRIPT_ERR_WITNESS_PROGRAM_MISMATCH);

    // Sizes outside 2..40 and 64 are not witness programs at all, and neither
    // is version 0 with 64 bytes: a witness on such a spend is refused.
    for (const auto& [version, size] : {std::pair{2, size_t{41}}, std::pair{2, size_t{63}}, std::pair{2, size_t{65}}, std::pair{0, size_t{64}}}) {
        BOOST_CHECK(!SpendReserved(version, size, BLOCK_FLAGS, err));
        BOOST_CHECK(!SpendReserved(version, size, SCRIPT_VERIFY_P2SH | SCRIPT_VERIFY_WITNESS | SCRIPT_VERIFY_WITNESS_V1_512, err));
        BOOST_CHECK_EQUAL(err, SCRIPT_ERR_WITNESS_UNEXPECTED);
    }
}

BOOST_AUTO_TEST_SUITE_END()
