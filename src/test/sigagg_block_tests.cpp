// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

// Proved blocks: block templates with and without -proveblocks, the short
// forms the mempool keeps for compact block relay, and which signatures a
// proof covers. Only built with -DWITH_SIGAGG=ON.

#include <addresstype.h>
#include <blockencodings.h>
#include <consensus/merkle.h>
#include <consensus/validation.h>
#include <hash.h>
#include <key.h>
#include <node/miner.h>
#include <pow.h>
#include <pq/pq_scheme.h>
#include <script/interpreter.h>
#include <sigagg/block.h>
#include <sigagg/commitment.h>
#include <test/util/setup_common.h>
#include <txmempool.h>
#include <undo.h>
#include <uint512.h>
#include <validation.h>

#include <boost/test/unit_test.hpp>

#include <initializer_list>
#include <new>
#include <stdexcept>
#include <set>
#include <string>
#include <vector>

using node::BlockAssembler;
using node::CBlockTemplate;

namespace {
constexpr size_t MLDSA65_SHORT_FORM{768 + 9};
constexpr size_t MLDSA87_SHORT_FORM{1024 + 9};

bool IsShortFormSize(size_t n) { return n == MLDSA65_SHORT_FORM || n == MLDSA87_SHORT_FORM; }

size_t ShortFormCount(const CTransaction& tx)
{
    size_t n{0};
    for (const auto& in : tx.vin) {
        for (const auto& item : in.scriptWitness.stack) n += IsShortFormSize(item.size());
    }
    return n;
}

//! Recomputes the witness commitment and the merkle root after a change to
//! the witnesses of a block.
void Recommit(CBlock& block)
{
    const int pos{GetWitnessCommitmentIndex(block)};
    BOOST_REQUIRE(pos != NO_WITNESS_COMMITMENT);
    uint256 root{BlockWitnessMerkleRoot(block)};
    CHash256().Write(root).Write(block.vtx[0]->vin[0].scriptWitness.stack.at(0)).Finalize(root);
    CMutableTransaction cb{*block.vtx[0]};
    std::copy(root.begin(), root.end(), cb.vout[pos].scriptPubKey.begin() + 6);
    block.vtx[0] = MakeTransactionRef(std::move(cb));
    block.hashMerkleRoot = BlockMerkleRoot(block);
}

//! Replaces the witness of one transaction of a block.
void SetWitness(CBlock& block, size_t tx_index, const CTransaction& from)
{
    CMutableTransaction tx{*block.vtx.at(tx_index)};
    BOOST_REQUIRE_EQUAL(tx.vin.size(), from.vin.size());
    for (size_t i = 0; i < tx.vin.size(); ++i) tx.vin[i].scriptWitness = from.vin[i].scriptWitness;
    block.vtx[tx_index] = MakeTransactionRef(std::move(tx));
    Recommit(block);
}

struct ProvedBlockSetup : public TestChain100Setup {
    const CKey mldsa65{GenerateRandomKey(pq::SchemeId::MLDSA_65)};
    const CKey mldsa87{GenerateRandomKey(pq::SchemeId::MLDSA_87)};
    const CKey slhdsa{GenerateRandomKey(pq::SchemeId::SLHDSA_128S)};
    const CScript miner_script{CScript() << ToByteVector(coinbaseKey.GetPubKey()) << OP_CHECKSIG};
    //! Mempool transactions: two signed with ML-DSA-65 and one with
    //! ML-DSA-87, which a proof can cover; one signed with SLH-DSA; and one
    //! that needs both an ML-DSA-87 and an SLH-DSA signature, as a vault
    //! spend does. The last two stay outside any proof.
    std::vector<CTransactionRef> spends;
    CTransactionRef slh_spend;
    CTransactionRef vault_spend;
    //! What the vault spend's ML-DSA-87 signature signs.
    uint512 vault_sighash;

