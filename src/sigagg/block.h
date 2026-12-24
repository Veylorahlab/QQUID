// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef QUIDPAY_SIGAGG_BLOCK_H
#define QUIDPAY_SIGAGG_BLOCK_H

#include <sigagg/sigagg.h>

#include <span>
#include <string>
#include <utility>
#include <vector>

class CBlock;
class CBlockUndo;

namespace sigagg {

struct BlockSignatures {
    //! ML-DSA signatures that passed, in the order the scripts checked them.
    std::vector<SignedMessage> mldsa;
    //! Transaction and input index of each entry in mldsa.
    std::vector<std::pair<uint32_t, uint32_t>> where;
    //! Every other signature that passed (SLH-DSA and others): stays plain.
    size_t other_count{0};
    size_t other_bytes{0};
};

//! Re-runs every input script of a connected block with a checker that records
//! each signature that passes. Needs the block's undo data for the spent
//! outputs. False, with a reason, if any script fails.
bool CollectBlockSignatures(const CBlock& block, const CBlockUndo& undo, unsigned int flags,
                            BlockSignatures& out, std::string& error);

//! The short form of a signature in a stripped block: the commitment w1, the
//! first 8 bytes of SHA256 of the key, then the hash type byte.
size_t StrippedItemSize(Scheme scheme);

//! Makes the stripped form of a block: each ML-DSA signature in the witness
//! is replaced by its short form. claims are those Prove returned for sigs.
bool StripBlock(const CBlock& block, const BlockSignatures& sigs, const std::vector<Claim>& claims,
                CBlock& stripped, std::string& error);

//! Checks the scripts of a stripped or proved block: runs every input script,
//! taking each short form as a claim for the key it names (full signatures are
//! checked as usual), and checks the proof against those claims. The signature
//! check cost limit is computed for full-size signatures. Block validation
//! calls this for proved blocks (see sigagg/commitment.h); there the block's
//! witness commitment covers the short forms as mined.
//! With only_txs, checks just the transactions marked there (the others must
//! be checked as usual by the caller); claims come from those, in order.
bool CheckStrippedBlock(const CBlock& stripped, const CBlockUndo& undo, unsigned int flags,
                        std::span<const unsigned char> proof, std::string& error,
                        const std::vector<bool>* only_txs = nullptr);

//! Miner side: turns a complete block with full signatures into a proved block.
//! Strips it, puts the proof in the coinbase witness and its commitment in a
//! coinbase output, and updates the witness commitment and merkle root. The
//! proof of work must be redone afterwards. undo holds the spent outputs.
bool MakeProvedBlock(const CBlock& block, const CBlockUndo& undo, unsigned int flags,
                     CBlock& proved, std::string& error, Profile profile = Profile::LOW_MEMORY);

} // namespace sigagg

#endif // QUIDPAY_SIGAGG_BLOCK_H
