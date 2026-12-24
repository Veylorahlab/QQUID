#!/usr/bin/env python3
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Test -v2only: a node that refuses unencrypted peer connections.

Mainnet and testnet nodes run with -v2only by default. Regtest has it off so
that the other tests can use plain connections; this test switches it on.

Node 0 has -v2only. Node 1 supports both transports. Node 2 has the encrypted
transport switched off, like software that only speaks the old protocol.
"""

from test_framework.p2p import P2PInterface
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import (
    assert_equal,
    p2p_port,
)


class V2OnlyTest(BitcoinTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 3
        self.extra_args = [["-v2transport=1", "-v2only=1"], ["-v2transport=1"], ["-v2transport=0"]]

    def setup_network(self):
        self.setup_nodes()

    def run_test(self):
        strict, both, plain = self.nodes
        refused = "unencrypted (v1) connection refused"
        downgrade = "retrying with v1 transport protocol for peer"

        self.log.info("-v2only cannot be combined with -v2transport=0")
        self.stop_node(0)
        strict.assert_start_raises_init_error(["-v2transport=0", "-v2only=1"], "Error: -v2only needs the v2 transport: remove -v2transport=0, or set -v2only=0 to allow unencrypted connections.")
        self.start_node(0)

        self.log.info("An encrypted peer connects to the strict node, in both directions")
        self.connect_nodes(1, 0, peer_advertises_v2=True)
        assert_equal(strict.getpeerinfo()[0]["transport_protocol_type"], "v2")
        self.generate(both, 3, sync_fun=lambda: self.sync_all([strict, both]))
        self.disconnect_nodes(1, 0)
        self.connect_nodes(0, 1, peer_advertises_v2=True)
        assert_equal(strict.getpeerinfo()[0]["transport_protocol_type"], "v2")
        self.generate(strict, 2, sync_fun=lambda: self.sync_all([strict, both]))
        self.disconnect_nodes(0, 1)

        self.log.info("An inbound plain peer is dropped at its first message")
        with strict.assert_debug_log(expected_msgs=[refused], timeout=10):
            # expect_success=False: the node may have dropped the peer already.
            peer = strict.add_p2p_connection(P2PInterface(), wait_for_verack=False, supports_v2_p2p=False, expect_success=False)
            peer.wait_for_disconnect()
        self.wait_until(lambda: strict.getpeerinfo() == [])

        with strict.assert_debug_log(expected_msgs=[refused], timeout=10):
            plain.addnode(f"127.0.0.1:{p2p_port(0)}", "onetry")
            self.wait_until(lambda: plain.getpeerinfo() == [])
        self.wait_until(lambda: strict.getpeerinfo() == [])

        self.log.info("The strict node does not fall back to a plain connection when it connects out")
        with strict.assert_debug_log(expected_msgs=["start sending v2 handshake to peer"], unexpected_msgs=[downgrade]):
            # Asking for a plain connection by name still gives an encrypted attempt.
            strict.addnode(f"127.0.0.1:{p2p_port(2)}", "onetry", v2transport=False)
            self.wait_until(lambda: strict.getpeerinfo() == [])
        assert_equal(plain.getblockcount(), 0)
        assert_equal(strict.getblockcount(), 5)

        self.log.info("An encrypted test peer is accepted")
        peer = strict.add_p2p_connection(P2PInterface(), supports_v2_p2p=True)
        assert_equal(strict.getpeerinfo()[0]["transport_protocol_type"], "v2")
        peer.peer_disconnect()


if __name__ == '__main__':
    V2OnlyTest(__file__).main()
