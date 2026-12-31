#!/usr/bin/env python3
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Test proved blocks (research).

Only runs on nodes built with -DWITH_SIGAGG=ON. A proved block replaces
ML-DSA signatures with short forms and carries one aggregate proof in the
coinbase witness, committed by its hash in a coinbase output. The test makes
one from a normal block, checks that both nodes accept it (the second gets it
over the network), and that these are refused: a changed proof, a proof
without its commitment, short forms without a proof, a proof that does not
match its block, and two proof commitments.

It also checks which signatures a proof covers. A vault spend needs an
SLH-DSA signature, which no proof covers, so it stays in full, its ML-DSA
signature included. Every input is answered for either by the proof or by
full signatures: a covered signature given in full, an uncovered one given
as a short form, a changed signature outside the proof and a proof
commitment that covers nothing are all refused.
"""

from decimal import Decimal
import hashlib

from test_framework.messages import CBlock, CTxOut, from_hex, ser_uint256
from test_framework.script import CScript, OP_RETURN
from test_framework.test_framework import BitcoinTestFramework, SkipTest
from test_framework.util import assert_equal, assert_greater_than

TAG = b"QSAG"


def commitment_index(tx):
    found = [i for i, o in enumerate(tx.vout) if bytes(o.scriptPubKey)[:6] == bytes([OP_RETURN, 36]) + TAG and len(o.scriptPubKey) == 38]
    return found


def rebuild(block):
    """Recompute the coinbase witness commitment and the merkle root."""
    cb = block.vtx[0]
    reserved = cb.wit.vtxinwit[0].scriptWitness.stack[0]
    root = block.calc_witness_merkle_root()
    commit = hashlib.sha256(hashlib.sha256(ser_uint256(root) + reserved).digest()).digest()
    for o in cb.vout:
        s = bytes(o.scriptPubKey)
        if len(s) >= 38 and s[:6] == bytes.fromhex("6a24aa21a9ed"):
            o.scriptPubKey = CScript(s[:6] + commit + s[38:])
    block.hashMerkleRoot = block.calc_merkle_root()


class SigAggProvedBlockTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 2
        self.setup_clean_chain = True
        args = ["-pqstrongschemes", "-pqaddressesonly", "-addresstype=bech32pq", "-walletdefaultscheme=ml-dsa-65", "-keypool=3"]
        self.extra_args = [args, args]
        self.rpc_timeout = 600

    def skip_test_if_missing_module(self):
        self.skip_if_no_wallet()

    def submit(self, block):
        """Submit, trying nonces until the proof of work passes."""
        for _ in range(256):
            res = self.nodes[0].submitblock(block.serialize().hex())
            if res != "high-hash":
                return res
            block.nNonce += 1
        raise AssertionError("no nonce found")

    def run_test(self):
        node, peer = self.nodes
        if "unknown command" in node.help("makeprovedblock"):
            raise SkipTest("node built without -DWITH_SIGAGG=ON")
        wallet = node.get_wallet_rpc(self.default_wallet_name)
        everyday = wallet.getnewaddress()
        self.generatetoaddress(node, 110, everyday)

        vault = wallet.getnewvaultaddress()
        wallet.sendtoaddress(vault, 3)
        self.generate(node, 1)
        txids = [wallet.sendtoaddress(wallet.getnewaddress(), 1) for _ in range(3)]
        u = next(u for u in wallet.listunspent() if u["address"] == vault)
        raw = wallet.createrawtransaction([{"txid": u["txid"], "vout": u["vout"]}], [{everyday: Decimal("2.999")}])
        txids.append(node.sendrawtransaction(wallet.signrawtransactionwithwallet(raw)["hex"]))
        self.sync_mempools()

        self.log.info("Make a proved block from a normal block")
        normal = node.generateblock(everyday, txids, False, called_by_framework=True)["hex"]
        res = node.makeprovedblock(normal)
        self.log.info(f"  block {res['block_bytes']} bytes, proved {res['proved_block_bytes']} bytes "
                      f"(weight {res['block_weight']} -> {res['proved_block_weight']}), {res['seconds']:.2f} s to prove")
        proved = from_hex(CBlock(), res["block"])
        cb = proved.vtx[0]
        assert_equal(len(commitment_index(cb)), 1)
        stack = cb.wit.vtxinwit[0].scriptWitness.stack
        assert_equal(len(stack), 2)
        proof = stack[1]
        assert_equal(bytes(cb.vout[commitment_index(cb)[0]].scriptPubKey)[6:], hashlib.sha256(proof).digest())

        def variant(change):
            b = from_hex(CBlock(), res["block"])
            change(b)
            return b

        self.log.info("A changed proof is refused as a mutated block")
        def flip_proof(b):
            s = b.vtx[0].wit.vtxinwit[0].scriptWitness.stack
            s[1] = s[1][:100] + bytes([s[1][100] ^ 1]) + s[1][101:]
        assert_equal(self.submit(variant(flip_proof)), "bad-sigagg-proof-hash")

        self.log.info("A changed proof with its commitment updated is refused by the proof check")
        def flip_proof_and_commit(b):
            flip_proof(b)
            s = b.vtx[0].wit.vtxinwit[0].scriptWitness.stack
            i = commitment_index(b.vtx[0])[0]
            b.vtx[0].vout[i].scriptPubKey = CScript(bytes([OP_RETURN, 36]) + TAG + hashlib.sha256(s[1]).digest())
            rebuild(b)
        assert_equal(self.submit(variant(flip_proof_and_commit)), "bad-sigagg-proof")

        self.log.info("A proof without its commitment is refused")
        def drop_commit(b):
            del b.vtx[0].vout[commitment_index(b.vtx[0])[0]]
            rebuild(b)
        assert_equal(self.submit(variant(drop_commit)), "bad-witness-nonce-size")

        self.log.info("Short forms without a proof are refused")
        def drop_proof(b):
            drop_commit(b)
            del b.vtx[0].wit.vtxinwit[0].scriptWitness.stack[1]
        r = self.submit(variant(drop_proof))
        assert r is not None and r.startswith("block-script-verify-flag-failed") or r == "mandatory-script-verify-flag-failed", r

        self.log.info("Two proof commitments are refused")
        def two_commits(b):
            i = commitment_index(b.vtx[0])[0]
            b.vtx[0].vout.append(CTxOut(0, b.vtx[0].vout[i].scriptPubKey))
            rebuild(b)
        assert_equal(self.submit(variant(two_commits)), "bad-sigagg-commitments")

        self.log.info("A changed short form is refused by the proof check")
        def flip_short_form(b):
            tx = b.vtx[1]
            for w in tx.wit.vtxinwit:
                st = w.scriptWitness.stack
                for k, item in enumerate(st):
                    if len(item) in (777, 1033):
                        st[k] = bytes([item[0] ^ 1]) + item[1:]
                        rebuild(b)
                        return
            raise AssertionError("no short form")
        assert_equal(self.submit(variant(flip_short_form)), "bad-sigagg-proof")

        self.log.info("The vault spend stays in full; the other transactions carry short forms")
        full = from_hex(CBlock(), normal)
        vault_txid = txids[-1]
        for tx, tx_full in zip(proved.vtx[1:], full.vtx[1:]):
            assert_equal(tx.txid_hex, tx_full.txid_hex)
            forms = sum(1 for w in tx.wit.vtxinwit for item in w.scriptWitness.stack if len(item) in (777, 1033))
            if tx.txid_hex == vault_txid:
                assert_equal(forms, 0)
                assert_equal(tx.wtxid_hex, tx_full.wtxid_hex)
                sizes = sorted(len(item) for item in tx.wit.vtxinwit[0].scriptWitness.stack)
                # ML-DSA-87 and SLH-DSA signatures, each with its hash type byte.
                assert 4628 in sizes and 7857 in sizes, sizes
            else:
                assert_greater_than(forms, 0)
                assert tx.wtxid_hex != tx_full.wtxid_hex
        index = {tx.txid_hex: i for i, tx in enumerate(proved.vtx)}

        self.log.info("A signature the proof covers cannot be given in full as well")
        def restore_full(b):
            b.vtx[index[txids[0]]] = full.vtx[index[txids[0]]]
            rebuild(b)
        assert_equal(self.submit(variant(restore_full)), "bad-sigagg-proof")

        self.log.info("A changed signature outside the proof is refused by the usual check")
        def flip_item(b, txid, size):
            st = b.vtx[index[txid]].wit.vtxinwit[0].scriptWitness.stack
            k = next(k for k, item in enumerate(st) if len(item) == size)
            st[k] = st[k][:100] + bytes([st[k][100] ^ 1]) + st[k][101:]
            rebuild(b)
        for size in (4628, 7857):
            r = self.submit(variant(lambda b: flip_item(b, vault_txid, size)))
            assert r is not None and "script-verify-flag-failed" in r, r

        self.log.info("Nothing of short-form size is taken for a vault signature")
        def short_in_vault(b, size, new_size):
            st = b.vtx[index[vault_txid]].wit.vtxinwit[0].scriptWitness.stack
            k = next(k for k, item in enumerate(st) if len(item) == size)
            st[k] = bytes(new_size - 1) + st[k][-1:]
            rebuild(b)
        assert_equal(self.submit(variant(lambda b: short_in_vault(b, 4628, 1033))), "bad-sigagg-proof")
        assert_equal(self.submit(variant(lambda b: short_in_vault(b, 7857, 777))), "bad-sigagg-proof")

        self.log.info("A block may leave a transaction in full, outside the proof; then its short form is refused")
        mixed_res = node.makeprovedblock(normal, False, [txids[0]])
        mixed = from_hex(CBlock(), mixed_res["block"])
        assert_equal(mixed.vtx[index[txids[0]]].wtxid_hex, full.vtx[index[txids[0]]].wtxid_hex)
        def mixed_variant(change):
            b = from_hex(CBlock(), mixed_res["block"])
            change(b)
            return b
        def short_form_uncovered(b):
            b.vtx[index[txids[0]]] = proved.vtx[index[txids[0]]]
            rebuild(b)
        assert_equal(self.submit(mixed_variant(short_form_uncovered)), "bad-sigagg-proof")
        def flip_kept(b):
            st = b.vtx[index[txids[0]]].wit.vtxinwit[0].scriptWitness.stack
            st[0] = st[0][:100] + bytes([st[0][100] ^ 1]) + st[0][101:]
            rebuild(b)
        r = self.submit(mixed_variant(flip_kept))
        assert r is not None and "script-verify-flag-failed" in r, r

        self.log.info("A proof commitment that covers no signature is refused")
        def empty_commitment(b):
            b.vtx[0].vout.append(CTxOut(0, CScript(bytes([OP_RETURN, 36]) + TAG + hashlib.sha256(b"").digest())))
            b.vtx[0].wit.vtxinwit[0].scriptWitness.stack.append(b"")
            rebuild(b)
        b = from_hex(CBlock(), normal)
        empty_commitment(b)
        assert_equal(self.submit(b), "bad-sigagg-empty")

        self.log.info("The proved block is accepted and reaches the other node")
        assert_equal(self.submit(proved), None)
        assert_equal(node.getbestblockhash(), proved.hash_hex)
        self.sync_blocks()
        assert_equal(peer.getbestblockhash(), proved.hash_hex)
        assert_equal(node.getrawmempool(), [])
        info = node.getblock(proved.hash_hex)
        assert_equal(len(info["tx"]), 1 + len(txids))
        assert_greater_than(res["block_bytes"], res["proved_block_bytes"] - len(proof))

        self.log.info("After a reorg the transactions go back to the mempool with full signatures")
        node.invalidateblock(proved.hash_hex)
        assert_equal(sorted(node.getrawmempool()), sorted(txids))
        for t in txids:
            assert not any(len(w) in (2 * 777, 2 * 1033) for vin in node.getrawtransaction(t, True)["vin"] for w in vin.get("txinwitness", []))
        node.reconsiderblock(proved.hash_hex)
        assert_equal(node.getbestblockhash(), proved.hash_hex)
        assert_equal(node.getrawmempool(), [])

        self.log.info("Coins from the proved block can be spent, in a block proved with the compact settings")
        txid = wallet.sendtoaddress(wallet.getnewaddress(), 1)
        normal = node.generateblock(everyday, [txid], False, called_by_framework=True)["hex"]
        low = node.makeprovedblock(normal)
        compact = node.makeprovedblock(normal, True)
        self.log.info(f"  proved block {low['proved_block_bytes']} bytes (low memory), {compact['proved_block_bytes']} bytes (compact)")
        assert_greater_than(low["proved_block_bytes"], compact["proved_block_bytes"])
        block = from_hex(CBlock(), compact["block"])
        assert_equal(self.submit(block), None)
        assert_equal(node.getbestblockhash(), block.hash_hex)
        self.sync_blocks()

        self.log.info("A block that proves some transactions and leaves one in full is accepted")
        pair = [wallet.sendtoaddress(wallet.getnewaddress(), 1) for _ in range(2)]
        normal = node.generateblock(everyday, pair, False, called_by_framework=True)["hex"]
        block = from_hex(CBlock(), node.makeprovedblock(normal, False, [pair[1]])["block"])
        assert_equal(self.submit(block), None)
        assert_equal(node.getbestblockhash(), block.hash_hex)
        self.sync_blocks()
        self.generate(node, 2)
        self.restart_node(1, extra_args=self.extra_args[1] + ["-reindex"])
        self.connect_nodes(0, 1)
        self.sync_blocks()


if __name__ == "__main__":
    SigAggProvedBlockTest(__file__).main()
