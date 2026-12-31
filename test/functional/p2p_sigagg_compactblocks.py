#!/usr/bin/env python3
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Test compact block relay of proved blocks.

A proved block carries ML-DSA signatures as short forms, so its transactions
have other witness ids than the copies in a peer's mempool. A node keeps the
short form of each mempool transaction and matches a proved block's compact
announcement against those, so it rebuilds the block without asking for
transactions it already has.

Only runs on nodes built with -DWITH_SIGAGG=ON.
"""

from decimal import Decimal

from test_framework.messages import CBlock, from_hex
from test_framework.test_framework import BitcoinTestFramework, SkipTest
from test_framework.util import assert_equal


def message_count(node, direction, name):
    """Messages of one kind exchanged with the node's only peer."""
    peers = node.getpeerinfo()
    assert_equal(len(peers), 1)
    return name in peers[0][f"bytes{direction}_per_msg"]


class SigAggCompactBlocksTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 2
        self.setup_clean_chain = True
        args = ["-pqstrongschemes", "-pqaddressesonly", "-addresstype=bech32pq", "-walletdefaultscheme=ml-dsa-65", "-keypool=3",
                "-debug=cmpctblock"]
        self.extra_args = [args, args]
        self.rpc_timeout = 600

    def skip_test_if_missing_module(self):
        self.skip_if_no_wallet()

    def submit(self, node, block):
        """Submit, trying nonces until the proof of work passes."""
        for _ in range(256):
            res = node.submitblock(block.serialize().hex())
            if res != "high-hash":
                return res
            block.nNonce += 1
        raise AssertionError("no nonce found")

    def relay_proved_block(self, txids, expect_requested):
        """Node 0 proves and submits a block with txids; node 1 must rebuild it
        from its compact form, asking for expect_requested transactions."""
        node, peer = self.nodes
        normal = node.generateblock(self.everyday, txids, False, called_by_framework=True)["hex"]
        proved_hex = node.makeprovedblock(normal)["block"]
        proved = from_hex(CBlock(), proved_hex)
        # A damaged proof is refused by both nodes, whichever way it arrives.
        damaged = from_hex(CBlock(), proved_hex)
        stack = damaged.vtx[0].wit.vtxinwit[0].scriptWitness.stack
        stack[1] = stack[1][:100] + bytes([stack[1][100] ^ 1]) + stack[1][101:]
        for n in (node, peer):
            assert_equal(self.submit(n, damaged), "bad-sigagg-proof-hash")
            assert n.getbestblockhash() != damaged.hash_hex
        short_forms = sum(1 for tx in proved.vtx[1:] for w in tx.wit.vtxinwit for item in w.scriptWitness.stack if len(item) in (777, 1033))
        assert short_forms >= len([t for t in txids if t != self.vault_txid])
        in_mempool = len(txids) - expect_requested
        expected = (f"Successfully reconstructed block {proved.hash_hex} with 1 txn prefilled, {in_mempool} txn from mempool "
                    f"(incl at least 0 from extra pool) and {expect_requested} txn")
        with peer.assert_debug_log(expected_msgs=[expected], timeout=60):
            assert_equal(self.submit(node, proved), None)
            self.sync_blocks()
        assert_equal(peer.getbestblockhash(), proved.hash_hex)
        assert_equal(peer.getrawmempool(), [])
        return proved

    def run_test(self):
        node, peer = self.nodes
        if "unknown command" in node.help("makeprovedblock"):
            raise SkipTest("node built without -DWITH_SIGAGG=ON")
        wallet = node.get_wallet_rpc(self.default_wallet_name)
        self.everyday = wallet.getnewaddress()
        self.generatetoaddress(node, 110, self.everyday)
        vault = wallet.getnewvaultaddress()
        for _ in range(3):
            wallet.sendtoaddress(vault, 3)
        self.generate(node, 1)
        # Reconnect so the message counts below start from zero.
        self.disconnect_nodes(0, 1)
        self.connect_nodes(0, 1)

        def make_transactions():
            txids = [wallet.sendtoaddress(wallet.getnewaddress(), 1) for _ in range(4)]
            u = next(u for u in wallet.listunspent() if u["address"] == vault)
            raw = wallet.createrawtransaction([{"txid": u["txid"], "vout": u["vout"]}], [{self.everyday: Decimal("2.999")}])
            self.vault_txid = node.sendrawtransaction(wallet.signrawtransactionwithwallet(raw)["hex"])
            return txids + [self.vault_txid]

        self.log.info("A proved block is rebuilt from the mempool, with no transaction requested")
        txids = make_transactions()
        self.sync_mempools()
        self.relay_proved_block(txids, expect_requested=0)
        assert message_count(peer, "recv", "cmpctblock")
        assert not message_count(peer, "sent", "getblocktxn")
        assert not message_count(peer, "recv", "blocktxn")
        assert not message_count(peer, "recv", "block")
        assert not message_count(node, "recv", "getblocktxn")

        self.log.info("A block without a proof is still rebuilt from the mempool")
        txids = make_transactions()
        self.sync_mempools()
        with peer.assert_debug_log(expected_msgs=[f"1 txn prefilled, {len(txids)} txn from mempool (incl at least 0 from extra pool) and 0 txn"], timeout=60):
            block_hash = node.generateblock(self.everyday, txids, called_by_framework=True)["hash"]
            self.sync_blocks()
        assert_equal(peer.getbestblockhash(), block_hash)
        assert not message_count(peer, "sent", "getblocktxn")

        self.log.info("A transaction the peer never saw is the only one it asks for")
        txids = make_transactions()
        self.sync_mempools()
        self.disconnect_nodes(0, 1)
        unseen = wallet.sendtoaddress(wallet.getnewaddress(), 1)
        self.connect_nodes(0, 1)
        assert unseen not in peer.getrawmempool()
        self.relay_proved_block(txids + [unseen], expect_requested=1)
        assert message_count(peer, "sent", "getblocktxn")
        assert message_count(peer, "recv", "blocktxn")
        assert not message_count(peer, "recv", "block")

        self.log.info("The short forms leave the mempool with their transactions")
        assert_equal(node.getmempoolinfo()["size"], 0)
        assert_equal(peer.getmempoolinfo()["size"], 0)
        # Run the mempool consistency check once more on both nodes.
        self.generate(node, 1)


if __name__ == "__main__":
    SigAggCompactBlocksTest(__file__).main()
