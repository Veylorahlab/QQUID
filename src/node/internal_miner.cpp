// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <node/internal_miner.h>

#include <chain.h>
#include <common/system.h>
#include <consensus/merkle.h>
#include <interfaces/mining.h>
#include <logging.h>
#include <pow.h>
#include <primitives/block.h>
#include <util/signalinterrupt.h>
#include <util/threadnames.h>
#include <util/time.h>
#include <validation.h>

#include <algorithm>
#include <chrono>
#include <exception>
#include <limits>
#include <memory>

using namespace std::chrono_literals;

namespace node {
namespace {
//! A block is rebuilt after this long so that it picks up new transactions.
constexpr auto TEMPLATE_MAX_AGE{30s};
//! Nonces tried between two checks of the stop flag and the chain tip.
constexpr int HASHES_PER_CHECK{8};

int64_t NowMillis() { return TicksSinceEpoch<std::chrono::milliseconds>(SteadyClock::now()); }
} // namespace

InternalMiner::~InternalMiner() { Stop(); }

int InternalMiner::MaxThreads() { return std::max(1, GetNumCores()); }

void InternalMiner::SetState(InternalMinerStatus::State state, const std::string& message)
{
    LOCK(m_mutex);
    // A thread that is on its way out must not overwrite the stopped state.
    if (m_stop) return;
    m_state = state;
    m_message = message;
}

bool InternalMiner::Start(const CScript& coinbase_script, int threads)
{
    if (coinbase_script.empty() || !m_chainman || !m_mining) return false;
    Stop();
    threads = std::clamp(threads, 1, MaxThreads());
    // Work built for an earlier address must not be reused.
    WITH_LOCK(m_work_mutex, m_work_valid = false);

    LOCK(m_mutex);
    m_stop = false;
    m_hashes = 0;
    m_rate_hashes = 0;
    m_rate_time_ms = NowMillis();
    m_rate = 0;
    m_thread_count = threads;
    m_state = InternalMinerStatus::State::MINING;
    m_message.clear();
    for (int i = 0; i < threads; ++i) {
        m_threads.emplace_back([this, i, threads, coinbase_script] { ThreadMine(i, threads, coinbase_script); });
    }
    LogInfo("Built-in miner started with %d thread(s)\n", threads);
    return true;
}

void InternalMiner::Stop()
{
    std::vector<std::thread> threads;
    {
        LOCK(m_mutex);
        if (m_threads.empty()) return;
        m_stop = true;
        threads.swap(m_threads);
        m_thread_count = 0;
        m_state = InternalMinerStatus::State::STOPPED;
        m_message.clear();
        m_rate = 0;
    }
    for (auto& thread : threads) {
        if (thread.joinable()) thread.join();
    }
    LogInfo("Built-in miner stopped\n");
}

InternalMinerStatus InternalMiner::Status() const
{
    InternalMinerStatus status;
    LOCK(m_mutex);
    status.state = m_state;
    status.threads = m_thread_count;
    status.blocks_found = m_blocks_found;
    status.message = m_message;
    if (m_chainman) status.launch_time = m_chainman->GetConsensus().nLaunchTime;
    if (m_state == InternalMinerStatus::State::MINING) {
        const int64_t now{NowMillis()};
        const uint64_t hashes{m_hashes};
        // Sample over at least two seconds so the figure is steady.
        if (now - m_rate_time_ms >= 2000) {
            m_rate = double(hashes - m_rate_hashes) * 1000.0 / double(now - m_rate_time_ms);
            m_rate_hashes = hashes;
            m_rate_time_ms = now;
        }
        status.hashes_per_second = m_rate;
    }
    return status;
}

bool InternalMiner::GetWork(const CScript& coinbase_script, CBlock& block, int& height, SteadyClock::time_point& created)
{
    ChainstateManager& chainman{*m_chainman};
    const uint256 tip{WITH_LOCK(chainman.GetMutex(), return chainman.ActiveChain().Tip()->GetBlockHash())};

    // The mutex is held while the block is built, so the other threads wait
    // for it instead of building the same block themselves.
    LOCK(m_work_mutex);
    if (!m_work_valid || m_work.hashPrevBlock != tip || SteadyClock::now() - m_work_created > TEMPLATE_MAX_AGE) {
        m_work_valid = false;
        std::unique_ptr<interfaces::BlockTemplate> block_template{m_mining->createNewBlock({.coinbase_output_script = coinbase_script})};
        if (!block_template) return false; // the node is shutting down
        m_work = block_template->getBlock();
        m_work.hashMerkleRoot = BlockMerkleRoot(m_work);
        {
            LOCK(chainman.GetMutex());
            const CBlockIndex* prev{chainman.m_blockman.LookupBlockIndex(m_work.hashPrevBlock)};
            if (!prev) return false;
            m_work_height = prev->nHeight + 1;
        }
        m_work_created = SteadyClock::now();
        m_work_valid = true;
    }
    block = m_work;
    height = m_work_height;
    created = m_work_created;
    return true;
}

void InternalMiner::ThreadMine(int index, int threads, CScript coinbase_script)
{
    util::ThreadRename(strprintf("miner.%d", index));
    ChainstateManager& chainman{*m_chainman};
    const Consensus::Params& consensus{chainman.GetConsensus()};

    const auto stopping = [&] { return m_stop.load() || bool(chainman.m_interrupt); };
    const auto pause = [&](std::chrono::milliseconds time) {
        const auto end{SteadyClock::now() + time};
        while (!stopping() && SteadyClock::now() < end) UninterruptibleSleep(100ms);
    };

    while (!stopping()) {
        // No block after genesis is valid before the launch time, so wait for it.
        if (consensus.nLaunchTime > 0 && GetTime() < consensus.nLaunchTime) {
            SetState(InternalMinerStatus::State::WAITING_FOR_LAUNCH);
            pause(1s);
            continue;
        }

        CBlock block;
        int height{0};
        SteadyClock::time_point created;
        try {
            if (!GetWork(coinbase_script, block, height, created)) {
                pause(1s);
                continue;
            }
        } catch (const std::exception& e) {
            SetState(InternalMinerStatus::State::BLOCK_ERROR, e.what());
            pause(5s);
            continue;
        }
        SetState(InternalMinerStatus::State::MINING);

        // Every thread works on the same block, so each one takes its own nonces.
        uint64_t nonce{uint64_t(index)};
        bool found{false};
        while (!stopping() && nonce <= std::numeric_limits<uint32_t>::max()) {
            for (int i = 0; i < HASHES_PER_CHECK && nonce <= std::numeric_limits<uint32_t>::max(); ++i, nonce += threads) {
                block.nNonce = uint32_t(nonce);
                ++m_hashes;
                if (CheckProofOfWork(block, consensus, height)) {
                    found = true;
                    break;
                }
            }
            if (found) break;
            if (SteadyClock::now() - created > TEMPLATE_MAX_AGE) break;
            if (WITH_LOCK(chainman.GetMutex(), return chainman.ActiveChain().Tip()->GetBlockHash()) != block.hashPrevBlock) break;
        }
        if (!found || stopping()) continue;

        const auto shared_block{std::make_shared<const CBlock>(std::move(block))};
        bool new_block{false};
        if (!chainman.ProcessNewBlock(shared_block, /*force_processing=*/true, /*min_pow_checked=*/true, &new_block) || !new_block) continue;
        // Two threads can find a block at the same height. Only the one that
        // became part of the chain counts.
        const bool in_chain{WITH_LOCK(chainman.GetMutex(), {
            const CBlockIndex* index{chainman.m_blockman.LookupBlockIndex(shared_block->GetHash())};
            return index && chainman.ActiveChain().Contains(index);
        })};
        if (in_chain) {
            ++m_blocks_found;
            LogInfo("Built-in miner found block %s at height %d\n", shared_block->GetHash().ToString(), height);
        }
    }
}
} // namespace node
