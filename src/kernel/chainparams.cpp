// Copyright (c) 2010 Satoshi Nakamoto
// Copyright (c) 2009-present The Bitcoin Core developers
// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <kernel/chainparams.h>

#include <chainparamsseeds.h>
#include <consensus/amount.h>
#include <consensus/merkle.h>
#include <consensus/params.h>
#include <hash.h>
#include <kernel/messagestartchars.h>
#include <logging.h>
#include <pq/pqhd_params.h>
#include <primitives/block.h>
#include <primitives/transaction.h>
#include <script/interpreter.h>
#include <script/script.h>
#include <uint256.h>
#include <util/chaintype.h>
#include <util/strencodings.h>

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <type_traits>

using namespace util::hex_literals;

// Workaround MSVC bug triggering C7595 when calling consteval constructors in
// initializer lists.
// https://developercommunity.visualstudio.com/t/Bogus-C7595-error-on-valid-C20-code/10906093
#if defined(_MSC_VER)
auto consteval_ctor(auto&& input) { return input; }
#else
#define consteval_ctor(input) (input)
#endif

static CBlock CreateGenesisBlock(const char* pszTimestamp, const CScript& genesisOutputScript, uint32_t nTime, uint32_t nNonce, uint32_t nBits, int32_t nVersion, const CAmount& genesisReward)
{
    CMutableTransaction txNew;
    txNew.version = 1;
    txNew.vin.resize(1);
    txNew.vout.resize(1);
    txNew.vin[0].scriptSig = CScript() << 486604799 << CScriptNum(4) << std::vector<unsigned char>((const unsigned char*)pszTimestamp, (const unsigned char*)pszTimestamp + strlen(pszTimestamp));
    txNew.vout[0].nValue = genesisReward;
    txNew.vout[0].scriptPubKey = genesisOutputScript;

    CBlock genesis;
    genesis.nTime    = nTime;
    genesis.nBits    = nBits;
    genesis.nNonce   = nNonce;
    genesis.nVersion = nVersion;
    genesis.vtx.push_back(MakeTransactionRef(std::move(txNew)));
    genesis.hashPrevBlock.SetNull();
    genesis.hashMerkleRoot = BlockMerkleRoot(genesis);
    return genesis;
}

/**
 * Build the genesis block. Note that the output of its generation
 * transaction cannot be spent since it did not originally exist in the
 * database.
 *
 * CBlock(hash=000000000019d6, ver=1, hashPrevBlock=00000000000000, hashMerkleRoot=4a5e1e, nTime=1231006505, nBits=1d00ffff, nNonce=2083236893, vtx=1)
 *   CTransaction(hash=4a5e1e, ver=1, vin.size=1, vout.size=1, nLockTime=0)
 *     CTxIn(COutPoint(000000, -1), coinbase 04ffff001d0104455468652054696d65732030332f4a616e2f32303039204368616e63656c6c6f72206f6e206272696e6b206f66207365636f6e64206261696c6f757420666f722062616e6b73)
 *     CTxOut(nValue=50.00000000, scriptPubKey=0x5F1DF16B2B704C8A578D0B)
 *   vMerkleTree: 4a5e1e
 */
