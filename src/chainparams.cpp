// Copyright (c) 2010 Satoshi Nakamoto
// Copyright (c) 2009-2022 The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <chainparams.h>

#include <chainparamsbase.h>
#include <common/args.h>
#include <consensus/params.h>
#include <deploymentinfo.h>
#include <logging.h>
#include <tinyformat.h>
#include <util/chaintype.h>
#include <util/strencodings.h>
#include <util/string.h>

#include <cassert>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

using util::SplitString;

void ReadRegTestArgs(const ArgsManager& args, CChainParams::RegTestOptions& options)
{
    if (auto value = args.GetBoolArg("-fastprune")) options.fastprune = *value;
    if (HasTestOption(args, "bip94")) options.enforce_bip94 = true;

    if (const auto value = args.GetArg("-auxpowactivationheight")) {
        if (*value == "never") {
            options.auxpow_start_height = Consensus::AUXPOW_DISABLED;
        } else {
            const auto height = ToIntegral<int32_t>(*value);
            if (!height || *height < 0 || *height >= Consensus::AUXPOW_DISABLED) {
                throw std::runtime_error(strprintf("Invalid value (%s) for -auxpowactivationheight: expected an integer from 0 to %d, or 'never'.", *value, Consensus::AUXPOW_DISABLED - 1));
            }
            options.auxpow_start_height = *height;
        }
        LogInfo("Setting regtest AuxPoW activation height to %s\n", *value);
    }

    if (const auto value = args.GetArg("-scriptsigrulesheight")) {
        const auto height = ToIntegral<int32_t>(*value);
        if (!height || *height < 0 || *height >= Consensus::AUXPOW_DISABLED) {
            throw std::runtime_error(strprintf("Invalid value (%s) for -scriptsigrulesheight: expected an integer from 0 to %d.", *value, Consensus::AUXPOW_DISABLED - 1));
        }
        options.scriptsig_rules_height = *height;
    }

    if (const auto value = args.GetArg("-launchtime")) {
        const auto time = ToIntegral<int64_t>(*value);
        if (!time || *time < 0 || *time > std::numeric_limits<uint32_t>::max()) {
            throw std::runtime_error(strprintf("Invalid value (%s) for -launchtime: expected seconds since the epoch.", *value));
        }
        options.launch_time = *time;
    }

    if (const auto value = args.GetArg("-slowstartblocks")) {
        const auto blocks = ToIntegral<int32_t>(*value);
        if (!blocks || *blocks < 0) {
            throw std::runtime_error(strprintf("Invalid value (%s) for -slowstartblocks: expected a number of blocks.", *value));
        }
        options.subsidy_slow_start_blocks = *blocks;
    }

    options.pq_strong_schemes_only = args.GetBoolArg("-pqstrongschemes", false);
    options.pq_addresses_only = args.GetBoolArg("-pqaddressesonly", false);
    options.pq_recovery_keys = args.GetBoolArg("-pqrecoverykeys", false);

    for (const std::string& arg : args.GetArgs("-testactivationheight")) {
        const auto found{arg.find('@')};
        if (found == std::string::npos) {
            throw std::runtime_error(strprintf("Invalid format (%s) for -testactivationheight=name@height.", arg));
        }

        const auto value{arg.substr(found + 1)};
        const auto height{ToIntegral<int32_t>(value)};
        if (!height || *height < 0 || *height >= std::numeric_limits<int>::max()) {
            throw std::runtime_error(strprintf("Invalid height value (%s) for -testactivationheight=name@height.", arg));
        }

        const auto deployment_name{arg.substr(0, found)};
        if (const auto buried_deployment = GetBuriedDeployment(deployment_name)) {
            options.activation_heights[*buried_deployment] = *height;
        } else {
            throw std::runtime_error(strprintf("Invalid name (%s) for -testactivationheight=name@height.", arg));
        }
    }

    for (const std::string& arg : args.GetArgs("-testcheckpoint")) {
        const auto found{arg.find('@')};
        const auto height{found == std::string::npos ? std::nullopt : ToIntegral<int32_t>(arg.substr(0, found))};
        const auto hash{found == std::string::npos ? std::nullopt : uint256::FromHex(arg.substr(found + 1))};
        if (!height || *height <= 0 || !hash) {
            throw std::runtime_error(strprintf("Invalid format (%s) for -testcheckpoint=height@hash.", arg));
        }
        options.checkpoints[*height] = *hash;
    }

    for (const std::string& strDeployment : args.GetArgs("-vbparams")) {
        std::vector<std::string> vDeploymentParams = SplitString(strDeployment, ':');
        if (vDeploymentParams.size() < 3 || 4 < vDeploymentParams.size()) {
            throw std::runtime_error("Version bits parameters malformed, expecting deployment:start:end[:min_activation_height]");
        }
        CChainParams::VersionBitsParameters vbparams{};
        const auto start_time{ToIntegral<int64_t>(vDeploymentParams[1])};
        if (!start_time) {
            throw std::runtime_error(strprintf("Invalid nStartTime (%s)", vDeploymentParams[1]));
        }
        vbparams.start_time = *start_time;
        const auto timeout{ToIntegral<int64_t>(vDeploymentParams[2])};
        if (!timeout) {
            throw std::runtime_error(strprintf("Invalid nTimeout (%s)", vDeploymentParams[2]));
        }
        vbparams.timeout = *timeout;
        if (vDeploymentParams.size() >= 4) {
            const auto min_activation_height{ToIntegral<int64_t>(vDeploymentParams[3])};
            if (!min_activation_height) {
                throw std::runtime_error(strprintf("Invalid min_activation_height (%s)", vDeploymentParams[3]));
            }
            vbparams.min_activation_height = *min_activation_height;
        } else {
            vbparams.min_activation_height = 0;
        }
        bool found = false;
        for (int j=0; j < (int)Consensus::MAX_VERSION_BITS_DEPLOYMENTS; ++j) {
            if (vDeploymentParams[0] == VersionBitsDeploymentInfo[j].name) {
                options.version_bits_parameters[Consensus::DeploymentPos(j)] = vbparams;
                found = true;
                LogInfo("Setting version bits activation parameters for %s to start=%ld, timeout=%ld, min_activation_height=%d",
                        vDeploymentParams[0], vbparams.start_time, vbparams.timeout, vbparams.min_activation_height);
                break;
            }
        }
        if (!found) {
            throw std::runtime_error(strprintf("Invalid deployment (%s)", vDeploymentParams[0]));
        }
    }
}

