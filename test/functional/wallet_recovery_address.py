#!/usr/bin/env python3
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Test addresses with a hash-based recovery key.

A recovery address is a bech32pq address whose script accepts either of two
keys: an ML-DSA-65 key for normal use and an SLH-DSA key as a recovery path.
If lattice signatures are ever switched off by a network upgrade, the coins
can still be moved with the SLH-DSA key.

The test gets such an address from getnewrecoveryaddress, receives to it and
spends from it the normal way (one ML-DSA-65 signature). It then shows, with a
script of the same shape and keys made for the test, that the SLH-DSA key
alone can spend, and that a wallet holding neither key cannot.
"""

from decimal import Decimal

from test_framework.descriptors import descsum_create
from test_framework.messages import tx_from_hex
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import (
    assert_equal,
    assert_greater_than,
)
from test_framework.wallet_util import generate_keypair

ML_DSA_65 = 10
SLH_DSA_128S = 12
ML_DSA_65_SIG = 3309
SLH_DSA_128S_SIG = 7856


class WalletRecoveryAddressTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 1
        self.setup_clean_chain = True
        self.extra_args = [["-pqstrongschemes", "-pqaddressesonly", "-addresstype=bech32pq", "-walletdefaultscheme=ml-dsa-65", "-keypool=3"]]

    def skip_test_if_missing_module(self):
        self.skip_if_no_wallet()

    def run_test(self):
        node = self.nodes[0]
        wallet = node.get_wallet_rpc(self.default_wallet_name)
        everyday = wallet.getnewaddress()
        self.generatetoaddress(node, 110, everyday)

        self.log.info("getnewrecoveryaddress gives an address of the expected either-key script")
        desc = next(d["desc"] for d in wallet.listdescriptors()["descriptors"] if d["active"] and d["desc"].startswith("wsh512(") and not d["internal"])
        seed = desc[len("wsh512(pk(pqhd("):].split(")")[0]
        coin = desc.split("/")[2]
        expected = f"wsh512(multi(1,pqhd({seed})/10007h/{coin}/{ML_DSA_65}h/{ML_DSA_65}h/0h/*h,pqhd({seed})/10007h/{coin}/{SLH_DSA_128S}h/{ML_DSA_65}h/0h/*h))"
        expected = node.getdescriptorinfo(expected)["descriptor"]
        address = wallet.getnewrecoveryaddress("with recovery")
        assert expected in [d["desc"] for d in wallet.listdescriptors()["descriptors"]]
        assert_equal(address, wallet.deriveaddresses(expected, [0, 0])[0])
        info = wallet.getaddressinfo(address)
        assert_equal(info["ismine"], True)
        assert_equal(info["witness_version"], 1)
        assert_equal(info["labels"], ["with recovery"])
        # An ML-DSA-65 key (scheme byte 0a) and an SLH-DSA key (scheme byte 0c).
        assert info["desc"].startswith("wsh512(multi(1,0a") and ",0c" in info["desc"], info["desc"][:60]
        # Not the vault script, and not an everyday address.
        vault_address = wallet.getnewvaultaddress()
        assert address != vault_address
        assert address != everyday
        # The vault and the recovery address share no key. If they did, the
        # wallet could sign a normal spend with the SLH-DSA key instead.
        def keys(addr):
            return set(wallet.getaddressinfo(addr)["desc"].split("#")[0].rstrip(")").split(",")[1:])
        assert_equal(len(keys(address)), 2)
        assert_equal(len(keys(vault_address)), 2)
        assert_equal(keys(address) & keys(vault_address), set())

        self.log.info("A normal spend carries one ML-DSA-65 signature")
        wallet.sendtoaddress(address, 10)
        self.generatetoaddress(node, 1, everyday)
        utxo = next(u for u in wallet.listunspent() if u["address"] == address)
        assert_equal(utxo["spendable"], True)
        txid = wallet.send(outputs=[{everyday: 4}], inputs=[{"txid": utxo["txid"], "vout": utxo["vout"]}], add_inputs=False)["txid"]
        tx = tx_from_hex(wallet.gettransaction(txid)["hex"])
        stack = tx.wit.vtxinwit[0].scriptWitness.stack
        # Empty item, one signature with its hash type byte, the script.
        assert_equal(len(stack), 3)
        assert_equal(stack[0], b"")
        assert_equal(len(stack[1]), ML_DSA_65_SIG + 1)
        self.generatetoaddress(node, 1, everyday)
        assert_equal(node.getrawmempool(), [])

        self.log.info("With a script of the same shape, the SLH-DSA key alone can spend")
        ml_secret, ml_public = generate_keypair(scheme="ml-dsa-65")
        slh_secret, slh_public = generate_keypair(scheme="slh-dsa-128s")
        node.createwallet("recovery")
        recovery = node.get_wallet_rpc("recovery")
        slh_only = descsum_create(f"wsh512(multi(1,{ml_public.hex()},{slh_secret}))")
        result = recovery.importdescriptors([{"desc": slh_only, "timestamp": "now"}])
        assert result[0]["success"], result
        shared = node.deriveaddresses(descsum_create(f"wsh512(multi(1,{ml_public.hex()},{slh_public.hex()}))"))[0]
        assert_equal(recovery.getaddressinfo(shared)["ismine"], True)
        wallet.sendtoaddress(shared, 3)
        self.generatetoaddress(node, 1, everyday)
        utxo = next(u for u in recovery.listunspent() if u["address"] == shared)
        raw = node.createrawtransaction([{"txid": utxo["txid"], "vout": utxo["vout"]}], [{everyday: Decimal("2.99")}])
        signed = recovery.signrawtransactionwithwallet(raw)
        assert_equal(signed["complete"], True)
        stack = tx_from_hex(signed["hex"]).wit.vtxinwit[0].scriptWitness.stack
        assert_equal(len(stack), 3)
        assert_equal(len(stack[1]), SLH_DSA_128S_SIG + 1)
        assert_equal(node.testmempoolaccept([signed["hex"]])[0]["allowed"], True)

        self.log.info("A wallet with neither key cannot sign, and a damaged signature is refused")
        node.createwallet("stranger")
        stranger = node.get_wallet_rpc("stranger")
        assert_equal(stranger.signrawtransactionwithwallet(raw, [{"txid": utxo["txid"], "vout": utxo["vout"], "scriptPubKey": utxo["scriptPubKey"], "amount": utxo["amount"]}])["complete"], False)
        damaged = tx_from_hex(signed["hex"])
        sig = bytearray(damaged.wit.vtxinwit[0].scriptWitness.stack[1])
        sig[100] ^= 1
        damaged.wit.vtxinwit[0].scriptWitness.stack[1] = bytes(sig)
        assert_equal(node.testmempoolaccept([damaged.serialize().hex()])[0]["allowed"], False)

        node.sendrawtransaction(signed["hex"])
        self.generatetoaddress(node, 1, everyday)
        assert_equal(node.getrawmempool(), [])
        assert_greater_than(wallet.getbalance(), 0)


if __name__ == '__main__':
    WalletRecoveryAddressTest(__file__).main()
