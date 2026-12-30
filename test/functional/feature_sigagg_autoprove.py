#!/usr/bin/env python3
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Test proving while building a block (-proveblocks).

Node 0 runs with -proveblocks, node 1 with the defaults. Checks that:
- without the option blocks are built with full signatures and no proof;
- with it, a block template with enough ML-DSA signatures becomes a proved
  block: short forms, the proof in the coinbase witness, its hash in a
  coinbase output, and getblocktemplate names both;
- a vault spend, which needs an SLH-DSA signature, stays in full (its ML-DSA
  signature too) and weighs what it did;
- templates below -proveblocksminsigs, with only a vault spend, or with no
  transactions are left as they are, and so is one whose proof would need
  more memory than -proveblocksmaxmem allows: mining carries on;
- a node with the defaults accepts all of these blocks.

Only runs on nodes built with -DWITH_SIGAGG=ON.
"""

from decimal import Decimal
import hashlib

from test_framework.messages import CBlock, from_hex
from test_framework.script import OP_RETURN
from test_framework.test_framework import BitcoinTestFramework, SkipTest
from test_framework.util import assert_equal, assert_greater_than

TAG = b"QSAG"
SHORT_FORM_SIZES = (777, 1033)
MIN_SIGS = 3


def proof_commitments(tx):
    return [bytes(o.scriptPubKey) for o in tx.vout
            if len(o.scriptPubKey) == 38 and bytes(o.scriptPubKey)[:6] == bytes([OP_RETURN, 36]) + TAG]


def short_forms(tx):
    return sum(1 for w in tx.wit.vtxinwit for item in w.scriptWitness.stack if len(item) in SHORT_FORM_SIZES)


class SigAggAutoProveTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 2
        self.setup_clean_chain = True
        args = ["-pqstrongschemes", "-pqaddressesonly", "-addresstype=bech32pq", "-walletdefaultscheme=ml-dsa-65", "-keypool=3"]
        self.extra_args = [args + ["-proveblocks", f"-proveblocksminsigs={MIN_SIGS}"], args]
        self.rpc_timeout = 600

    def skip_test_if_missing_module(self):
        self.skip_if_no_wallet()

    def block(self, node, block_hash):
        return from_hex(CBlock(), node.getblock(block_hash, 0))

    def assert_plain(self, block):
        assert_equal(proof_commitments(block.vtx[0]), [])
        assert_equal(len(block.vtx[0].wit.vtxinwit[0].scriptWitness.stack), 1)
        assert_equal(sum(short_forms(tx) for tx in block.vtx), 0)

    def run_test(self):
        prover, plain = self.nodes
        if "unknown command" in prover.help("makeprovedblock"):
            raise SkipTest("node built without -DWITH_SIGAGG=ON")
        wallet = prover.get_wallet_rpc(self.default_wallet_name)
        everyday = wallet.getnewaddress()
        self.generatetoaddress(prover, 110, everyday)
        vault = wallet.getnewvaultaddress()
        for _ in range(2):
            wallet.sendtoaddress(vault, 3)
        self.log.info("A template without signatures a proof can cover is not proved")
        self.assert_plain(self.block(prover, self.generate(prover, 1)[0]))

        def pay(count):
            return [wallet.sendtoaddress(wallet.getnewaddress(), 1) for _ in range(count)]

        def spend_vault():
            u = next(u for u in wallet.listunspent() if u["address"] == vault)
            raw = wallet.createrawtransaction([{"txid": u["txid"], "vout": u["vout"]}], [{everyday: Decimal("2.999")}])
            return prover.sendrawtransaction(wallet.signrawtransactionwithwallet(raw)["hex"])

        self.log.info("By default a block is built with full signatures and no proof")
        txids = pay(4)
        self.sync_mempools()
        weights = {t: plain.getmempoolentry(t)["weight"] for t in txids}
        block_hash = self.generatetoaddress(plain, 1, everyday)[0]
        block = self.block(plain, block_hash)
        self.assert_plain(block)
        assert_equal(len(block.vtx), 5)
        info = prover.getblock(block_hash, 2)
        for tx in info["tx"][1:]:
            assert_equal(tx["weight"], weights[tx["txid"]])

        self.log.info("With -proveblocks a template with enough ML-DSA signatures is proved")
        txids = pay(4)
        vault_txid = spend_vault()
        self.sync_mempools()
        weights = {t: prover.getmempoolentry(t)["weight"] for t in txids + [vault_txid]}
        with prover.assert_debug_log(expected_msgs=["proved block template", "proof made"]):
            tmpl = prover.getblocktemplate({"rules": ["segwit"]})
        proof = bytes.fromhex(tmpl["sigagg_proof"])
        commitment = bytes.fromhex(tmpl["sigagg_proof_commitment"])
        assert_equal(commitment, bytes([OP_RETURN, 36]) + TAG + hashlib.sha256(proof).digest())
        assert_equal(len(tmpl["transactions"]), 5)
        for tx in tmpl["transactions"]:
            if tx["txid"] == vault_txid:
                assert_equal(tx["weight"], weights[vault_txid])
            else:
                assert_greater_than(weights[tx["txid"]], tx["weight"])
        # The node with the defaults offers the same transactions unproved.
        plain_tmpl = plain.getblocktemplate({"rules": ["segwit"]})
        assert "sigagg_proof" not in plain_tmpl and "sigagg_proof_commitment" not in plain_tmpl
        assert_equal(sorted(t["txid"] for t in plain_tmpl["transactions"]), sorted(t["txid"] for t in tmpl["transactions"]))
        for tx in plain_tmpl["transactions"]:
            assert_equal(tx["weight"], weights[tx["txid"]])

        self.log.info("The same template again reuses the proof")
        with prover.assert_debug_log(expected_msgs=["proof reused"], unexpected_msgs=["proof made"]):
            block_hash = self.generatetoaddress(prover, 1, everyday, sync_fun=self.no_op)[0]
        block = self.block(prover, block_hash)
        coinbase = block.vtx[0]
        assert_equal(proof_commitments(coinbase), [commitment])
        stack = coinbase.wit.vtxinwit[0].scriptWitness.stack
        assert_equal(len(stack), 2)
        assert_equal(stack[1], proof)

        self.log.info("ML-DSA signatures are short forms; the vault spend stays in full and weighs the same")
        info = prover.getblock(block_hash, 2)
        assert_equal(len(info["tx"]), 6)
        for tx, decoded in zip(block.vtx[1:], info["tx"][1:]):
            if decoded["txid"] == vault_txid:
                assert_equal(short_forms(tx), 0)
                assert_equal(decoded["weight"], weights[vault_txid])
                # SLH-DSA-SHA2-128s: a 7,856-byte signature and the hash type byte.
                assert_equal(max(len(item) for item in tx.wit.vtxinwit[0].scriptWitness.stack), 7857)
            else:
                assert_greater_than(short_forms(tx), 0)
                assert_greater_than(weights[decoded["txid"]], decoded["weight"])
        assert_greater_than(sum(short_forms(tx) for tx in block.vtx), MIN_SIGS)
        # The proof is witness data of the coinbase and counts in the block weight.
        assert_greater_than(info["weight"], len(proof))
        assert_greater_than(info["tx"][0]["weight"], len(proof))

        self.log.info("A node with the defaults accepts the proved block")
        self.sync_blocks()
        assert_equal(plain.getbestblockhash(), block_hash)
        assert_equal(plain.getrawmempool(), [])

        self.log.info("Below -proveblocksminsigs the template is left as it is")
        txids = pay(1)
        assert_greater_than(MIN_SIGS, len(prover.getrawtransaction(txids[0], True)["vin"]))
        with prover.assert_debug_log(expected_msgs=[], unexpected_msgs=["proved block template"]):
            block_hash = self.generate(prover, 1)[0]
        self.assert_plain(self.block(prover, block_hash))
        assert_equal(len(prover.getblock(block_hash)["tx"]), 2)

        self.log.info("A template with only a vault spend is not proved")
        vault_txid = spend_vault()
        block_hash = self.generate(prover, 1)[0]
        self.assert_plain(self.block(prover, block_hash))
        assert vault_txid in prover.getblock(block_hash)["tx"]

        self.log.info("An empty template is not proved")
        self.assert_plain(self.block(prover, self.generate(prover, 1)[0]))

        self.log.info("Coins from proved and unproved blocks are spendable, and the chain reindexes")
        txids = pay(4)
        block_hash = self.generate(prover, 1)[0]
        assert_equal(len(proof_commitments(self.block(plain, block_hash).vtx[0])), 1)
        self.restart_node(1, extra_args=self.extra_args[1] + ["-reindex"])
        self.connect_nodes(0, 1)
        self.sync_blocks()

        self.log.info("Without enough memory for the proof, the block is mined without one")
        self.restart_node(0, extra_args=self.extra_args[0] + ["-proveblocksmaxmem=1"])
        self.connect_nodes(0, 1)
        wallet = prover.get_wallet_rpc(self.default_wallet_name)
        txids = pay(4)
        with prover.assert_debug_log(expected_msgs=["block template not proved: not enough memory to prove"], unexpected_msgs=["proved block template"]):
            block_hash = self.generate(prover, 1)[0]
        block = self.block(prover, block_hash)
        self.assert_plain(block)
        assert_equal(sorted(tx.txid_hex for tx in block.vtx[1:]), sorted(txids))

        self.log.info("-proveblocksminsigs must be at least 1")
        self.stop_node(1)
        plain.assert_start_raises_init_error(self.extra_args[1] + ["-proveblocks", "-proveblocksminsigs=0"],
                                             "Error: -proveblocksminsigs must be at least 1.")


if __name__ == "__main__":
    SigAggAutoProveTest(__file__).main()
