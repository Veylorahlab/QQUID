// Copyright (c) 2027 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <chain.h>
#include <chainparams.h>
#include <consensus/validation.h>
#include <kernel/chainparams.h>
#include <node/blockstorage.h>
#include <pow.h>
#include <primitives/block.h>
#include <sync.h>
#include <test/util/setup_common.h>
#include <uint256.h>
#include <util/chaintype.h>
#include <util/strencodings.h>
#include <util/time.h>
#include <validation.h>

#include <boost/test/unit_test.hpp>

#include <memory>
#include <string>
#include <vector>

BOOST_AUTO_TEST_SUITE(checkpoints_tests)

//! The main network's checkpoints are the ones this release was given.
BOOST_FIXTURE_TEST_CASE(mainnet_checkpoints, BasicTestingSetup)
{
    const auto params{CChainParams::Main()};
    const MapCheckpoints& checkpoints{params->Checkpoints().mapCheckpoints};

    const auto at = [&](int height) {
        const auto it{checkpoints.find(height)};
        return it == checkpoints.end() ? std::string{"none"} : it->second.ToString();
    };
    BOOST_CHECK_EQUAL(checkpoints.size(), 6U);
    BOOST_CHECK_EQUAL(at(100), "4c10cb329d74cfc843a71e8fee0780aa77d3a7ae25a68e42100a87a4702459de");
    BOOST_CHECK_EQUAL(at(250), "33f93808334383d81c60e6f5371b5e7f77564c15ab61b41ef45e7c7c175837f8");
    BOOST_CHECK_EQUAL(at(500), "817c24e4b165c906186e19853927e8e848572380d4b9a939c45597acb2577136");
    BOOST_CHECK_EQUAL(at(750), "be64dfc6b0bc7151b09cccfccd39560b71b1fc1e8271013d1cfafbc55d335a22");
    BOOST_CHECK_EQUAL(at(1000), "9983816334a9ea15187e047cbc013592b1fec3d9d6b98e821c8a6871edf80a95");
    BOOST_CHECK_EQUAL(at(1500), "dadc459dd51a8f72d8e852ef2292fa0d9203820fa9ff2650e2ae8a36fed23e01");
    BOOST_CHECK_EQUAL(at(101), "none");
    BOOST_CHECK_EQUAL(params->Checkpoints().GetHeight(), 1500);

    // No checkpoint is an empty hash or the genesis block, and the block
    // taken as valid without checking scripts again is the last checkpoint.
    for (const auto& [height, hash] : checkpoints) {
        BOOST_CHECK(height > 0);
        BOOST_CHECK(!hash.IsNull());
        BOOST_CHECK(hash != params->GenesisBlock().GetHash());
    }
    BOOST_CHECK(params->GetConsensus().defaultAssumeValid == checkpoints.rbegin()->second);

    // The test network and regtest have none.
    BOOST_CHECK(CChainParams::TestNet()->Checkpoints().mapCheckpoints.empty());
    BOOST_CHECK(CChainParams::RegTest({})->Checkpoints().mapCheckpoints.empty());
    BOOST_CHECK_EQUAL(CChainParams::RegTest({})->Checkpoints().GetHeight(), 0);
}

