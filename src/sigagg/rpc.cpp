// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <sigagg/block.h>
#include <sigagg/sigagg.h>

#include <chain.h>
#include <core_io.h>
#include <serialize.h>
#include <streams.h>
#include <node/blockstorage.h>
#include <rpc/protocol.h>
#include <rpc/server.h>
#include <rpc/server_util.h>
#include <rpc/util.h>
#include <coins.h>
#include <consensus/merkle.h>
#include <pow.h>
#include <consensus/validation.h>
#include <undo.h>
#include <util/chaintype.h>
#include <univalue.h>
#include <util/strencodings.h>
#include <validation.h>

#include <chrono>
#include <set>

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
            {RPCResult::Type::NUM, "other_signatures", "Signatures that stay plain: SLH-DSA, and ML-DSA signatures of an input that also needs one of those (a vault spend)"},
            {RPCResult::Type::NUM, "other_signature_bytes", "Their size"},
            {RPCResult::Type::NUM, "proof_bytes", /*optional=*/true, "Size of the proof"},
            {RPCResult::Type::NUM, "claims_bytes", /*optional=*/true, "Size of keys, messages and commitments given to the checker"},
            {RPCResult::Type::NUM, "prove_seconds", /*optional=*/true, "Time to make the proof"},
            {RPCResult::Type::NUM, "check_seconds", /*optional=*/true, "Time to check it"},
            {RPCResult::Type::BOOL, "valid", /*optional=*/true, "Whether the proof checked"},
            {RPCResult::Type::NUM, "block_bytes", /*optional=*/true, "Size of the block"},
            {RPCResult::Type::NUM, "stripped_block_bytes", /*optional=*/true, "Size of the block with each ML-DSA signature replaced by its short form"},
            {RPCResult::Type::BOOL, "stripped_valid", /*optional=*/true, "Whether the stripped block and the proof check"},
            {RPCResult::Type::STR_HEX, "proof", /*optional=*/true, "The proof"},
            {RPCResult::Type::STR_HEX, "claims", /*optional=*/true, "The claims"},
            {RPCResult::Type::STR_HEX, "stripped_block", /*optional=*/true, "The stripped block"},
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

            std::vector<sigagg::Claim> decoded;
            CBlock stripped;
            if (!sigagg::DecodeClaims(claims, decoded) || !sigagg::StripBlock(block, sigs, decoded, stripped, error)) {
                throw JSONRPCError(RPC_MISC_ERROR, "Stripping failed: " + error);
            }
            const bool stripped_valid{sigagg::CheckStrippedBlock(stripped, undo, GetBlockScriptFlags(*index, chainman), proof, error)};
            ret.pushKV("block_bytes", ::GetSerializeSize(TX_WITH_WITNESS(block)));
            ret.pushKV("stripped_block_bytes", ::GetSerializeSize(TX_WITH_WITNESS(stripped)));
            ret.pushKV("stripped_valid", stripped_valid);
            if (!request.params[1].isNull() && request.params[1].get_bool()) {
                ret.pushKV("proof", HexStr(proof));
                ret.pushKV("claims", HexStr(claims));
                DataStream ss;
                ss << TX_WITH_WITNESS(stripped);
                ret.pushKV("stripped_block", HexStr(ss));
            }
            return ret;
        },
    };
}

RPCHelpMan checkstrippedblock()
{
    return RPCHelpMan{
        "checkstrippedblock",
        "Research only. Checks a stripped block (ML-DSA signatures replaced by short forms) and its\n"
        "proof. The block must be in the active chain, which supplies the spent outputs.\n",
        {
            {"stripped_block", RPCArg::Type::STR_HEX, RPCArg::Optional::NO, "The stripped block"},
            {"proof", RPCArg::Type::STR_HEX, RPCArg::Default{""}, "The proof (empty for a block without ML-DSA signatures)"},
        },
        RPCResult{RPCResult::Type::OBJ, "", "", {
            {RPCResult::Type::BOOL, "valid", "Whether every script passed and the proof matched"},
            {RPCResult::Type::STR, "reason", /*optional=*/true, "Why not"},
        }},
        RPCExamples{HelpExampleCli("checkstrippedblock", "\"block\" \"proof\"")},
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue {
            ChainstateManager& chainman = EnsureAnyChainman(request.context);
            CBlock stripped;
            if (!DecodeHexBlk(stripped, request.params[0].get_str())) {
                throw JSONRPCError(RPC_DESERIALIZATION_ERROR, "Block decode failed");
            }
            const auto proof{request.params[1].isNull() || request.params[1].get_str().empty() ? std::vector<unsigned char>{} : ParseHexV(request.params[1], "proof")};
            const CBlockIndex* index;
            {
                LOCK(cs_main);
                index = chainman.m_blockman.LookupBlockIndex(stripped.GetHash());
                if (!index || !chainman.ActiveChain().Contains(index) || !(index->nStatus & BLOCK_HAVE_UNDO) || index->nHeight == 0) {
                    throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Block not in the active chain");
                }
            }
            CBlockUndo undo;
            if (!chainman.m_blockman.ReadBlockUndo(undo, *index)) {
                throw JSONRPCError(RPC_MISC_ERROR, "Can't read undo data from disk");
            }
            UniValue ret(UniValue::VOBJ);
            std::string error;
            bool valid{false};
            bool mutated{false};
            if (BlockMerkleRoot(stripped, &mutated) != stripped.hashMerkleRoot || mutated) {
                error = "transactions do not match the header";
            } else {
                valid = sigagg::CheckStrippedBlock(stripped, undo, GetBlockScriptFlags(*index, chainman), proof, error);
            }
            ret.pushKV("valid", valid);
            if (!valid) ret.pushKV("reason", error);
            return ret;
        },
    };
}

