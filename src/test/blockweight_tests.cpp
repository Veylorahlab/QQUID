// Copyright (c) 2026-present QUIDPAY
// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <arith_uint256.h>
#include <chain.h>
#include <consensus/blockweight.h>
#include <consensus/params.h>
#include <consensus/validation.h>
#include <node/miner.h>
#include <pow.h>
#include <primitives/block.h>
#include <random.h>
#include <script/script.h>
#include <test/util/setup_common.h>
#include <uint256.h>
#include <validation.h>

#include <boost/test/unit_test.hpp>

#include <deque>
#include <vector>

BOOST_FIXTURE_TEST_SUITE(blockweight_tests, BasicTestingSetup)

BOOST_AUTO_TEST_CASE(median)
{
    BOOST_CHECK_EQUAL(BlockWeightMedian({}), 0U);
    BOOST_CHECK_EQUAL(BlockWeightMedian({5}), 5U);
    BOOST_CHECK_EQUAL(BlockWeightMedian({9, 1, 5}), 5U);
    BOOST_CHECK_EQUAL(BlockWeightMedian({4, 1, 3, 2}), 2U); // lower median
}

BOOST_AUTO_TEST_CASE(next_penalty_free_weight)
{
    constexpr uint64_t F{BLOCK_WEIGHT_PENALTY_FREE_FLOOR};
    // Small blocks never push the limit below the floor.
    BOOST_CHECK_EQUAL(NextPenaltyFreeWeight(F, 0), F);
    BOOST_CHECK_EQUAL(NextPenaltyFreeWeight(F, 1'000), F);
    // Growth is capped at 10% per period.
    BOOST_CHECK_EQUAL(NextPenaltyFreeWeight(F, F * 2), F * 11 / 10);
    BOOST_CHECK_EQUAL(NextPenaltyFreeWeight(F, F + 100), F + 100);
    // Shrinking follows the median down to the floor.
    BOOST_CHECK_EQUAL(NextPenaltyFreeWeight(10'000'000, 5'000'000), 5'000'000U);
    BOOST_CHECK_EQUAL(NextPenaltyFreeWeight(10'000'000, 1'000), F);
    // Never above half the hard ceiling, however long the growth runs.
    uint64_t n{F};
    for (int i = 0; i < 1000; ++i) n = NextPenaltyFreeWeight(n, MAX_BLOCK_WEIGHT);
    BOOST_CHECK_EQUAL(n, MAX_BLOCK_WEIGHT / 2);
    BOOST_CHECK_EQUAL(MaxBlockWeightFor(n), MAX_BLOCK_WEIGHT);
    BOOST_CHECK_EQUAL(MaxBlockWeightFor(F), 2 * F);
}

BOOST_AUTO_TEST_CASE(subsidy_penalty)
{
    constexpr CAmount S{40 * COIN};
    constexpr uint64_t N{BLOCK_WEIGHT_PENALTY_FREE_FLOOR};
    BOOST_CHECK_EQUAL(PenalizedSubsidy(S, 0, N), S);
    BOOST_CHECK_EQUAL(PenalizedSubsidy(S, N, N), S);
    BOOST_CHECK_EQUAL(PenalizedSubsidy(S, 2 * N, N), 0);
    BOOST_CHECK_EQUAL(PenalizedSubsidy(S, 3 * N, N), 0);
    // 50% over the free weight costs (0.5)^2 = 25% of the subsidy.
    BOOST_CHECK_EQUAL(PenalizedSubsidy(S, N + N / 2, N), S * 3 / 4);
    // 10% over costs 1%.
    BOOST_CHECK_EQUAL(PenalizedSubsidy(S, N + N / 10, N), S * 99 / 100);
    // One weight unit over rounds the penalty up to at least 1 quidlet.
    BOOST_CHECK_EQUAL(PenalizedSubsidy(S, N + 1, N), S - 1);
    // Monotonic: heavier never pays more.
    CAmount prev{S};
    for (uint64_t w = N; w <= 2 * N; w += N / 64) {
        const CAmount cur{PenalizedSubsidy(S, w, N)};
        BOOST_CHECK(cur <= prev);
        prev = cur;
    }
    BOOST_CHECK_EQUAL(PenalizedSubsidy(0, 2 * N, N), 0);
}

BOOST_AUTO_TEST_CASE(subsidy_penalty_tail_emission)
{
    // The size penalty applies to the 0.625 QPAY tail exactly as to earlier
    // stages, at the largest penalty-free weight too.
    constexpr CAmount T{TAIL_EMISSION};
    for (const uint64_t N : {uint64_t{BLOCK_WEIGHT_PENALTY_FREE_FLOOR}, uint64_t{MAX_BLOCK_WEIGHT / 2}}) {
        BOOST_CHECK_EQUAL(PenalizedSubsidy(T, N, N), T);
        BOOST_CHECK_EQUAL(PenalizedSubsidy(T, N + N / 2, N), T * 3 / 4);
        BOOST_CHECK_EQUAL(PenalizedSubsidy(T, N + N / 10, N), T * 99 / 100);
        BOOST_CHECK_EQUAL(PenalizedSubsidy(T, N + 1, N), T - 1);
        BOOST_CHECK(PenalizedSubsidy(T, 2 * N - 1, N) < T / 10000);
        BOOST_CHECK_EQUAL(PenalizedSubsidy(T, 2 * N, N), 0);
        CAmount prev{T};
        for (uint64_t w = N; w <= 2 * N; w += N / 256) {
            const CAmount cur{PenalizedSubsidy(T, w, N)};
            BOOST_CHECK(cur >= 0 && cur <= prev);
            prev = cur;
        }
    }
}

namespace {
struct FakeChain {
    //! Distinct per chain: the limit cache is keyed by block hash.
    explicit FakeChain(uint8_t tag) : m_tag{tag} {}
    uint8_t m_tag;
    std::deque<CBlockIndex> index;
    std::deque<uint256> hashes;
    CBlockIndex* Tip() { return index.empty() ? nullptr : &index.back(); }
    void Add(uint32_t weight)
    {
        CBlockIndex* prev{Tip()};
        index.emplace_back();
        CBlockIndex& b{index.back()};
        hashes.emplace_back(uint256{static_cast<uint8_t>(0)});
        // Unique hash per block (height in the first bytes).
        const int h{prev ? prev->nHeight + 1 : 0};
        uint256& hash{hashes.back()};
        hash.data()[0] = h & 0xff;
        hash.data()[1] = (h >> 8) & 0xff;
        hash.data()[2] = (h >> 16) & 0xff;
        hash.data()[31] = m_tag;
        b.phashBlock = &hash;
        b.pprev = prev;
        b.nHeight = h;
        b.nBlockWeight = weight;
        b.BuildSkip();
    }
};
} // namespace

BOOST_AUTO_TEST_CASE(chain_limit_tracks_median_with_growth_cap)
{
    Consensus::Params params;
    params.nBlockWeightPeriod = 10;
    params.nBlockWeightWindow = 30;
    constexpr uint64_t F{BLOCK_WEIGHT_PENALTY_FREE_FLOOR};

    FakeChain chain{0xa1};
    // Genesis and the first period use the floor.
    BOOST_CHECK_EQUAL(GetPenaltyFreeBlockWeight(nullptr, params), F);
    for (int i = 0; i < 10; ++i) {
        BOOST_CHECK_EQUAL(GetPenaltyFreeBlockWeight(chain.Tip(), params), F);
        chain.Add(1'000);
    }
    // Small blocks keep it at the floor.
    BOOST_CHECK_EQUAL(GetPenaltyFreeBlockWeight(chain.Tip(), params), F);

    // Full 8M blocks for a long time: grows 10% per period, capped at the ceiling / 2.
    uint64_t expected{F};
    for (int period = 1; period < 40; ++period) {
        for (int i = 0; i < 10; ++i) chain.Add(MAX_BLOCK_WEIGHT);
        // Median of the last 30 blocks is MAX_BLOCK_WEIGHT once the window is full of them.
        expected = std::min<uint64_t>(expected * 11 / 10, MAX_BLOCK_WEIGHT / 2);
        if (period < 3) {
            // Window still holds some small blocks at first.
            continue;
        }
        BOOST_CHECK(GetPenaltyFreeBlockWeight(chain.Tip(), params) <= expected);
    }
    BOOST_CHECK_EQUAL(GetPenaltyFreeBlockWeight(chain.Tip(), params), MAX_BLOCK_WEIGHT / 2);

    // Usage drops: limit falls back to the floor once the window is small blocks.
    for (int i = 0; i < 40; ++i) chain.Add(1'000);
    BOOST_CHECK_EQUAL(GetPenaltyFreeBlockWeight(chain.Tip(), params), F);

}

BOOST_AUTO_TEST_CASE(chain_limit_one_period_growth)
{
    Consensus::Params params;
    params.nBlockWeightPeriod = 10;
    params.nBlockWeightWindow = 10;
    constexpr uint64_t F{BLOCK_WEIGHT_PENALTY_FREE_FLOOR};
    FakeChain chain{0xa2};
    for (int i = 0; i < 10; ++i) chain.Add(5'000'000);
    // Median 5M, previous 4M: capped at 4.4M.
    BOOST_CHECK_EQUAL(GetPenaltyFreeBlockWeight(chain.Tip(), params), F * 11 / 10);
    for (int i = 0; i < 10; ++i) chain.Add(4'200'000);
    // Median 4.2M is under the 4.84M cap, so it is used directly.
    BOOST_CHECK_EQUAL(GetPenaltyFreeBlockWeight(chain.Tip(), params), 4'200'000U);
}

BOOST_AUTO_TEST_CASE(limit_cache_reset_and_missing_weights)
{
    Consensus::Params params;
    params.nBlockWeightPeriod = 10;
    params.nBlockWeightWindow = 10;

    ResetPenaltyFreeBlockWeightCache();
    BOOST_CHECK_EQUAL(PenaltyFreeBlockWeightCacheSize(), 0U);
    FakeChain chain{0xa3};
    for (int i = 0; i < 30; ++i) chain.Add(5'000'000);
    BOOST_CHECK_EQUAL(GetPenaltyFreeBlockWeight(chain.Tip(), params), 5'000'000U);
    // Boundaries 9, 19 and 29: 4.4M (growth cap), 4.84M (growth cap), then the 5M median.
    BOOST_CHECK(PenaltyFreeBlockWeightCacheSize() > 0);
    const size_t cached{PenaltyFreeBlockWeightCacheSize()};
    // Asking again uses the cache and adds nothing.
    BOOST_CHECK_EQUAL(GetPenaltyFreeBlockWeight(chain.Tip(), params), 5'000'000U);
    BOOST_CHECK_EQUAL(PenaltyFreeBlockWeightCacheSize(), cached);
    // The cache can be emptied, and the result is the same when worked out again.
    ResetPenaltyFreeBlockWeightCache();
    BOOST_CHECK_EQUAL(PenaltyFreeBlockWeightCacheSize(), 0U);
    BOOST_CHECK_EQUAL(GetPenaltyFreeBlockWeight(chain.Tip(), params), 5'000'000U);

    // A block whose data has not arrived has weight 0: the result is not
    // trusted, so TryGet says so and nothing is cached.
    ResetPenaltyFreeBlockWeightCache();
    FakeChain gap{0xa4};
    for (int i = 0; i < 30; ++i) gap.Add(i == 15 ? 0 : 5'000'000);
    BOOST_CHECK(!TryGetPenaltyFreeBlockWeight(gap.Tip(), params).has_value());
    // The boundary before the gap (height 9) is complete and may be cached; the
    // ones after it are not.
    BOOST_CHECK(PenaltyFreeBlockWeightCacheSize() <= 1U);
    BOOST_CHECK(TryGetPenaltyFreeBlockWeight(chain.Tip(), params).has_value());
    ResetPenaltyFreeBlockWeightCache();
}

BOOST_AUTO_TEST_CASE(limit_cache_is_bounded)
{
    Consensus::Params params;
    params.nBlockWeightPeriod = 1;
    params.nBlockWeightWindow = 1;
    ResetPenaltyFreeBlockWeightCache();
    // With a period of one block every block is a boundary, so a long chain
    // would add one entry per block. The cache is cleared when it fills up.
    FakeChain chain{0xa5};
    for (int i = 0; i < 12'000; ++i) chain.Add(1'000);
    for (int i = 0; i < 12'000; i += 97) {
        CBlockIndex* b{&chain.index[i]};
        GetPenaltyFreeBlockWeight(b, params);
        BOOST_CHECK(PenaltyFreeBlockWeightCacheSize() <= 10'000U);
    }
    GetPenaltyFreeBlockWeight(chain.Tip(), params);
    BOOST_CHECK(PenaltyFreeBlockWeightCacheSize() <= 10'000U);
    ResetPenaltyFreeBlockWeightCache();
}

BOOST_AUTO_TEST_SUITE_END()

// Block-level checks against the real validation code.
BOOST_AUTO_TEST_SUITE(blockweight_validation_tests)

namespace {
CBlock MakeHeavyBlock(TestChain100Setup& setup, size_t padding_bytes, CAmount coinbase_reduction)
{
    Chainstate& chainstate{setup.m_node.chainman->ActiveChainstate()};
    node::BlockAssembler::Options options;
    options.coinbase_output_script = CScript() << OP_TRUE;
    CBlock block{node::BlockAssembler{chainstate, nullptr, options}.CreateNewBlock()->block};
    CMutableTransaction coinbase{*block.vtx[0]};
    coinbase.vout[0].nValue -= coinbase_reduction;
    CScript padding;
    padding << OP_RETURN;
    padding.insert(padding.end(), padding_bytes, 0x00);
    coinbase.vout.emplace_back(0, padding);
    block.vtx[0] = MakeTransactionRef(std::move(coinbase));
    node::RegenerateCommitments(block, *setup.m_node.chainman);
    return block;
}

BlockValidationState Check(TestChain100Setup& setup, const CBlock& block)
{
    LOCK(cs_main);
    return TestBlockValidity(setup.m_node.chainman->ActiveChainstate(), block, /*check_pow=*/false, /*check_merkle_root=*/true);
}
} // namespace

BOOST_FIXTURE_TEST_CASE(penalty_and_hard_limit, TestChain100Setup)
{
    const auto& consensus{m_node.chainman->GetConsensus()};
    const CBlockIndex* tip{WITH_LOCK(cs_main, return m_node.chainman->ActiveChain().Tip())};
    const uint64_t n{GetPenaltyFreeBlockWeight(tip, consensus)};
    BOOST_CHECK_EQUAL(n, BLOCK_WEIGHT_PENALTY_FREE_FLOOR);
    const CAmount subsidy{GetBlockSubsidy(tip->nHeight + 1, consensus)};

    // About 1.5 MB of non-witness data: weight about 6M, between N and 2N.
    CBlock heavy{MakeHeavyBlock(*this, 1'500'000, 0)};
    const uint64_t weight{static_cast<uint64_t>(GetBlockWeight(heavy))};
    BOOST_REQUIRE(weight > n && weight < 2 * n);
    const CAmount penalty{subsidy - PenalizedSubsidy(subsidy, weight, n)};
    BOOST_REQUIRE(penalty > 0);

    // Full subsidy is rejected.
    BOOST_CHECK_EQUAL(Check(*this, heavy).GetRejectReason(), "bad-cb-amount");
    // Paying the penalty makes it valid.
    CBlock paid{MakeHeavyBlock(*this, 1'500'000, penalty)};
    BOOST_CHECK_EQUAL(GetBlockWeight(paid), GetBlockWeight(heavy));
    BOOST_CHECK(Check(*this, paid).IsValid());
    // One quidlet short of the penalty is still rejected.
    CBlock almost{MakeHeavyBlock(*this, 1'500'000, penalty - 1)};
    BOOST_CHECK_EQUAL(Check(*this, almost).GetRejectReason(), "bad-cb-amount");

    // Above 2N the block is invalid whatever the coinbase claims.
    CBlock too_heavy{MakeHeavyBlock(*this, 2'100'000, subsidy)};
    BOOST_REQUIRE(static_cast<uint64_t>(GetBlockWeight(too_heavy)) > 2 * n);
    BOOST_CHECK_EQUAL(Check(*this, too_heavy).GetRejectReason(), "bad-blk-weight-adaptive");

    // A normal block at or under N needs no reduction.
    CBlock normal{MakeHeavyBlock(*this, 100'000, 0)};
    BOOST_CHECK(Check(*this, normal).IsValid());
}

BOOST_FIXTURE_TEST_CASE(over_limit_block_rejected_on_arrival, TestChain100Setup)
{
    // A block over its adaptive hard limit is refused when it arrives, before it
    // is written to disk or any of its transactions are checked.
    CBlock too_heavy{MakeHeavyBlock(*this, 2'100'000, 0)};
    const int height{WITH_LOCK(cs_main, return m_node.chainman->ActiveChain().Height()) + 1};
    while (!CheckProofOfWork(too_heavy, m_node.chainman->GetConsensus(), height)) ++too_heavy.nNonce;
    const uint256 hash{too_heavy.GetHash()};
    bool new_block{false};
    m_node.chainman->ProcessNewBlock(std::make_shared<const CBlock>(too_heavy), /*force_processing=*/true, /*min_pow_checked=*/true, &new_block);
    BOOST_CHECK(!new_block);
    LOCK(cs_main);
    const CBlockIndex* index{m_node.chainman->m_blockman.LookupBlockIndex(hash)};
    BOOST_REQUIRE(index != nullptr);
    BOOST_CHECK(index->nStatus & BLOCK_FAILED_VALID);
    BOOST_CHECK(!(index->nStatus & BLOCK_HAVE_DATA));
    BOOST_CHECK(m_node.chainman->ActiveChain().Tip()->GetBlockHash() != hash);
}

BOOST_AUTO_TEST_CASE(penalized_subsidy_matches_exact_math)
{
    // The 64-bit computation must equal ceil(s * e^2 / n^2) exactly.
    FastRandomContext rng{/*fDeterministic=*/true};
    for (int i = 0; i < 200000; ++i) {
        const uint64_t n{1 + rng.randrange(MAX_BLOCK_WEIGHT / 2)};
        const uint64_t w{n + rng.randrange(n + 1)};
        const CAmount s{static_cast<CAmount>(rng.randrange(uint64_t{40} * COIN + 1))};
        const CAmount got{PenalizedSubsidy(s, w, n)};
        if (w <= n || s == 0) {
            BOOST_CHECK_EQUAL(got, s);
            continue;
        }
        if (w >= 2 * n) {
            BOOST_CHECK_EQUAL(got, 0);
            continue;
        }
        const arith_uint256 e{w - n};
        const arith_uint256 num{arith_uint256{static_cast<uint64_t>(s)} * e * e};
        const arith_uint256 den{arith_uint256{n} * arith_uint256{n}};
        const arith_uint256 penalty{(num + den - 1) / den};
        BOOST_CHECK_EQUAL(got, s - static_cast<CAmount>(penalty.GetLow64()));
    }
}

BOOST_AUTO_TEST_SUITE_END()