//! The rule itself, without a chain.
BOOST_FIXTURE_TEST_CASE(checkpoint_rule, BasicTestingSetup)
{
    const uint256 hash_a{uint256::FromHex("00000000000000000000000000000000000000000000000000000000000000aa").value()};
    const uint256 hash_b{uint256::FromHex("00000000000000000000000000000000000000000000000000000000000000bb").value()};
    const uint256 other{uint256::FromHex("00000000000000000000000000000000000000000000000000000000000000cc").value()};
    const CCheckpointData data{{{10, hash_a}, {20, hash_b}}};

    const auto check = [&](int height, const uint256& hash, const CBlockIndex* last) {
        BlockValidationState state;
        const bool ok{CheckAgainstCheckpoints(data, height, hash, last, state)};
        BOOST_CHECK_EQUAL(ok, state.IsValid());
        if (!ok) BOOST_CHECK(state.GetResult() == BlockValidationResult::BLOCK_CHECKPOINT);
        return state.GetRejectReason();
    };

    // The node has no checkpoint's block yet: only the hashes are held to.
    BOOST_CHECK_EQUAL(check(9, other, nullptr), "");
    BOOST_CHECK_EQUAL(check(10, hash_a, nullptr), "");
    BOOST_CHECK_EQUAL(check(10, other, nullptr), "checkpoint mismatch");
    BOOST_CHECK_EQUAL(check(10, hash_b, nullptr), "checkpoint mismatch");
    BOOST_CHECK_EQUAL(check(20, hash_b, nullptr), "");
    BOOST_CHECK_EQUAL(check(20, hash_a, nullptr), "checkpoint mismatch");
    BOOST_CHECK_EQUAL(check(21, other, nullptr), "");

    // The node has the block of the checkpoint at 10: nothing new below it.
    CBlockIndex at_10;
    at_10.nHeight = 10;
    BOOST_CHECK_EQUAL(check(1, other, &at_10), "bad-fork-prior-to-checkpoint");
    BOOST_CHECK_EQUAL(check(9, other, &at_10), "bad-fork-prior-to-checkpoint");
    BOOST_CHECK_EQUAL(check(10, other, &at_10), "checkpoint mismatch");
    BOOST_CHECK_EQUAL(check(11, other, &at_10), "");
    BOOST_CHECK_EQUAL(check(20, other, &at_10), "checkpoint mismatch");

    // And of the one at 20.
    CBlockIndex at_20;
    at_20.nHeight = 20;
    BOOST_CHECK_EQUAL(check(15, other, &at_20), "bad-fork-prior-to-checkpoint");
    BOOST_CHECK_EQUAL(check(19, other, &at_20), "bad-fork-prior-to-checkpoint");
    BOOST_CHECK_EQUAL(check(20, other, &at_20), "checkpoint mismatch");
    BOOST_CHECK_EQUAL(check(21, other, &at_20), "");

    // A chain without checkpoints is not affected.
    BlockValidationState state;
    BOOST_CHECK(CheckAgainstCheckpoints(CCheckpointData{}, 10, other, nullptr, state));
}

namespace {
//! A header with the same parent as `block` but another content, with valid
//! proof of work. Different values of `variant` give different headers.
CBlockHeader Rival(const CBlock& block, const Consensus::Params& consensus, int height, uint8_t variant = 1)
{
    CBlock rival{block};
    rival.hashMerkleRoot = uint256{variant};
    rival.nNonce = 0;
    while (!CheckProofOfWork(rival, consensus, height)) ++rival.nNonce;
    BOOST_REQUIRE(rival.GetHash() != block.GetHash());
    return rival.GetBlockHeader();
}
} // namespace

