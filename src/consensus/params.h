// Copyright (c) 2009-2010 Satoshi Nakamoto
// Copyright (c) 2009-2022 The Bitcoin Core developers
// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_CONSENSUS_PARAMS_H
#define BITCOIN_CONSENSUS_PARAMS_H

#include <uint256.h>

#include <array>
#include <chrono>
#include <limits>
#include <map>
#include <optional>
#include <vector>

namespace Consensus {

static constexpr int AUXPOW_DISABLED = std::numeric_limits<int>::max();

/**
 * A buried deployment is one where the height of the activation has been hardcoded into
 * the client implementation long after the consensus change has activated. See BIP 90.
 */
enum BuriedDeployment : int16_t {
    // buried deployments get negative values to avoid overlap with DeploymentPos
    DEPLOYMENT_HEIGHTINCB = std::numeric_limits<int16_t>::min(),
    DEPLOYMENT_CLTV,
    DEPLOYMENT_DERSIG,
    DEPLOYMENT_CSV,
    DEPLOYMENT_SEGWIT,
};
constexpr bool ValidDeployment(BuriedDeployment dep) { return dep <= DEPLOYMENT_SEGWIT; }

enum DeploymentPos : uint16_t {
    DEPLOYMENT_TESTDUMMY,
    // NOTE: Also add new deployments to VersionBitsDeploymentInfo in deploymentinfo.cpp
    MAX_VERSION_BITS_DEPLOYMENTS
};
constexpr bool ValidDeployment(DeploymentPos dep) { return dep < MAX_VERSION_BITS_DEPLOYMENTS; }

/**
 * Struct for each individual consensus rule change using BIP9.
 */
struct BIP9Deployment {
    /** Bit position to select the particular bit in nVersion. */
    int bit{28};
    /** Start MedianTime for version bits miner confirmation. Can be a date in the past */
    int64_t nStartTime{NEVER_ACTIVE};
    /** Timeout/expiry MedianTime for the deployment attempt. */
    int64_t nTimeout{NEVER_ACTIVE};
    /** If lock in occurs, delay activation until at least this block
     *  height.  Note that activation will only occur on a retarget
     *  boundary.
     */
    int min_activation_height{0};
    /** Period of blocks to check signalling in (usually retarget period, ie params.DifficultyAdjustmentInterval()) */
    uint32_t period{2016};
    /**
     * Minimum blocks including miner confirmation of the total of 2016 blocks in a retargeting period,
     * which is also used for BIP9 deployments.
     * Examples: 1916 for 95%, 1512 for testchains.
     */
    uint32_t threshold{1916};

    /** Constant for nTimeout very far in the future. */
    static constexpr int64_t NO_TIMEOUT = std::numeric_limits<int64_t>::max();

    /** Special value for nStartTime indicating that the deployment is always active.
     *  This is useful for testing, as it means tests don't need to deal with the activation
     *  process (which takes at least 3 BIP9 intervals). Only tests that specifically test the
     *  behaviour during activation cannot use this. */
    static constexpr int64_t ALWAYS_ACTIVE = -1;

