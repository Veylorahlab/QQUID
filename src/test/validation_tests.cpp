// Copyright (c) 2014-2021 The Bitcoin Core developers
// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <chainparams.h>
#include <consensus/amount.h>
#include <consensus/merkle.h>
#include <core_io.h>
#include <hash.h>
#include <net.h>
#include <pow.h>
#include <primitives/block.h>
#include <uint256.h>
#include <util/chaintype.h>
#include <versionbits.h>
#include <util/time.h>
#include <validation.h>

#include <algorithm>
#include <limits>
#include <string>

#include <test/util/setup_common.h>

#include <boost/test/unit_test.hpp>

BOOST_FIXTURE_TEST_SUITE(validation_tests, TestingSetup)

static void TestBlockSubsidyHalvings(const Consensus::Params& consensusParams)
{
    // Subsidy schedule:
    // - Initial subsidy is 40 * COIN.
    // - At each of the first three steps, the subsidy quarters (right shift by 2).
    // - After that it stays at TAIL_EMISSION (0.625 * COIN) forever.
    // - The distance between steps doubles each time (cumulative height schedule).
    //
    // This test checks behavior at each subsidy transition boundary.
    const CAmount initial_subsidy{40 * COIN};
    BOOST_CHECK_EQUAL(GetBlockSubsidy(/*nHeight=*/0, consensusParams), initial_subsidy);

    const int64_t interval0{consensusParams.nSubsidyHalvingInterval};
    BOOST_CHECK(interval0 > 0);

    CAmount prev_subsidy{initial_subsidy};
    int64_t interval{interval0};
    int64_t boundary_height{interval0};

    // Iterate transitions until we hit the int height limit.
    for (int step = 0; step <= 64; ++step) {
        if (boundary_height > std::numeric_limits<int>::max()) break;

        const int boundary{static_cast<int>(boundary_height)};
        // After three quarterings the subsidy stays at the tail emission.
        const CAmount expected{step < TAIL_EMISSION_STEP ? prev_subsidy >> 2 : TAIL_EMISSION};
        BOOST_TEST_CONTEXT("step=" << step << " boundary=" << boundary_height << " interval0=" << interval0) {
            if (boundary > 0) {
                BOOST_CHECK_EQUAL(GetBlockSubsidy(boundary - 1, consensusParams), prev_subsidy);
            }

            BOOST_CHECK_EQUAL(GetBlockSubsidy(boundary, consensusParams), expected);
        }

        BOOST_CHECK(expected > 0);
        prev_subsidy = expected;

        // Next boundary increases by a doubled interval.
        if (interval > (std::numeric_limits<int64_t>::max() / 2)) break;
        interval *= 2;
        if (boundary_height > (std::numeric_limits<int64_t>::max() - interval)) break;
        boundary_height += interval;
    }
}

static void TestBlockSubsidyHalvings(int nSubsidyHalvingInterval)
{
    Consensus::Params consensusParams;
    consensusParams.nSubsidyHalvingInterval = nSubsidyHalvingInterval;
    TestBlockSubsidyHalvings(consensusParams);
}

BOOST_AUTO_TEST_CASE(block_subsidy_test)
{
    const auto chainParams = CreateChainParams(*m_node.args, ChainType::MAIN);
    TestBlockSubsidyHalvings(chainParams->GetConsensus()); // As in main
    TestBlockSubsidyHalvings(150); // As in regtest
    TestBlockSubsidyHalvings(1000); // Just another interval
}

BOOST_AUTO_TEST_CASE(subsidy_limit_test)
{
    const auto chainParams = CreateChainParams(*m_node.args, ChainType::MAIN);
    // Exact total subsidy up to a fixed height, based on the subsidy schedule with tail emission.
    // Keeping this as a constant catches accidental changes to emission parameters.
    constexpr int64_t max_height{14'000'000};
    constexpr CAmount expected_total{CAmount{4238281250000000}};

    const auto& consensus{chainParams->GetConsensus()};
    BOOST_CHECK(consensus.nSubsidyHalvingInterval > 0);

    CAmount sum{0};
    CAmount subsidy{GetBlockSubsidy(/*nHeight=*/0, consensus)};

    int64_t height{0};
    int64_t interval{consensus.nSubsidyHalvingInterval};
    int64_t next_change{interval};

    while (height < max_height) {
        const int64_t end{std::min<int64_t>(max_height, next_change)};
        const int64_t blocks{end - height};
        BOOST_CHECK(blocks >= 0);

        BOOST_CHECK(subsidy <= 40 * COIN);
        sum += subsidy * blocks;
        BOOST_CHECK(MoneyRange(sum));

        height = end;
        if (height >= max_height) break;

        // Move to next step: quarter subsidy (down to the tail) and double interval.
        subsidy = std::max(subsidy >> 2, TAIL_EMISSION);
        interval *= 2;
        next_change += interval;
    }

    BOOST_CHECK_EQUAL(sum, expected_total);
}