    //! The script a key's coins are locked with, and the output script for a
    //! witness script (the 64-byte witness program the wallet's addresses use).
    static CScript WitnessScript(const CKey& key) { return CScript() << ToByteVector(key.GetPubKey()) << OP_CHECKSIG; }
    static CScript PayTo(const CScript& witness_script) { return GetScriptForDestination(WitnessV1ScriptHash512(witness_script)); }
    //! Both keys must sign, as for a vault address.
    CScript VaultScript() const
    {
        return CScript() << ToByteVector(mldsa87.GetPubKey()) << OP_CHECKSIGVERIFY << ToByteVector(slhdsa.GetPubKey()) << OP_CHECKSIG;
    }

    //! Spends output n of funding, locked with witness_script, to the miner
    //! script and submits it to the mempool. keys sign in the order given,
    //! which is the order the witness lists the signatures in.
    CTransactionRef Spend(const CTransactionRef& funding, uint32_t n, const CScript& witness_script,
                          const std::vector<const CKey*>& keys, uint512* sighash = nullptr)
    {
        CMutableTransaction mtx;
        mtx.vin.emplace_back(COutPoint{funding->GetHash(), n});
        mtx.vout.emplace_back(funding->vout.at(n).nValue - COIN, miner_script);
        PrecomputedTransactionData txdata;
        txdata.Init(mtx, {funding->vout.at(n)}, /*force=*/true);
        uint512 hash;
        BOOST_REQUIRE(SignatureHash512(hash, witness_script, mtx, 0, SIGHASH_ALL, funding->vout.at(n).nValue, &txdata));
        if (sighash) *sighash = hash;
        auto& stack{mtx.vin[0].scriptWitness.stack};
        for (const CKey* key : keys) {
            std::vector<unsigned char> sig;
            BOOST_REQUIRE(key->Sign512(hash, sig));
            sig.push_back(SIGHASH_ALL);
            stack.push_back(std::move(sig));
        }
        stack.emplace_back(witness_script.begin(), witness_script.end());
        const CTransactionRef tx{MakeTransactionRef(std::move(mtx))};
        const MempoolAcceptResult result{WITH_LOCK(::cs_main, return m_node.chainman->ProcessTransaction(tx))};
        BOOST_REQUIRE_MESSAGE(result.m_result_type == MempoolAcceptResult::ResultType::VALID, result.m_state.ToString());
        return tx;
    }

    ProvedBlockSetup()
    {
        // Pay one coinbase out to five outputs and mine that.
        const std::vector<const CKey*> keys{&mldsa65, &mldsa65, &mldsa87, &slhdsa};
        std::vector<CTxOut> outputs;
        outputs.reserve(keys.size() + 1);
        for (const CKey* key : keys) outputs.emplace_back(5 * COIN, PayTo(WitnessScript(*key)));
        outputs.emplace_back(5 * COIN, PayTo(VaultScript()));
        const CTransactionRef coinbase{m_coinbase_txns[0]};
        const CMutableTransaction fund{CreateValidMempoolTransaction({coinbase}, {COutPoint{coinbase->GetHash(), 0}}, 1,
                                                                     {coinbaseKey}, outputs, /*submit=*/false)};
        const CBlock block{CreateAndProcessBlock({fund}, miner_script)};
        BOOST_REQUIRE_EQUAL(block.GetHash(), WITH_LOCK(::cs_main, return m_node.chainman->ActiveChain().Tip()->GetBlockHash()));
        const CTransactionRef funding{block.vtx.at(1)};
        for (uint32_t i = 0; i < keys.size(); ++i) {
            const CTransactionRef tx{Spend(funding, i, WitnessScript(*keys[i]), {keys[i]})};
            (i == 3 ? slh_spend : spends.emplace_back()) = tx;
        }
        // The witness lists the signatures in reverse order of their checks.
        vault_spend = Spend(funding, 4, VaultScript(), {&slhdsa, &mldsa87}, &vault_sighash);
        BOOST_REQUIRE_EQUAL(m_node.mempool->size(), 5U);
    }

    std::unique_ptr<CBlockTemplate> Template(bool prove, size_t min_sigs = 1, size_t max_mem_mib = 0)
    {
        BlockAssembler::Options options;
        options.coinbase_output_script = miner_script;
        options.prove_blocks = prove;
        options.prove_blocks_min_sigs = min_sigs;
        options.prove_blocks_max_mem_mib = max_mem_mib;
        return BlockAssembler{m_node.chainman->ActiveChainstate(), m_node.mempool.get(), options}.CreateNewBlock();
    }