static CBlock CreateGenesisBlock(uint32_t nTime, uint32_t nNonce, uint32_t nBits, int32_t nVersion, const CAmount& genesisReward)
{
    const char* pszTimestamp = "spectrum.ieee.org 09/Dec/2020 Photonic Quantum Computer Displays 'Supremacy' Over Supercomputers.";
    const CScript genesisOutputScript = CScript() << "070903b9fdabf894363dea700a33acedb349b8d3d605ab6a8a997bf885581a5cb656758d18b3d17b144aeba442ccdd5538c4d88dd45d28ea8cf3b1e60f73af23a6ac866d56f8c49eabf84ad3e7a90c4b198f7a661cae08869fb07ba0ca2a2dcbbba5619f43e214c088da988eae9a39d6a5992c697cf56b46b6a81d6710b2c84d7134546b3eafc43da6454641a85b8a4a09747f4e284be53f03dfcfcbb1c0b9706100e73644fbc8b359bc23508f1b4350fe5e2da08a33cf0b5186ce83dd1bcc4a6d6240575d4d08d1e15922994f12ad44743e271a76683f66a9273491da8a217dd25a870e37e227577cbd462e97b49c32b2399cc2c9db2ba6955f0143cba62ce9e9b79f844220ad3e382caebd0880d273b3d7590a8ccdf7d26c8a21c64d637d8d5c0dae178513231f532c0b26244d25610cd83931e42c3039e3c15101104e40d53bf4c6f599322e2956e802551803757fde82593892798feaccbdc52b495197f276c4858ae16253bb186872c4c87665bae41b1411b26c6ec636dad53619d183d492d6996cc18cb6fad8cb7ef00889a88ce5438603d8b6e90a1cca4203b4d46b4942b59492af797c44f582730834be341178d5ef6e9f82e1caa440686525bf83c753e4a6beb9254d1db68c15fbb34906871039f90644da1468493bf729211f308403a911943e066a98081d8dd661bd97a6b9e774479d6861afcd048c2a17d70a481d5e38c067b42629bda1aceba8613ebb1827511545465025886b6510b622816f43f24b1d0300dcc2db24ca7cb02aa6e583e5a6c0e8a7bde1110fd50e37d5557e865d9a66ad9c3d19d6f3a277c71abfa572cb7a647954f5c0293bd298984483ab6ed65b2915921aadc0f98600870bea13668d21b1a31d10ec28622bf9c28e23501846c0fa02ce7158aac4b7977d51debf1168cd03b7d49a480c1b385c52d5a079a2be884e45b332003ca198963797a1c45eda0f9a0dce6f03869ae78b937b819d38b7e1120d7fa9a8a96a9fd691d6c6f448a1ebb74862e95d8b7f3cf45d99f2981f4f5622ea05d8fc094ec9a0670a2684622c556964e530c1372b442918856aa79494c199a6912ffa2a893c7e7e1c090892264d6e4b583281eb2dc252c61e4904382c56f2c36f736a755b515aa2b108201bf1502de3228cf258700d8a7bec14f113e8d6be8daf7796237a5cd9adda37ca201cd9c7f3dedc574b595f21c4865244e5dde5c5c5f330fa2e58a988da0e223f0a42e41f9f9dd9908e82a86819ec690c5716"_hex << OP_CHECKSIG;
    return CreateGenesisBlock(pszTimestamp, genesisOutputScript, nTime, nNonce, nBits, nVersion, genesisReward);
}

/**
 * Quidpay genesis. The single output is an OP_RETURN, so the genesis block
 * creates no spendable coins: Quidpay has no premine. Every coin comes from
 * public CPU mining after launch.
 */
// Quidpay genesis parameters. Nonces were found by mining the genesis header
// with Quidpay's yespower (rebuild with -DQUIDPAY_MINE_GENESIS to re-mine).
static constexpr uint32_t QUIDPAY_GENESIS_TIME{1797984000}; // 2026-12-23 00:00:00 UTC
static constexpr uint32_t QUIDPAY_TEST_GENESIS_TIME{1796601600}; // 2026-12-07 00:00:00 UTC
static constexpr char QUIDPAY_MAIN_GENESIS_TEXT[]{"Quidpay 28/Dec/2026 Fair launch: no premine, CPU mined, post-quantum from block zero"};
static constexpr char QUIDPAY_TEST_GENESIS_TEXT[]{"Quidpay 07/Dec/2026 Fair launch: no premine, CPU mined, post-quantum from block zero"};
// Fair launch. No block after genesis is valid with a timestamp before the
// launch time.
// Mainnet launch: 2027-01-01 00:00:00 UTC. The genesis block is unchanged.
static constexpr int64_t QUIDPAY_MAIN_LAUNCH_TIME{1798761600};
// Testnet launch time for the first public testnet run (2026-12-25 12:00:00
// UTC, already past, so testnet is open for mining). For another run, set
// QUIDPAY_TEST_LAUNCH_TIME just before a public testnet starts and build the
// testnet binaries from that commit, so testnet rehearses the mainnet launch.
static constexpr int64_t QUIDPAY_TEST_LAUNCH_TIME{1798200000};
// Mainnet and testnet pay the full subsidy from block 1 (no slow start).
static constexpr int QUIDPAY_SLOW_START_BLOCKS{0};
// The first day of blocks is retargeted over a shorter window.
static constexpr int QUIDPAY_EARLY_POW_BLOCKS{1440};
static constexpr int64_t QUIDPAY_EARLY_POW_WINDOW{8};
static constexpr uint32_t QUIDPAY_MAIN_GENESIS_NONCE{775};
static constexpr uint32_t QUIDPAY_TEST_GENESIS_NONCE{850};

