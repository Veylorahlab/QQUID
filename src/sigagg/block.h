// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef QUIDPAY_SIGAGG_BLOCK_H
#define QUIDPAY_SIGAGG_BLOCK_H

#include <primitives/transaction.h>
#include <sigagg/sigagg.h>

#include <set>
#include <span>
#include <string>
#include <utility>
#include <vector>

class CBlock;
class CBlockUndo;
class CCoinsView;

namespace sigagg {

struct BlockSignatures {
    //! ML-DSA signatures in the witness that passed, in the order the scripts
    //! checked them.
    std::vector<SignedMessage> mldsa;
    //! Transaction and input index of each entry in mldsa.
    std::vector<std::pair<uint32_t, uint32_t>> where;
    //! Every other signature that passed: stays plain. These are SLH-DSA and
    //! other schemes, any signature outside the witness, and ML-DSA
    //! signatures of an input that also has one of those (a vault spend).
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

//! The form of tx that a proved block made by MakeProvedBlock carries: each
//! ML-DSA signature that passes its check is replaced by its short form.
//! spent holds the outputs tx spends, in input order. Null if tx has no such
//! signature or one of its scripts fails. No proof is made. A node uses this
//! to recognise its mempool transactions in a proved block's compact relay.
CTransactionRef ShortFormTransaction(const CTransaction& tx, const std::vector<CTxOut>& spent, unsigned int flags);

//! Fills undo with the outputs that the transactions of block spend, taken
//! from coins (which is not changed) and from earlier transactions of the
//! block. False if an input is missing.
bool SpentOutputsOfBlock(const CBlock& block, CCoinsView& coins, int height, CBlockUndo& undo);

//! Checks the scripts of a stripped or proved block: runs every input script,
//! taking each short form as a claim for the key it names (full signatures are
//! checked as usual), and checks the proof against those claims. An input
//! that mixes short forms with signatures in full fails. The signature
//! check cost limit is computed for full-size signatures. Block validation
//! calls this for proved blocks (see sigagg/commitment.h); there the block's
//! witness commitment covers the short forms as mined.
//! With only_txs, checks just the transactions marked there (the others must
//! be checked as usual by the caller); claims come from those, in order.
//! covered, if given, receives the number of signature checks the proof
//! answered for (zero for a block without short forms).
bool CheckStrippedBlock(const CBlock& stripped, const CBlockUndo& undo, unsigned int flags,
                        std::span<const unsigned char> proof, std::string& error,
                        const std::vector<bool>* only_txs = nullptr, size_t* covered = nullptr);

//! Miner side: turns a complete block with full signatures into a proved block.
//! Strips it, puts the proof in the coinbase witness and its commitment in a
//! coinbase output, and updates the witness commitment and merkle root. The
//! proof of work must be redone afterwards. undo holds the spent outputs.
//! With fewer than min_signatures ML-DSA signatures nothing is proved and the
//! call fails. The last few proofs are kept, so proving the same signatures
//! again (a block template built twice from the same transactions) is free.
//! With max_memory set, nothing is proved and the call fails if
//! ProvingMemoryEstimate is above it. A failure of the prover, running out of
//! memory while preparing its input included, also fails the call; the caller
//! then keeps the block as it was.
//! Transactions listed in keep_full keep their signatures in full and are left
//! out of the proof (a block may mix both; used by tests).
bool MakeProvedBlock(const CBlock& block, const CBlockUndo& undo, unsigned int flags,
                     CBlock& proved, std::string& error, Profile profile = Profile::LOW_MEMORY,
                     size_t min_signatures = 1, const std::set<Txid>* keep_full = nullptr,
                     uint64_t max_memory = 0);

//! Number of proofs made since the node started (not counting reused ones).
uint64_t ProofsMade();

//! A rough upper estimate of the memory, in bytes, that proving the ML-DSA
//! signatures of a block takes. It goes up in steps, because the prover's
//! tables have a power-of-two number of rows. Measured before the remainder
//! comparison was added to the constraints, which costs about 12% more:
//! about 6.8 GB for a full block of 700 ML-DSA-65 signatures with the
//! low-memory settings, 11.8 GB with the compact ones.
uint64_t ProvingMemoryEstimate(const BlockSignatures& sigs, Profile profile);

//! Tests only: replaces the prover. Pass nullptr to restore it.
using ProverFn = bool (*)(const std::vector<SignedMessage>&, std::vector<unsigned char>&, std::vector<unsigned char>&, Profile);
void SetProverForTesting(ProverFn prover);

} // namespace sigagg

#endif // QUIDPAY_SIGAGG_BLOCK_H
