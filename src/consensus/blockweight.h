// Copyright (c) 2026-present QUIDPAY
// Copyright (c) 2026 The Quidpay developers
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
 * Quidpay adaptive block weight.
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
    // penalty = ceil(s * e^2 / n^2), with e = weight - n < n, computed exactly in
    // 64-bit integers (no compiler-specific 128-bit type, so every platform agrees):
    //   ceil(x * e / n^2) = ceil(ceil(x * e / n) / n), with x = s * e
    //   x * e / n = qx * e + rx * e / n, with x = qx * n + rx
    // qx * e < x and rx * e < n^2 fit in 64 bits when x fits and n < 2^32.
    const uint64_t s{static_cast<uint64_t>(subsidy)};
    const uint64_t e{weight - penalty_free};
    const uint64_t n{penalty_free};
    // Consensus inputs are far inside these bounds (n <= 8,000,000, subsidy <= 40 QPAY);
    // anything outside them gets no subsidy rather than an inexact one.
    if (n > UINT32_MAX || s > UINT64_MAX / e) return 0;
    const uint64_t x{s * e};
    const uint64_t qx{x / n};
    const uint64_t rx{x % n};
    const uint64_t t{qx * e + (rx * e + n - 1) / n};
    const uint64_t penalty{(t + n - 1) / n};
    return subsidy - static_cast<CAmount>(penalty);
}

#endif // BITCOIN_CONSENSUS_BLOCKWEIGHT_H
