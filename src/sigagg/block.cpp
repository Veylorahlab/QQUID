// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <sigagg/block.h>

#include <pq/pq_scheme.h>
#include <primitives/block.h>
#include <pubkey.h>
#include <script/interpreter.h>
#include <script/script_error.h>
#include <undo.h>
#include <util/string.h>
#include <consensus/merkle.h>
#include <consensus/validation.h>
#include <crypto/sha256.h>
#include <hash.h>
#include <sigagg/commitment.h>
#include <uint256.h>

#include <algorithm>
#include <array>
#include <optional>

namespace sigagg {

namespace {
std::optional<Scheme> MLDSAScheme(const CPubKey& pk)
{
    if (pk.size() == 0) return std::nullopt;
    if (pk[0] == pq::kSchemePrefixMLDSA65 && pk.size() == 1 + PubKeySize(Scheme::MLDSA65)) return Scheme::MLDSA65;
    if (pk[0] == pq::kSchemePrefixMLDSA87 && pk.size() == 1 + PubKeySize(Scheme::MLDSA87)) return Scheme::MLDSA87;
    return std::nullopt;
}

std::array<unsigned char, 8> KeyTag(const unsigned char* pk, size_t len)
{
    unsigned char h[CSHA256::OUTPUT_SIZE];
    CSHA256().Write(pk, len).Finalize(h);
    std::array<unsigned char, 8> tag;
    std::copy(h, h + 8, tag.begin());
    return tag;
}

class RecordingChecker : public TransactionSignatureChecker
{
    BlockSignatures& m_out;
    std::pair<uint32_t, uint32_t> m_where;

    void Record(const CPubKey& pk, const unsigned char* msg, size_t msg_len, const std::vector<unsigned char>& sig) const
    {
        const auto scheme{MLDSAScheme(pk)};
        if (!scheme || sig.size() != SignatureSize(*scheme)) {
            ++m_out.other_count;
            m_out.other_bytes += sig.size();
            return;
        }
        m_out.mldsa.push_back({*scheme, std::vector<unsigned char>(pk.begin() + 1, pk.end()),
                               std::vector<unsigned char>(msg, msg + msg_len), sig});
        m_out.where.push_back(m_where);
    }

protected:
    bool VerifyPostQuantumSignature(const std::vector<unsigned char>& sig, const CPubKey& pk, const uint256& sighash) const override
    {
        if (!TransactionSignatureChecker::VerifyPostQuantumSignature(sig, pk, sighash)) return false;
        Record(pk, sighash.begin(), 32, sig);
        return true;
    }

    bool VerifyPostQuantumSignature512(const std::vector<unsigned char>& sig, const CPubKey& pk, const uint512& sighash) const override
    {
        if (!TransactionSignatureChecker::VerifyPostQuantumSignature512(sig, pk, sighash)) return false;
        Record(pk, sighash.begin(), 64, sig);
        return true;
    }

public:
    RecordingChecker(const CTransaction& tx, unsigned int in, const CAmount& amount,
                     const PrecomputedTransactionData& txdata, bool allow_legacy, BlockSignatures& out)
        : TransactionSignatureChecker(&tx, in, amount, txdata, MissingDataBehavior::FAIL, allow_legacy), m_out(out), m_where{0, in} {}
    void SetTx(uint32_t tx_index) { m_where.first = tx_index; }
};

//! True if sig (without its hash type byte) has the size of a short form for
//! an ML-DSA key. Full signatures have other sizes and are checked as usual.
bool IsShortForm(const std::vector<unsigned char>& sig, const CPubKey& pk)
{
    const auto scheme{MLDSAScheme(pk)};
    return scheme && sig.size() == CommitmentSize(*scheme) + 8;
}

//! Takes short forms in place of ML-DSA signatures and records them as claims;
//! checks every other signature, full ML-DSA ones included, as usual.
class StrippedChecker : public TransactionSignatureChecker
{
    std::vector<Claim>& m_claims;
    std::vector<size_t>& m_used;