#ifdef QUIDPAY_MINE_GENESIS
#include <arith_uint256.h>
#include <iostream>
static void QuidpayMineGenesis(CBlock& genesis, const Consensus::Params&, const char* label)
{
    arith_uint256 target;
    target.SetCompact(genesis.nBits);
    while (UintToArith256(genesis.GetPoWHash()) > target) ++genesis.nNonce;
    std::cerr << strprintf("QUIDPAY_GENESIS %s nonce=%u hash=%s merkle=%s\n", label, genesis.nNonce,
                           genesis.GetHash().ToString(), genesis.hashMerkleRoot.ToString());
}
#define QUIDPAY_GENESIS_ASSERTS_MAIN QuidpayMineGenesis(genesis, consensus, "main"); consensus.hashGenesisBlock = genesis.GetHash();
#define QUIDPAY_GENESIS_ASSERTS_TEST QuidpayMineGenesis(genesis, consensus, "test"); consensus.hashGenesisBlock = genesis.GetHash();
#else
#define QUIDPAY_GENESIS_ASSERTS_MAIN \
    assert(consensus.hashGenesisBlock == uint256{"bf43476f7a4a2073825efd7c120eb424ed10aab7b9f6c10899092b078c01967d"}); \
    assert(genesis.hashMerkleRoot == uint256{"1a8805dee116e983d1cfd37eb42fd5f7ca369e891408aebfe57e1b961abccb59"});
#define QUIDPAY_GENESIS_ASSERTS_TEST \
    assert(consensus.hashGenesisBlock == uint256{"107b0cf53c708034fe207a97770f81e63c1066a716329b97c4ccae5fe9af3a14"}); \
    assert(genesis.hashMerkleRoot == uint256{"dc36fded72eb8d598e10ac404427735010f8a21e38f0b1574b923bda44028757"});
#endif

static CBlock CreateQuidpayGenesisBlock(const char* pszTimestamp, uint32_t nTime, uint32_t nNonce, uint32_t nBits)
{
    const CScript genesisOutputScript = CScript() << OP_RETURN;
    return CreateGenesisBlock(pszTimestamp, genesisOutputScript, nTime, nNonce, nBits, /*nVersion=*/1, /*genesisReward=*/0);
}

/**
 * Main network on which people trade goods and services.
 */