//! A node given checkpoints refuses headers that conflict with them, as they
//! arrive from the network.
BOOST_AUTO_TEST_CASE(conflicting_headers_are_rejected)
{
    // A chain of 100 blocks, made by a node without checkpoints.
    std::vector<CBlock> chain; // chain[h] is the block at height h
    NodeSeconds tip_time;
    {
        TestChain100Setup maker{ChainType::REGTEST};
        LOCK(cs_main);
        const CChain& active{maker.m_node.chainman->ActiveChain()};
        BOOST_REQUIRE_EQUAL(active.Height(), 100);
        for (int h{0}; h <= 100; ++h) {
            CBlock block;
            BOOST_REQUIRE(maker.m_node.chainman->m_blockman.ReadBlock(block, *active[h]));
            chain.push_back(block);
        }
        tip_time = active.Tip()->Time();
    }

    // A fresh node whose checkpoints are that chain's blocks 50 and 80.
    const std::string checkpoint_50{"-testcheckpoint=50@" + chain[50].GetHash().ToString()};
    const std::string checkpoint_80{"-testcheckpoint=80@" + chain[80].GetHash().ToString()};
    TestingSetup node{ChainType::REGTEST, {.extra_args = {checkpoint_50.c_str(), checkpoint_80.c_str()}}};
    SetMockTime(tip_time);
    ChainstateManager& chainman{*node.m_node.chainman};
    const Consensus::Params& consensus{chainman.GetConsensus()};
    BOOST_REQUIRE_EQUAL(chainman.GetParams().Checkpoints().GetHeight(), 80);
    BOOST_REQUIRE(chainman.GetParams().GenesisBlock().GetHash() == chain[0].GetHash());

    const auto offer = [&](const CBlockHeader& header) {
        BlockValidationState state;
        const bool ok{chainman.ProcessNewBlockHeaders({{header}}, /*min_pow_checked=*/true, state)};
        BOOST_CHECK_EQUAL(ok, state.IsValid());
        if (!ok && state.GetRejectReason() != "bad-diffbits") {
            BOOST_CHECK(state.GetResult() == BlockValidationResult::BLOCK_CHECKPOINT);
        }
        return state.GetRejectReason();
    };
    const auto offer_chain = [&](int from, int to) {
        for (int h{from}; h <= to; ++h) BOOST_REQUIRE_EQUAL(offer(chain[h].GetBlockHeader()), "");
    };
    const auto known = [&](const uint256& hash) {
        LOCK(cs_main);
        return chainman.m_blockman.LookupBlockIndex(hash) != nullptr;
    };
    const auto last_checkpoint_height = [&] {
        LOCK(cs_main);
        const CBlockIndex* last{chainman.m_blockman.GetLastCheckpoint(chainman.GetParams().Checkpoints())};
        return last ? last->nHeight : -1;
    };

    // Below the first checkpoint, before the node has it, branches are allowed.
    offer_chain(1, 49);
    BOOST_CHECK_EQUAL(last_checkpoint_height(), -1);
    const CBlockHeader early_rival{Rival(chain[30], consensus, 30)};
    BOOST_CHECK_EQUAL(offer(early_rival), "");
    BOOST_CHECK(known(early_rival.GetHash()));

    // Another block at the checkpoint's height is refused and not kept.
    const CBlockHeader rival_50{Rival(chain[50], consensus, 50)};
    BOOST_CHECK_EQUAL(offer(rival_50), "checkpoint mismatch");
    BOOST_CHECK(!known(rival_50.GetHash()));

    // The checkpoint's own block is accepted.
    offer_chain(50, 50);
    BOOST_CHECK_EQUAL(last_checkpoint_height(), 50);

    // Now no branch may start below it, however it is built.
    const CBlockHeader rival_40{Rival(chain[40], consensus, 40)};
    BOOST_CHECK_EQUAL(offer(rival_40), "bad-fork-prior-to-checkpoint");
    BOOST_CHECK(!known(rival_40.GetHash()));
    const CBlockHeader rival_1{Rival(chain[1], consensus, 1)};
    BOOST_CHECK_EQUAL(offer(rival_1), "bad-fork-prior-to-checkpoint");
    // Nor may the branch that was there already grow.
    CBlock on_early_rival{chain[31]};
    on_early_rival.hashPrevBlock = early_rival.GetHash();
    BOOST_CHECK_EQUAL(offer(Rival(on_early_rival, consensus, 31)), "bad-fork-prior-to-checkpoint");

    // Between two checkpoints a branch is still possible, but it cannot
    // pass the next checkpoint's height with another block.
    offer_chain(51, 79);
    const CBlockHeader rival_60{Rival(chain[60], consensus, 60)};
    BOOST_CHECK_EQUAL(offer(rival_60), "");
    BOOST_CHECK_EQUAL(offer(Rival(chain[80], consensus, 80)), "checkpoint mismatch");
    offer_chain(80, 80);
    BOOST_CHECK_EQUAL(last_checkpoint_height(), 80);
    BOOST_CHECK_EQUAL(offer(Rival(chain[60], consensus, 60, /*variant=*/2)), "bad-fork-prior-to-checkpoint");
    BOOST_CHECK_EQUAL(offer(Rival(chain[79], consensus, 79)), "bad-fork-prior-to-checkpoint");
    // The branch from 60 that the node already has cannot grow either.
    CBlock on_rival_60{chain[61]};
    on_rival_60.hashPrevBlock = rival_60.GetHash();
    BOOST_CHECK_EQUAL(offer(Rival(on_rival_60, consensus, 61)), "bad-fork-prior-to-checkpoint");

    // Above the last checkpoint the usual rules apply: branches are allowed.
    offer_chain(81, 100);
    BOOST_CHECK_EQUAL(offer(Rival(chain[90], consensus, 90)), "");
    BOOST_CHECK_EQUAL(offer(Rival(chain[81], consensus, 81)), "");

    // Headers the node already has are not looked at again.
    BOOST_CHECK_EQUAL(offer(chain[10].GetBlockHeader()), "");
    {
        LOCK(cs_main);
        BOOST_CHECK_EQUAL(chainman.m_best_header->nHeight, 100);
        BOOST_CHECK(chainman.m_best_header->GetBlockHash() == chain[100].GetHash());
    }
    SetMockTime(0s);
}

