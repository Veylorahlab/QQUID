// Copyright (c) 2010 Satoshi Nakamoto
// Copyright (c) 2009-present The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <chainparamsbase.h>

#include <common/args.h>
#include <tinyformat.h>
#include <util/chaintype.h>

#include <cassert>

void SetupChainParamsBaseOptions(ArgsManager& argsman)
{
    argsman.AddArg("-chain=<chain>", "Use the chain <chain> (default: main). Allowed values: " LIST_CHAIN_NAMES, ArgsManager::ALLOW_ANY, OptionsCategory::CHAINPARAMS);
    argsman.AddArg("-regtest", "Enter regression test mode, which uses a special chain in which blocks can be solved instantly. "
                 "This is intended for regression testing tools and app development. Equivalent to -chain=regtest.", ArgsManager::ALLOW_ANY | ArgsManager::DEBUG_ONLY, OptionsCategory::CHAINPARAMS);
    argsman.AddArg("-testactivationheight=name@height.", "Set the activation height of 'name' (segwit, bip34, dersig, cltv, csv). (regtest-only)", ArgsManager::ALLOW_ANY | ArgsManager::DEBUG_ONLY, OptionsCategory::DEBUG_TEST);
    argsman.AddArg("-testcheckpoint=height@hash", "Require the block at 'height' to have the hash 'hash', as a checkpoint does on mainnet. May be given more than once. (regtest-only)", ArgsManager::ALLOW_ANY | ArgsManager::DEBUG_ONLY, OptionsCategory::DEBUG_TEST);
    argsman.AddArg("-launchtime=<t>", "Reject blocks after genesis whose timestamp is before this time, in seconds since the epoch (regtest-only, default: 0, no rule)", ArgsManager::ALLOW_ANY | ArgsManager::DEBUG_ONLY, OptionsCategory::CHAINPARAMS);
    argsman.AddArg("-pqstrongschemes", "Accept signatures for ML-DSA-65, ML-DSA-87 and SLH-DSA keys only, as mainnet does (regtest-only, default: 0)", ArgsManager::ALLOW_ANY | ArgsManager::DEBUG_ONLY, OptionsCategory::CHAINPARAMS);
    argsman.AddArg("-pqaddressesonly", "Make the wallet issue bech32pq addresses only, as on mainnet (regtest-only, default: 0)", ArgsManager::ALLOW_ANY | ArgsManager::DEBUG_ONLY, OptionsCategory::CHAINPARAMS);
    argsman.AddArg("-pqrecoverykeys", "Give new bech32pq wallet addresses an SLH-DSA recovery key, as on mainnet (regtest-only, default: 0)", ArgsManager::ALLOW_ANY | ArgsManager::DEBUG_ONLY, OptionsCategory::CHAINPARAMS);
    argsman.AddArg("-slowstartblocks=<n>", "Raise the block subsidy in equal steps over the first n blocks (regtest-only, default: 0, no slow start)", ArgsManager::ALLOW_ANY | ArgsManager::DEBUG_ONLY, OptionsCategory::CHAINPARAMS);
    argsman.AddArg("-scriptsigrulesheight=<n>", "Set the height from which scriptSigs must be push-only with minimal pushes and a clean stack (regtest-only, default: never; mainnet and testnet: 0). Blocks already stored are not rechecked: use a fresh data directory or -reindex after changing it.", ArgsManager::ALLOW_ANY | ArgsManager::DEBUG_ONLY | ArgsManager::DISALLOW_NEGATION | ArgsManager::DISALLOW_ELISION, OptionsCategory::DEBUG_TEST);
    argsman.AddArg("-auxpowactivationheight=<height|never>", "Set the AuxPoW activation height (regtest-only, default: 0). Use 'never' to disable activation. Also controls the yespower-to-scrypt switch, difficulty rules, and post-activation PQ script rules. Use a fresh datadir when changing rules for existing blocks.", ArgsManager::ALLOW_ANY | ArgsManager::DEBUG_ONLY | ArgsManager::DISALLOW_NEGATION | ArgsManager::DISALLOW_ELISION, OptionsCategory::DEBUG_TEST);
    argsman.AddArg("-testnet", "Use the testnet chain. Equivalent to -chain=test.", ArgsManager::ALLOW_ANY, OptionsCategory::CHAINPARAMS);
    argsman.AddArg("-vbparams=deployment:start:end[:min_activation_height]", "Use given start/end times and min_activation_height for specified version bits deployment (regtest-only)", ArgsManager::ALLOW_ANY | ArgsManager::DEBUG_ONLY, OptionsCategory::CHAINPARAMS);
}

static std::unique_ptr<CBaseChainParams> globalChainBaseParams;

const CBaseChainParams& BaseParams()
{
    assert(globalChainBaseParams);
    return *globalChainBaseParams;
}

/**
 * Port numbers for incoming Tor connections (8756, 18756, 18779) have been
 * chosen arbitrarily to keep ranges of used ports tight.
 */
std::unique_ptr<CBaseChainParams> CreateBaseChainParams(const ChainType chain)
{
    switch (chain) {
    case ChainType::MAIN:
        return std::make_unique<CBaseChainParams>("", 7585);
    case ChainType::TESTNET:
        return std::make_unique<CBaseChainParams>("testnet", 17585);
    case ChainType::REGTEST:
        return std::make_unique<CBaseChainParams>("regtest", 17595);
    }
    assert(false);
}

void SelectBaseParams(const ChainType chain)
{
    globalChainBaseParams = CreateBaseChainParams(chain);
    gArgs.SelectConfigNetwork(ChainTypeToString(chain));
}