class CMainParams : public CChainParams {
public:
    CMainParams() {
        m_chain_type = ChainType::MAIN;
        // 40 QPAY per block, quartering on a doubling interval three times
        // (40 -> 10 -> 2.5), then a permanent tail of 0.625 QPAY per block
        // from height 3,587,500 (~year 6.8, 35,875,000 QPAY issued by then).
        // There is no hard supply cap.
        consensus.nSubsidyHalvingInterval = 512500; // initial interval
        consensus.BIP34Height = 1;
        consensus.BIP34Hash = uint256{};
        consensus.BIP65Height = 1;
        consensus.BIP66Height = 1;
        consensus.CSVHeight = 1;
        consensus.SegwitHeight = 1;
        // Quidpay: CPU-only forever. AuxPoW (scrypt merged mining) is never
        // activated on mainnet; the PQ rule era applies from genesis.
        consensus.nAuxpowStartHeight = Consensus::AUXPOW_DISABLED;
        consensus.nPQRulesStartHeight = 0;
        consensus.nPerBlockRetargetHeight = 0; // difficulty follows hashrate every block from launch
        consensus.nScriptSigRulesHeight = 0; // push-only, minimal-push, clean-stack scriptSigs
        consensus.nAuxpowChainId = 8;
        consensus.fStrictChainId = true;
        // Suppress unknown versionbit warnings until auxpow activation height.
        consensus.MinBIP9WarningHeight = consensus.nAuxpowStartHeight;
        consensus.powLimit = uint256{"01ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff"};
        consensus.nPowTargetTimespan = 5 * 24 * 60 * 60; // 5 days
        consensus.nPowTargetSpacing = 60;
        consensus.fPowAllowMinDifficultyBlocks = false;
        consensus.enforce_BIP94 = false;
        consensus.fPowNoRetargeting = false;
        consensus.nPowAllowMinDifficultyBlocksAfterHeight = std::nullopt;
        consensus.nPowAveragingWindow = 17;
        consensus.nPowMaxAdjustDown = 32; // 32% adjustment down
        consensus.nPowMaxAdjustUp = 16;   // 16% adjustment up
        // Fair launch. Block 1 needs about 1,200,000 hashes (compact 0x1e0dfb23):
        // one minute for 20,000 hashes per second, roughly one high-end desktop
        // processor or a handful of ordinary ones. The easiest target, powLimit
        // (about 128 hashes), is unchanged, so difficulty can still fall as far
        // as before if fewer miners turn up.
        consensus.powStartLimit = uint256{"00000dfb23000000000000000000000000000000000000000000000000000000"};
        consensus.nPowEarlyBlocks = QUIDPAY_EARLY_POW_BLOCKS;
        consensus.nPowEarlyAveragingWindow = QUIDPAY_EARLY_POW_WINDOW;
        consensus.nLaunchTime = QUIDPAY_MAIN_LAUNCH_TIME;
        consensus.fPQStrongSchemesOnly = true;
        consensus.fPQAddressesOnly = true;
        consensus.fPQRecoveryKeys = true;
        consensus.nSubsidySlowStartBlocks = QUIDPAY_SLOW_START_BLOCKS;
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].bit = 28;
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].nStartTime = Consensus::BIP9Deployment::NEVER_ACTIVE;
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].nTimeout = Consensus::BIP9Deployment::NO_TIMEOUT;
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].min_activation_height = 0; // No activation delay
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].threshold = 6048; // 75% of 8064
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].period = 8064;

        // The minimum chain work is left at zero for now: set it from
        // "chainwork" of `getblockheader <hash of the last checkpoint>` at
        // the next release.
        consensus.nMinimumChainWork = uint256{};
        // The last checkpoint, block 1500. A node catching up skips the
        // script checks of blocks up to it that are buried deep enough.
        consensus.defaultAssumeValid = uint256{"dadc459dd51a8f72d8e852ef2292fa0d9203820fa9ff2650e2ae8a36fed23e01"};

        /**
         * The message start string is designed to be unlikely to occur in normal data.
         * The characters are rarely used upper ASCII, not valid as UTF-8, and produce
         * a large 32-bit integer with any alignment.
         */
        pchMessageStart[0] = 0xd1;
        pchMessageStart[1] = 0x9a;
        pchMessageStart[2] = 0x44;
        pchMessageStart[3] = 0xc9;
        nDefaultPort = 41410;
        nPruneAfterHeight = 100000;
        m_assumed_blockchain_size = 1;
        m_assumed_chain_state_size = 1;

        genesis = CreateQuidpayGenesisBlock(QUIDPAY_MAIN_GENESIS_TEXT, QUIDPAY_GENESIS_TIME, QUIDPAY_MAIN_GENESIS_NONCE, 0x2001ffff);
        consensus.hashGenesisBlock = genesis.GetHash();
        QUIDPAY_GENESIS_ASSERTS_MAIN

        // Note that of those which support the service bits prefix, most only support a subset of
        // possible options.
        // This is fine at runtime as we'll fall back to using them as an addrfetch if they don't support the
        // service bits we want, but we should get them updated to support all service bits wanted by any
        // release ASAP to avoid it where possible.
        // Quidpay has no public seed nodes yet; add DNS seeds before launch.


        // Quidpay prefixes; chosen to not collide with testnet or regtest.
        base58Prefixes[PUBKEY_ADDRESS] = std::vector<unsigned char>(1,58);  // 'Q'
        base58Prefixes[SCRIPT_ADDRESS] = std::vector<unsigned char>(1,50);
        base58Prefixes[SCRIPT_ADDRESS2] = std::vector<unsigned char>(1,52);
        base58Prefixes[SECRET_KEY] =     std::vector<unsigned char>(1,190);

        bech32_hrp = "qpay";
        bech32_pq_hrp = "qp";
        m_pqhd_coin_type = pqhd::COIN_TYPE_MAIN;

        vFixedSeeds = std::vector<uint8_t>(std::begin(chainparams_seed_main), std::end(chainparams_seed_main));

        fDefaultConsistencyChecks = false;
        m_is_mockable_chain = false;

        m_assumeutxo_data = {};

        // Checkpoints: the hash the block at each of these heights must
        // have. A chain with another block at one of them is refused, and
        // once a node has the last of them it accepts no fork that starts
        // below it. To add one at a release, take the hash from
        // `quidpay-cli getblockhash <height>` on more than one node, for a
        // block that is at least some hundreds of blocks deep, and raise
        // defaultAssumeValid above to the newest.
        checkpointData = {
            {
                {100, uint256{"4c10cb329d74cfc843a71e8fee0780aa77d3a7ae25a68e42100a87a4702459de"}},
                {250, uint256{"33f93808334383d81c60e6f5371b5e7f77564c15ab61b41ef45e7c7c175837f8"}},
                {500, uint256{"817c24e4b165c906186e19853927e8e848572380d4b9a939c45597acb2577136"}},
                {750, uint256{"be64dfc6b0bc7151b09cccfccd39560b71b1fc1e8271013d1cfafbc55d335a22"}},
                {1000, uint256{"9983816334a9ea15187e047cbc013592b1fec3d9d6b98e821c8a6871edf80a95"}},
                {1500, uint256{"dadc459dd51a8f72d8e852ef2292fa0d9203820fa9ff2650e2ae8a36fed23e01"}},
            }};

        chainTxData = ChainTxData{};
    }
};

