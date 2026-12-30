// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef QUIDPAY_SIGAGG_COMMITMENT_H
#define QUIDPAY_SIGAGG_COMMITMENT_H

#include <crypto/sha256.h>
#include <primitives/transaction.h>
#include <script/script.h>
#include <uint256.h>

#include <algorithm>
#include <array>
#include <span>

//! Proved blocks (research). A block may replace ML-DSA signatures in its
//! witnesses with short forms if it carries one aggregate proof for them:
//! - the proof is the second item of the coinbase input's witness, after the
//!   32-byte witness reserved value;
//! - exactly one coinbase output is OP_RETURN, push of 36 bytes: "QSAG" then
//!   SHA256 of the proof, so the proof is committed through the txid.
namespace sigagg {

inline constexpr std::array<unsigned char, 4> PROOF_COMMITMENT_TAG{'Q', 'S', 'A', 'G'};
inline constexpr int NO_PROOF_COMMITMENT{-1};
inline constexpr int SEVERAL_PROOF_COMMITMENTS{-2};

inline bool IsProofCommitment(const CScript& s)
{
    return s.size() == 38 && s[0] == OP_RETURN && s[1] == 36 &&
           std::equal(PROOF_COMMITMENT_TAG.begin(), PROOF_COMMITMENT_TAG.end(), s.begin() + 2);
}

//! Index of the proof commitment output of a coinbase, or one of the two
//! negative values above.
inline int GetProofCommitmentIndex(const CTransaction& coinbase)
{
    int found{NO_PROOF_COMMITMENT};
    for (size_t i = 0; i < coinbase.vout.size(); ++i) {
        if (!IsProofCommitment(coinbase.vout[i].scriptPubKey)) continue;
        if (found != NO_PROOF_COMMITMENT) return SEVERAL_PROOF_COMMITMENTS;
        found = static_cast<int>(i);
    }
    return found;
}

inline uint256 ProofHash(std::span<const unsigned char> proof)
{
    uint256 h;
    CSHA256().Write(proof.data(), proof.size()).Finalize(h.begin());
    return h;
}

inline CScript ProofCommitmentScript(const uint256& proof_hash)
{
    std::vector<unsigned char> data(PROOF_COMMITMENT_TAG.begin(), PROOF_COMMITMENT_TAG.end());
    data.insert(data.end(), proof_hash.begin(), proof_hash.end());
    return CScript() << OP_RETURN << data;
}

//! True if any witness item of tx has the size of a short form (commitment,
//! 8-byte key tag and hash type byte, for ML-DSA-65 or ML-DSA-87). In a proved
//! block only such transactions can hold short forms; the others are checked
//! as in any block.
inline bool MayHoldShortForms(const CTransaction& tx)
{
    for (const auto& in : tx.vin) {
        for (const auto& item : in.scriptWitness.stack) {
            if (item.size() == 768 + 9 || item.size() == 1024 + 9) return true;
        }
    }
    return false;
}

inline bool ProofMatchesCommitment(const CScript& commitment, std::span<const unsigned char> proof)
{
    const uint256 h{ProofHash(proof)};
    return IsProofCommitment(commitment) && std::equal(h.begin(), h.end(), commitment.begin() + 6);
}

} // namespace sigagg

#endif // QUIDPAY_SIGAGG_COMMITMENT_H