RPCHelpMan makeprovedblock()
{
    return RPCHelpMan{
        "makeprovedblock",
        "Research only. Turns a block that builds on the current tip and has full signatures into a\n"
        "proved block: ML-DSA signatures replaced by short forms, the proof in the coinbase witness\n"
        "and its hash in a coinbase output. On regtest it also redoes the proof of work.\n",
        {
            {"block", RPCArg::Type::STR_HEX, RPCArg::Optional::NO, "The block with full signatures"},
            {"compact", RPCArg::Type::BOOL, RPCArg::Default{false}, "Make a smaller proof using about twice the memory"},
            {"keep_full", RPCArg::Type::ARR, RPCArg::Default{UniValue::VARR}, "Transactions whose signatures stay in full, outside the proof",
                {
                    {"txid", RPCArg::Type::STR_HEX, RPCArg::Optional::OMITTED, "A transaction id"},
                },
            },
        },
        RPCResult{RPCResult::Type::OBJ, "", "", {
            {RPCResult::Type::STR_HEX, "block", "The proved block"},
            {RPCResult::Type::NUM, "block_bytes", "Size of the block given"},
            {RPCResult::Type::NUM, "proved_block_bytes", "Size of the proved block, proof included"},
            {RPCResult::Type::NUM, "block_weight", "Weight of the block given"},
            {RPCResult::Type::NUM, "proved_block_weight", "Weight of the proved block"},
            {RPCResult::Type::NUM, "seconds", "Time to prove"},
        }},
        RPCExamples{HelpExampleCli("makeprovedblock", "\"block\"")},
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue {
            ChainstateManager& chainman = EnsureAnyChainman(request.context);
            CBlock block;
            if (!DecodeHexBlk(block, request.params[0].get_str())) {
                throw JSONRPCError(RPC_DESERIALIZATION_ERROR, "Block decode failed");
            }
            CBlockUndo undo;
            unsigned int flags;
            int height;
            {
                LOCK(cs_main);
                const CBlockIndex* tip{chainman.ActiveChain().Tip()};
                if (block.hashPrevBlock != tip->GetBlockHash()) {
                    throw JSONRPCError(RPC_INVALID_PARAMETER, "Block does not build on the tip");
                }
                height = tip->nHeight + 1;
                CBlockIndex next;
                next.pprev = const_cast<CBlockIndex*>(tip);
                next.nHeight = height;
                const uint256 hash{block.GetHash()};
                next.phashBlock = &hash;
                flags = GetBlockScriptFlags(next, chainman);
                if (!sigagg::SpentOutputsOfBlock(block, chainman.ActiveChainstate().CoinsTip(), height, undo)) {
                    throw JSONRPCError(RPC_INVALID_PARAMETER, "Block spends missing coins");
                }
            }
            CBlock proved;
            std::string error;
            const auto t0{std::chrono::steady_clock::now()};
            const auto profile{!request.params[1].isNull() && request.params[1].get_bool() ? sigagg::Profile::COMPACT : sigagg::Profile::LOW_MEMORY};
            std::set<Txid> keep_full;
            if (!request.params[2].isNull()) {
                for (const UniValue& txid : request.params[2].get_array().getValues()) {
                    keep_full.insert(Txid::FromUint256(ParseHashV(txid, "txid")));
                }
            }
            if (!sigagg::MakeProvedBlock(block, undo, flags, proved, error, profile, /*min_signatures=*/1, &keep_full)) {
                throw JSONRPCError(RPC_MISC_ERROR, error);
            }
            const double secs{std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count()};
            if (chainman.GetParams().GetChainType() == ChainType::REGTEST) {
                while (!CheckProofOfWork(proved, chainman.GetConsensus(), height)) ++proved.nNonce;
            }
            DataStream ss;
            ss << TX_WITH_WITNESS(proved);
            UniValue ret(UniValue::VOBJ);
            ret.pushKV("block", HexStr(ss));
            ret.pushKV("block_bytes", ::GetSerializeSize(TX_WITH_WITNESS(block)));
            ret.pushKV("proved_block_bytes", ss.size());
            ret.pushKV("block_weight", GetBlockWeight(block));
            ret.pushKV("proved_block_weight", GetBlockWeight(proved));
            ret.pushKV("seconds", secs);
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
        {"hidden", &checkstrippedblock},
        {"hidden", &makeprovedblock},
    };
    for (const auto& c : commands) {
        t.appendCommand(c.name, &c);
    }
}