/**
 * Testnet: public test network which is reset from time to time.
 */
class CTestNetParams : public CChainParams {
public:
    CTestNetParams() {
        m_chain_type = ChainType::TESTNET;
        consensus.nSubsidyHalvingInterval = 512500;
        consensus.BIP34Height = 1;
        consensus.BIP34Hash = uint256{};
        consensus.BIP65Height = 1;
        consensus.BIP66Height = 1;
        consensus.CSVHeight = 1;
        consensus.SegwitHeight = 1;
        // Quidpay: CPU-only forever, PQ rule era from genesis.
        consensus.nAuxpowStartHeight = Consensus::AUXPOW_DISABLED;
        consensus.nPQRulesStartHeight = 0;
        consensus.nPerBlockRetargetHeight = 0; // difficulty follows hashrate every block from launch
        consensus.nScriptSigRulesHeight = 0; // push-only, minimal-push, clean-stack scriptSigs
        consensus.nAuxpowChainId = 8;
        consensus.fStrictChainId = true;
        consensus.MinBIP9WarningHeight = 1; // segwit activation height + miner confirmation window
        consensus.powLimit = uint256{"01ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff"};
        consensus.nPowTargetTimespan = 5 * 24 * 60 * 60; // 5 days
        consensus.nPowTargetSpacing = 60;
        consensus.fPowAllowMinDifficultyBlocks = false; // as on mainnet, so testnet rehearses the same launch
        consensus.enforce_BIP94 = false;
        consensus.fPowNoRetargeting = false;
        consensus.nPowAllowMinDifficultyBlocksAfterHeight = std::nullopt;
        consensus.nPowAveragingWindow = 17;
        consensus.nPowMaxAdjustDown = 32; // 32% adjustment down
        consensus.nPowMaxAdjustUp = 16;   // 16% adjustment up
        // Fair launch rules as on mainnet, with a much easier start (about
        // 2,048 hashes, compact 0x1f1fffff) because few machines mine testnet.
        consensus.powStartLimit = uint256{"001fffff00000000000000000000000000000000000000000000000000000000"};
        consensus.nPowEarlyBlocks = QUIDPAY_EARLY_POW_BLOCKS;
        consensus.nPowEarlyAveragingWindow = QUIDPAY_EARLY_POW_WINDOW;
        consensus.nLaunchTime = QUIDPAY_TEST_LAUNCH_TIME;
        consensus.fPQStrongSchemesOnly = true;
        consensus.fPQAddressesOnly = true;
        consensus.fPQRecoveryKeys = true;
        consensus.nSubsidySlowStartBlocks = QUIDPAY_SLOW_START_BLOCKS;
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].bit = 28;
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].nStartTime = Consensus::BIP9Deployment::NEVER_ACTIVE;
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].nTimeout = Consensus::BIP9Deployment::NO_TIMEOUT;
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].min_activation_height = 0; // No activation delay
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].threshold = 6048; // 75% of 8064
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].period = 8064;

        consensus.nMinimumChainWork = uint256{};
        consensus.defaultAssumeValid = uint256{};

        pchMessageStart[0] = 0xd1;
        pchMessageStart[1] = 0x9a;
        pchMessageStart[2] = 0x42;
        pchMessageStart[3] = 0x7e;
        nDefaultPort = 41420;
        nPruneAfterHeight = 1000;
        m_assumed_blockchain_size = 22;
        m_assumed_chain_state_size = 3;

        genesis = CreateQuidpayGenesisBlock(QUIDPAY_TEST_GENESIS_TEXT, QUIDPAY_TEST_GENESIS_TIME + 1, QUIDPAY_TEST_GENESIS_NONCE, 0x2001ffff);
        consensus.hashGenesisBlock = genesis.GetHash();
        QUIDPAY_GENESIS_ASSERTS_TEST

        vFixedSeeds = std::vector<uint8_t>(std::begin(chainparams_seed_test), std::end(chainparams_seed_test));
        vSeeds.clear();
        // nodes with support for servicebits filtering should be at the top

        base58Prefixes[PUBKEY_ADDRESS] = std::vector<unsigned char>(1,111);
        base58Prefixes[SCRIPT_ADDRESS] = std::vector<unsigned char>(1,196);
        base58Prefixes[SCRIPT_ADDRESS2] = std::vector<unsigned char>(1,198);
        base58Prefixes[SECRET_KEY] =     std::vector<unsigned char>(1,239);

        bech32_hrp = "tqpay";
        bech32_pq_hrp = "tqp";
        m_pqhd_coin_type = pqhd::COIN_TYPE_TEST;

        fDefaultConsistencyChecks = false;
        m_is_mockable_chain = false;

        m_assumeutxo_data = {};

        chainTxData = ChainTxData{};
    }
};

