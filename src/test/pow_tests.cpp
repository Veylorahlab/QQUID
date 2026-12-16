// Copyright (c) 2015-2022 The Bitcoin Core developers
// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <arith_uint256.h>
#include <chain.h>
#include <chainparams.h>
#include <common/args.h>
#include <pow.h>
#include <test/util/random.h>
#include <test/util/setup_common.h>
#include <tinyformat.h>
#include <util/chaintype.h>

#include <cmath>
#include <optional>
#include <utility>
#include <vector>

#include <boost/test/unit_test.hpp>

namespace {
int64_t ClampTimespan(int64_t actual_timespan, const Consensus::Params& params)
{
    if (actual_timespan < params.nPowTargetTimespan / 4) {
        return params.nPowTargetTimespan / 4;
    }
    if (actual_timespan > params.nPowTargetTimespan * 4) {
        return params.nPowTargetTimespan * 4;
    }
    return actual_timespan;
}

arith_uint256 ScaleTarget(arith_uint256 target, int64_t actual_timespan, const Consensus::Params& params)
{
    const arith_uint256 pow_limit = UintToArith256(params.powLimit);
    int shift{0};
    if (actual_timespan > 0) {
        uint64_t timespan = static_cast<uint64_t>(actual_timespan);
        int actual_bits{0};
        while (timespan != 0) {
            ++actual_bits;
            timespan >>= 1;
        }
        const int target_bits = target.bits();
        if (target_bits + actual_bits > 256) {
            shift = target_bits + actual_bits - 256;
        }
    }
    if (shift > 0) {
        target >>= shift;
    }
    target *= actual_timespan;
    target /= params.nPowTargetTimespan;
    if (shift > 0) {
        target <<= shift;
    }
    if (target > pow_limit) {
        target = pow_limit;
    }
    return target;
}

arith_uint256 ScaleTargetLegacyOverflow(arith_uint256 target, int64_t actual_timespan, const Consensus::Params& params)
{
    const arith_uint256 pow_limit = UintToArith256(params.powLimit);
    const bool shift = target.bits() > pow_limit.bits() - 1;
    if (shift) {
        target >>= 1;
    }
    target *= actual_timespan;
    target /= params.nPowTargetTimespan;
    if (shift) {
        target <<= 1;
    }
    if (target > pow_limit) {
        target = pow_limit;
    }
    return target;
}

arith_uint256 CalculateExpectedTarget(uint32_t nBits, int64_t actual_timespan, const Consensus::Params& params)
{
    arith_uint256 target;
    target.SetCompact(nBits);
    return ScaleTargetLegacyOverflow(target, ClampTimespan(actual_timespan, params), params);
}
} // namespace

/** Parameters without the fair launch difficulty rules, for tests of the
 *  rules that apply once the chain has a full history. */
static Consensus::Params WithoutLaunchRules(Consensus::Params params)
{
    params.powStartLimit = uint256{};
    params.nPowEarlyBlocks = 0;
    params.nPowEarlyAveragingWindow = 0;
    return params;
}

BOOST_FIXTURE_TEST_SUITE(pow_tests, BasicTestingSetup)

BOOST_AUTO_TEST_CASE(regtest_auxpow_activation_override)
{
    ArgsManager args;
    BOOST_CHECK_EQUAL(CreateChainParams(args, ChainType::REGTEST)->GetConsensus().nAuxpowStartHeight, 0);
    // Quidpay: AuxPoW (scrypt merged mining) is never active on mainnet or
    // testnet, while the post-quantum rule era applies from genesis.
    BOOST_CHECK_EQUAL(CreateChainParams(args, ChainType::TESTNET)->GetConsensus().nAuxpowStartHeight, Consensus::AUXPOW_DISABLED);
    BOOST_CHECK_EQUAL(CreateChainParams(args, ChainType::MAIN)->GetConsensus().nAuxpowStartHeight, Consensus::AUXPOW_DISABLED);
    BOOST_CHECK_EQUAL(CreateChainParams(args, ChainType::TESTNET)->GetConsensus().nPQRulesStartHeight, 0);
    BOOST_CHECK_EQUAL(CreateChainParams(args, ChainType::MAIN)->GetConsensus().nPQRulesStartHeight, 0);
    BOOST_CHECK_EQUAL(CreateChainParams(args, ChainType::REGTEST)->GetConsensus().nPQRulesStartHeight, 0);
    BOOST_CHECK(!CreateChainParams(args, ChainType::MAIN)->GetConsensus().fPowGenesisScrypt);
    BOOST_CHECK(!CreateChainParams(args, ChainType::TESTNET)->GetConsensus().fPowGenesisScrypt);

    for (const auto& [value, expected] : std::vector<std::pair<std::string, int>>{
             {"0", 0}, {"1", 1}, {"500", 500}, {"2147483646", 2147483646}, {"never", Consensus::AUXPOW_DISABLED}}) {
        args.ForceSetArg("-auxpowactivationheight", value);
        const auto params = CreateChainParams(args, ChainType::REGTEST);
        const auto& consensus = params->GetConsensus();
        BOOST_CHECK_EQUAL(consensus.nAuxpowStartHeight, expected);
        BOOST_CHECK(consensus.fPowNoRetargeting);
        BOOST_CHECK(consensus.fPowGenesisScrypt);
        BOOST_CHECK(CheckProofOfWork(params->GenesisBlock(), consensus, 0));
        BOOST_CHECK_EQUAL(params->GenesisBlock().GetHash(), CChainParams::RegTest({})->GenesisBlock().GetHash());
        BOOST_CHECK_THROW(CreateChainParams(args, ChainType::MAIN), std::runtime_error);
        BOOST_CHECK_THROW(CreateChainParams(args, ChainType::TESTNET), std::runtime_error);
    }
    for (const auto* value : {"", "-1", "neverx", "1.5", "2147483647", "2147483648", "99999999999999999999"}) {
        args.ForceSetArg("-auxpowactivationheight", value);
        BOOST_CHECK_THROW(CreateChainParams(args, ChainType::REGTEST), std::runtime_error);
    }
}