    /** Special value for nStartTime indicating that the deployment is never active.
     *  This is useful for integrating the code changes for a new feature
     *  prior to deploying it on some or all networks. */
    static constexpr int64_t NEVER_ACTIVE = -2;
};

/**
 * Parameters that influence chain consensus.
 */
struct Params {
    uint256 hashGenesisBlock;
    int nSubsidyHalvingInterval;
    /**
     * Hashes of blocks that
     * - are known to be consensus valid, and
     * - buried in the chain, and
     * - fail if the default script verify flags are applied.
     */
    std::map<uint256, uint32_t> script_flag_exceptions;
    /** Block height and hash at which BIP34 becomes active */
    int BIP34Height;
    uint256 BIP34Hash;
    /** Block height at which BIP65 becomes active */
    int BIP65Height;
    /** Block height at which BIP66 becomes active */
    int BIP66Height;
    /** Block height at which CSV (BIP68, BIP112 and BIP113) becomes active */
    int CSVHeight;
    /** Block height at which Segwit (BIP141, BIP143 and BIP147) becomes active.
     * Note that segwit v0 script rules are enforced on all blocks except the
     * BIP 16 exception blocks. */
    int SegwitHeight;
    /** Block height at which auxpow (and associated signature rules) activates. */
    int nAuxpowStartHeight{AUXPOW_DISABLED};
    /** Quidpay: block height from which the post-quantum script/signature rule
     *  era (strict PQ scripts, witness v1 512-bit, SHA-512 opcodes, all PQ
     *  signature schemes) applies. In the base code this era was tied to AuxPoW
     *  activation; Quidpay separates the two so the new rules apply from genesis
     *  while AuxPoW (scrypt merged mining) stays permanently disabled. */
    int nPQRulesStartHeight{AUXPOW_DISABLED};
    /** Quidpay: block height from which difficulty is retargeted every block
     *  (averaging window of nPowAveragingWindow blocks, median-time based,
     *  clamped by nPowMaxAdjustUp/Down). In the base code this rule was tied to
     *  AuxPoW activation; Quidpay uses it from genesis so difficulty follows
     *  hashrate within minutes and the legacy whole-period retarget (which can
     *  overflow while difficulty is low) is never used. */
    int nPerBlockRetargetHeight{AUXPOW_DISABLED};
    /** Quidpay: block height from which scriptSigs must be push-only with minimal
     *  pushes and every script must leave a clean stack (consensus). This stops
     *  the common third-party txid changes (see doc/quidpay.md for the limits).
     *  0 on mainnet and testnet. */
    int nScriptSigRulesHeight{AUXPOW_DISABLED};
    /** Quidpay adaptive block weight: blocks per period (limit is fixed within a period). */
    int nBlockWeightPeriod{1440};
    /** Quidpay adaptive block weight: number of blocks whose median sets the next period's limit. */
    int nBlockWeightWindow{10080};
    /** Auxpow chain ID (encoded in nVersion bits 16..20 when auxpow is set). */
    int32_t nAuxpowChainId{0};
    /** Enforce strict auxpow chain ID checks. */
    bool fStrictChainId{false};
    /** Don't warn about unknown BIP 9 activations below this height.
     * This prevents us from warning about the CSV and segwit activations. */
    int MinBIP9WarningHeight;
    std::array<BIP9Deployment,MAX_VERSION_BITS_DEPLOYMENTS> vDeployments;
    /** Proof of work parameters */
    uint256 powLimit;
    bool fPowAllowMinDifficultyBlocks;
    /**
     * Enforce BIP94 timewarp attack mitigation. This also enforces
      * the block storm mitigation.
      */
    bool enforce_BIP94;
    bool fPowNoRetargeting;
    /** Fixed genesis PoW is independent of configurable regtest activation. */
    bool fPowGenesisScrypt{false};
    int64_t nPowTargetSpacing;
    int64_t nPowTargetTimespan;
    std::optional<uint32_t> nPowAllowMinDifficultyBlocksAfterHeight;
    int64_t nPowAveragingWindow;
    int64_t nPowMaxAdjustDown;
    int64_t nPowMaxAdjustUp;
    /** Quidpay fair launch: the target of block 1, and of the blocks the
     *  averaging window would need from before block 1. Null means powLimit
     *  and switches the launch rules below off (regtest). powLimit stays the
     *  easiest target the retarget can ever reach. */
    uint256 powStartLimit{};
    /** Quidpay fair launch: blocks at heights 1..nPowEarlyBlocks are retargeted
     *  over nPowEarlyAveragingWindow blocks instead of nPowAveragingWindow. */
    int nPowEarlyBlocks{0};
    int64_t nPowEarlyAveragingWindow{0};
    /** Quidpay fair launch: a block at height 1 or above is invalid when its
     *  timestamp is earlier than this (seconds since the epoch). 0 means no rule. */
    int64_t nLaunchTime{0};
    /** Quidpay: only the stronger signature schemes may be used for new keys.
     *  Falcon-512 and ML-DSA-44 (NIST categories 1 and 2) are left out. */
    bool fPQStrongSchemesOnly{false};
    /** Quidpay: wallets on this network issue only bech32pq addresses, for
     *  receiving and for change. Wallet behaviour, not a consensus rule: the
     *  older address types stay valid to pay to and to spend from. */
    bool fPQAddressesOnly{false};
    /** Quidpay: a new ML-DSA or Falcon bech32pq address, for receiving or for
     *  change, also accepts an SLH-DSA recovery key derived from the same
     *  wallet seed. Wallet behaviour, not a consensus rule. */
    bool fPQRecoveryKeys{false};
    /** Quidpay fair launch: the subsidy of heights 1..nSubsidySlowStartBlocks
     *  rises in equal steps up to the full subsidy. 0 means no slow start. */
    int nSubsidySlowStartBlocks{0};
    std::chrono::seconds PowTargetSpacing() const
    {
        return std::chrono::seconds{nPowTargetSpacing};
    }
    std::chrono::seconds PoWTargetSpacing() const
    {
        return PowTargetSpacing();
    }
    int64_t DifficultyAdjustmentInterval() const { return nPowTargetTimespan / nPowTargetSpacing; }
    int64_t AveragingWindowTimespan() const { return nPowAveragingWindow * PoWTargetSpacing().count(); }
    int64_t MinActualTimespan() const { return (AveragingWindowTimespan() * (100 - nPowMaxAdjustUp)) / 100; }
    int64_t MaxActualTimespan() const { return (AveragingWindowTimespan() * (100 + nPowMaxAdjustDown)) / 100; }
    /** True when the fair launch difficulty rules are in use. */
    bool UsesLaunchPowRules() const { return !powStartLimit.IsNull(); }
    /** Averaging window used to work out the target of the block at this height. */
    int64_t AveragingWindowAt(int64_t height) const
    {
        return (nPowEarlyAveragingWindow > 0 && height <= nPowEarlyBlocks) ? nPowEarlyAveragingWindow : nPowAveragingWindow;
    }
    /** The best chain should have at least this much work */
    uint256 nMinimumChainWork;
    /** By default assume that the signatures in ancestors of this block are valid */
    uint256 defaultAssumeValid;

    int DeploymentHeight(BuriedDeployment dep) const
    {
        switch (dep) {
        case DEPLOYMENT_HEIGHTINCB:
            return BIP34Height;
        case DEPLOYMENT_CLTV:
            return BIP65Height;
        case DEPLOYMENT_DERSIG:
            return BIP66Height;
        case DEPLOYMENT_CSV:
            return CSVHeight;
        case DEPLOYMENT_SEGWIT:
            return SegwitHeight;
        } // no default case, so the compiler can warn about missing cases
        return std::numeric_limits<int>::max();
    }
};

} // namespace Consensus

#endif // BITCOIN_CONSENSUS_PARAMS_H