/**
 * Regression test: intended for private networks only. Has minimal difficulty to ensure that
 * blocks can be found instantly.
 */
class CRegTestParams : public CChainParams
{
public:
    explicit CRegTestParams(const RegTestOptions& opts)
    {
        m_chain_type = ChainType::REGTEST;
        consensus.nSubsidyHalvingInterval = 20;
        consensus.BIP34Height = 1; // Always active unless overridden
        consensus.BIP34Hash = uint256();
        consensus.BIP65Height = 1;  // Always active unless overridden
        consensus.BIP66Height = 1;  // Always active unless overridden
        consensus.CSVHeight = 1;    // Always active unless overridden
        consensus.SegwitHeight = 0; // Always active unless overridden
        consensus.nAuxpowStartHeight = opts.auxpow_start_height;
        // Regtest keeps the PQ rule era tied to the (configurable) AuxPoW
        // height so the inherited test suite exercises both eras.
        consensus.nPQRulesStartHeight = opts.auxpow_start_height;
        // Off by default so the inherited test suite can build arbitrary scriptSigs;
        // enable with -scriptsigrulesheight=<n>.
        consensus.nScriptSigRulesHeight = opts.scriptsig_rules_height;
        // Fair launch rules are off by default; tests switch them on.
        consensus.nLaunchTime = opts.launch_time;
        consensus.nSubsidySlowStartBlocks = opts.subsidy_slow_start_blocks;
        // The mainnet scheme and address rules are off by default so the
        // inherited test suite can use every scheme and address type.
        consensus.fPQStrongSchemesOnly = opts.pq_strong_schemes_only;
        consensus.fPQAddressesOnly = opts.pq_addresses_only;
        consensus.fPQRecoveryKeys = opts.pq_recovery_keys;
        consensus.nBlockWeightPeriod = 144;
        consensus.nBlockWeightWindow = 1008;
        consensus.nAuxpowChainId = 8;
        consensus.fStrictChainId = true;
        consensus.MinBIP9WarningHeight = 1;
        consensus.powLimit = uint256{"0f0f0f0f0f0f0f0f0f0f0f0f0f0f0f0f0f0f0f0f0f0f0f0f0f0f0f0f0f0f0f0f"};
        consensus.nPowTargetTimespan = 4 * 60 * 60; // 4 hours
        consensus.nPowTargetSpacing = 60;
        consensus.fPowAllowMinDifficultyBlocks = true;
        consensus.enforce_BIP94 = true;
        consensus.fPowNoRetargeting = true;
        consensus.fPowGenesisScrypt = true;
        consensus.nPowAllowMinDifficultyBlocksAfterHeight = std::nullopt;
        consensus.nPowAveragingWindow = 17;
        consensus.nPowMaxAdjustDown = 0; // disabled on regtest
        consensus.nPowMaxAdjustUp = 0;   // disabled on regtest

        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].bit = 28;
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].nStartTime = 0;
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].nTimeout = Consensus::BIP9Deployment::NO_TIMEOUT;
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].min_activation_height = 0; // No activation delay
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].threshold = 108; // 75% for testchains
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].period = 144; // Faster than normal for regtest (144 instead of 2016)


        consensus.nMinimumChainWork = uint256{"0000000000000000000000000000000000000000000000000000000000000001"};
        consensus.defaultAssumeValid = uint256{"0000000000000000000000000000000000000000000000000000000000000000"};

        pchMessageStart[0] = 0xba;
        pchMessageStart[1] = 0xdc;
        pchMessageStart[2] = 0xfe;
        pchMessageStart[3] = 0x10;
        nDefaultPort = 18778;
        nPruneAfterHeight = opts.fastprune ? 100 : 1000;
        m_assumed_blockchain_size = 0;
        m_assumed_chain_state_size = 0;

        for (const auto& [dep, height] : opts.activation_heights) {
            switch (dep) {
            case Consensus::BuriedDeployment::DEPLOYMENT_SEGWIT:
                consensus.SegwitHeight = int{height};
                break;
            case Consensus::BuriedDeployment::DEPLOYMENT_HEIGHTINCB:
                consensus.BIP34Height = int{height};
                break;
            case Consensus::BuriedDeployment::DEPLOYMENT_DERSIG:
                consensus.BIP66Height = int{height};
                break;
            case Consensus::BuriedDeployment::DEPLOYMENT_CLTV:
                consensus.BIP65Height = int{height};
                break;
            case Consensus::BuriedDeployment::DEPLOYMENT_CSV:
                consensus.CSVHeight = int{height};
                break;
            }
        }

        for (const auto& [deployment_pos, version_bits_params] : opts.version_bits_parameters) {
            consensus.vDeployments[deployment_pos].nStartTime = version_bits_params.start_time;
            consensus.vDeployments[deployment_pos].nTimeout = version_bits_params.timeout;
            consensus.vDeployments[deployment_pos].min_activation_height = version_bits_params.min_activation_height;
        }

        genesis = CreateGenesisBlock(1609074580, 0, 0x200f0f0f, 1, 50 * COIN);
        consensus.hashGenesisBlock = genesis.GetHash();
        assert(consensus.hashGenesisBlock == uint256{"c19a1b559b1ea55d7c5ee23031c6a06fb917c641ae896587f42a1847bf2a2e8b"});
        assert(genesis.hashMerkleRoot == uint256{"50a03c5c0b982dccfd03bebc0f6142fa298354743dce82be936e69335d614ff8"});

        vFixedSeeds.clear(); //!< Regtest mode doesn't have any fixed seeds.
        vSeeds.clear();
        vSeeds.emplace_back("dummySeed.invalid.");

        fDefaultConsistencyChecks = true;
        m_is_mockable_chain = true;

        // AssumeUTXO data for deterministic regtest test vectors.
        // The height-299 entry is used by feature_assumeutxo.py.
        m_assumeutxo_data = {
            {.height = 110,
             .hash_serialized = AssumeutxoHash{uint256{"ce0b9b56f2138751bf65bd90e57a2167be543e4e6474a7746bca79fb71d61d68"}},
             .m_chain_tx_count = 111,
             .blockhash = consteval_ctor(uint256{"9d05cba2cd230339cea9eb165fabf698c6007aaa84c216c9b3beaae0568897dd"})},
            {.height = 200,
             .hash_serialized = AssumeutxoHash{uint256{"c98bd5c4849e578be0350de474ed116a466d9904259e56dc8be8ffaa5f71f3a1"}},
             .m_chain_tx_count = 202,
             .blockhash = consteval_ctor(uint256{"aa1a5ef824634ac172e8a45764645565ae94c6c64b82c9091823022d966440e0"})},
            {.height = 299,
             .hash_serialized = AssumeutxoHash{uint256{"09a82c1be5bcc5f679eb8d0803c30db16e3bb6cb5444bcddf9da979cd02a60e1"}},
             .m_chain_tx_count = 334,
             .blockhash = consteval_ctor(uint256{"b90366390fd976525e702ab7f541c360d8c9ed858d46bf8ab4239e1345e5c1ea"})},
        };

        checkpointData = {opts.checkpoints};

        chainTxData = ChainTxData{};

        base58Prefixes[PUBKEY_ADDRESS] = std::vector<unsigned char>(1,117);
        base58Prefixes[SCRIPT_ADDRESS] = std::vector<unsigned char>(1,186);
        base58Prefixes[SCRIPT_ADDRESS2] = std::vector<unsigned char>(1,122);
        base58Prefixes[SECRET_KEY] =     std::vector<unsigned char>(1,15);

        bech32_hrp = "rtbc";
        bech32_pq_hrp = "rq";
        m_pqhd_coin_type = pqhd::COIN_TYPE_TEST;
    }
};

