#!/usr/bin/env python3
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Test the fair launch rules on regtest.

Launch time (-launchtime): no block after genesis is valid with a timestamp
before the launch time, and the node cannot mine one either.

Slow start (-slowstartblocks): the subsidy of the first blocks rises in equal
steps to the full amount, and the stages after it are not shifted.
"""

from test_framework.blocktools import (
    create_block,
    create_coinbase,
)
from test_framework.messages import COIN
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import (
    assert_equal,
    assert_raises_rpc_error,
)

LAUNCH_TIME = 2_000_000_000
SLOW_START_BLOCKS = 10
MAX_FUTURE_BLOCK_TIME = 2 * 60 * 60


class FairLaunchTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 1
        self.setup_clean_chain = True
        self.extra_args = [[f"-launchtime={LAUNCH_TIME}", f"-slowstartblocks={SLOW_START_BLOCKS}"]]

    def block_at(self, node, time):
        tip = node.getbestblockhash()
        height = node.getblockcount() + 1
        block = create_block(int(tip, 16), create_coinbase(height), time)
        block.solve()
        return block

    def run_test(self):
        node = self.nodes[0]
        address = node.get_deterministic_priv_key().address

        self.log.info("Long before launch nothing can be mined or accepted")
        node.setmocktime(LAUNCH_TIME - MAX_FUTURE_BLOCK_TIME - 60)
        assert_raises_rpc_error(-1, "time-before-launch", node.generatetoaddress, 1, address, called_by_framework=True)
        early = self.block_at(node, LAUNCH_TIME - MAX_FUTURE_BLOCK_TIME - 60)
        assert_equal(node.submitblock(early.serialize().hex()), "time-before-launch")
        # A block stamped at the launch time is too far in the future for now.
        future = self.block_at(node, LAUNCH_TIME)
        assert_equal(node.submitblock(future.serialize().hex()), "time-too-new")
        assert_equal(node.getblockcount(), 0)

        self.log.info("One second before launch is still too early")
        node.setmocktime(LAUNCH_TIME - 1)
        assert_raises_rpc_error(-1, "time-before-launch", node.generatetoaddress, 1, address, called_by_framework=True)
        almost = self.block_at(node, LAUNCH_TIME - 1)
        assert_equal(node.submitblock(almost.serialize().hex()), "time-before-launch")
        assert_equal(node.getblockcount(), 0)

        self.log.info("At the launch time blocks are valid")
        node.setmocktime(LAUNCH_TIME)
        self.generatetoaddress(node, 1, address, sync_fun=self.no_op)
        assert_equal(node.getblockcount(), 1)

        self.log.info("A coinbase claiming the full subsidy during the slow start is rejected")
        greedy = self.block_at(node, LAUNCH_TIME + 1)
        assert_equal(node.submitblock(greedy.serialize().hex()), "bad-cb-amount")
        assert_equal(node.getblockcount(), 1)

        self.generatetoaddress(node, 24, address, sync_fun=self.no_op)
        assert_equal(node.getblockcount(), 25)
        for height in range(1, 26):
            assert node.getblockheader(node.getblockhash(height))["time"] >= LAUNCH_TIME

        self.log.info("The subsidy rises in equal steps over the slow start")
        full = 40 * COIN
        for height in range(1, SLOW_START_BLOCKS):
            assert_equal(node.getblockstats(height, ["subsidy"])["subsidy"], full * height // SLOW_START_BLOCKS)
        assert_equal(node.getblockstats(1, ["subsidy"])["subsidy"], 4 * COIN)
        assert_equal(node.getblockstats(SLOW_START_BLOCKS, ["subsidy"])["subsidy"], full)
        assert_equal(node.getblockstats(SLOW_START_BLOCKS + 1, ["subsidy"])["subsidy"], full)

        self.log.info("The stages after the slow start are not shifted")
        # Regtest's first stage ends at height 20.
        assert_equal(node.getblockstats(19, ["subsidy"])["subsidy"], full)
        assert_equal(node.getblockstats(20, ["subsidy"])["subsidy"], 10 * COIN)


if __name__ == '__main__':
    FairLaunchTest(__file__).main()
