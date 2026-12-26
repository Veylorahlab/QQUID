// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <sigagg/block.h>

#include <pq/pq_scheme.h>
#include <primitives/block.h>
#include <pubkey.h>
#include <script/interpreter.h>
#include <script/script_error.h>
#include <coins.h>
#include <undo.h>
#include <util/string.h>
#include <consensus/merkle.h>
#include <consensus/validation.h>
#include <crypto/sha256.h>
#include <hash.h>
#include <sigagg/commitment.h>
#include <sync.h>
#include <uint256.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <new>
#include <deque>
#include <iterator>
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
    const std::vector<std::vector<unsigned char>>& m_witness;

    //! Only a signature that sits in the input's witness can be replaced by a
    //! short form: the transaction id commits to everything else.
    bool InWitness(const std::vector<unsigned char>& sig) const
    {
        return std::any_of(m_witness.begin(), m_witness.end(), [&](const auto& item) {
            return item.size() == sig.size() + 1 && std::equal(sig.begin(), sig.end(), item.begin());
        });
    }

    void Record(const CPubKey& pk, const unsigned char* msg, size_t msg_len, const std::vector<unsigned char>& sig) const
    {
        const auto scheme{MLDSAScheme(pk)};
        if (!scheme || sig.size() != SignatureSize(*scheme) || !InWitness(sig)) {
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
        : TransactionSignatureChecker(&tx, in, amount, txdata, MissingDataBehavior::FAIL, allow_legacy), m_out(out), m_where{0, in}, m_witness(tx.vin[in].scriptWitness.stack) {}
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
    //! Signatures given in full that passed the usual check.
    size_t& m_full_passed;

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
        if (!IsShortForm(sig, pk)) {
            if (!TransactionSignatureChecker::VerifyPostQuantumSignature(sig, pk, sighash)) return false;
            ++m_full_passed;
            return true;
        }
        return Take(sig, pk, sighash.begin(), 32);
    }

    bool VerifyPostQuantumSignature512(const std::vector<unsigned char>& sig, const CPubKey& pk, const uint512& sighash) const override
    {
        if (!IsShortForm(sig, pk)) {
            if (!TransactionSignatureChecker::VerifyPostQuantumSignature512(sig, pk, sighash)) return false;
            ++m_full_passed;
            return true;
        }
        return Take(sig, pk, sighash.begin(), 64);
    }

public:
    StrippedChecker(const CTransaction& tx, unsigned int in, const CAmount& amount, const PrecomputedTransactionData& txdata,
                    bool allow_legacy, std::vector<Claim>& claims, std::vector<size_t>& used, size_t& full_passed)
        : TransactionSignatureChecker(&tx, in, amount, txdata, MissingDataBehavior::FAIL, allow_legacy), m_claims(claims), m_used(used), m_full_passed(full_passed) {}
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

namespace {
//! Runs the input scripts of one transaction, recording each signature that
//! passes as coming from transaction number tx_index.
bool CollectTxSignatures(const CTransaction& tx, uint32_t tx_index, const std::vector<CTxOut>& spent, unsigned int flags,
                         BlockSignatures& out, std::string& error)
{
    const bool allow_legacy = !(flags & SCRIPT_VERIFY_PQ_STRICT);
    PrecomputedTransactionData txdata;
    txdata.Init(tx, std::vector<CTxOut>(spent));
    for (unsigned int j = 0; j < tx.vin.size(); ++j) {
        ScriptError serror{SCRIPT_ERR_UNKNOWN_ERROR};
        BlockSignatures input;
        RecordingChecker checker(tx, j, spent[j].nValue, txdata, allow_legacy, input);
        checker.SetTx(tx_index);
        if (!VerifyScript(tx.vin[j].scriptSig, spent[j].scriptPubKey, &tx.vin[j].scriptWitness, flags, checker, &serror)) {
            error = "script failed in transaction " + util::ToString(tx_index) + " input " + util::ToString(j) + ": " + ScriptErrorString(serror);
            return false;
        }
        out.other_count += input.other_count;
        out.other_bytes += input.other_bytes;
        if (input.other_count > 0) {
            // An input with a signature that must stay in full (SLH-DSA in a
            // vault or recovery spend) stays in full altogether: the rules
            // do not let one input mix short forms and full signatures.
            out.other_count += input.mldsa.size();
            for (const auto& s : input.mldsa) out.other_bytes += s.sig.size();
            continue;
        }
        std::move(input.mldsa.begin(), input.mldsa.end(), std::back_inserter(out.mldsa));
        out.where.insert(out.where.end(), input.where.begin(), input.where.end());
    }
    return true;
}

bool StripTransactions(std::vector<CMutableTransaction>& txs, const BlockSignatures& sigs, const std::vector<Claim>& claims, std::string& error);
} // namespace

bool CollectBlockSignatures(const CBlock& block, const CBlockUndo& undo, unsigned int flags,
                            BlockSignatures& out, std::string& error)
{
    if (block.vtx.empty() || undo.vtxundo.size() + 1 != block.vtx.size()) {
        error = "undo data does not match the block";
        return false;
    }
    for (size_t i = 1; i < block.vtx.size(); ++i) {
        const CTransaction& tx = *block.vtx[i];
        std::vector<CTxOut> spent;
        if (!SpentOutputs(tx, undo.vtxundo[i - 1], spent)) {
            error = "undo data does not match the block";
            return false;
        }
        if (!CollectTxSignatures(tx, i, spent, flags, out, error)) return false;
    }
    return true;
}

CTransactionRef ShortFormTransaction(const CTransaction& tx, const std::vector<CTxOut>& spent, unsigned int flags)
{
    if (tx.IsCoinBase() || spent.size() != tx.vin.size()) return nullptr;
    // Cheap test first: without a witness item of the size of an ML-DSA
    // signature there is nothing to replace, and no script needs to run.
    const auto mldsa_size = [](const std::vector<unsigned char>& item) {
        return item.size() == SignatureSize(Scheme::MLDSA65) + 1 || item.size() == SignatureSize(Scheme::MLDSA87) + 1;
    };
    if (std::none_of(tx.vin.begin(), tx.vin.end(), [&](const CTxIn& in) {
            return std::any_of(in.scriptWitness.stack.begin(), in.scriptWitness.stack.end(), mldsa_size);
        })) {
        return nullptr;
    }
    BlockSignatures sigs;
    std::string error;
    if (!CollectTxSignatures(tx, 0, spent, flags, sigs, error) || sigs.mldsa.empty()) return nullptr;
    std::vector<unsigned char> claims_bytes;
    std::vector<Claim> claims;
    if (!Commit(sigs.mldsa, claims_bytes) || !DecodeClaims(claims_bytes, claims)) return nullptr;
    std::vector<CMutableTransaction> txs;
    txs.emplace_back(tx);
    if (!StripTransactions(txs, sigs, claims, error)) return nullptr;
    return MakeTransactionRef(std::move(txs[0]));
}

bool SpentOutputsOfBlock(const CBlock& block, CCoinsView& coins, int height, CBlockUndo& undo)
{
    undo.vtxundo.clear();
    CCoinsViewCache view{&coins};
    for (size_t i = 0; i < block.vtx.size(); ++i) {
        const CTransaction& tx{*block.vtx[i]};
        if (tx.IsCoinBase()) {
            AddCoins(view, tx, height);
            continue;
        }
        if (!view.HaveInputs(tx)) return false;
        CTxUndo txundo;
        txundo.vprevout.reserve(tx.vin.size());
        for (const CTxIn& txin : tx.vin) {
            txundo.vprevout.emplace_back();
            if (!view.SpendCoin(txin.prevout, &txundo.vprevout.back())) return false;
        }
        AddCoins(view, tx, height);
        undo.vtxundo.push_back(std::move(txundo));
    }
    return true;
}

bool StripBlock(const CBlock& block, const BlockSignatures& sigs, const std::vector<Claim>& claims,
                CBlock& stripped, std::string& error)
{
    std::vector<CMutableTransaction> txs;
    txs.reserve(block.vtx.size());
    for (const auto& tx : block.vtx) txs.emplace_back(*tx);
    if (!StripTransactions(txs, sigs, claims, error)) return false;
    stripped = block;
    stripped.vtx.clear();
    for (auto& tx : txs) stripped.vtx.push_back(MakeTransactionRef(std::move(tx)));
    return true;
}

namespace {
bool StripTransactions(std::vector<CMutableTransaction>& txs, const BlockSignatures& sigs, const std::vector<Claim>& claims, std::string& error)
{
    if (claims.size() != sigs.mldsa.size() || sigs.where.size() != sigs.mldsa.size()) {
        error = "claims do not match the signatures";
        return false;
    }
    for (size_t k = 0; k < claims.size(); ++k) {
        const auto& s{sigs.mldsa[k]};
        const auto& c{claims[k]};
        if (c.scheme != s.scheme || c.pubkey != s.pubkey || c.msg != s.msg) {
            error = "claims do not match the signatures";
            return false;
        }
        const auto [ti, ii] = sigs.where[k];
        if (ti >= txs.size() || ii >= txs[ti].vin.size()) {
            error = "claims do not match the signatures";
            return false;
        }
        auto& stack{txs[ti].vin[ii].scriptWitness.stack};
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
    return true;
}
} // namespace

bool CheckStrippedBlock(const CBlock& stripped, const CBlockUndo& undo, unsigned int flags,
                        std::span<const unsigned char> proof, std::string& error,
                        const std::vector<bool>* only_txs, size_t* covered)
{
    if (covered) *covered = 0;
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
            size_t first_full{0};
            {
                StrippedChecker checker(tx, j, spent[j].nValue, txdata, allow_legacy, first_claims, used, first_full);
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
            size_t full_passed{0};
            const size_t claims_before{claims.size()};
            StrippedChecker checker(tx, j, spent[j].nValue, txdata, allow_legacy, claims, used2, full_passed);
            if (!VerifyScriptWithBudget(tx.vin[j].scriptSig, spent[j].scriptPubKey, &witness, flags, checker, full_size, &serror)) {
                error = "script failed in transaction " + util::ToString(i) + " input " + util::ToString(j) + ": " + ScriptErrorString(serror);
                return false;
            }
            // One input is answered for either by the proof or by signatures
            // in full, never by a mix. This keeps an input that needs a
            // signature the proof cannot cover (SLH-DSA: vault and recovery
            // spends) wholly outside the proof.
            if (claims.size() > claims_before && full_passed > 0) {
                error = "transaction " + util::ToString(i) + " input " + util::ToString(j) + " mixes short forms and full signatures";
                return false;
            }
        }
    }
    if (covered) *covered = claims.size();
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

namespace {
//! The last proofs made, by the hash of what was proved and the settings.
struct ProofCache {
    struct Entry {
        uint256 key;
        std::vector<unsigned char> proof;
        std::vector<unsigned char> claims;
    };
    static constexpr size_t MAX_ENTRIES{2};
    Mutex mutex;
    std::deque<Entry> entries GUARDED_BY(mutex);
    uint64_t made GUARDED_BY(mutex){0};
};
ProofCache g_proof_cache;
std::atomic<ProverFn> g_prover_for_testing{nullptr};

uint256 ProofCacheKey(const std::vector<SignedMessage>& sigs, Profile profile)
{
    HashWriter h;
    h << static_cast<int>(profile);
    for (const auto& s : sigs) h << static_cast<uint8_t>(s.scheme) << s.pubkey << s.msg << s.sig;
    return h.GetSHA256();
}

bool ProveWithCache(const std::vector<SignedMessage>& sigs, std::vector<unsigned char>& proof,
                    std::vector<unsigned char>& claims, Profile profile)
{
    const uint256 key{ProofCacheKey(sigs, profile)};
    {
        LOCK(g_proof_cache.mutex);
        for (const auto& e : g_proof_cache.entries) {
            if (e.key == key) {
                proof = e.proof;
                claims = e.claims;
                return true;
            }
        }
    }
    const ProverFn prover{g_prover_for_testing.load()};
    try {
        if (!(prover ? prover(sigs, proof, claims, profile) : Prove(sigs, proof, claims, profile))) return false;
    } catch (const std::bad_alloc&) {
        return false;
    }
    // Never hand out or keep a proof that does not check.
    if (!Verify(proof, claims)) return false;
    LOCK(g_proof_cache.mutex);
    ++g_proof_cache.made;
    g_proof_cache.entries.push_front({key, proof, claims});
    if (g_proof_cache.entries.size() > ProofCache::MAX_ENTRIES) g_proof_cache.entries.pop_back();
    return true;
}
} // namespace

void SetProverForTesting(ProverFn prover) { g_prover_for_testing = prover; }

uint64_t ProvingMemoryEstimate(const BlockSignatures& sigs, Profile profile)
{
    // The prover fills two tables per parameter set, each with a power-of-two
    // number of rows: 256 rows per signature in one, 64 rows per transform
    // (11 transforms per ML-DSA-65 signature, 15 per ML-DSA-87 signature) in
    // the other. Its memory follows the rows, so it goes up in steps and not
    // with the number of signatures. Measured with the low-memory settings:
    // about 8.8 KiB per row of either ML-DSA-65 table and 0.1 GiB besides
    // (0.8 GiB for 64 signatures, 1.8 GiB for 129, 2.9 GiB for 200); the
    // compact settings take 1.7 times that, and the first table of
    // ML-DSA-87 is 1.4 times as wide. The figures below are rounded up.
    const bool compact{profile == Profile::COMPACT};
    const uint64_t row{(compact ? 18 : 10) * uint64_t{1024}};
    const uint64_t wide_row{(compact ? 25 : 14) * uint64_t{1024}};
    uint64_t n65{0}, n87{0};
    for (const auto& s : sigs.mldsa) ++(s.scheme == Scheme::MLDSA87 ? n87 : n65);
    uint64_t total{uint64_t{400} * 1024 * 1024};
    if (n65 > 0) total += row * (std::bit_ceil(256 * n65) + std::bit_ceil(11 * 64 * n65));
    if (n87 > 0) total += wide_row * std::bit_ceil(256 * n87) + row * std::bit_ceil(15 * 64 * n87);
    return total;
}

uint64_t ProofsMade()
{
    LOCK(g_proof_cache.mutex);
    return g_proof_cache.made;
}

bool MakeProvedBlock(const CBlock& block, const CBlockUndo& undo, unsigned int flags,
                     CBlock& proved, std::string& error, Profile profile, size_t min_signatures,
                     const std::set<Txid>* keep_full, uint64_t max_memory)
{
    BlockSignatures sigs;
    if (!CollectBlockSignatures(block, undo, flags, sigs, error)) return false;
    if (keep_full && !keep_full->empty()) {
        BlockSignatures kept;
        for (size_t k = 0; k < sigs.mldsa.size(); ++k) {
            if (keep_full->contains(block.vtx[sigs.where[k].first]->GetHash())) continue;
            kept.mldsa.push_back(std::move(sigs.mldsa[k]));
            kept.where.push_back(sigs.where[k]);
        }
        sigs = std::move(kept);
    }
    if (sigs.mldsa.empty()) {
        error = "no ML-DSA signatures to prove";
        return false;
    }
    if (sigs.mldsa.size() < min_signatures) {
        error = "fewer ML-DSA signatures than the minimum to prove";
        return false;
    }
    if (max_memory > 0 && ProvingMemoryEstimate(sigs, profile) > max_memory) {
        error = "not enough memory to prove (about " + util::ToString(ProvingMemoryEstimate(sigs, profile) >> 20) + " MiB needed)";
        return false;
    }
    std::vector<unsigned char> proof, claims_bytes;
    std::vector<Claim> claims;
    if (!ProveWithCache(sigs.mldsa, proof, claims_bytes, profile) || !DecodeClaims(claims_bytes, claims)) {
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
