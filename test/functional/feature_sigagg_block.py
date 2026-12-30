#!/usr/bin/env python3
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Test the research RPCs for block signature aggregation.

Only runs on a node built with -DWITH_SIGAGG=ON. It mines blocks holding
ML-DSA-65 spends and vault spends (ML-DSA-87 plus SLH-DSA), asks the node to
make one proof for the ML-DSA signatures of each block, and checks that the
proof is accepted for its own block and refused when changed or presented
with another block's claims. SLH-DSA signatures stay outside the proof, and
so does the ML-DSA-87 signature of a vault input: an input is covered
either wholly or not at all.
"""

from decimal import Decimal

from test_framework.test_framework import BitcoinTestFramework, SkipTest
from test_framework.util import assert_equal, assert_greater_than, assert_raises_rpc_error

ML_DSA_65_SIG = 3309
ML_DSA_87_SIG = 4627


def flipped_hex(h):
    """The hex string with the lowest bit of its first byte flipped."""
    return format(int(h[:2], 16) ^ 1, "02x") + h[2:]


class SigAggBlockTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 1
        self.setup_clean_chain = True
        self.extra_args = [["-pqstrongschemes", "-pqaddressesonly", "-addresstype=bech32pq", "-walletdefaultscheme=ml-dsa-65", "-keypool=3", "-rpcservertimeout=600"]]
        self.rpc_timeout = 600

    def skip_test_if_missing_module(self):
        self.skip_if_no_wallet()

    def run_test(self):
        node = self.nodes[0]
        if "unknown command" in node.help("proveblocksignatures"):
            raise SkipTest("node built without -DWITH_SIGAGG=ON")
        wallet = node.get_wallet_rpc(self.default_wallet_name)
        everyday = wallet.getnewaddress()
        self.generatetoaddress(node, 110, everyday)

        self.log.info("A block with only a coinbase has nothing to prove")
        res = node.proveblocksignatures(node.getbestblockhash())
        assert_equal(res["mldsa_signatures"], 0)
        assert "proof_bytes" not in res

        self.log.info("Fill a vault, then mine a block with ML-DSA-65 and vault spends")
        vault = wallet.getnewvaultaddress()
        for _ in range(2):
            wallet.sendtoaddress(vault, 3)
        self.generate(node, 1)
        txids = [wallet.sendtoaddress(wallet.getnewaddress(), 1) for _ in range(3)]
        vault_utxos = [u for u in wallet.listunspent() if u["address"] == vault]
        assert_equal(len(vault_utxos), 2)
        raw = wallet.createrawtransaction([{"txid": u["txid"], "vout": u["vout"]} for u in vault_utxos], [{everyday: Decimal("5.99")}])
        signed = wallet.signrawtransactionwithwallet(raw)
        assert signed["complete"]
        txids.append(node.sendrawtransaction(signed["hex"]))
        block = self.generate(node, 1)[0]
        assert_equal(len(node.getblock(block)["tx"]), 1 + len(txids))

        self.log.info("Prove and check the block's ML-DSA signatures")
        res = node.proveblocksignatures(block, True)
        self.log.info(f"  {res['mldsa_signatures']} ML-DSA signatures ({res['mldsa_signature_bytes']} bytes), "
                      f"{res['other_signatures']} other ({res['other_signature_bytes']} bytes); proof {res['proof_bytes']} bytes, "
                      f"claims {res['claims_bytes']} bytes, {res['prove_seconds']:.2f} s to prove, {res['check_seconds']:.3f} s to check")
        assert_equal(res["valid"], True)
        mldsa65 = sum(len(node.getrawtransaction(t, True, block)["vin"]) for t in txids[:3])
        # Each of the two vault inputs keeps both its signatures in full.
        assert_equal(res["mldsa_signatures"], mldsa65)
        assert_equal(res["mldsa_signature_bytes"], mldsa65 * ML_DSA_65_SIG)
        assert_equal(res["other_signatures"], 4)
        assert_greater_than(res["other_signature_bytes"], 2 * ML_DSA_87_SIG)
        proof, claims = res["proof"], res["claims"]
        assert_equal(node.checksignatureproof(proof, claims), True)

        self.log.info("The stripped block (short forms in place of ML-DSA signatures) checks with the proof")
        self.log.info(f"  block {res['block_bytes']} bytes, stripped {res['stripped_block_bytes']} bytes")
        assert_equal(res["stripped_valid"], True)
        assert_equal(res["block_bytes"] - res["stripped_block_bytes"], mldsa65 * (ML_DSA_65_SIG - 776))
        stripped = res["stripped_block"]
        assert_equal(node.checkstrippedblock(stripped, proof), {"valid": True})
        full = node.getblock(block, 0)
        assert_equal(node.checkstrippedblock(full, proof)["valid"], False)
        assert_equal(node.checkstrippedblock(stripped, flipped_hex(proof))["valid"], False)
        assert_equal(node.checkstrippedblock(stripped)["valid"], False)
        # Change one byte of a short form's commitment: scripts still pass,
        # the proof no longer matches.
        pk_len, w1_len = (1952, 768) if res["claims"][:2] == "41" else (2592, 1024)
        msg_len = int.from_bytes(bytes.fromhex(res["claims"][2 * (1 + pk_len):2 * (1 + pk_len + 4)]), "little")
        w1_start = 1 + pk_len + 4 + msg_len
        w1_hex = res["claims"][2 * w1_start:2 * (w1_start + w1_len)]
        at = stripped.index(w1_hex)
        bad = stripped[:at] + flipped_hex(w1_hex[:2]) + stripped[at + 2:]
        r = node.checkstrippedblock(bad, proof)
        assert_equal((r["valid"], r["reason"]), (False, "proof does not match the block"))
        # Change the key tag after the commitment: the script check fails.
        tag_at = at + len(w1_hex)
        bad = stripped[:tag_at] + flipped_hex(stripped[tag_at:tag_at + 2]) + stripped[tag_at + 2:]
        r = node.checkstrippedblock(bad, proof)
        assert_equal(r["valid"], False)
        assert "script failed" in r["reason"]

        self.log.info("A changed proof or changed claims are refused")
        mid = len(proof) // 2
        flipped = proof[:mid] + format(int(proof[mid:mid + 2], 16) ^ 1, "02x") + proof[mid + 2:]
        assert_equal(node.checksignatureproof(flipped, claims), False)
        cmid = len(claims) - 20
        changed = claims[:cmid] + format(int(claims[cmid:cmid + 2], 16) ^ 1, "02x") + claims[cmid + 2:]
        assert_equal(node.checksignatureproof(proof, changed), False)
        assert_equal(node.checksignatureproof(proof[:-2], claims), False)
        assert_equal(node.checksignatureproof("00", claims), False)

        self.log.info("A proof is refused for another block's claims")
        wallet.sendtoaddress(wallet.getnewaddress(), 1)
        other = self.generate(node, 1)[0]
        res2 = node.proveblocksignatures(other, True)
        assert_equal(res2["valid"], True)
        assert_equal(node.checksignatureproof(proof, res2["claims"]), False)
        assert_equal(node.checksignatureproof(res2["proof"], claims), False)

        self.log.info("Blocks outside the active chain are refused")
        node.invalidateblock(other)
        assert_raises_rpc_error(-5, "Block not in the active chain", node.proveblocksignatures, other)
        node.reconsiderblock(other)


if __name__ == "__main__":
    SigAggBlockTest(__file__).main()