BOOST_AUTO_TEST_CASE(regtest_auxpow_override_pow_and_difficulty_boundary)
{
    ArgsManager args;
    args.ForceSetArg("-auxpowactivationheight", "20");
    auto params = CreateChainParams(args, ChainType::REGTEST)->GetConsensus();
    CBlockHeader header;
    header.nVersion = 1;
    header.nTime = 1000;
    header.nBits = UintToArith256(params.powLimit).GetCompact();
    const auto yespower = header.GetPoWHash();
    const auto scrypt = header.GetScryptPoWHash();
    BOOST_REQUIRE(yespower != scrypt);
    BOOST_CHECK(GetPoWHashForHeight(header, params, 19) == yespower);
    BOOST_CHECK(GetPoWHashForHeight(header, params, 20) == scrypt);
    BOOST_CHECK(GetPoWHashForHeight(header, params, 21) == scrypt);

    // Regtest keeps no-retargeting before, at and after the selected activation.
    CBlockIndex previous;
    previous.nBits = header.nBits;
    previous.nTime = header.nTime;
    for (const int height : {19, 20, 21}) {
        previous.nHeight = height - 1;
        BOOST_CHECK_EQUAL(GetNextWorkRequired(&previous, &header, params), previous.nBits);
    }

    args.ForceSetArg("-auxpowactivationheight", "never");
    params = CreateChainParams(args, ChainType::REGTEST)->GetConsensus();
    BOOST_CHECK(UseScryptPoW(params, 0));
    BOOST_CHECK(GetPoWHashForHeight(header, params, 0) == scrypt);
    for (const int height : {1, 19, 20, 21, 1000, Consensus::AUXPOW_DISABLED - 1}) {
        BOOST_CHECK(!UsePostAuxpowPowRules(params, height));
        BOOST_CHECK(GetPoWHashForHeight(header, params, height) == yespower);
    }
}

/* Test calculation of next difficulty target with no constraints applying */
BOOST_AUTO_TEST_CASE(get_next_work)
{
    const auto chainParams = CreateChainParams(*m_node.args, ChainType::MAIN);
    auto consensus = chainParams->GetConsensus();
    consensus.nAuxpowStartHeight = Consensus::AUXPOW_DISABLED;
    consensus.nPerBlockRetargetHeight = Consensus::AUXPOW_DISABLED; // test the AuxPoW switch alone
    CBlockIndex pindexLast;
    const arith_uint256 pow_limit = UintToArith256(consensus.powLimit);
    arith_uint256 start_target = pow_limit >> 16;
    pindexLast.nHeight = consensus.DifficultyAdjustmentInterval() - 1;
    pindexLast.nTime = 1'000'000;
    pindexLast.nBits = start_target.GetCompact();
    int64_t nLastRetargetTime = pindexLast.nTime - consensus.nPowTargetTimespan;

    const arith_uint256 expected_target = CalculateExpectedTarget(pindexLast.nBits, pindexLast.GetBlockTime() - nLastRetargetTime, consensus);
    unsigned int expected_nbits = expected_target.GetCompact();
    BOOST_CHECK_EQUAL(CalculateNextWorkRequired(&pindexLast, nLastRetargetTime, consensus), expected_nbits);
    BOOST_CHECK(PermittedDifficultyTransition(consensus, pindexLast.nHeight + 1, pindexLast.nBits, expected_nbits));
}

/* Test the constraint on the upper bound for next work */
BOOST_AUTO_TEST_CASE(get_next_work_pow_limit)
{
    const auto chainParams = CreateChainParams(*m_node.args, ChainType::MAIN);
    auto consensus = chainParams->GetConsensus();
    consensus.nAuxpowStartHeight = Consensus::AUXPOW_DISABLED;
    consensus.nPerBlockRetargetHeight = Consensus::AUXPOW_DISABLED; // test the AuxPoW switch alone
    CBlockIndex pindexLast;
    const arith_uint256 pow_limit = UintToArith256(consensus.powLimit);
    pindexLast.nHeight = consensus.DifficultyAdjustmentInterval() - 1;
    pindexLast.nTime = consensus.nPowTargetTimespan * 12;
    pindexLast.nBits = pow_limit.GetCompact();
    int64_t nLastRetargetTime = pindexLast.nTime - (consensus.nPowTargetTimespan * 10);

    const arith_uint256 expected_target = CalculateExpectedTarget(pindexLast.nBits, pindexLast.GetBlockTime() - nLastRetargetTime, consensus);
    unsigned int expected_nbits = expected_target.GetCompact();
    BOOST_CHECK_EQUAL(CalculateNextWorkRequired(&pindexLast, nLastRetargetTime, consensus), expected_nbits);
    BOOST_CHECK(PermittedDifficultyTransition(consensus, pindexLast.nHeight + 1, pindexLast.nBits, expected_nbits));
}

/* Test the constraint on the lower bound for actual time taken */
BOOST_AUTO_TEST_CASE(get_next_work_lower_limit_actual)
{
    const auto chainParams = CreateChainParams(*m_node.args, ChainType::MAIN);
    auto consensus = chainParams->GetConsensus();
    consensus.nAuxpowStartHeight = Consensus::AUXPOW_DISABLED;
    consensus.nPerBlockRetargetHeight = Consensus::AUXPOW_DISABLED; // test the AuxPoW switch alone
    CBlockIndex pindexLast;
    const arith_uint256 pow_limit = UintToArith256(consensus.powLimit);
    arith_uint256 start_target = pow_limit >> 16;
    pindexLast.nHeight = consensus.DifficultyAdjustmentInterval() - 1;
    pindexLast.nTime = 3'000'000;
    pindexLast.nBits = start_target.GetCompact();
    int64_t nLastRetargetTime = pindexLast.nTime - (consensus.nPowTargetTimespan / 10);

    const arith_uint256 expected_target = CalculateExpectedTarget(pindexLast.nBits, pindexLast.GetBlockTime() - nLastRetargetTime, consensus);
    unsigned int expected_nbits = expected_target.GetCompact();
    BOOST_CHECK_EQUAL(CalculateNextWorkRequired(&pindexLast, nLastRetargetTime, consensus), expected_nbits);
    BOOST_CHECK(PermittedDifficultyTransition(consensus, pindexLast.nHeight + 1, pindexLast.nBits, expected_nbits));
    // Test that reducing nbits further would not be a PermittedDifficultyTransition.
    arith_uint256 invalid_target = expected_target;
    invalid_target >>= 1;
    unsigned int invalid_nbits = invalid_target.GetCompact();
    BOOST_CHECK(!PermittedDifficultyTransition(consensus, pindexLast.nHeight + 1, pindexLast.nBits, invalid_nbits));
}

