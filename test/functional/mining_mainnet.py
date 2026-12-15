#!/usr/bin/env python3
# Copyright (c) 2025 The Bitcoin Core developers
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Test mining from launch on a precomputed Quidpay testnet chain.

The test replays precomputed testnet blocks (testnet has mainnet's launch
rules with an easier starting difficulty): first blocks 60 seconds apart,
which keep the starting difficulty, then blocks 1 second apart, which the
per-block retarget must make harder. Every block's nBits is checked by
consensus on submit, and getmininginfo must report the next block's target.
See test/functional/data/README.md for vector generation details.
"""

from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import (
    assert_equal,
)
from test_framework.blocktools import nbits_str, target_str

from test_framework.messages import uint256_from_compact
from test_framework.util import assert_greater_than

import json
import os

class MiningMainnetTest(BitcoinTestFramework):

    def set_test_params(self):
        self.num_nodes = 1
        self.setup_clean_chain = True
        # Mainnet is closed until its launch time and starts at a difficulty
        # too high to precompute blocks for. Testnet has the same rules with
        # an easier start.
        self.chain = "testnet"

    def add_options(self, parser):
        parser.add_argument(
            '--datafile',
            default='data/mainnet_quidpay_alt.json',
            help='Block data file (default: %(default)s)',
        )

    def submit_precomputed(self, block_height, block_data, node):
        self.log.debug(f"height={block_height}")
        assert_equal(node.submitblock(block_data["hex"]), None)
        assert_equal(node.getbestblockhash(), block_data["hash"])


    def run_test(self):
        node = self.nodes[0]
        # Clear disk space warning
        node.stderr.seek(0)
        node.stderr.truncate()
        self.log.info("Load alternative mainnet blocks")
        path = os.path.join(os.path.dirname(os.path.realpath(__file__)), self.options.datafile)
        vectors = None
        with open(path, encoding='utf-8') as f:
            vectors = json.load(f)

        on_time = int(vectors['on_time_blocks'])
        fast = int(vectors['fast_blocks'])
        blocks = vectors["blocks"]
        assert_equal(len(blocks), on_time + fast)
        assert_equal(node.getblockhash(0), vectors['genesis_hash'])
        initial_nbits = int(vectors['initial_nbits'], 16)
        expected_next_bits = vectors["expected_next_bits"]

        for i, block in enumerate(blocks):
            self.submit_precomputed(i + 1, block, node)
        assert_equal(node.getblockcount(), on_time + fast)

        self.log.info("On-time blocks stay close to the starting difficulty")
        min_target = uint256_from_compact(initial_nbits)
        assert_equal(blocks[0]["bits"], nbits_str(initial_nbits))
        for i in range(on_time):
            target = uint256_from_compact(int(blocks[i]["bits"], 16))
            assert target <= min_target and target * 10 >= min_target * 9

        self.log.info("Fast blocks raise the difficulty every block")
        last_target = uint256_from_compact(int(blocks[-1]["bits"], 16))
        assert_greater_than(uint256_from_compact(initial_nbits), last_target)
        # Median-time-past lags by a few blocks, so start after it catches up.
        for i in range(on_time + 6, on_time + fast):
            prev = uint256_from_compact(int(blocks[i - 1]["bits"], 16))
            cur = uint256_from_compact(int(blocks[i]["bits"], 16))
            assert cur <= prev
            assert cur * 100 >= prev * 84 - prev  # at most 16% harder per block

        # Testnet lets a block use the minimum difficulty when none has been
        # found for six block intervals, so ask at the time the vectors end.
        node.stderr.seek(0)
        node.stderr.truncate()
        self.restart_node(0, extra_args=[f"-mocktime={blocks[-1]['time'] + 1}"])
        node.stderr.seek(0)
        node.stderr.truncate()

        self.log.info("Check the next block's difficulty with getmininginfo")
        mining_info = node.getmininginfo()
        assert_equal(mining_info['bits'], blocks[-1]["bits"])
        assert_equal(mining_info['next']['height'], on_time + fast + 1)
        assert_greater_than(mining_info['next']['difficulty'], mining_info['difficulty'])
        assert_greater_than(int(mining_info['target'], 16), int(mining_info['next']['target'], 16))
        assert_equal(mining_info["next"]["bits"], expected_next_bits)

        self.log.info("getblock RPC should show historical target")
        block_info = node.getblock(node.getblockhash(1))

        assert_equal(block_info['bits'], nbits_str(initial_nbits))
        assert_equal(block_info['target'], target_str(uint256_from_compact(initial_nbits)))


if __name__ == '__main__':
    MiningMainnetTest(__file__).main()
