// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <sigagg/block.h>
#include <sigagg/sigagg.h>

#include <chain.h>
#include <node/blockstorage.h>
#include <rpc/protocol.h>
#include <rpc/server.h>
#include <rpc/server_util.h>
#include <rpc/util.h>
#include <undo.h>
#include <univalue.h>
#include <util/strencodings.h>
#include <validation.h>

#include <chrono>

namespace {
RPCHelpMan proveblocksignatures()
{
    return RPCHelpMan{
        "proveblocksignatures",
        "Research only. Makes one aggregate proof for the ML-DSA signatures of a block in the active\n"
        "chain, checks it, and reports sizes and times. Nothing is stored or relayed.\n",
        {
            {"blockhash", RPCArg::Type::STR_HEX, RPCArg::Optional::NO, "The block hash"},
            {"include_proof", RPCArg::Type::BOOL, RPCArg::Default{false}, "Also return the proof and claims as hex"},
        },
        RPCResult{RPCResult::Type::OBJ, "", "", {
            {RPCResult::Type::NUM, "mldsa_signatures", "ML-DSA signatures covered by the proof"},
            {RPCResult::Type::NUM, "mldsa_signature_bytes", "Their size as plain signatures"},
            {RPCResult::Type::NUM, "other_signatures", "Other signatures (SLH-DSA), which stay plain"},
            {RPCResult::Type::NUM, "other_signature_bytes", "Their size"},
            {RPCResult::Type::NUM, "proof_bytes", /*optional=*/true, "Size of the proof"},
            {RPCResult::Type::NUM, "claims_bytes", /*optional=*/true, "Size of keys, messages and commitments given to the checker"},
            {RPCResult::Type::NUM, "prove_seconds", /*optional=*/true, "Time to make the proof"},
            {RPCResult::Type::NUM, "check_seconds", /*optional=*/true, "Time to check it"},
            {RPCResult::Type::BOOL, "valid", /*optional=*/true, "Whether the proof checked"},
            {RPCResult::Type::STR_HEX, "proof", /*optional=*/true, "The proof"},
            {RPCResult::Type::STR_HEX, "claims", /*optional=*/true, "The claims"},
        }},
        RPCExamples{HelpExampleCli("proveblocksignatures", "\"blockhash\"")},
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue {
            ChainstateManager& chainman = EnsureAnyChainman(request.context);
            const uint256 hash{ParseHashV(request.params[0], "blockhash")};
            const CBlockIndex* index;
            {
                LOCK(cs_main);
                index = chainman.m_blockman.LookupBlockIndex(hash);
                if (!index || !chainman.ActiveChain().Contains(index)) {
                    throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Block not in the active chain");
                }
                if (!(index->nStatus & BLOCK_HAVE_DATA) || !(index->nStatus & BLOCK_HAVE_UNDO)) {
                    throw JSONRPCError(RPC_MISC_ERROR, "Block data not available");
                }
            }
            CBlock block;
            CBlockUndo undo;
            if (!chainman.m_blockman.ReadBlock(block, *index) || (index->nHeight > 0 && !chainman.m_blockman.ReadBlockUndo(undo, *index))) {
                throw JSONRPCError(RPC_MISC_ERROR, "Can't read block from disk");
            }
            sigagg::BlockSignatures sigs;
            std::string error;
            if (index->nHeight > 0 && !sigagg::CollectBlockSignatures(block, undo, GetBlockScriptFlags(*index, chainman), sigs, error)) {
                throw JSONRPCError(RPC_MISC_ERROR, error);
            }
            size_t plain{0};
            for (const auto& s : sigs.mldsa) plain += s.sig.size();
            UniValue ret(UniValue::VOBJ);
            ret.pushKV("mldsa_signatures", sigs.mldsa.size());
            ret.pushKV("mldsa_signature_bytes", plain);
            ret.pushKV("other_signatures", sigs.other_count);
            ret.pushKV("other_signature_bytes", sigs.other_bytes);
            if (sigs.mldsa.empty()) return ret;

            std::vector<unsigned char> proof, claims;
            const auto t0{std::chrono::steady_clock::now()};
            if (!sigagg::Prove(sigs.mldsa, proof, claims)) {
                throw JSONRPCError(RPC_MISC_ERROR, "Proving failed");
            }
            const auto t1{std::chrono::steady_clock::now()};
            const bool valid{sigagg::Verify(proof, claims)};
            const auto t2{std::chrono::steady_clock::now()};
            ret.pushKV("proof_bytes", proof.size());
            ret.pushKV("claims_bytes", claims.size());
            ret.pushKV("prove_seconds", std::chrono::duration<double>(t1 - t0).count());
            ret.pushKV("check_seconds", std::chrono::duration<double>(t2 - t1).count());
            ret.pushKV("valid", valid);
            if (!request.params[1].isNull() && request.params[1].get_bool()) {
                ret.pushKV("proof", HexStr(proof));
                ret.pushKV("claims", HexStr(claims));
            }
            return ret;
        },
    };
}

RPCHelpMan checksignatureproof()
{
    return RPCHelpMan{
        "checksignatureproof",
        "Research only. Checks an aggregate signature proof against claims, both as hex.\n",
        {
            {"proof", RPCArg::Type::STR_HEX, RPCArg::Optional::NO, "The proof"},
            {"claims", RPCArg::Type::STR_HEX, RPCArg::Optional::NO, "The claims"},
        },
        RPCResult{RPCResult::Type::BOOL, "", "Whether the proof is valid for the claims"},
        RPCExamples{HelpExampleCli("checksignatureproof", "\"proof\" \"claims\"")},
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue {
            const auto proof{ParseHexV(request.params[0], "proof")};
            const auto claims{ParseHexV(request.params[1], "claims")};
            return sigagg::Verify(proof, claims);
        },
    };
}
} // namespace

void RegisterSigAggRPCCommands(CRPCTable& t)
{
    static const CRPCCommand commands[]{
        {"hidden", &proveblocksignatures},
        {"hidden", &checksignatureproof},
    };
    for (const auto& c : commands) {
        t.appendCommand(c.name, &c);
    }
}
