// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef QUIDPAY_SIGAGG_SIGAGG_H
#define QUIDPAY_SIGAGG_SIGAGG_H

#include <cstdint>
#include <span>
#include <vector>

//! Interface to the aggregate signature proof library in
//! contrib/signature-aggregation. Built only with -DWITH_SIGAGG=ON. Block
//! validation uses it through sigagg/block.h to check proved blocks.
namespace sigagg {

enum class Scheme : uint8_t { MLDSA65 = 65, MLDSA87 = 87 };

struct SignedMessage {
    Scheme scheme;
    std::vector<unsigned char> pubkey;
    std::vector<unsigned char> msg;
    std::vector<unsigned char> sig;
};

//! Proof settings, both 128-bit: compact proofs need about twice the memory
//! (about 11.8 GB for 700 ML-DSA-65 signatures against 6.8 GB).
enum class Profile : int { COMPACT = 0, LOW_MEMORY = 1 };

//! One proof for all signatures, plus the claims (keys, messages and
//! commitments) it must be checked against. False on malformed input.
bool Prove(const std::vector<SignedMessage>& sigs,
           std::vector<unsigned char>& proof,
           std::vector<unsigned char>& claims,
           Profile profile = Profile::LOW_MEMORY);

//! The claims for the signatures (keys, messages and commitments), in the
//! format Prove returns, without making a proof. False on malformed input.
bool Commit(const std::vector<SignedMessage>& sigs, std::vector<unsigned char>& claims);

//! True only if the proof is valid for the claims.
bool Verify(std::span<const unsigned char> proof, std::span<const unsigned char> claims);

//! One claim: key, message and the signature's public commitment w1.
struct Claim {
    Scheme scheme;
    std::vector<unsigned char> pubkey;
    std::vector<unsigned char> msg;
    std::vector<unsigned char> w1;
};

//! Sizes for each scheme (key without its prefix byte, signature without the
//! hash type byte, commitment).
size_t PubKeySize(Scheme scheme);
size_t SignatureSize(Scheme scheme);
size_t CommitmentSize(Scheme scheme);

//! The claims format that Prove returns and Verify takes.
std::vector<unsigned char> EncodeClaims(const std::vector<Claim>& claims);
bool DecodeClaims(std::span<const unsigned char> bytes, std::vector<Claim>& claims);

} // namespace sigagg

#endif // QUIDPAY_SIGAGG_SIGAGG_H
