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
#include <uint256.h>

namespace sigagg {

namespace {
class RecordingChecker : public TransactionSignatureChecker
{
    BlockSignatures& m_out;

    void Record(const CPubKey& pk, const unsigned char* msg, size_t msg_len, const std::vector<unsigned char>& sig) const
    {
        Scheme scheme;
        if (pk[0] == pq::kSchemePrefixMLDSA65) {
            scheme = Scheme::MLDSA65;
        } else if (pk[0] == pq::kSchemePrefixMLDSA87) {
            scheme = Scheme::MLDSA87;
        } else {
            ++m_out.other_count;
            m_out.other_bytes += sig.size();
            return;
        }
        m_out.mldsa.push_back({scheme, std::vector<unsigned char>(pk.begin() + 1, pk.end()),
                               std::vector<unsigned char>(msg, msg + msg_len), sig});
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
        : TransactionSignatureChecker(&tx, in, amount, txdata, MissingDataBehavior::FAIL, allow_legacy), m_out(out) {}
};
} // namespace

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
            if (!VerifyScript(tx.vin[j].scriptSig, spent[j].scriptPubKey, &tx.vin[j].scriptWitness, flags, checker, &serror)) {
                error = "script failed in transaction " + std::to_string(i) + " input " + std::to_string(j) + ": " + ScriptErrorString(serror);
                return false;
            }
        }
    }
    return true;
}

} // namespace sigagg