    //! Runs the proved-block script check on a block that builds on the tip,
    //! with the proof in its coinbase witness.
    bool Check(const CBlock& block, std::string& error, size_t* covered = nullptr)
    {
        const auto& cb_witness{block.vtx[0]->vin[0].scriptWitness.stack};
        return Check(block, cb_witness.size() > 1 ? cb_witness[1] : std::vector<unsigned char>{}, error, covered);
    }

    bool Check(const CBlock& block, const std::vector<unsigned char>& proof, std::string& error, size_t* covered = nullptr)
    {
        LOCK(::cs_main);
        Chainstate& chainstate{m_node.chainman->ActiveChainstate()};
        const CBlockIndex* tip{chainstate.m_chain.Tip()};
        CBlockUndo undo;
        if (!sigagg::SpentOutputsOfBlock(block, chainstate.CoinsTip(), tip->nHeight + 1, undo)) {
            error = "missing inputs";
            return false;
        }
        return sigagg::CheckStrippedBlock(block, undo, GetBlockScriptFlags(*tip, *m_node.chainman), proof, error, nullptr, covered);
    }

    size_t IndexOf(const CBlock& block, const Txid& txid)
    {
        for (size_t i = 0; i < block.vtx.size(); ++i) {
            if (block.vtx[i]->GetHash() == txid) return i;
        }
        BOOST_FAIL("transaction not in the block");
        return 0;
    }
};
} // namespace

BOOST_FIXTURE_TEST_SUITE(sigagg_block_tests, ProvedBlockSetup)

BOOST_AUTO_TEST_CASE(mempool_keeps_short_forms)
{
    CTxMemPool& pool{*m_node.mempool};
    LOCK2(::cs_main, pool.cs);
    // One short form per transaction signed with ML-DSA alone; none for the
    // SLH-DSA spend, and none for the vault spend, which needs both.
    BOOST_CHECK_EQUAL(pool.m_short_form_txs.size(), spends.size());
    BOOST_CHECK(!pool.m_short_form_txs.contains(slh_spend->GetHash()));
    BOOST_CHECK(!pool.m_short_form_txs.contains(vault_spend->GetHash()));
    for (const auto& tx : spends) {
        const auto it{pool.m_short_form_txs.find(tx->GetHash())};
        BOOST_REQUIRE(it != pool.m_short_form_txs.end());
        const CTransaction& short_form{*it->second};
        BOOST_CHECK(short_form.GetHash() == tx->GetHash());
        BOOST_CHECK(short_form.GetWitnessHash() != tx->GetWitnessHash());
        BOOST_CHECK_EQUAL(ShortFormCount(short_form), 1U);
        BOOST_CHECK_EQUAL(ShortFormCount(*tx), 0U);
        BOOST_CHECK_LT(short_form.GetTotalSize(), tx->GetTotalSize());
    }
    BOOST_CHECK_GT(pool.m_short_form_usage, 0U);
    pool.check(m_node.chainman->ActiveChainstate().CoinsTip(), m_node.chainman->ActiveChain().Height() + 1);

    // They leave with their transactions, and the memory count returns to zero.
    for (const auto& tx : spends) pool.removeRecursive(*tx, MemPoolRemovalReason::CONFLICT);
    BOOST_CHECK(pool.m_short_form_txs.empty());
    BOOST_CHECK_EQUAL(pool.m_short_form_usage, 0U);
}