// Fair launch slow start: the subsidy of heights 1..1440 rises in equal steps
// to the full 40 QPAY. Later heights, including every stage boundary, pay
// exactly what they paid without it.
BOOST_AUTO_TEST_CASE(slow_start_subsidy_test)
{
    for (const auto chain : {ChainType::MAIN, ChainType::TESTNET}) {
        const auto chain_params = CreateChainParams(*m_node.args, chain);
        const Consensus::Params& consensus{chain_params->GetConsensus()};
        BOOST_CHECK_EQUAL(consensus.nSubsidySlowStartBlocks, 1440);

        BOOST_CHECK_EQUAL(GetBlockSubsidy(1, consensus), 40 * COIN / 1440); // 0.02777777 QPAY
        BOOST_CHECK_EQUAL(GetBlockSubsidy(1, consensus), 2'777'777);
        BOOST_CHECK_EQUAL(GetBlockSubsidy(2, consensus), 5'555'555);
        BOOST_CHECK_EQUAL(GetBlockSubsidy(720, consensus), 20 * COIN);
        BOOST_CHECK_EQUAL(GetBlockSubsidy(1439, consensus), 40 * COIN * 1439 / 1440);
        BOOST_CHECK_EQUAL(GetBlockSubsidy(1439, consensus), 3'997'222'222);
        BOOST_CHECK_EQUAL(GetBlockSubsidy(1440, consensus), 40 * COIN);
        BOOST_CHECK_EQUAL(GetBlockSubsidy(1441, consensus), 40 * COIN);

        CAmount first_day{0};
        CAmount previous{0};
        for (int height = 1; height <= 1440; ++height) {
            const CAmount subsidy{GetBlockSubsidy(height, consensus)};
            BOOST_CHECK(subsidy > previous); // strictly rising
            BOOST_CHECK(subsidy <= 40 * COIN);
            previous = subsidy;
            first_day += subsidy;
        }
        // First 1,440 blocks: 28,819.99999360 QPAY, against 57,600 without the slow start.
        BOOST_CHECK_EQUAL(first_day, 2'881'999'999'360);
        BOOST_CHECK_EQUAL(40 * COIN * 1440, 57'600 * COIN);

        // The stage boundaries are not shifted.
        BOOST_CHECK_EQUAL(GetBlockSubsidy(512'499, consensus), 40 * COIN);
        BOOST_CHECK_EQUAL(GetBlockSubsidy(512'500, consensus), 10 * COIN);
        BOOST_CHECK_EQUAL(GetBlockSubsidy(1'537'499, consensus), 10 * COIN);
        BOOST_CHECK_EQUAL(GetBlockSubsidy(1'537'500, consensus), 5 * COIN / 2);
        BOOST_CHECK_EQUAL(GetBlockSubsidy(3'587'499, consensus), 5 * COIN / 2);
        BOOST_CHECK_EQUAL(GetBlockSubsidy(3'587'500, consensus), TAIL_EMISSION);
    }

    // Regtest has no slow start unless a test asks for one.
    const auto regtest = CreateChainParams(*m_node.args, ChainType::REGTEST);
    BOOST_CHECK_EQUAL(regtest->GetConsensus().nSubsidySlowStartBlocks, 0);
    BOOST_CHECK_EQUAL(GetBlockSubsidy(1, regtest->GetConsensus()), 40 * COIN);

    // A slow start longer than the first stage still never exceeds the stage's subsidy.
    Consensus::Params odd{regtest->GetConsensus()};
    odd.nSubsidyHalvingInterval = 20;
    odd.nSubsidySlowStartBlocks = 100;
    BOOST_CHECK_EQUAL(GetBlockSubsidy(19, odd), 40 * COIN * 19 / 100);
    BOOST_CHECK_EQUAL(GetBlockSubsidy(20, odd), 10 * COIN * 20 / 100);
    BOOST_CHECK_EQUAL(GetBlockSubsidy(100, odd), 5 * COIN / 2);
}

BOOST_AUTO_TEST_CASE(tail_emission_test)
{
    // Mainnet schedule: 40, 10 and 2.5 QPAY per block for the first three
    // stages, then a permanent tail of exactly 0.625 QPAY per block.
    const auto chainParams = CreateChainParams(*m_node.args, ChainType::MAIN);
    const auto& consensus{chainParams->GetConsensus()};
    BOOST_CHECK_EQUAL(consensus.nSubsidyHalvingInterval, 512500);
    BOOST_CHECK_EQUAL(TAIL_EMISSION, 5 * COIN / 8);

    // Stage boundaries: 512,500 / 1,537,500 / 3,587,500.
    BOOST_CHECK_EQUAL(GetBlockSubsidy(0, consensus), 40 * COIN);
    BOOST_CHECK_EQUAL(GetBlockSubsidy(512'499, consensus), 40 * COIN);
    BOOST_CHECK_EQUAL(GetBlockSubsidy(512'500, consensus), 10 * COIN);
    BOOST_CHECK_EQUAL(GetBlockSubsidy(1'537'499, consensus), 10 * COIN);
    BOOST_CHECK_EQUAL(GetBlockSubsidy(1'537'500, consensus), 5 * COIN / 2);
    BOOST_CHECK_EQUAL(GetBlockSubsidy(3'587'499, consensus), 5 * COIN / 2);
    BOOST_CHECK_EQUAL(GetBlockSubsidy(3'587'500, consensus), TAIL_EMISSION);

    // The tail never changes again, out to the largest representable height.
    for (const int64_t h : {int64_t{3'587'501}, int64_t{7'687'500}, int64_t{7'687'501}, int64_t{15'887'500},
                            int64_t{100'000'000}, int64_t{1'000'000'000}, int64_t{std::numeric_limits<int>::max()}}) {
        BOOST_CHECK_EQUAL(GetBlockSubsidy(static_cast<int>(h), consensus), TAIL_EMISSION);
    }

    // The reward is never zero at any height (sampled every stage boundary
    // and in between, for main, test, regtest and a range of intervals).
    for (const int interval : {consensus.nSubsidyHalvingInterval, 20, 150, 1000, 1}) {
        Consensus::Params p{consensus};
        p.nSubsidyHalvingInterval = interval;
        for (int64_t h{0}; h <= std::numeric_limits<int>::max(); h = h * 2 + 1) {
            // The slow start pays less than the tail for a short while, but never nothing.
            const CAmount floor{h >= 1 && h < p.nSubsidySlowStartBlocks ? 1 : TAIL_EMISSION};
            BOOST_CHECK(GetBlockSubsidy(static_cast<int>(h), p) >= floor);
        }
        BOOST_CHECK_EQUAL(GetBlockSubsidy(std::numeric_limits<int>::max(), p), TAIL_EMISSION);
    }

    // Supply when the tail starts (~year 6.8): 35,875,000 QPAY, as planned.
    const CAmount at_tail{40 * COIN * 512'500 + 10 * COIN * 1'025'000 + 5 * COIN / 2 * 2'050'000};
    BOOST_CHECK_EQUAL(at_tail, 35'875'000 * COIN);
    // Long-run issuance: 0.625 QPAY * 1440 blocks/day = 900 QPAY a day.
    BOOST_CHECK_EQUAL(TAIL_EMISSION * 1440, 900 * COIN);

    // MAX_MONEY is a per-amount sanity bound, not a supply cap. Total supply
    // at the largest representable height (~4,080 years of blocks) stays far
    // below int64_t, and passes MAX_MONEY only after about 500 years.
    BOOST_CHECK_EQUAL(MAX_MONEY, 200'000'000 * COIN);
    const int64_t tail_blocks_to_max_height{int64_t{std::numeric_limits<int>::max()} - 3'587'500 + 1};
    const CAmount supply_at_max_height{at_tail + TAIL_EMISSION * tail_blocks_to_max_height};
    BOOST_CHECK(supply_at_max_height > 0);
    BOOST_CHECK(supply_at_max_height < std::numeric_limits<CAmount>::max() / 4);
    const int64_t blocks_per_year{1440 * 365};
    BOOST_CHECK(at_tail + TAIL_EMISSION * (500 * blocks_per_year - 3'587'500) < MAX_MONEY);

    // The genesis block creates no spendable coins: no premine.
    BOOST_CHECK_EQUAL(chainParams->GenesisBlock().vtx[0]->vout[0].nValue, 0);
    BOOST_CHECK(chainParams->GenesisBlock().vtx[0]->vout[0].scriptPubKey.IsUnspendable());
}

BOOST_AUTO_TEST_CASE(header_pow_worker_pool_reuses_threads)
{
    ChainstateManager& chainman = *Assert(m_node.chainman);
    const CBlockHeader header = chainman.GetParams().GenesisBlock().GetBlockHeader();
    std::vector<CBlockHeader> headers(256, header);

    BOOST_CHECK(chainman.HasValidHeadersProofOfWork(headers));
    BOOST_CHECK(chainman.HasValidHeadersProofOfWork(headers));
}

//! Test retrieval of valid assumeutxo values.
BOOST_AUTO_TEST_CASE(test_assumeutxo)
{
    const auto params = CreateChainParams(*m_node.args, ChainType::REGTEST);

    // These heights don't have assumeutxo configurations associated, per the contents
    // of kernel/chainparams.cpp.
    std::vector<int> bad_heights{0, 100, 111, 115, 209, 211};

    for (auto empty : bad_heights) {
        const auto out = params->AssumeutxoForHeight(empty);
        BOOST_CHECK(!out);
    }

    const auto out110 = *params->AssumeutxoForHeight(110);
    BOOST_CHECK_EQUAL(out110.hash_serialized.ToString(), "ce0b9b56f2138751bf65bd90e57a2167be543e4e6474a7746bca79fb71d61d68");
    BOOST_CHECK_EQUAL(out110.m_chain_tx_count, 111U);

    const auto out110_2 = *params->AssumeutxoForBlockhash(uint256{"9d05cba2cd230339cea9eb165fabf698c6007aaa84c216c9b3beaae0568897dd"});
    BOOST_CHECK_EQUAL(out110_2.hash_serialized.ToString(), "ce0b9b56f2138751bf65bd90e57a2167be543e4e6474a7746bca79fb71d61d68");
    BOOST_CHECK_EQUAL(out110_2.m_chain_tx_count, 111U);
}

BOOST_AUTO_TEST_CASE(block_malleation)
{
    // Test utilities that calls `IsBlockMutated` and then clears the validity
    // cache flags on `CBlock`.
    auto is_mutated = [](CBlock& block, bool check_witness_root) {
        bool mutated{IsBlockMutated(block, check_witness_root)};
        block.fChecked = false;
        block.m_checked_witness_commitment = false;
        block.m_checked_merkle_root = false;
        return mutated;
    };
    auto is_not_mutated = [&is_mutated](CBlock& block, bool check_witness_root) {
        return !is_mutated(block, check_witness_root);
    };

    // Test utilities to create coinbase transactions and insert witness
    // commitments.
    //
    // Note: this will not include the witness stack by default to avoid
    // triggering the "no witnesses allowed for blocks that don't commit to
    // witnesses" rule when testing other malleation vectors.
    auto create_coinbase_tx = [](bool include_witness = false) {
        CMutableTransaction coinbase;
        coinbase.vin.resize(1);
        if (include_witness) {
            coinbase.vin[0].scriptWitness.stack.resize(1);
            coinbase.vin[0].scriptWitness.stack[0] = std::vector<unsigned char>(32, 0x00);
        }

        coinbase.vout.resize(1);
        coinbase.vout[0].scriptPubKey.resize(MINIMUM_WITNESS_COMMITMENT);
        coinbase.vout[0].scriptPubKey[0] = OP_RETURN;
        coinbase.vout[0].scriptPubKey[1] = 0x24;
        coinbase.vout[0].scriptPubKey[2] = 0xaa;
        coinbase.vout[0].scriptPubKey[3] = 0x21;
        coinbase.vout[0].scriptPubKey[4] = 0xa9;
        coinbase.vout[0].scriptPubKey[5] = 0xed;

        auto tx = MakeTransactionRef(coinbase);
        assert(tx->IsCoinBase());
        return tx;
    };
    auto insert_witness_commitment = [](CBlock& block, uint256 commitment) {
        assert(!block.vtx.empty() && block.vtx[0]->IsCoinBase() && !block.vtx[0]->vout.empty());

        CMutableTransaction mtx{*block.vtx[0]};
        CHash256().Write(commitment).Write(std::vector<unsigned char>(32, 0x00)).Finalize(commitment);
        memcpy(&mtx.vout[0].scriptPubKey[6], commitment.begin(), 32);
        block.vtx[0] = MakeTransactionRef(mtx);
    };

    {
        CBlock block;

        // Empty block is expected to have merkle root of 0x0.
        BOOST_CHECK(block.vtx.empty());
        block.hashMerkleRoot = uint256{1};
        BOOST_CHECK(is_mutated(block, /*check_witness_root=*/false));
        block.hashMerkleRoot = uint256{};
        BOOST_CHECK(is_not_mutated(block, /*check_witness_root=*/false));

        // Block with a single coinbase tx is mutated if the merkle root is not
        // equal to the coinbase tx's hash.
        block.vtx.push_back(create_coinbase_tx());
        BOOST_CHECK(block.vtx[0]->GetHash().ToUint256() != block.hashMerkleRoot);
        BOOST_CHECK(is_mutated(block, /*check_witness_root=*/false));
        block.hashMerkleRoot = block.vtx[0]->GetHash().ToUint256();
        BOOST_CHECK(is_not_mutated(block, /*check_witness_root=*/false));

        // Block with two transactions is mutated if the merkle root does not
        // match the double sha256 of the concatenation of the two transaction
        // hashes.
        block.vtx.push_back(MakeTransactionRef(CMutableTransaction{}));
        BOOST_CHECK(is_mutated(block, /*check_witness_root=*/false));
        HashWriter hasher;
        hasher.write(block.vtx[0]->GetHash());
        hasher.write(block.vtx[1]->GetHash());
        block.hashMerkleRoot = hasher.GetHash();
        BOOST_CHECK(is_not_mutated(block, /*check_witness_root=*/false));

        // Block with two transactions is mutated if any node is duplicate.
        {
            block.vtx[1] = block.vtx[0];
            HashWriter hasher;
            hasher.write(block.vtx[0]->GetHash());
            hasher.write(block.vtx[1]->GetHash());
            block.hashMerkleRoot = hasher.GetHash();
            BOOST_CHECK(is_mutated(block, /*check_witness_root=*/false));
        }

        // Blocks with 64-byte coinbase transactions are not considered mutated
        block.vtx.clear();
        {
            CMutableTransaction mtx;
            mtx.vin.resize(1);
            mtx.vout.resize(1);
            mtx.vout[0].scriptPubKey.resize(4);
            block.vtx.push_back(MakeTransactionRef(mtx));
            block.hashMerkleRoot = block.vtx.back()->GetHash().ToUint256();
            assert(block.vtx.back()->IsCoinBase());
            assert(GetSerializeSize(TX_NO_WITNESS(block.vtx.back())) == 64);
        }
        BOOST_CHECK(is_not_mutated(block, /*check_witness_root=*/false));
    }

    {
        // Test merkle root malleation

        // Pseudo code to mine transactions tx{1,2,3}:
        //
        // ```
        // loop {
        //   tx1 = random_tx()
        //   tx2 = random_tx()
        //   tx3 = deserialize_tx(txid(tx1) || txid(tx2));
        //   if serialized_size_without_witness(tx3) == 64 {
        //     print(hex(tx3))
        //     break
        //   }
        // }
        // ```
        //
        // The `random_tx` function used to mine the txs below simply created
        // empty transactions with a random version field.
        CMutableTransaction tx1;
        BOOST_CHECK(DecodeHexTx(tx1, "ff204bd0000000000000", /*try_no_witness=*/true, /*try_witness=*/false));
        CMutableTransaction tx2;
        BOOST_CHECK(DecodeHexTx(tx2, "8ae53c92000000000000", /*try_no_witness=*/true, /*try_witness=*/false));
        CMutableTransaction tx3;
        BOOST_CHECK(DecodeHexTx(tx3, "cdaf22d00002c6a7f848f8ae4d30054e61dcf3303d6fe01d282163341f06feecc10032b3160fcab87bdfe3ecfb769206ef2d991b92f8a268e423a6ef4d485f06", /*try_no_witness=*/true, /*try_witness=*/false));
        {
            // Verify that double_sha256(txid1||txid2) == txid3
            HashWriter hasher;
            hasher.write(tx1.GetHash());
            hasher.write(tx2.GetHash());
            assert(hasher.GetHash() == tx3.GetHash().ToUint256());
            // Verify that tx3 is 64 bytes in size (without witness).
            assert(GetSerializeSize(TX_NO_WITNESS(tx3)) == 64);
        }

        CBlock block;
        block.vtx.push_back(MakeTransactionRef(tx1));
        block.vtx.push_back(MakeTransactionRef(tx2));
        uint256 merkle_root = block.hashMerkleRoot = BlockMerkleRoot(block);
        BOOST_CHECK(is_not_mutated(block, /*check_witness_root=*/false));

        // Mutate the block by replacing the two transactions with one 64-byte
        // transaction that serializes into the concatenation of the txids of
        // the transactions in the unmutated block.
        block.vtx.clear();
        block.vtx.push_back(MakeTransactionRef(tx3));
        BOOST_CHECK(!block.vtx.back()->IsCoinBase());
        BOOST_CHECK(BlockMerkleRoot(block) == merkle_root);
        BOOST_CHECK(is_mutated(block, /*check_witness_root=*/false));
    }

    {
        CBlock block;
        block.vtx.push_back(create_coinbase_tx(/*include_witness=*/true));
        {
            CMutableTransaction mtx;
            mtx.vin.resize(1);
            mtx.vin[0].scriptWitness.stack.resize(1);
            mtx.vin[0].scriptWitness.stack[0] = {0};
            block.vtx.push_back(MakeTransactionRef(mtx));
        }
        block.hashMerkleRoot = BlockMerkleRoot(block);
        // Block with witnesses is considered mutated if the witness commitment
        // is not validated.
        BOOST_CHECK(is_mutated(block, /*check_witness_root=*/false));
        // Block with invalid witness commitment is considered mutated.
        BOOST_CHECK(is_mutated(block, /*check_witness_root=*/true));

        // Block with valid commitment is not mutated
        {
            auto commitment{BlockWitnessMerkleRoot(block)};
            insert_witness_commitment(block, commitment);
            block.hashMerkleRoot = BlockMerkleRoot(block);
        }
        BOOST_CHECK(is_not_mutated(block, /*check_witness_root=*/true));

        // Malleating witnesses should be caught by `IsBlockMutated`.
        {
            CMutableTransaction mtx{*block.vtx[1]};
            assert(!mtx.vin[0].scriptWitness.stack[0].empty());
            ++mtx.vin[0].scriptWitness.stack[0][0];
            block.vtx[1] = MakeTransactionRef(mtx);
        }
        // Without also updating the witness commitment, the merkle root should
        // not change when changing one of the witnesses.
        BOOST_CHECK(block.hashMerkleRoot == BlockMerkleRoot(block));
        BOOST_CHECK(is_mutated(block, /*check_witness_root=*/true));
        {
            auto commitment{BlockWitnessMerkleRoot(block)};
            insert_witness_commitment(block, commitment);
            block.hashMerkleRoot = BlockMerkleRoot(block);
        }
        BOOST_CHECK(is_not_mutated(block, /*check_witness_root=*/true));

        // Test malleating the coinbase witness reserved value
        {
            CMutableTransaction mtx{*block.vtx[0]};
            mtx.vin[0].scriptWitness.stack.resize(0);
            block.vtx[0] = MakeTransactionRef(mtx);
            block.hashMerkleRoot = BlockMerkleRoot(block);
        }
        BOOST_CHECK(is_mutated(block, /*check_witness_root=*/true));
    }
}

namespace {
constexpr int64_t TEST_LAUNCH_TIME{2'000'000'000};
struct LaunchTimeTestingSetup : TestingSetup {
    LaunchTimeTestingSetup() : TestingSetup{ChainType::REGTEST, {.extra_args = {"-launchtime=2000000000"}}} {}
};
} // namespace

// Fair launch: no block after genesis is valid with a timestamp before the
// launch time, and a node does not accept one stamped at the launch time
// until its own clock is within the future-timestamp limit of it.
BOOST_FIXTURE_TEST_CASE(launch_time_rule, LaunchTimeTestingSetup)
{
    ChainstateManager& chainman{*Assert(m_node.chainman)};
    const Consensus::Params& consensus{chainman.GetConsensus()};
    BOOST_REQUIRE_EQUAL(consensus.nLaunchTime, TEST_LAUNCH_TIME);
    const CBlockIndex* genesis{WITH_LOCK(cs_main, return chainman.ActiveChain().Tip())};
    BOOST_REQUIRE_EQUAL(genesis->nHeight, 0);
    BOOST_REQUIRE_LT(genesis->GetBlockTime(), TEST_LAUNCH_TIME);

    // A header for the block after `prev`, with valid proof of work.
    const auto make_header = [&](const CBlockIndex* prev, int64_t time, uint32_t salt) {
        CBlockHeader header;
        header.nVersion = VERSIONBITS_TOP_BITS;
        header.hashPrevBlock = prev->GetBlockHash();
        header.hashMerkleRoot = uint256{static_cast<uint8_t>(salt)};
        header.nTime = static_cast<uint32_t>(time);
        header.nBits = GetNextWorkRequired(prev, &header, consensus);
        while (!CheckProofOfWork(header, consensus, prev->nHeight + 1)) ++header.nNonce;
        return header;
    };
    const auto reject_reason = [&](const CBlockHeader& header) -> std::string {
        BlockValidationState state;
        const bool accepted{chainman.ProcessNewBlockHeaders({{header}}, /*min_pow_checked=*/true, state)};
        return accepted ? "" : state.GetRejectReason();
    };

    // Long before launch: a block stamped "now" is too early, and a block
    // stamped at the launch time is too far in the future. Nothing is valid.
    SetMockTime(TEST_LAUNCH_TIME - 3 * 60 * 60);
    BOOST_CHECK_EQUAL(reject_reason(make_header(genesis, TEST_LAUNCH_TIME - 3 * 60 * 60, 1)), "time-before-launch");
    BOOST_CHECK_EQUAL(reject_reason(make_header(genesis, TEST_LAUNCH_TIME - 1, 2)), "time-before-launch");
    BOOST_CHECK_EQUAL(reject_reason(make_header(genesis, TEST_LAUNCH_TIME, 3)), "time-too-new");

    // At launch: one second early is still invalid, the launch second is valid.
    SetMockTime(TEST_LAUNCH_TIME);
    BOOST_CHECK_EQUAL(reject_reason(make_header(genesis, TEST_LAUNCH_TIME - 1, 4)), "time-before-launch");
    const CBlockHeader first{make_header(genesis, TEST_LAUNCH_TIME, 5)};
    BOOST_CHECK_EQUAL(reject_reason(first), "");
    const CBlockIndex* first_index{WITH_LOCK(cs_main, return chainman.m_blockman.LookupBlockIndex(first.GetHash()))};
    BOOST_REQUIRE(first_index != nullptr);

    // Later blocks are checked the same way.
    BOOST_REQUIRE_LT(first_index->GetMedianTimePast(), TEST_LAUNCH_TIME + 1);
    BOOST_CHECK_EQUAL(reject_reason(make_header(first_index, TEST_LAUNCH_TIME - 1, 6)), "time-too-old");
    const CBlockHeader second{make_header(first_index, TEST_LAUNCH_TIME + 1, 7)};
    BOOST_CHECK_EQUAL(reject_reason(second), "");
    const CBlockIndex* second_index{WITH_LOCK(cs_main, return chainman.m_blockman.LookupBlockIndex(second.GetHash()))};
    BOOST_REQUIRE(second_index != nullptr);
    // Median-time-past of block 2 is block 1's time, so a block 3 stamped
    // before the launch can only be refused by one of the two rules.
    const std::string third{reject_reason(make_header(second_index, TEST_LAUNCH_TIME - 1, 8))};
    BOOST_CHECK(third == "time-too-old" || third == "time-before-launch");
    SetMockTime(0);
}

// The launch time set for each network.
BOOST_AUTO_TEST_CASE(launch_time_parameters)
{
    const auto main_params{CreateChainParams(*m_node.args, ChainType::MAIN)};
    const auto test_params{CreateChainParams(*m_node.args, ChainType::TESTNET)};
    const auto regtest_params{CreateChainParams(*m_node.args, ChainType::REGTEST)};
    // Mainnet carries a placeholder until the release is built: 2100-01-01.
    BOOST_CHECK_EQUAL(main_params->GetConsensus().nLaunchTime, 4'102'444'800);
    BOOST_CHECK_GT(main_params->GetConsensus().nLaunchTime, main_params->GenesisBlock().GetBlockTime());
    BOOST_CHECK_LE(main_params->GetConsensus().nLaunchTime, std::numeric_limits<uint32_t>::max());
    // Testnet has its own placeholder; regtest has no rule unless asked.
    BOOST_CHECK_EQUAL(test_params->GetConsensus().nLaunchTime, 4'102'444'800);
    BOOST_CHECK_GT(test_params->GetConsensus().nLaunchTime, test_params->GenesisBlock().GetBlockTime());
    BOOST_CHECK_EQUAL(regtest_params->GetConsensus().nLaunchTime, 0);
    // The genesis blocks are unchanged.
    BOOST_CHECK_EQUAL(main_params->GenesisBlock().GetHash().ToString(), "c885c9e274d5133daed6ff8be0f2e2bed5faa88d96fddf9dcb4504b7dfa3cb36");
    BOOST_CHECK_EQUAL(test_params->GenesisBlock().GetHash().ToString(), "107b0cf53c708034fe207a97770f81e63c1066a716329b97c4ccae5fe9af3a14");
}

// Testnet and mainnet must not accept each other's addresses, keys or peers.
BOOST_AUTO_TEST_CASE(testnet_is_separate_from_mainnet)
{
    const auto main_params{CreateChainParams(*m_node.args, ChainType::MAIN)};
    const auto test_params{CreateChainParams(*m_node.args, ChainType::TESTNET)};
    for (const auto type : {CChainParams::PUBKEY_ADDRESS, CChainParams::SCRIPT_ADDRESS, CChainParams::SCRIPT_ADDRESS2, CChainParams::SECRET_KEY}) {
        BOOST_CHECK(main_params->Base58Prefix(type) != test_params->Base58Prefix(type));
    }
    BOOST_CHECK(main_params->Bech32HRP() != test_params->Bech32HRP());
    BOOST_CHECK(main_params->Bech32PQHRP() != test_params->Bech32PQHRP());
    BOOST_CHECK(main_params->MessageStart() != test_params->MessageStart());
    BOOST_CHECK(main_params->GetDefaultPort() != test_params->GetDefaultPort());
    BOOST_CHECK_EQUAL(main_params->GetDefaultPort(), 41410);
    BOOST_CHECK_EQUAL(test_params->GetDefaultPort(), 41420);
    BOOST_CHECK(main_params->GenesisBlock().GetHash() != test_params->GenesisBlock().GetHash());

    // The launch rules are the same on both; only the starting difficulty is
    // easier on testnet.
    const Consensus::Params& main_consensus{main_params->GetConsensus()};
    const Consensus::Params& test_consensus{test_params->GetConsensus()};
    BOOST_CHECK_EQUAL(main_consensus.nSubsidySlowStartBlocks, test_consensus.nSubsidySlowStartBlocks);
    BOOST_CHECK_EQUAL(main_consensus.nPowEarlyBlocks, test_consensus.nPowEarlyBlocks);
    BOOST_CHECK_EQUAL(main_consensus.nPowEarlyAveragingWindow, test_consensus.nPowEarlyAveragingWindow);
    BOOST_CHECK_EQUAL(main_consensus.nPowAveragingWindow, test_consensus.nPowAveragingWindow);
    BOOST_CHECK_EQUAL(main_consensus.nPowMaxAdjustUp, test_consensus.nPowMaxAdjustUp);
    BOOST_CHECK_EQUAL(main_consensus.nPowMaxAdjustDown, test_consensus.nPowMaxAdjustDown);
    BOOST_CHECK_EQUAL(main_consensus.fPowAllowMinDifficultyBlocks, test_consensus.fPowAllowMinDifficultyBlocks);
    BOOST_CHECK(!test_consensus.nPowAllowMinDifficultyBlocksAfterHeight.has_value());
    BOOST_CHECK(test_consensus.nLaunchTime > 0);
    BOOST_CHECK(main_consensus.powLimit == test_consensus.powLimit);
}

BOOST_AUTO_TEST_SUITE_END()