    bool Take(const std::vector<unsigned char>& item, const CPubKey& pk, const unsigned char* msg, size_t msg_len) const
    {
        const auto scheme{MLDSAScheme(pk)};
        const size_t w1_len{CommitmentSize(*scheme)};
        if (item.size() != w1_len + 8) return false;
        const auto tag{KeyTag(pk.begin() + 1, pk.size() - 1)};
        if (!std::equal(tag.begin(), tag.end(), item.begin() + w1_len)) return false;
        m_claims.push_back({*scheme, std::vector<unsigned char>(pk.begin() + 1, pk.end()),
                            std::vector<unsigned char>(msg, msg + msg_len),
                            std::vector<unsigned char>(item.begin(), item.begin() + w1_len)});
        m_used.push_back(StrippedItemSize(*scheme));
        return true;
    }

protected:
    bool VerifyPostQuantumSignature(const std::vector<unsigned char>& sig, const CPubKey& pk, const uint256& sighash) const override
    {
        if (!IsShortForm(sig, pk)) return TransactionSignatureChecker::VerifyPostQuantumSignature(sig, pk, sighash);
        return Take(sig, pk, sighash.begin(), 32);
    }

    bool VerifyPostQuantumSignature512(const std::vector<unsigned char>& sig, const CPubKey& pk, const uint512& sighash) const override
    {
        if (!IsShortForm(sig, pk)) return TransactionSignatureChecker::VerifyPostQuantumSignature512(sig, pk, sighash);
        return Take(sig, pk, sighash.begin(), 64);
    }

public:
    StrippedChecker(const CTransaction& tx, unsigned int in, const CAmount& amount, const PrecomputedTransactionData& txdata,
                    bool allow_legacy, std::vector<Claim>& claims, std::vector<size_t>& used)
        : TransactionSignatureChecker(&tx, in, amount, txdata, MissingDataBehavior::FAIL, allow_legacy), m_claims(claims), m_used(used) {}
};

bool SpentOutputs(const CTransaction& tx, const CTxUndo& txundo, std::vector<CTxOut>& spent)
{
    if (txundo.vprevout.size() != tx.vin.size()) return false;
    spent.clear();
    for (const auto& coin : txundo.vprevout) spent.push_back(coin.out);
    return true;
}
} // namespace

size_t StrippedItemSize(Scheme scheme) { return CommitmentSize(scheme) + 8 + 1; }

bool CollectBlockSignatures(const CBlock& block, const CBlockUndo& undo, unsigned int flags,
                            BlockSignatures& out, std::string& error)
{
    if (block.vtx.empty() || undo.vtxundo.size() + 1 != block.vtx.size()) {
        error = "undo data does not match the block";
        return false;
    }
    const bool allow_legacy = !(flags & SCRIPT_VERIFY_PQ_STRICT);
    for (size_t i = 1; i < block.vtx.size(); ++i) {
        const CTransaction& tx = *block.vtx[i];
        const CTxUndo& txundo = undo.vtxundo[i - 1];
        if (txundo.vprevout.size() != tx.vin.size()) {
            error = "undo data does not match the block";
            return false;
        }
        std::vector<CTxOut> spent;
        spent.reserve(tx.vin.size());
        for (const auto& coin : txundo.vprevout) spent.push_back(coin.out);
        PrecomputedTransactionData txdata;
        txdata.Init(tx, std::vector<CTxOut>(spent));
        for (unsigned int j = 0; j < tx.vin.size(); ++j) {
            ScriptError serror{SCRIPT_ERR_UNKNOWN_ERROR};
            RecordingChecker checker(tx, j, spent[j].nValue, txdata, allow_legacy, out);
            checker.SetTx(i);
            if (!VerifyScript(tx.vin[j].scriptSig, spent[j].scriptPubKey, &tx.vin[j].scriptWitness, flags, checker, &serror)) {
                error = "script failed in transaction " + util::ToString(i) + " input " + util::ToString(j) + ": " + ScriptErrorString(serror);
                return false;
            }
        }
    }
    return true;
}

bool StripBlock(const CBlock& block, const BlockSignatures& sigs, const std::vector<Claim>& claims,
                CBlock& stripped, std::string& error)
{
    if (claims.size() != sigs.mldsa.size() || sigs.where.size() != sigs.mldsa.size()) {
        error = "claims do not match the signatures";
        return false;
    }
    std::vector<CMutableTransaction> txs;
    txs.reserve(block.vtx.size());
    for (const auto& tx : block.vtx) txs.emplace_back(*tx);
    for (size_t k = 0; k < claims.size(); ++k) {
        const auto& s{sigs.mldsa[k]};
        const auto& c{claims[k]};
        if (c.scheme != s.scheme || c.pubkey != s.pubkey || c.msg != s.msg) {
            error = "claims do not match the signatures";
            return false;
        }
        const auto [ti, ii] = sigs.where[k];
        auto& stack{txs.at(ti).vin.at(ii).scriptWitness.stack};
        // The same signature can be checked more than once (once per matching
        // key try); replace every copy, keeping the hash type byte.
        bool found{false};
        for (auto& item : stack) {
            if (item.size() == s.sig.size() + 1 && std::equal(s.sig.begin(), s.sig.end(), item.begin())) {
                const unsigned char hashtype{item.back()};
                const auto tag{KeyTag(s.pubkey.data(), s.pubkey.size())};
                item.assign(c.w1.begin(), c.w1.end());
                item.insert(item.end(), tag.begin(), tag.end());
                item.push_back(hashtype);
                found = true;
            } else if (item.size() == StrippedItemSize(s.scheme) && std::equal(c.w1.begin(), c.w1.end(), item.begin())) {
                found = true; // already replaced for an earlier check of the same signature
            }
        }
        if (!found) {
            error = "signature not found in the witness";
            return false;
        }
    }
    stripped = block;
    stripped.vtx.clear();
    for (auto& tx : txs) stripped.vtx.push_back(MakeTransactionRef(std::move(tx)));
    return true;
}

bool CheckStrippedBlock(const CBlock& stripped, const CBlockUndo& undo, unsigned int flags,
                        std::span<const unsigned char> proof, std::string& error,
                        const std::vector<bool>* only_txs)
{
    if (only_txs && only_txs->size() != stripped.vtx.size()) {
        error = "transaction selection does not match the block";
        return false;
    }
    if (stripped.vtx.empty() || undo.vtxundo.size() + 1 != stripped.vtx.size()) {
        error = "undo data does not match the block";
        return false;
    }
    const bool allow_legacy = !(flags & SCRIPT_VERIFY_PQ_STRICT);
    std::vector<Claim> claims;
    for (size_t i = 1; i < stripped.vtx.size(); ++i) {
        if (only_txs && !(*only_txs)[i]) continue;
        const CTransaction& tx = *stripped.vtx[i];
        std::vector<CTxOut> spent;
        if (!SpentOutputs(tx, undo.vtxundo[i - 1], spent)) {
            error = "undo data does not match the block";
            return false;
        }
        PrecomputedTransactionData txdata;
        txdata.Init(tx, std::vector<CTxOut>(spent));
        for (unsigned int j = 0; j < tx.vin.size(); ++j) {
            const CScriptWitness& witness{tx.vin[j].scriptWitness};
            const int64_t stripped_size{static_cast<int64_t>(tx.vin[j].scriptSig.size() + ::GetSerializeSize(witness.stack))};
            // First pass without the limit, to learn which items were short
            // forms; the second applies the limit for the full-size signatures.
            // Both pass the same way unless the limit is reached.
            std::vector<Claim> first_claims;
            std::vector<size_t> used;
            ScriptError serror{SCRIPT_ERR_UNKNOWN_ERROR};
            {
                StrippedChecker checker(tx, j, spent[j].nValue, txdata, allow_legacy, first_claims, used);
                if (!VerifyScriptWithBudget(tx.vin[j].scriptSig, spent[j].scriptPubKey, &witness, flags, checker, int64_t{1} << 40, &serror)) {
                    error = "script failed in transaction " + util::ToString(i) + " input " + util::ToString(j) + ": " + ScriptErrorString(serror);
                    return false;
                }
            }
            int64_t full_size{stripped_size};
            for (const auto& item : witness.stack) {
                for (const auto& c : first_claims) {
                    if (item.size() == c.w1.size() + 9 && std::equal(c.w1.begin(), c.w1.end(), item.begin())) {
                        full_size += static_cast<int64_t>(SignatureSize(c.scheme) + 1 - item.size());
                        break;
                    }
                }
            }
            std::vector<size_t> used2;
            StrippedChecker checker(tx, j, spent[j].nValue, txdata, allow_legacy, claims, used2);
            if (!VerifyScriptWithBudget(tx.vin[j].scriptSig, spent[j].scriptPubKey, &witness, flags, checker, full_size, &serror)) {
                error = "script failed in transaction " + util::ToString(i) + " input " + util::ToString(j) + ": " + ScriptErrorString(serror);
                return false;
            }
        }
    }
    if (claims.empty()) {
        if (!proof.empty()) {
            error = "proof given for a block without ML-DSA signatures";
            return false;
        }
        return true;
    }
    if (!Verify(proof, EncodeClaims(claims))) {
        error = "proof does not match the block";
        return false;
    }
    return true;
}

bool MakeProvedBlock(const CBlock& block, const CBlockUndo& undo, unsigned int flags,
                     CBlock& proved, std::string& error, Profile profile)
{
    BlockSignatures sigs;
    if (!CollectBlockSignatures(block, undo, flags, sigs, error)) return false;
    if (sigs.mldsa.empty()) {
        error = "no ML-DSA signatures to prove";
        return false;
    }
    std::vector<unsigned char> proof, claims_bytes;
    std::vector<Claim> claims;
    if (!Prove(sigs.mldsa, proof, claims_bytes, profile) || !DecodeClaims(claims_bytes, claims)) {
        error = "proving failed";
        return false;
    }
    if (!StripBlock(block, sigs, claims, proved, error)) return false;

    CMutableTransaction cb{*proved.vtx[0]};
    if (cb.vin.size() != 1) {
        error = "bad coinbase";
        return false;
    }
    std::erase_if(cb.vout, [](const CTxOut& o) { return IsProofCommitment(o.scriptPubKey); });
    cb.vout.emplace_back(0, ProofCommitmentScript(ProofHash(proof)));
    auto& stack{cb.vin[0].scriptWitness.stack};
    std::vector<unsigned char> reserved(32, 0);
    if (!stack.empty() && stack[0].size() == 32) reserved = stack[0];
    stack = {reserved, proof};
    proved.vtx[0] = MakeTransactionRef(std::move(cb));

    // The witness root changes with the short forms (the coinbase counts as zero).
    const int commitpos{GetWitnessCommitmentIndex(proved)};
    if (commitpos == NO_WITNESS_COMMITMENT) {
        error = "block has no witness commitment";
        return false;
    }
    uint256 root{BlockWitnessMerkleRoot(proved)};
    CHash256().Write(root).Write(reserved).Finalize(root);
    CMutableTransaction cb2{*proved.vtx[0]};
    CScript& script{cb2.vout[commitpos].scriptPubKey};
    std::copy(root.begin(), root.end(), script.begin() + 6);
    proved.vtx[0] = MakeTransactionRef(std::move(cb2));
    proved.hashMerkleRoot = BlockMerkleRoot(proved);
    return true;
}

} // namespace sigagg