BOOST_AUTO_TEST_CASE(template_without_proving_is_unchanged)
{
    // The default: no proof, full signatures.
    BOOST_CHECK(!node::DEFAULT_PROVE_BLOCKS);
    BOOST_CHECK(!BlockAssembler::Options{}.prove_blocks);
    const uint64_t proofs_before{sigagg::ProofsMade()};
    const auto plain{Template(/*prove=*/false)};
    BOOST_CHECK_EQUAL(plain->block.vtx.size(), 6U);
    BOOST_CHECK_EQUAL(sigagg::GetProofCommitmentIndex(*plain->block.vtx[0]), sigagg::NO_PROOF_COMMITMENT);
    BOOST_CHECK_EQUAL(plain->block.vtx[0]->vin[0].scriptWitness.stack.size(), 1U);
    for (const auto& tx : plain->block.vtx) BOOST_CHECK_EQUAL(ShortFormCount(*tx), 0U);

    // Proving on, but fewer signatures than the minimum: the same template.
    const auto below{Template(/*prove=*/true, /*min_sigs=*/4)};
    BOOST_CHECK_EQUAL(sigagg::GetProofCommitmentIndex(*below->block.vtx[0]), sigagg::NO_PROOF_COMMITMENT);
    BOOST_CHECK(below->block.vtx[0]->GetWitnessHash() == plain->block.vtx[0]->GetWitnessHash());
    for (size_t i = 1; i < plain->block.vtx.size(); ++i) {
        BOOST_CHECK(below->block.vtx[i]->GetWitnessHash() == plain->block.vtx[i]->GetWitnessHash());
    }
    BOOST_CHECK_EQUAL(sigagg::ProofsMade(), proofs_before);
}

BOOST_AUTO_TEST_CASE(mining_carries_on_when_proving_fails)
{
    const auto plain{Template(/*prove=*/false)};
    const auto same_as_plain = [&](const CBlockTemplate& tmpl) {
        BOOST_REQUIRE_EQUAL(tmpl.block.vtx.size(), plain->block.vtx.size());
        BOOST_CHECK_EQUAL(sigagg::GetProofCommitmentIndex(*tmpl.block.vtx[0]), sigagg::NO_PROOF_COMMITMENT);
        for (size_t i = 0; i < plain->block.vtx.size(); ++i) {
            BOOST_CHECK(tmpl.block.vtx[i]->GetWitnessHash() == plain->block.vtx[i]->GetWitnessHash());
        }
        BOOST_CHECK(tmpl.vchCoinbaseCommitment == plain->vchCoinbaseCommitment);
    };
    const uint64_t proofs_before{sigagg::ProofsMade()};

    // Not enough memory for the proof: the template is built without one.
    // (CreateNewBlock checks every template it returns, so each of these is
    // a valid block.)
    same_as_plain(*Template(/*prove=*/true, /*min_sigs=*/1, /*max_mem_mib=*/1));

    // The prover reports a failure.
    sigagg::SetProverForTesting([](const std::vector<sigagg::SignedMessage>&, std::vector<unsigned char>&, std::vector<unsigned char>&, sigagg::Profile) { return false; });
    same_as_plain(*Template(/*prove=*/true));

    // The prover runs out of memory.
    sigagg::SetProverForTesting([](const std::vector<sigagg::SignedMessage>&, std::vector<unsigned char>&, std::vector<unsigned char>&, sigagg::Profile) -> bool { throw std::bad_alloc{}; });
    same_as_plain(*Template(/*prove=*/true));

    // The prover returns a proof that does not check: it is not used.
    sigagg::SetProverForTesting([](const std::vector<sigagg::SignedMessage>& sigs, std::vector<unsigned char>& proof, std::vector<unsigned char>& claims, sigagg::Profile) {
        proof.assign(1000, 0);
        return sigagg::Commit(sigs, claims);
    });
    same_as_plain(*Template(/*prove=*/true));

    sigagg::SetProverForTesting(nullptr);
    BOOST_CHECK_EQUAL(sigagg::ProofsMade(), proofs_before);
    // With the prover back, the same mempool gives a proved template.
    BOOST_CHECK(sigagg::GetProofCommitmentIndex(*Template(/*prove=*/true)->block.vtx[0]) >= 0);

    // The estimate grows with the number of signatures and the settings.
    sigagg::BlockSignatures few, many;
    few.mldsa.resize(10, {sigagg::Scheme::MLDSA65, {}, {}, {}});
    many.mldsa.resize(700, {sigagg::Scheme::MLDSA65, {}, {}, {}});
    BOOST_CHECK_LT(sigagg::ProvingMemoryEstimate(few, sigagg::Profile::LOW_MEMORY), uint64_t{1} << 30);
    BOOST_CHECK_GT(sigagg::ProvingMemoryEstimate(many, sigagg::Profile::LOW_MEMORY), uint64_t{6800} << 20);
    BOOST_CHECK_GT(sigagg::ProvingMemoryEstimate(many, sigagg::Profile::COMPACT), uint64_t{11800} << 20);
    // The estimate follows the prover's tables, which have a power-of-two
    // number of rows, and stays above what was measured: 1,836 MiB for 129
    // ML-DSA-65 signatures and 3,011 MiB for 200, low-memory settings.
    const auto estimate{[](size_t n65, size_t n87 = 0) {
        sigagg::BlockSignatures s;
        s.mldsa.resize(n65, {sigagg::Scheme::MLDSA65, {}, {}, {}});
        s.mldsa.resize(n65 + n87, {sigagg::Scheme::MLDSA87, {}, {}, {}});
        return sigagg::ProvingMemoryEstimate(s, sigagg::Profile::LOW_MEMORY);
    }};
    BOOST_CHECK_GT(estimate(129), uint64_t{1836} << 20);
    BOOST_CHECK_GT(estimate(200), uint64_t{3011} << 20);
    BOOST_CHECK_EQUAL(estimate(200), estimate(256));
    BOOST_CHECK_LT(estimate(129), estimate(200));
    BOOST_CHECK_GT(estimate(48, 12), uint64_t{960} << 20);
    BOOST_CHECK_GT(estimate(0, 64), estimate(64));
    BOOST_CHECK_EQUAL(estimate(0), uint64_t{400} << 20);
}