/* Test the constraint on the upper bound for actual time taken */
BOOST_AUTO_TEST_CASE(get_next_work_upper_limit_actual)
{
    const auto chainParams = CreateChainParams(*m_node.args, ChainType::MAIN);
    auto consensus = chainParams->GetConsensus();
    consensus.nAuxpowStartHeight = Consensus::AUXPOW_DISABLED;
    consensus.nPerBlockRetargetHeight = Consensus::AUXPOW_DISABLED; // test the AuxPoW switch alone
    CBlockIndex pindexLast;
    const arith_uint256 pow_limit = UintToArith256(consensus.powLimit);
    arith_uint256 start_target = pow_limit >> 16;
    pindexLast.nHeight = consensus.DifficultyAdjustmentInterval() - 1;
    pindexLast.nTime = consensus.nPowTargetTimespan * 12;
    pindexLast.nBits = start_target.GetCompact();
    int64_t nLastRetargetTime = pindexLast.nTime - (consensus.nPowTargetTimespan * 10);

    const arith_uint256 expected_target = CalculateExpectedTarget(pindexLast.nBits, pindexLast.GetBlockTime() - nLastRetargetTime, consensus);
    unsigned int expected_nbits = expected_target.GetCompact();
    BOOST_CHECK_EQUAL(CalculateNextWorkRequired(&pindexLast, nLastRetargetTime, consensus), expected_nbits);
    BOOST_CHECK(PermittedDifficultyTransition(consensus, pindexLast.nHeight + 1, pindexLast.nBits, expected_nbits));
    // Test that increasing nbits further would not be a PermittedDifficultyTransition.
    arith_uint256 invalid_target = expected_target;
    invalid_target <<= 1;
    unsigned int invalid_nbits = invalid_target.GetCompact();
    BOOST_CHECK(!PermittedDifficultyTransition(consensus, pindexLast.nHeight + 1, pindexLast.nBits, invalid_nbits));
}

BOOST_AUTO_TEST_CASE(get_next_work_first_retarget_period)
{
    Consensus::Params params = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    params.nPowTargetTimespan = 10;
    params.nPowTargetSpacing = 1;
    params.fPowAllowMinDifficultyBlocks = false;
    params.fPowNoRetargeting = false;

    const int interval = params.DifficultyAdjustmentInterval();
    std::vector<CBlockIndex> blocks(interval);
    for (int i = 0; i < interval; ++i) {
        blocks[i].nHeight = i;
        blocks[i].nTime = 1000 + i;
        blocks[i].nBits = UintToArith256(params.powLimit).GetCompact();
        blocks[i].pprev = i ? &blocks[i - 1] : nullptr;
        blocks[i].BuildSkip();
    }

    CBlockHeader dummy;
    dummy.nTime = blocks.back().nTime + params.nPowTargetSpacing;
    unsigned int expected = CalculateNextWorkRequired(&blocks.back(), blocks.front().GetBlockTime(), params);
    unsigned int actual = GetNextWorkRequired(&blocks.back(), &dummy, params);
    BOOST_CHECK_EQUAL(actual, expected);
}

BOOST_AUTO_TEST_CASE(get_next_work_mainnet_historical_first_retarget)
{
    Consensus::Params params = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    params.nPerBlockRetargetHeight = Consensus::AUXPOW_DISABLED; // legacy rule

    CBlockIndex pindex_last;
    pindex_last.nHeight = params.DifficultyAdjustmentInterval() - 1;
    pindex_last.nTime = 1'609'162'893; // historical height 7199
    pindex_last.nBits = 0x2001ffffU;

    const int64_t genesis_time = 1'609'074'580; // historical genesis timestamp
    const unsigned int expected_nbits = 0x1e43b698U; // historical height 7200

    BOOST_CHECK_EQUAL(CalculateNextWorkRequired(&pindex_last, genesis_time, params), expected_nbits);
    BOOST_CHECK(PermittedDifficultyTransition(params, pindex_last.nHeight + 1, pindex_last.nBits, expected_nbits));
}

BOOST_AUTO_TEST_CASE(get_next_work_new_insufficient_blocks)
{
    Consensus::Params params = WithoutLaunchRules(CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus());
    params.nAuxpowStartHeight = 0;
    params.nPerBlockRetargetHeight = Consensus::AUXPOW_DISABLED; // test the AuxPoW switch alone
    params.nPowAveragingWindow = 17;
    params.nPowMaxAdjustDown = 32;
    params.nPowMaxAdjustUp = 16;
    params.nPowAllowMinDifficultyBlocksAfterHeight = std::nullopt;
    params.fPowAllowMinDifficultyBlocks = false;
    params.fPowNoRetargeting = false;

    CBlockIndex genesis;
    genesis.nHeight = 0;
    genesis.nTime = 1000;
    genesis.nBits = UintToArith256(params.powLimit).GetCompact();
    genesis.pprev = nullptr;

    CBlockIndex pindexLast;
    pindexLast.nHeight = 1;
    pindexLast.nTime = genesis.nTime + params.nPowTargetSpacing;
    pindexLast.nBits = genesis.nBits;
    pindexLast.pprev = &genesis;

    CBlockHeader dummy;
    dummy.nTime = pindexLast.nTime + params.nPowTargetSpacing;

    unsigned int expected = UintToArith256(params.powLimit).GetCompact();
    BOOST_CHECK_EQUAL(GetNextWorkRequired(&pindexLast, &dummy, params), expected);
}