static std::unique_ptr<const CChainParams> globalChainParams;

const CChainParams &Params() {
    assert(globalChainParams);
    return *globalChainParams;
}

std::unique_ptr<const CChainParams> CreateChainParams(const ArgsManager& args, const ChainType chain)
{
    if (chain != ChainType::REGTEST && args.IsArgSet("-auxpowactivationheight")) {
        throw std::runtime_error("-auxpowactivationheight is only supported on regtest.");
    }
    if (chain != ChainType::REGTEST && args.IsArgSet("-scriptsigrulesheight")) {
        throw std::runtime_error("-scriptsigrulesheight is only supported on regtest.");
    }
    if (chain != ChainType::REGTEST && (args.IsArgSet("-launchtime") || args.IsArgSet("-slowstartblocks"))) {
        throw std::runtime_error("-launchtime and -slowstartblocks are only supported on regtest.");
    }
    if (chain != ChainType::REGTEST && (args.IsArgSet("-pqstrongschemes") || args.IsArgSet("-pqaddressesonly") || args.IsArgSet("-pqrecoverykeys"))) {
        throw std::runtime_error("-pqstrongschemes, -pqaddressesonly and -pqrecoverykeys are only supported on regtest.");
    }
    switch (chain) {
    case ChainType::MAIN:
        return CChainParams::Main();
    case ChainType::TESTNET:
        return CChainParams::TestNet();
    case ChainType::REGTEST: {
        auto opts = CChainParams::RegTestOptions{};
        ReadRegTestArgs(args, opts);
        return CChainParams::RegTest(opts);
    }
    }
    assert(false);
}

void SelectParams(const ChainType chain)
{
    SelectBaseParams(chain);
    globalChainParams = CreateChainParams(gArgs, chain);
}
