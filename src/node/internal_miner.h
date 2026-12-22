// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_NODE_INTERNAL_MINER_H
#define BITCOIN_NODE_INTERNAL_MINER_H

#include <primitives/block.h>
#include <script/script.h>
#include <sync.h>
#include <util/time.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <vector>

class ChainstateManager;
namespace interfaces {
class Mining;
} // namespace interfaces

namespace node {

/** What the built-in miner is doing, for the GUI and the RPC interface. */
struct InternalMinerStatus {
    enum class State {
        STOPPED,
        MINING,
        WAITING_FOR_LAUNCH, //!< the launch time of the network is still ahead
        BLOCK_ERROR,        //!< the last attempt to build a block failed (see message)
    };
    State state{State::STOPPED};
    int threads{0};
    double hashes_per_second{0};
    uint64_t blocks_found{0};
    int64_t launch_time{0};
    std::string message;
};

/**
 * Built-in CPU miner.
 *
 * Runs a number of threads that build blocks on the active tip and search for
 * a nonce, the same work `generatetoaddress` does, until it is stopped. The
 * threads share one block and each searches its own share of the nonce range.
 * The block is dropped when the tip changes or it gets old, so new
 * transactions are picked up. It is not consensus code: a block it finds goes through
 * ProcessNewBlock like a block from any other source.
 */
class InternalMiner
{
public:
    /** Both objects are owned by the node context. They are only used while
     *  the miner runs, which is between the end of startup and Stop(). */
    InternalMiner(const std::unique_ptr<ChainstateManager>& chainman, const std::unique_ptr<interfaces::Mining>& mining)
        : m_chainman{chainman}, m_mining{mining} {}
    ~InternalMiner() EXCLUSIVE_LOCKS_REQUIRED(!m_mutex, !m_work_mutex);

    /** Start mining to `coinbase_script` with `threads` threads. A running
     *  miner is stopped first. Returns false if nothing was started. */
    bool Start(const CScript& coinbase_script, int threads) EXCLUSIVE_LOCKS_REQUIRED(!m_mutex, !m_work_mutex);
    /** Stop mining and join the threads. */
    void Stop() EXCLUSIVE_LOCKS_REQUIRED(!m_mutex);
    InternalMinerStatus Status() const EXCLUSIVE_LOCKS_REQUIRED(!m_mutex);

    /** Largest thread count Start() accepts. */
    static int MaxThreads();

private:
    void ThreadMine(int index, int threads, CScript coinbase_script) EXCLUSIVE_LOCKS_REQUIRED(!m_mutex, !m_work_mutex);
    /** The block every thread works on. It is built once and shared, and
     *  built again when the tip has changed or it is too old. Returns false
     *  if there is no block to work on. Throws what createNewBlock throws. */
    bool GetWork(const CScript& coinbase_script, CBlock& block, int& height, SteadyClock::time_point& created) EXCLUSIVE_LOCKS_REQUIRED(!m_work_mutex);
    void SetState(InternalMinerStatus::State state, const std::string& message = {}) EXCLUSIVE_LOCKS_REQUIRED(!m_mutex);

    const std::unique_ptr<ChainstateManager>& m_chainman;
    const std::unique_ptr<interfaces::Mining>& m_mining;
    mutable Mutex m_mutex;
    std::vector<std::thread> m_threads GUARDED_BY(m_mutex);
    int m_thread_count GUARDED_BY(m_mutex){0};
    InternalMinerStatus::State m_state GUARDED_BY(m_mutex){InternalMinerStatus::State::STOPPED};
    std::string m_message GUARDED_BY(m_mutex);
    Mutex m_work_mutex;
    CBlock m_work GUARDED_BY(m_work_mutex);
    int m_work_height GUARDED_BY(m_work_mutex){0};
    SteadyClock::time_point m_work_created GUARDED_BY(m_work_mutex);
    bool m_work_valid GUARDED_BY(m_work_mutex){false};
    std::atomic<bool> m_stop{true};
    std::atomic<uint64_t> m_hashes{0};
    std::atomic<uint64_t> m_blocks_found{0};
    //! Hash counter and time of the previous rate sample.
    mutable uint64_t m_rate_hashes GUARDED_BY(m_mutex){0};
    mutable int64_t m_rate_time_ms GUARDED_BY(m_mutex){0};
    mutable double m_rate GUARDED_BY(m_mutex){0};
};
} // namespace node

#endif // BITCOIN_NODE_INTERNAL_MINER_H