/* Quidpay: mainnet and testnet retarget every block from block 1, and difficulty
 * follows the block interval both ways even while difficulty is low. */
BOOST_AUTO_TEST_CASE(quidpay_per_block_retarget_from_launch)
{
    for (const auto chain : {ChainType::MAIN, ChainType::TESTNET}) {
        const Consensus::Params params = CreateChainParams(*m_node.args, chain)->GetConsensus();
        BOOST_CHECK_EQUAL(params.nAuxpowStartHeight, Consensus::AUXPOW_DISABLED);
        for (const int height : {1, 2, 7199, 7200, 7201, 1'000'000}) {
            BOOST_CHECK(UsePerBlockRetarget(params, height));
            BOOST_CHECK(!UsePostAuxpowPowRules(params, height));
        }
    }

    const Consensus::Params params = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    const arith_uint256 pow_limit{UintToArith256(params.powLimit)};
    for (const arith_uint256& start : std::vector<arith_uint256>{pow_limit, pow_limit >> 1, pow_limit >> 20}) {
        for (const int64_t spacing : {15, 30, 60, 120, 240}) {
            std::vector<CBlockIndex> blocks(100);
            for (size_t i = 0; i < blocks.size(); ++i) {
                blocks[i].pprev = i ? &blocks[i - 1] : nullptr;
                blocks[i].nHeight = i;
                blocks[i].nTime = 1'700'000'000 + i * spacing;
                blocks[i].nBits = start.GetCompact();
            }
            CBlockHeader next;
            next.nTime = blocks.back().nTime + spacing;
            arith_uint256 target;
            target.SetCompact(GetNextWorkRequired(&blocks.back(), &next, params));
            arith_uint256 previous;
            previous.SetCompact(blocks.back().nBits);
            if (spacing < params.nPowTargetSpacing) {
                BOOST_CHECK(target < previous); // fast blocks: harder
                BOOST_CHECK(target * 100 >= previous * 84 - previous); // at most 16% harder (with rounding)
            } else if (spacing > params.nPowTargetSpacing) {
                BOOST_CHECK(target > previous || previous.GetCompact() == pow_limit.GetCompact()); // slow blocks: easier (unless already at the minimum)
                BOOST_CHECK(target <= pow_limit);
            }
        }
    }

}

BOOST_AUTO_TEST_CASE(CheckProofOfWork_test_negative_target)
{
    const auto consensus = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    uint256 hash;
    unsigned int nBits;
    nBits = UintToArith256(consensus.powLimit).GetCompact(true);
    hash = uint256{1};
    BOOST_CHECK(!CheckProofOfWork(hash, nBits, consensus));
}

BOOST_AUTO_TEST_CASE(CheckProofOfWork_test_overflow_target)
{
    const auto consensus = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    uint256 hash;
    unsigned int nBits{~0x00800000U};
    hash = uint256{1};
    BOOST_CHECK(!CheckProofOfWork(hash, nBits, consensus));
}

BOOST_AUTO_TEST_CASE(CheckProofOfWork_test_too_easy_target)
{
    const auto consensus = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    uint256 hash;
    unsigned int nBits;
    arith_uint256 nBits_arith = UintToArith256(consensus.powLimit);
    nBits_arith *= 2;
    nBits = nBits_arith.GetCompact();
    hash = uint256{1};
    BOOST_CHECK(!CheckProofOfWork(hash, nBits, consensus));
}

BOOST_AUTO_TEST_CASE(use_scrypt_pow_height_switch)
{
    const auto params = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    BOOST_REQUIRE(params.nAuxpowStartHeight > 0);
    BOOST_CHECK(!UseScryptPoW(params, params.nAuxpowStartHeight - 1));
    BOOST_CHECK(UseScryptPoW(params, params.nAuxpowStartHeight));
}

BOOST_AUTO_TEST_CASE(checkpow_height_selects_hash)
{
    const auto params = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    BOOST_REQUIRE(params.nAuxpowStartHeight > 0);

    CBlockHeader header;
    header.nVersion = 1;
    header.hashPrevBlock.SetNull();
    header.hashMerkleRoot.SetNull();
    header.nTime = 1;
    header.nBits = UintToArith256(params.powLimit).GetCompact();
    header.nNonce = 1;

    const bool expected_pre = CheckProofOfWork(header.GetPoWHash(), header.nBits, params);
    const bool expected_post = CheckProofOfWork(header.GetScryptPoWHash(), header.nBits, params);

    BOOST_CHECK_EQUAL(CheckProofOfWork(header, params, params.nAuxpowStartHeight - 1), expected_pre);
    BOOST_CHECK_EQUAL(CheckProofOfWork(header, params, params.nAuxpowStartHeight), expected_post);
}

