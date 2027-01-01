#!/usr/bin/env python3
# Copyright (c) 2027 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Test checkpoints between nodes.

Node 0 has no checkpoints. Node 1 is given two blocks of node 0's chain as
checkpoints (-testcheckpoint). A longer chain that leaves node 0's chain
below the last checkpoint reorganises node 0 and is refused by node 1.
"""

from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import assert_equal


class CheckpointsTest(BitcoinTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 3

    def setup_network(self):
        self.setup_nodes()

    def run_test(self):
        honest, guarded, attacker = self.nodes
        address = honest.get_deterministic_priv_key().address

        self.log.info("The honest chain: 30 blocks")
        self.generatetoaddress(honest, 30, address, sync_fun=self.no_op)
        checkpoint_10 = honest.getblockhash(10)
        checkpoint_20 = honest.getblockhash(20)

        self.log.info("A node with checkpoints at 10 and 20 downloads it")
        self.restart_node(1, extra_args=[f"-testcheckpoint=10@{checkpoint_10}", f"-testcheckpoint=20@{checkpoint_20}"])
        self.connect_nodes(1, 0)
        self.sync_blocks([honest, guarded])
        assert_equal(guarded.getbestblockhash(), honest.getbestblockhash())

        self.log.info("Another miner builds a longer chain from block 15")
        for height in range(1, 16):
            attacker.submitblock(honest.getblock(honest.getblockhash(height), 0))
        assert_equal(attacker.getblockcount(), 15)
        self.generatetoaddress(attacker, 25, attacker.get_deterministic_priv_key().address, sync_fun=self.no_op)
        assert_equal(attacker.getblockcount(), 40)
        rival_tip = attacker.getbestblockhash()

        self.log.info("Without checkpoints the longer chain wins")
        self.disconnect_nodes(1, 0)
        self.connect_nodes(0, 2)
        self.sync_blocks([honest, attacker])
        assert_equal(honest.getbestblockhash(), rival_tip)

        self.log.info("With checkpoints it is refused: block 20 stays as it was")
        with guarded.assert_debug_log(["bad-fork-prior-to-checkpoint"]):
            self.connect_nodes(1, 2)
            results = [guarded.submitblock(attacker.getblock(attacker.getblockhash(height), 0)) for height in range(16, 41)]
        assert_equal(results[0], "bad-fork-prior-to-checkpoint")
        assert None not in results
        assert_equal(guarded.getblockcount(), 30)
        assert_equal(guarded.getblockhash(20), checkpoint_20)
        assert rival_tip not in [tip["hash"] for tip in guarded.getchaintips()]

        self.log.info("A branch that starts above the last checkpoint is still followed")
        self.restart_node(2, extra_args=[])
        fork_point = 25
        brancher = self.nodes[2]
        brancher.invalidateblock(brancher.getblockhash(16))
        for height in range(16, fork_point + 1):
            brancher.submitblock(guarded.getblock(guarded.getblockhash(height), 0))
        assert_equal(brancher.getblockhash(20), checkpoint_20)
        assert_equal(brancher.getblockcount(), fork_point)
        self.generatetoaddress(brancher, 10, brancher.get_deterministic_priv_key().address, sync_fun=self.no_op)
        self.connect_nodes(1, 2)
        self.sync_blocks([guarded, brancher])
        assert_equal(guarded.getblockcount(), 35)
        assert_equal(guarded.getblockhash(20), checkpoint_20)

        self.log.info("A wrong checkpoint option is refused at startup")
        self.stop_node(1)
        guarded.assert_start_raises_init_error(extra_args=["-testcheckpoint=10"], expected_msg="Error: Invalid format (10) for -testcheckpoint=height@hash.")


if __name__ == '__main__':
    CheckpointsTest(__file__).main()
