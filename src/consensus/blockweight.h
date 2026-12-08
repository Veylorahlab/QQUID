// Copyright (c) 2026-present QQUID
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_CONSENSUS_BLOCKWEIGHT_H
#define BITCOIN_CONSENSUS_BLOCKWEIGHT_H

#include <consensus/amount.h>
#include <consensus/consensus.h>

#include <algorithm>
#include <cstdint>
#include <vector>

/**
 * QQuid adaptive block weight.
 *
 * Every block has a penalty-free weight N and a hard limit of 2N (never above
 * MAX_BLOCK_WEIGHT). N is fixed for a period of blocks and recomputed at each
 * period boundary from the median weight of the blocks in the preceding window:
 *
 *   N_0 = BLOCK_WEIGHT_PENALTY_FREE_FLOOR
 *   N_p = clamp(median(window), FLOOR, min(N_{p-1} * 11 / 10, MAX_BLOCK_WEIGHT / 2))
 *
 * A block heavier than N may still be valid (up to 2N), but its coinbase may
 * claim less of the subsidy: subsidy * (1 - ((W - N) / N)^2). Fees are not
 * penalized. This makes it costly for miners to inflate the median.
 */

/** Penalty-free weight at launch and the lowest it can ever fall to. */
static constexpr uint64_t BLOCK_WEIGHT_PENALTY_FREE_FLOOR{4'000'000};
/** Growth cap per period: N may rise by at most 10% per period. */
static constexpr uint64_t BLOCK_WEIGHT_GROWTH_NUM{11};
static constexpr uint64_t BLOCK_WEIGHT_GROWTH_DEN{10};

static_assert(2 * BLOCK_WEIGHT_PENALTY_FREE_FLOOR <= MAX_BLOCK_WEIGHT);

/** Median of block weights (lower median for even sizes). Empty input returns 0. */
inline uint64_t BlockWeightMedian(std::vector<uint64_t> weights)
{
    if (weights.empty()) return 0;
    const auto mid{weights.begin() + (weights.size() - 1) / 2};
    std::nth_element(weights.begin(), mid, weights.end());
    return *mid;
}

/** Penalty-free weight for the next period, given the previous one and the window median. */
inline uint64_t NextPenaltyFreeWeight(uint64_t prev_penalty_free, uint64_t window_median)
{
    const uint64_t grow_cap{std::min<uint64_t>(prev_penalty_free * BLOCK_WEIGHT_GROWTH_NUM / BLOCK_WEIGHT_GROWTH_DEN,
                                               MAX_BLOCK_WEIGHT / 2)};
    return std::clamp<uint64_t>(window_median, BLOCK_WEIGHT_PENALTY_FREE_FLOOR, std::max(grow_cap, BLOCK_WEIGHT_PENALTY_FREE_FLOOR));
}

/** Hard weight limit for a block whose penalty-free weight is penalty_free. */
inline uint64_t MaxBlockWeightFor(uint64_t penalty_free)
{
    return std::min<uint64_t>(2 * penalty_free, MAX_BLOCK_WEIGHT);
}

/**
 * Subsidy a block of the given weight may claim. Returns the full subsidy at or
 * below penalty_free, zero at or above 2 * penalty_free, and a quadratic
 * reduction in between (rounded so the miner never gets more than the exact value).
 */
inline CAmount PenalizedSubsidy(CAmount subsidy, uint64_t weight, uint64_t penalty_free)
{
    if (subsidy <= 0 || weight <= penalty_free) return subsidy;
    if (weight >= 2 * penalty_free) return 0;
    const unsigned __int128 excess{weight - penalty_free};
    const unsigned __int128 n{penalty_free};
    const unsigned __int128 s{static_cast<uint64_t>(subsidy)};
    // penalty = ceil(s * excess^2 / n^2)
    const unsigned __int128 num{s * excess * excess};
    const unsigned __int128 den{n * n};
    const unsigned __int128 penalty{(num + den - 1) / den};
    return subsidy - static_cast<CAmount>(penalty);
}

#endif // BITCOIN_CONSENSUS_BLOCKWEIGHT_H