BOOST_AUTO_TEST_CASE(pow_activation_boundary_switches_everything_at_candidate_height)
{
    auto params = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    params.nAuxpowStartHeight = 100;
    params.nPerBlockRetargetHeight = Consensus::AUXPOW_DISABLED; // test the AuxPoW switch alone
    params.fPowAllowMinDifficultyBlocks = false;
    params.fPowNoRetargeting = false;
    params.nPowAllowMinDifficultyBlocksAfterHeight = std::nullopt;

    auto legacy_params = params;
    legacy_params.nAuxpowStartHeight = Consensus::AUXPOW_DISABLED;
    legacy_params.nPerBlockRetargetHeight = Consensus::AUXPOW_DISABLED; // test the AuxPoW switch alone

    arith_uint256 pow_limit = UintToArith256(params.powLimit);
    arith_uint256 fixed_target = pow_limit;
    fixed_target >>= 12;
    const unsigned int fixed_nbits = fixed_target.GetCompact();

    std::vector<CBlockIndex> blocks(103);
    for (int i = 0; i < 103; ++i) {
        blocks[i].nHeight = i;
        blocks[i].nTime = 1'000 + i * 120;
        blocks[i].nBits = fixed_nbits;
        blocks[i].pprev = i ? &blocks[i - 1] : nullptr;
        blocks[i].BuildSkip();
    }

    CBlockHeader final_pre_activation;
    final_pre_activation.nTime = blocks[98].nTime + 120;
    const unsigned int actual_pre_activation = GetNextWorkRequired(&blocks[98], &final_pre_activation, params);
    const unsigned int legacy_pre_activation = GetNextWorkRequired(&blocks[98], &final_pre_activation, legacy_params);

    CBlockHeader at_activation;
    at_activation.nTime = blocks[99].nTime + 120;
    const unsigned int actual_at_activation = GetNextWorkRequired(&blocks[99], &at_activation, params);
    const unsigned int legacy_at_activation = GetNextWorkRequired(&blocks[99], &at_activation, legacy_params);

    CBlockHeader first_post_activation;
    first_post_activation.nTime = blocks[100].nTime + 120;
    const unsigned int actual_first_post_activation = GetNextWorkRequired(&blocks[100], &first_post_activation, params);
    const unsigned int legacy_first_post_activation = GetNextWorkRequired(&blocks[100], &first_post_activation, legacy_params);

    BOOST_CHECK(!UsePostAuxpowPowRules(params, params.nAuxpowStartHeight - 1));
    BOOST_CHECK(UsePostAuxpowPowRules(params, params.nAuxpowStartHeight));
    BOOST_CHECK(UseScryptPoW(params, params.nAuxpowStartHeight));
    BOOST_CHECK_EQUAL(actual_pre_activation, legacy_pre_activation);
    BOOST_CHECK_EQUAL(actual_pre_activation, fixed_nbits);
    BOOST_CHECK(UseScryptPoW(params, params.nAuxpowStartHeight + 1));
    BOOST_CHECK_NE(actual_at_activation, legacy_at_activation);
    BOOST_CHECK_NE(actual_at_activation, fixed_nbits);
    BOOST_CHECK_NE(actual_first_post_activation, legacy_first_post_activation);
    BOOST_CHECK_NE(actual_first_post_activation, fixed_nbits);
    BOOST_CHECK_EQUAL(actual_at_activation, actual_first_post_activation);
}

BOOST_AUTO_TEST_CASE(permitted_difficulty_transition_switches_at_activation_height)
{
    auto params = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    params.nAuxpowStartHeight = 100;
    params.nPerBlockRetargetHeight = Consensus::AUXPOW_DISABLED; // test the AuxPoW switch alone
    params.fPowAllowMinDifficultyBlocks = false;
    params.fPowNoRetargeting = false;

    arith_uint256 pow_limit = UintToArith256(params.powLimit);
    arith_uint256 old_target = pow_limit;
    old_target >>= 12;
    const unsigned int old_nbits = old_target.GetCompact();

    arith_uint256 allowed_new_target;
    allowed_new_target.SetCompact(old_nbits);
    const int64_t down_num_sq = (100LL + params.nPowMaxAdjustDown) * (100LL + params.nPowMaxAdjustDown);
    allowed_new_target *= down_num_sq;
    allowed_new_target /= 10000LL;
    if (allowed_new_target > pow_limit) {
        allowed_new_target = pow_limit;
    }
    const unsigned int allowed_new_nbits = allowed_new_target.GetCompact();

    BOOST_REQUIRE_NE(allowed_new_nbits, old_nbits);

    BOOST_CHECK(!PermittedDifficultyTransition(params, params.nAuxpowStartHeight - 1, old_nbits, allowed_new_nbits));
    BOOST_CHECK(PermittedDifficultyTransition(params, params.nAuxpowStartHeight, old_nbits, allowed_new_nbits));
}

BOOST_AUTO_TEST_CASE(CheckProofOfWork_test_biger_hash_than_target)
{
    const auto consensus = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    uint256 hash;
    unsigned int nBits;
    arith_uint256 hash_arith = UintToArith256(consensus.powLimit);
    nBits = hash_arith.GetCompact();
    hash_arith *= 2; // hash > nBits
    hash = ArithToUint256(hash_arith);
    BOOST_CHECK(!CheckProofOfWork(hash, nBits, consensus));
}

BOOST_AUTO_TEST_CASE(CheckProofOfWork_test_zero_target)
{
    const auto consensus = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    uint256 hash;
    unsigned int nBits;
    arith_uint256 hash_arith{0};
    nBits = hash_arith.GetCompact();
    hash = ArithToUint256(hash_arith);
    BOOST_CHECK(!CheckProofOfWork(hash, nBits, consensus));
}

BOOST_AUTO_TEST_CASE(GetBlockProofEquivalentTime_test)
{
    const auto chainParams = CreateChainParams(*m_node.args, ChainType::MAIN);
    std::vector<CBlockIndex> blocks(10000);
    for (int i = 0; i < 10000; i++) {
        blocks[i].pprev = i ? &blocks[i - 1] : nullptr;
        blocks[i].nHeight = i;
        blocks[i].nTime = 1269211443 + i * chainParams->GetConsensus().nPowTargetSpacing;
        blocks[i].nBits = 0x207fffff; /* target 0x7fffff000... */
        blocks[i].nChainWork = i ? blocks[i - 1].nChainWork + GetBlockProof(blocks[i - 1]) : arith_uint256(0);
    }

    for (int j = 0; j < 1000; j++) {
        CBlockIndex *p1 = &blocks[m_rng.randrange(10000)];
        CBlockIndex *p2 = &blocks[m_rng.randrange(10000)];
        CBlockIndex *p3 = &blocks[m_rng.randrange(10000)];

        int64_t tdiff = GetBlockProofEquivalentTime(*p1, *p2, *p3, chainParams->GetConsensus());
        BOOST_CHECK_EQUAL(tdiff, p1->GetBlockTime() - p2->GetBlockTime());
    }
}