BOOST_AUTO_TEST_CASE(proved_template_and_compact_relay)
{
    CTxMemPool& pool{*m_node.mempool};
    const auto plain{Template(/*prove=*/false)};
    const uint64_t proofs_before{sigagg::ProofsMade()};
    const auto tmpl{Template(/*prove=*/true)};
    CBlock block{tmpl->block};
    BOOST_CHECK_EQUAL(sigagg::ProofsMade(), proofs_before + 1);

    // The coinbase carries the proof and commits to it.
    const int proofpos{sigagg::GetProofCommitmentIndex(*block.vtx[0])};
    BOOST_REQUIRE(proofpos >= 0);
    const auto& cb_witness{block.vtx[0]->vin[0].scriptWitness.stack};
    BOOST_REQUIRE_EQUAL(cb_witness.size(), 2U);
    BOOST_CHECK(sigagg::ProofMatchesCommitment(block.vtx[0]->vout[proofpos].scriptPubKey, cb_witness[1]));
    const int commitpos{GetWitnessCommitmentIndex(block)};
    BOOST_REQUIRE(commitpos != NO_WITNESS_COMMITMENT);
    const CScript& commitment{block.vtx[0]->vout[commitpos].scriptPubKey};
    BOOST_CHECK(tmpl->vchCoinbaseCommitment == std::vector<unsigned char>(commitment.begin(), commitment.end()));

    // Same transactions, fees and order as the plain template. ML-DSA
    // signatures are short forms, exactly those the mempool worked out. The
    // SLH-DSA spend and the vault spend (its ML-DSA-87 signature included)
    // are untouched and weigh what they did.
    BOOST_REQUIRE_EQUAL(block.vtx.size(), plain->block.vtx.size());
    BOOST_CHECK(tmpl->vTxFees == plain->vTxFees);
    BOOST_CHECK(tmpl->vTxSigOpsCost == plain->vTxSigOpsCost);
    BOOST_CHECK_EQUAL(block.vtx[0]->GetValueOut(), plain->block.vtx[0]->GetValueOut());
    {
        LOCK(pool.cs);
        for (size_t i = 1; i < block.vtx.size(); ++i) {
            const CTransaction& tx{*block.vtx[i]};
            BOOST_CHECK(tx.GetHash() == plain->block.vtx[i]->GetHash());
            if (tx.GetHash() == slh_spend->GetHash() || tx.GetHash() == vault_spend->GetHash()) {
                const CTransaction& full{tx.GetHash() == slh_spend->GetHash() ? *slh_spend : *vault_spend};
                BOOST_CHECK(tx.GetWitnessHash() == full.GetWitnessHash());
                BOOST_CHECK_EQUAL(GetTransactionWeight(tx), GetTransactionWeight(full));
                BOOST_CHECK_EQUAL(ShortFormCount(tx), 0U);
                continue;
            }
            const auto it{pool.m_short_form_txs.find(tx.GetHash())};
            BOOST_REQUIRE(it != pool.m_short_form_txs.end());
            BOOST_CHECK(tx.GetWitnessHash() == it->second->GetWitnessHash());
            BOOST_CHECK_EQUAL(ShortFormCount(tx), 1U);
            BOOST_CHECK_LT(GetTransactionWeight(tx), GetTransactionWeight(*plain->block.vtx[i]));
        }
    }
    // The proof counts in the block weight.
    BOOST_CHECK_GT(GetBlockWeight(block), 4 * static_cast<int64_t>(cb_witness[1].size()) / 4);
    BOOST_CHECK_GE(GetTransactionWeight(*block.vtx[0]), static_cast<int64_t>(cb_witness[1].size()));

    // The same template again reuses the proof.
    const auto again{Template(/*prove=*/true)};
    BOOST_CHECK_EQUAL(sigagg::ProofsMade(), proofs_before + 1);
    BOOST_CHECK(again->block.vtx[0]->GetWitnessHash() == block.vtx[0]->GetWitnessHash());

    // The proof covers exactly the three signatures of the ML-DSA spends.
    std::string error;
    size_t covered{0};
    BOOST_CHECK_MESSAGE(Check(block, error, &covered), error);
    BOOST_CHECK_EQUAL(covered, spends.size());

    // Compact relay: a node with the same mempool rebuilds the proved block
    // from the coinbase and the short ids alone, as it does the plain one.
    for (const CBlock* b : {&block, &plain->block}) {
        const CBlockHeaderAndShortTxIDs compact{*b, /*nonce=*/7};
        PartiallyDownloadedBlock partial{&pool};
        BOOST_REQUIRE(partial.InitData(compact, {}) == READ_STATUS_OK);
        for (size_t i = 0; i < b->vtx.size(); ++i) BOOST_CHECK(partial.IsTxAvailable(i));
        CBlock rebuilt;
        BOOST_REQUIRE(partial.FillBlock(rebuilt, /*vtx_missing=*/{}, /*segwit_active=*/true) == READ_STATUS_OK);
        BOOST_REQUIRE_EQUAL(rebuilt.vtx.size(), b->vtx.size());
        for (size_t i = 0; i < b->vtx.size(); ++i) BOOST_CHECK(rebuilt.vtx[i]->GetWitnessHash() == b->vtx[i]->GetWitnessHash());
    }

    // The proved block is accepted, and its transactions leave the mempool.
    const int height{WITH_LOCK(::cs_main, return m_node.chainman->ActiveChain().Height() + 1)};
    while (!CheckProofOfWork(block, m_node.chainman->GetConsensus(), height)) ++block.nNonce;
    BOOST_CHECK(m_node.chainman->ProcessNewBlock(std::make_shared<const CBlock>(block), true, true, nullptr));
    BOOST_CHECK(WITH_LOCK(::cs_main, return m_node.chainman->ActiveChain().Tip()->GetBlockHash()) == block.GetHash());
    BOOST_CHECK_EQUAL(pool.size(), 0U);
    BOOST_CHECK(WITH_LOCK(pool.cs, return pool.m_short_form_txs.empty()));
}