std::unique_ptr<const CChainParams> CChainParams::RegTest(const RegTestOptions& options)
{
    return std::make_unique<const CRegTestParams>(options);
}

std::unique_ptr<const CChainParams> CChainParams::Main()
{
    return std::make_unique<const CMainParams>();
}

std::unique_ptr<const CChainParams> CChainParams::TestNet()
{
    return std::make_unique<const CTestNetParams>();
}

std::vector<int> CChainParams::GetAvailableSnapshotHeights() const
{
    std::vector<int> heights;
    heights.reserve(m_assumeutxo_data.size());

    for (const auto& data : m_assumeutxo_data) {
        heights.emplace_back(data.height);
    }
    return heights;
}

std::optional<ChainType> GetNetworkForMagic(const MessageStartChars& message)
{
    const auto mainnet_msg = CChainParams::Main()->MessageStart();
    const auto testnet_msg = CChainParams::TestNet()->MessageStart();
    const auto regtest_msg = CChainParams::RegTest({})->MessageStart();

    if (std::ranges::equal(message, mainnet_msg)) {
        return ChainType::MAIN;
    } else if (std::ranges::equal(message, testnet_msg)) {
        return ChainType::TESTNET;
    } else if (std::ranges::equal(message, regtest_msg)) {
        return ChainType::REGTEST;
    }
    return std::nullopt;
}