//! The whole chain can still be downloaded by a node with checkpoints: blocks
//! connect through and past them.
BOOST_AUTO_TEST_CASE(blocks_connect_through_checkpoints)
{
    std::vector<std::shared_ptr<const CBlock>> chain;
    NodeSeconds tip_time;
    {
        TestChain100Setup maker{ChainType::REGTEST};
        LOCK(cs_main);
        const CChain& active{maker.m_node.chainman->ActiveChain()};
        for (int h{0}; h <= 100; ++h) {
            auto block{std::make_shared<CBlock>()};
            BOOST_REQUIRE(maker.m_node.chainman->m_blockman.ReadBlock(*block, *active[h]));
            chain.push_back(block);
        }
        tip_time = active.Tip()->Time();
    }
    const std::string checkpoint_50{"-testcheckpoint=50@" + chain[50]->GetHash().ToString()};
    const std::string checkpoint_100{"-testcheckpoint=100@" + chain[100]->GetHash().ToString()};
    TestingSetup node{ChainType::REGTEST, {.extra_args = {checkpoint_50.c_str(), checkpoint_100.c_str()}}};
    SetMockTime(tip_time);
    ChainstateManager& chainman{*node.m_node.chainman};
    for (int h{1}; h <= 100; ++h) {
        bool new_block{false};
        BOOST_REQUIRE(chainman.ProcessNewBlock(chain[h], /*force_processing=*/true, /*min_pow_checked=*/true, &new_block));
        BOOST_REQUIRE(new_block);
    }
    {
        LOCK(cs_main);
        BOOST_CHECK_EQUAL(chainman.ActiveChain().Height(), 100);
        BOOST_CHECK(chainman.ActiveChain().Tip()->GetBlockHash() == chain[100]->GetHash());
    }
    SetMockTime(0s);
}

//! The regtest option that sets checkpoints for tests refuses nonsense.
BOOST_FIXTURE_TEST_CASE(testcheckpoint_option, BasicTestingSetup)
{
    const std::string hash(64, 'a');
    const std::vector<std::string> bad_values{"", "5", "@" + hash, "5@", "5@abc", "0@" + hash, "-3@" + hash, "x@" + hash, "5:" + hash};
    for (const std::string& bad : bad_values) {
        ArgsManager args;
        args.ForceSetArg("-testcheckpoint", bad);
        BOOST_CHECK_THROW(CreateChainParams(args, ChainType::REGTEST), std::runtime_error);
    }
    ArgsManager args;
    args.ForceSetArg("-testcheckpoint", "5@" + hash);
    const auto params{CreateChainParams(args, ChainType::REGTEST)};
    BOOST_CHECK_EQUAL(params->Checkpoints().GetHeight(), 5);
    BOOST_CHECK_EQUAL(params->Checkpoints().mapCheckpoints.at(5).ToString(), hash);
    // It has no effect on the main network.
    BOOST_CHECK_EQUAL(CreateChainParams(args, ChainType::MAIN)->Checkpoints().GetHeight(), 1500);
}

BOOST_AUTO_TEST_SUITE_END()