void sanity_check_chainparams(const ArgsManager& args, ChainType chain_type)
{
    const auto chainParams = CreateChainParams(args, chain_type);
    const auto consensus = chainParams->GetConsensus();

    // hash genesis is correct
    BOOST_CHECK_EQUAL(consensus.hashGenesisBlock, chainParams->GenesisBlock().GetHash());

    // target timespan is an even multiple of spacing
    BOOST_CHECK_EQUAL(consensus.nPowTargetTimespan % consensus.nPowTargetSpacing, 0);

    // genesis nBits is positive, doesn't overflow and is lower than powLimit
    arith_uint256 pow_compact;
    bool neg, over;
    pow_compact.SetCompact(chainParams->GenesisBlock().nBits, &neg, &over);
    BOOST_CHECK(!neg && pow_compact != 0);
    BOOST_CHECK(!over);
    BOOST_CHECK(UintToArith256(consensus.powLimit) >= pow_compact);

    // ensure scaling doesn't exceed pow_limit and stays consistent with overflow guard
    if (!consensus.fPowNoRetargeting) {
        arith_uint256 pow_limit = UintToArith256(consensus.powLimit);
        arith_uint256 scaled = ScaleTarget(pow_limit, consensus.nPowTargetTimespan * 4, consensus);
        BOOST_CHECK_EQUAL(scaled, pow_limit);
    }
}

BOOST_AUTO_TEST_CASE(ChainParams_MAIN_sanity)
{
    sanity_check_chainparams(*m_node.args, ChainType::MAIN);
}

BOOST_AUTO_TEST_CASE(ChainParams_REGTEST_sanity)
{
    sanity_check_chainparams(*m_node.args, ChainType::REGTEST);
}

BOOST_AUTO_TEST_CASE(ChainParams_TESTNET_sanity)
{
    sanity_check_chainparams(*m_node.args, ChainType::TESTNET);
}

BOOST_AUTO_TEST_CASE(ChainParams_message_start_uniqueness)
{
    const auto main = CChainParams::Main();
    const auto testnet = CChainParams::TestNet();
    const auto regtest = CChainParams::RegTest({});

    BOOST_CHECK(main->MessageStart() != testnet->MessageStart());
    BOOST_CHECK(main->MessageStart() != regtest->MessageStart());
    BOOST_CHECK(testnet->MessageStart() != regtest->MessageStart());

    BOOST_CHECK(GetNetworkForMagic(main->MessageStart()).value() == ChainType::MAIN);
    BOOST_CHECK(GetNetworkForMagic(testnet->MessageStart()).value() == ChainType::TESTNET);
    BOOST_CHECK(GetNetworkForMagic(regtest->MessageStart()).value() == ChainType::REGTEST);
}

BOOST_AUTO_TEST_CASE(quidpay_permitted_transition_at_pow_limit)
{
    // Headers presync checks each transition with PermittedDifficultyTransition.
    // At powLimit the bound multiplication must not overflow, or the first
    // header after genesis would be rejected.
    const auto chain_params{CreateChainParams(*m_node.args, ChainType::MAIN)};
    const Consensus::Params& params{chain_params->GetConsensus()};
    const uint32_t genesis_bits{chain_params->GenesisBlock().nBits};
    const arith_uint256 pow_limit{UintToArith256(params.powLimit)};
    const auto bits{[](const auto& target) { return arith_uint256{target}.GetCompact(); }};
    BOOST_CHECK(PermittedDifficultyTransition(params, 1, genesis_bits, genesis_bits));
    BOOST_CHECK(PermittedDifficultyTransition(params, 1, pow_limit.GetCompact(), pow_limit.GetCompact()));

    // 10% harder is within the 16% bound; 30% harder is not.
    BOOST_CHECK(PermittedDifficultyTransition(params, 1, pow_limit.GetCompact(), bits(pow_limit / 10 * 9)));
    BOOST_CHECK(!PermittedDifficultyTransition(params, 1, pow_limit.GetCompact(), bits(pow_limit / 10 * 7)));
    // Easier than powLimit is never permitted.
    BOOST_CHECK(!PermittedDifficultyTransition(params, 1, bits(pow_limit / 2), bits(pow_limit + pow_limit / 4)));
    // From half of powLimit, 25% easier is within the 32% bound.
    BOOST_CHECK(PermittedDifficultyTransition(params, 1, bits(pow_limit / 2), bits(pow_limit / 8 * 5)));
}