BOOST_AUTO_TEST_CASE(proof_covers_exactly_the_short_forms)
{
    CTxMemPool& pool{*m_node.mempool};
    const CBlock proved{Template(/*prove=*/true)->block};
    const CBlock plain{Template(/*prove=*/false)->block};
    std::string error;
    size_t covered{0};
    BOOST_REQUIRE_MESSAGE(Check(proved, error, &covered), error);
    BOOST_CHECK_EQUAL(covered, 3U);

    const size_t first{IndexOf(proved, spends[0]->GetHash())};
    const size_t slh{IndexOf(proved, slh_spend->GetHash())};

    // A signature that the proof covers cannot also be given in full: the
    // block then makes one claim fewer than the proof answers for.
    {
        CBlock b{proved};
        SetWitness(b, first, *spends[0]);
        BOOST_CHECK(!Check(b, error));
        BOOST_CHECK_EQUAL(error, "proof does not match the block");
    }
    // Every short form must be covered: with the proof gone, or made for
    // fewer signatures, the block fails.
    {
        CBlock b{proved};
        CMutableTransaction cb{*b.vtx[0]};
        cb.vin[0].scriptWitness.stack[1].clear();
        b.vtx[0] = MakeTransactionRef(std::move(cb));
        BOOST_CHECK(!Check(b, error));
        BOOST_CHECK_EQUAL(error, "proof does not match the block");
    }

    // A block may prove some transactions and leave others in full.
    CBlock mixed;
    {
        LOCK(::cs_main);
        Chainstate& chainstate{m_node.chainman->ActiveChainstate()};
        const CBlockIndex* tip{chainstate.m_chain.Tip()};
        CBlockUndo undo;
        BOOST_REQUIRE(sigagg::SpentOutputsOfBlock(plain, chainstate.CoinsTip(), tip->nHeight + 1, undo));
        const std::set<Txid> keep_full{spends[0]->GetHash()};
        BOOST_REQUIRE_MESSAGE(sigagg::MakeProvedBlock(plain, undo, GetBlockScriptFlags(*tip, *m_node.chainman), mixed, error,
                                                      sigagg::Profile::LOW_MEMORY, 1, &keep_full), error);
    }
    BOOST_CHECK(mixed.vtx[first]->GetWitnessHash() == spends[0]->GetWitnessHash());
    BOOST_REQUIRE_MESSAGE(Check(mixed, error, &covered), error);
    BOOST_CHECK_EQUAL(covered, 2U);

    // The full signature left outside the proof is checked as in any block.
    {
        CBlock b{mixed};
        CMutableTransaction tx{*b.vtx[first]};
        tx.vin[0].scriptWitness.stack[0][100] ^= 1;
        SetWitness(b, first, CTransaction{tx});
        BOOST_CHECK(!Check(b, error));
        BOOST_CHECK_MESSAGE(error.starts_with("script failed in transaction"), error);
    }
    // Swapping it for its short form does not put it under the proof: that
    // input would be covered by neither a signature nor the proof.
    {
        CBlock b{mixed};
        const CTransactionRef short_form{WITH_LOCK(pool.cs, return pool.m_short_form_txs.at(spends[0]->GetHash()))};
        SetWitness(b, first, *short_form);
        BOOST_CHECK(b.vtx[first]->GetWitnessHash() == proved.vtx[first]->GetWitnessHash());
        BOOST_CHECK(!Check(b, error));
        BOOST_CHECK_EQUAL(error, "proof does not match the block");
    }

    // SLH-DSA stays outside the proof: its signature is checked in full, and
    // nothing of short-form size is taken in its place. The same holds for
    // both signatures of the vault spend.
    const size_t vault_index{IndexOf(proved, vault_spend->GetHash())};
    BOOST_CHECK(proved.vtx[vault_index]->GetWitnessHash() == vault_spend->GetWitnessHash());
    for (const CBlock* base : std::initializer_list<const CBlock*>{&proved, &mixed}) {
        {
            CBlock b{*base};
            CMutableTransaction tx{*b.vtx[slh]};
            tx.vin[0].scriptWitness.stack[0][100] ^= 1;
            SetWitness(b, slh, CTransaction{tx});
            BOOST_CHECK(!Check(b, error));
            BOOST_CHECK_MESSAGE(error.starts_with("script failed in transaction"), error);
        }
        for (const size_t item : {0U, 1U}) {
            CBlock b{*base};
            CMutableTransaction tx{*b.vtx[vault_index]};
            tx.vin[0].scriptWitness.stack[item][100] ^= 1;
            SetWitness(b, vault_index, CTransaction{tx});
            BOOST_CHECK(!Check(b, error));
            BOOST_CHECK_MESSAGE(error.starts_with("script failed in transaction"), error);
        }
        for (const size_t size : {MLDSA65_SHORT_FORM, MLDSA87_SHORT_FORM}) {
            CBlock b{*base};
            CMutableTransaction tx{*b.vtx[slh]};
            auto& sig{tx.vin[0].scriptWitness.stack[0]};
            const unsigned char hashtype{sig.back()};
            sig.assign(size, 0x42);
            sig.back() = hashtype;
            SetWitness(b, slh, CTransaction{tx});
            BOOST_CHECK(!Check(b, error));
            BOOST_CHECK_MESSAGE(error.starts_with("script failed in transaction"), error);
        }
    }

    // The vault input needs an ML-DSA-87 and an SLH-DSA signature. A block
    // that puts the first under the proof and leaves the second in full is
    // refused, although the proof itself is valid for it: an input is
    // answered for by the proof or by full signatures, never by both.
    {
        LOCK(::cs_main);
        Chainstate& chainstate{m_node.chainman->ActiveChainstate()};
        const CBlockIndex* tip{chainstate.m_chain.Tip()};
        const unsigned int flags{GetBlockScriptFlags(*tip, *m_node.chainman)};
        CBlockUndo undo;
        BOOST_REQUIRE(sigagg::SpentOutputsOfBlock(plain, chainstate.CoinsTip(), tip->nHeight + 1, undo));
        sigagg::BlockSignatures sigs;
        BOOST_REQUIRE_MESSAGE(sigagg::CollectBlockSignatures(plain, undo, flags, sigs, error), error);
        // The miner's own collection leaves the vault input out: three
        // signatures to prove, and three that stay (SLH-DSA twice, and the
        // vault's ML-DSA-87 one).
        BOOST_CHECK_EQUAL(sigs.mldsa.size(), 3U);
        BOOST_CHECK_EQUAL(sigs.other_count, 3U);
        // Add the vault's ML-DSA-87 signature by hand, in block order.
        const uint32_t vault{static_cast<uint32_t>(IndexOf(plain, vault_spend->GetHash()))};
        const auto& vault_sig{vault_spend->vin[0].scriptWitness.stack.at(1)};
        const CPubKey vault_key{mldsa87.GetPubKey()};
        sigagg::SignedMessage extra{sigagg::Scheme::MLDSA87,
                                    std::vector<unsigned char>(vault_key.begin() + 1, vault_key.end()),
                                    std::vector<unsigned char>(vault_sighash.begin(), vault_sighash.end()),
                                    std::vector<unsigned char>(vault_sig.begin(), vault_sig.end() - 1)};
        size_t at{0};
        while (at < sigs.where.size() && sigs.where[at].first < vault) ++at;
        sigs.mldsa.insert(sigs.mldsa.begin() + at, std::move(extra));
        sigs.where.insert(sigs.where.begin() + at, {vault, 0});
        std::vector<unsigned char> proof, claims_bytes;
        std::vector<sigagg::Claim> claims;
        BOOST_REQUIRE(sigagg::Prove(sigs.mldsa, proof, claims_bytes));
        BOOST_REQUIRE(sigagg::Verify(proof, claims_bytes));
        BOOST_REQUIRE(sigagg::DecodeClaims(claims_bytes, claims));
        CBlock b;
        BOOST_REQUIRE_MESSAGE(sigagg::StripBlock(plain, sigs, claims, b, error), error);
        BOOST_CHECK_EQUAL(ShortFormCount(*b.vtx[vault]), 1U);
        BOOST_CHECK(!sigagg::CheckStrippedBlock(b, undo, flags, proof, error));
        BOOST_CHECK_MESSAGE(error.ends_with("mixes short forms and full signatures"), error);
        // With the vault's signature back in full, the same proof answers for
        // one claim too many.
        b.vtx[vault] = plain.vtx[vault];
        BOOST_CHECK(!sigagg::CheckStrippedBlock(b, undo, flags, proof, error));
        BOOST_CHECK_EQUAL(error, "proof does not match the block");
    }

    // A proof made for one block does not carry over to another set of
    // signatures: the mixed block's proof on the fully stripped block fails.
    {
        CBlock b{proved};
        CMutableTransaction cb{*b.vtx[0]};
        cb.vin[0].scriptWitness.stack[1] = mixed.vtx[0]->vin[0].scriptWitness.stack[1];
        b.vtx[0] = MakeTransactionRef(std::move(cb));
        BOOST_CHECK(!Check(b, error));
        BOOST_CHECK_EQUAL(error, "proof does not match the block");
    }
}

BOOST_AUTO_TEST_SUITE_END()
