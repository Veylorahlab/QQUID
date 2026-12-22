#!/usr/bin/env python3
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Test the built-in miner RPCs: startmining, stopmining and getminerstatus."""

from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import (
    assert_equal,
    assert_greater_than,
    assert_raises_rpc_error,
)


class InternalMinerTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 2
        self.setup_clean_chain = True

    def run_test(self):
        node = self.nodes[0]
        address = node.get_deterministic_priv_key().address

        self.log.info("The miner is stopped after startup")
        status = node.getminerstatus()
        assert_equal(status["state"], "stopped")
        assert_equal(status["threads"], 0)
        assert_equal(status["blocksfound"], 0)

        self.log.info("Bad arguments are rejected")
        assert_raises_rpc_error(-5, "Invalid address", node.startmining, "notanaddress")
        assert_raises_rpc_error(-8, "threads must be between", node.startmining, address, 0)
        assert_raises_rpc_error(-8, "threads must be between", node.startmining, address, 100000)
        assert_equal(node.getminerstatus()["state"], "stopped")

        self.log.info("startmining finds blocks until stopmining")
        status = node.startmining(address, 1)
        assert_equal(status["state"], "mining")
        assert_equal(status["threads"], 1)
        self.wait_until(lambda: node.getblockcount() >= 10)
        status = node.stopmining()
        assert_equal(status["state"], "stopped")
        assert_equal(status["threads"], 0)
        height = node.getblockcount()
        assert_greater_than(height, 9)
        # Every block of the chain was found by the miner and counted once.
        assert_equal(node.getminerstatus()["blocksfound"], height)

        self.log.info("The blocks pay the address and the other node accepts them")
        block = node.getblock(node.getbestblockhash(), 2)
        assert_equal(block["tx"][0]["vout"][0]["scriptPubKey"]["address"], address)
        self.sync_blocks()
        assert_equal(self.nodes[1].getblockcount(), height)

        self.log.info("Nothing is mined after stopmining, and stopping twice is harmless")
        node.stopmining()
        assert_equal(node.getblockcount(), height)

        self.log.info("A running miner ends cleanly when the node stops")
        node.startmining(address, 2)
        self.wait_until(lambda: node.getblockcount() > height)
        self.restart_node(0)
        assert_equal(self.nodes[0].getminerstatus()["state"], "stopped")


if __name__ == '__main__':
    InternalMinerTest(__file__).main()