// Fixed vectors for the per-block retarget on mainnet parameters. The expected
// values were worked out separately with plain integer arithmetic. The
// calculation divides the average target by the window timespan before it
// multiplies by the measured timespan: multiplying first would overflow 256
// bits near the proof-of-work limit, and the two orders round differently for
// small values, so the order is part of the consensus rule.
BOOST_AUTO_TEST_CASE(quidpay_per_block_retarget_vectors)
{
    const auto chain_params{CreateChainParams(*m_node.args, ChainType::MAIN)};
    const Consensus::Params& params{chain_params->GetConsensus()};
    BOOST_REQUIRE_EQUAL(params.AveragingWindowTimespan(), 1020);
    BOOST_REQUIRE_EQUAL(params.MinActualTimespan(), 856);
    BOOST_REQUIRE_EQUAL(params.MaxActualTimespan(), 1346);
    BOOST_REQUIRE_EQUAL(UintToArith256(params.powLimit).GetCompact(), 0x2001ffffU);

    struct Vector {
        const char* name;
        const char* average_target;
        int64_t window_seconds; // median time of the last block minus that of the first
        uint32_t expected_bits;
    };
    const Vector vectors[]{
        {"pow limit, on schedule", "01ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff", 1020, 0x2001ffff},
        {"pow limit, slow", "01ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff", 5000, 0x2001ffff},
        {"pow limit, fast", "01ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff", 0, 0x2001adad},
        {"just under pow limit, slow", "01e0000000000000000000000000000000000000000000000000000000000000", 1500, 0x2001ffff},
        {"just under pow limit, slightly slow", "01e0000000000000000000000000000000000000000000000000000000000000", 1100, 0x2001e969},
        {"typical, on schedule", "00000000ffff0000000000000000000000000000000000000000000000000000", 1020, 0x1d00ffff},
        {"typical, fast", "00000000ffff0000000000000000000000000000000000000000000000000000", 600, 0x1d00e5a4},
        {"typical, slow", "00000000ffff0000000000000000000000000000000000000000000000000000", 1600, 0x1d012463},
        {"typical, time going backwards", "000000000ffff000000000000000000000000000000000000000000000000000", -300, 0x1c0d6d60},
        {"typical, very slow", "000000000ffff000000000000000000000000000000000000000000000000000", 100000, 0x1c151d08},
        {"typical, slightly fast", "00000000000404cb000000000000000000000000000000000000000000000000", 1000, 0x1b03ffbf},
        {"typical, slightly slow", "00000000000404cb000000000000000000000000000000000000000000000000", 1041, 0x1b0409d6},
        // Multiplying first would give 0x0207f700 and 0x0203fb00 here.
        {"small value, division first", "00000000000000000000000000000000000000000000000000000000000007f7", 1020, 0x0203fc00},
        {"smaller than the window", "00000000000000000000000000000000000000000000000000000000000003fb", 1020, 0x00000000},
    };
    const int64_t first_time{1'700'000'000};
    for (const auto& v : vectors) {
        BOOST_TEST_CONTEXT(v.name) {
            const auto average{uint256::FromHex(v.average_target)};
            BOOST_REQUIRE(average);
            const uint32_t bits{CalculateNextWorkRequiredNew(UintToArith256(*average), first_time + v.window_seconds, first_time, params)};
            BOOST_CHECK_EQUAL(bits, v.expected_bits);
            // The result never exceeds the proof-of-work limit.
            arith_uint256 target;
            target.SetCompact(bits);
            BOOST_CHECK(target <= UintToArith256(params.powLimit));
        }
    }
}

namespace {
/** A chain of block index entries whose targets follow the consensus rule. */
struct LaunchChain {
    const Consensus::Params& params;
    std::vector<CBlockIndex> blocks; //!< sized once: entries point at each other
    size_t count{1};

    LaunchChain(const Consensus::Params& p, size_t capacity, uint32_t genesis_time) : params{p}, blocks(capacity)
    {
        blocks[0].nHeight = 0;
        blocks[0].nTime = genesis_time;
        blocks[0].nBits = UintToArith256(params.powLimit).GetCompact();
    }
    const CBlockIndex& Tip() const { return blocks[count - 1]; }
    uint32_t NextBits() const { return GetNextWorkRequired(&Tip(), nullptr, params); }
    arith_uint256 NextTarget() const
    {
        arith_uint256 target;
        target.SetCompact(NextBits());
        return target;
    }
    void Add(uint32_t time)
    {
        BOOST_REQUIRE(count < blocks.size());
        CBlockIndex& next{blocks[count]};
        next.nHeight = Tip().nHeight + 1;
        next.nTime = time;
        next.nBits = NextBits();
        next.pprev = &blocks[count - 1];
        next.BuildSkip();
        ++count;
    }
};

/** Hashes a miner tries on average to find a block at this target. */
double ExpectedHashes(const arith_uint256& target)
{
    return std::pow(2.0, 256) / target.getdouble();
}
} // namespace

// Fair launch: block 1 starts at the launch target on mainnet and testnet.
BOOST_AUTO_TEST_CASE(quidpay_launch_start_difficulty)
{
    const Consensus::Params main_params = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    const Consensus::Params test_params = CreateChainParams(*m_node.args, ChainType::TESTNET)->GetConsensus();
    const Consensus::Params regtest_params = CreateChainParams(*m_node.args, ChainType::REGTEST)->GetConsensus();

    BOOST_CHECK(main_params.UsesLaunchPowRules());
    BOOST_CHECK(test_params.UsesLaunchPowRules());
    BOOST_CHECK(!regtest_params.UsesLaunchPowRules());
    BOOST_CHECK_EQUAL(UintToArith256(main_params.powStartLimit).GetCompact(), 0x1e0dfb23U);
    BOOST_CHECK_EQUAL(UintToArith256(test_params.powStartLimit).GetCompact(), 0x1f1fffffU);
    // About 1,200,000 hashes for block 1 on mainnet, against about 128 at the easiest target.
    BOOST_CHECK_CLOSE(ExpectedHashes(UintToArith256(main_params.powStartLimit)), 1'200'000.0, 0.01);
    BOOST_CHECK_CLOSE(ExpectedHashes(UintToArith256(main_params.powLimit)), 128.0, 0.01);
    BOOST_CHECK(UintToArith256(main_params.powStartLimit) < UintToArith256(main_params.powLimit));
    for (const auto* params : {&main_params, &test_params}) {
        BOOST_CHECK_EQUAL(params->nPowEarlyBlocks, 1440);
        BOOST_CHECK_EQUAL(params->nPowEarlyAveragingWindow, 8);
        BOOST_CHECK_EQUAL(params->AveragingWindowAt(1), 8);
        BOOST_CHECK_EQUAL(params->AveragingWindowAt(1440), 8);
        BOOST_CHECK_EQUAL(params->AveragingWindowAt(1441), 17);

        LaunchChain chain{*params, 4, 1'796'601'600};
        BOOST_CHECK_EQUAL(chain.NextBits(), UintToArith256(params->powStartLimit).GetCompact());
        // The genesis block's own (easiest) target does not make block 2 easier;
        // integer division may cost the last digit.
        chain.Add(1'800'000'000);
        const arith_uint256 start{UintToArith256(params->powStartLimit)};
        BOOST_CHECK(chain.NextTarget() <= start && chain.NextTarget() * 1000 >= start * 999);
    }
}

// Blocks that arrive exactly on schedule keep the launch target: the first
// blocks do not drift, and the long gap between genesis and block 1 is ignored.
BOOST_AUTO_TEST_CASE(quidpay_launch_on_schedule_keeps_target)
{
    const Consensus::Params params = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    const arith_uint256 start{UintToArith256(params.powStartLimit)};
    LaunchChain chain{params, 1600, 1'796'601'600};
    uint32_t time{1'800'000'000}; // weeks after genesis
    for (int height = 1; height <= 1500; ++height) {
        const arith_uint256 target{chain.NextTarget()};
        // Compact encoding and integer division lose a little each block.
        BOOST_CHECK_MESSAGE(target <= start && target * 1000 >= start * 995, strprintf("height %d", height));
        chain.Add(time);
        time += 60;
    }
}

// If far fewer miners turn up than the launch target assumes, the target
// eases every block and can fall all the way to powLimit, so the chain
// cannot stall.
BOOST_AUTO_TEST_CASE(quidpay_launch_low_hashrate_does_not_stall)
{
    const Consensus::Params params = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    const arith_uint256 pow_limit{UintToArith256(params.powLimit)};

    // Returns the height from which blocks take at most twice the target
    // spacing, and how long after launch that is.
    const auto simulate = [&](double hashrate, const char* label) {
        LaunchChain chain{params, 400, 1'796'601'600};
        double clock{1'800'000'000};
        int on_pace_height{0};
        double on_pace_seconds{0};
        double first_block_seconds{0};
        for (int height = 1; height <= 300; ++height) {
            const arith_uint256 target{chain.NextTarget()};
            BOOST_REQUIRE(target <= pow_limit);
            const double seconds{std::max(1.0, ExpectedHashes(target) / hashrate)};
            if (height == 1) first_block_seconds = seconds;
            if (on_pace_height == 0 && seconds <= 2 * params.nPowTargetSpacing) {
                on_pace_height = height;
                on_pace_seconds = clock - 1'800'000'000;
            }
            clock += seconds;
            chain.Add(static_cast<uint32_t>(clock));
        }
        BOOST_TEST_MESSAGE(strprintf("%s: block 1 takes %.0f s, blocks are within twice the target spacing from height %d, %.1f hours after launch",
                                     label, first_block_seconds, on_pace_height, on_pace_seconds / 3600));
        // Each block eases by at most the down limit (32%, plus rounding).
        for (size_t i = 2; i < chain.count; ++i) {
            arith_uint256 prev, cur;
            prev.SetCompact(chain.blocks[i - 1].nBits);
            cur.SetCompact(chain.blocks[i].nBits);
            BOOST_CHECK(cur * 100 <= prev * 133);
        }
        return std::pair{on_pace_height, on_pace_seconds};
    };
    // A tenth of the hashrate the launch target assumes (one ordinary laptop).
    const auto [tenth_height, tenth_seconds] = simulate(2'000.0, "2,000 H/s");
    BOOST_CHECK(tenth_height > 0 && tenth_height <= 40);
    BOOST_CHECK_LE(tenth_seconds, 3 * 3600);
    // A hundredth (one slow thread): slow, but it still recovers.
    const auto [hundredth_height, hundredth_seconds] = simulate(200.0, "200 H/s");
    BOOST_CHECK(hundredth_height > 0 && hundredth_height <= 80);
    BOOST_CHECK_LE(hundredth_seconds, 30 * 3600);
}

// A sudden jump in hashrate at launch: 100 times what the launch target
// assumes. Difficulty must catch up within minutes, and the short early window
// must do so sooner than the normal window would.
BOOST_AUTO_TEST_CASE(quidpay_launch_hashrate_jump_catches_up)
{
    const Consensus::Params launch_params = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    Consensus::Params long_window_params{launch_params};
    long_window_params.nPowEarlyBlocks = 0;
    long_window_params.nPowEarlyAveragingWindow = 0;
    const double hashrate{2'000'000.0};

    const auto simulate = [&](const Consensus::Params& params, const char* label) {
        LaunchChain chain{params, 400, 1'796'601'600};
        double clock{1'800'000'000};
        int caught_up_height{0};
        double caught_up_seconds{0};
        for (int height = 1; height <= 300; ++height) {
            const arith_uint256 target{chain.NextTarget()};
            // Timestamps have one-second resolution and must move forward.
            const double seconds{std::max(1.0, ExpectedHashes(target) / hashrate)};
            if (caught_up_height == 0 && seconds >= params.nPowTargetSpacing / 2.0) {
                caught_up_height = height;
                caught_up_seconds = clock - 1'800'000'000;
            }
            clock += seconds;
            chain.Add(static_cast<uint32_t>(clock));
        }
        BOOST_TEST_MESSAGE(strprintf("%s: blocks reach half the target spacing at height %d, %.1f minutes after launch",
                                     label, caught_up_height, caught_up_seconds / 60));
        // Each block is at most 16% harder than the one before (plus rounding).
        for (size_t i = 2; i < chain.count; ++i) {
            arith_uint256 prev, cur;
            prev.SetCompact(chain.blocks[i - 1].nBits);
            cur.SetCompact(chain.blocks[i].nBits);
            BOOST_CHECK(cur * 100 >= prev * 83);
        }
        return std::pair{caught_up_height, caught_up_seconds};
    };
    const auto [early_height, early_seconds] = simulate(launch_params, "8-block early window");
    const auto [long_height, long_seconds] = simulate(long_window_params, "17-block window");
    BOOST_CHECK(early_height > 0 && early_height <= 120);
    BOOST_CHECK_LE(early_seconds, 15 * 60);
    BOOST_CHECK_LE(early_height, long_height);
    BOOST_CHECK_LE(early_seconds, long_seconds);
}

// Once the window is full and past the early blocks, the launch rule is the
// plain moving-average rule: same result as parameters without launch rules.
BOOST_AUTO_TEST_CASE(quidpay_launch_rule_matches_steady_state_rule)
{
    const Consensus::Params launch_params = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    const Consensus::Params plain_params{WithoutLaunchRules(launch_params)};
    LaunchChain chain{launch_params, 1700, 1'796'601'600};
    uint32_t time{1'800'000'000};
    for (int height = 1; height <= 1600; ++height) {
        if (height > 1440 + 17 + 11) {
            BOOST_CHECK_EQUAL(GetNextWorkRequired(&chain.Tip(), nullptr, launch_params),
                              GetNextWorkRequired(&chain.Tip(), nullptr, plain_params));
        }
        chain.Add(time);
        time += 1 + m_rng.randrange(150);
    }
}

BOOST_AUTO_TEST_SUITE_END()
