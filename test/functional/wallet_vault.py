#!/usr/bin/env python3
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Test a "both must sign" vault address.

A vault address is a bech32pq address whose script needs two signatures over
the same transaction: one with an ML-DSA-87 key (lattice-based) and one with
an SLH-DSA key (hash-based). Coins there stay protected if either family of
schemes is broken, as long as the other holds.

The test gets the address from getnewvaultaddress, receives to it, spends
from it with the mainnet scheme rule switched on, and checks that the spend
carries both signatures and is refused when either one is missing or damaged.
"""

from decimal import Decimal

from test_framework.messages import tx_from_hex
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import (
    assert_equal,
    assert_greater_than,
    assert_raises_rpc_error,
)

ML_DSA_87 = 11
SLH_DSA_128S = 12
ML_DSA_87_SIG = 4627
SLH_DSA_128S_SIG = 7856


class WalletVaultTest(BitcoinTestFramework):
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

        self.log.info("getnewvaultaddress gives an address of the expected two-key script")
        desc = next(d["desc"] for d in wallet.listdescriptors()["descriptors"] if d["active"] and d["desc"].startswith("wsh512(") and not d["internal"])
        seed = desc[len("wsh512(pk(pqhd("):].split(")")[0]
        coin = desc.split("/")[2]
        vault = f"wsh512(multi(2,pqhd({seed})/10007h/{coin}/{ML_DSA_87}h/0h/0h/*h,pqhd({seed})/10007h/{coin}/{SLH_DSA_128S}h/0h/0h/*h))"
        vault = node.getdescriptorinfo(vault)["descriptor"]
        assert vault not in [d["desc"] for d in wallet.listdescriptors()["descriptors"]]
        vault_address = wallet.getnewvaultaddress("savings")
        assert vault in [d["desc"] for d in wallet.listdescriptors()["descriptors"]]
        assert_equal(vault_address, wallet.deriveaddresses(vault, [0, 0])[0])
        info = wallet.getaddressinfo(vault_address)
        assert_equal(info["ismine"], True)
        assert_equal(info["witness_version"], 1)
        assert_equal(info["labels"], ["savings"])
        # An everyday address is a different, one-key script.
        assert everyday != vault_address

        self.log.info("Receive to the vault")
        wallet.sendtoaddress(vault_address, 10)
        self.generatetoaddress(node, 1, everyday)
        utxo = next(u for u in wallet.listunspent() if u["address"] == vault_address)
        assert_equal(utxo["amount"], 10)
        assert_equal(utxo["spendable"], True)

        self.log.info("Spend from the vault: the wallet makes both signatures")
        raw = node.createrawtransaction([{"txid": utxo["txid"], "vout": utxo["vout"]}], [{everyday: Decimal("9.99")}])
        signed = wallet.signrawtransactionwithwallet(raw)
        assert_equal(signed["complete"], True)
        tx = tx_from_hex(signed["hex"])
        stack = tx.wit.vtxinwit[0].scriptWitness.stack
        # Empty item, two signatures (each with a one-byte hash type), the script.
        assert_equal(len(stack), 4)
        assert_equal(stack[0], b"")
        assert_equal(len(stack[1]), ML_DSA_87_SIG + 1)
        assert_equal(len(stack[2]), SLH_DSA_128S_SIG + 1)
        assert_equal(node.testmempoolaccept([signed["hex"]])[0]["allowed"], True)

        self.log.info("A spend with a signature missing or damaged is refused")
        for index in (1, 2):
            missing = tx_from_hex(signed["hex"])
            missing.wit.vtxinwit[0].scriptWitness.stack[index] = b""
            assert_equal(node.testmempoolaccept([missing.serialize().hex()])[0]["allowed"], False)

            damaged = tx_from_hex(signed["hex"])
            sig = bytearray(damaged.wit.vtxinwit[0].scriptWitness.stack[index])
            sig[100] ^= 1
            damaged.wit.vtxinwit[0].scriptWitness.stack[index] = bytes(sig)
            assert_equal(node.testmempoolaccept([damaged.serialize().hex()])[0]["allowed"], False)

        # One key's signature in both places does not satisfy the script.
        doubled = tx_from_hex(signed["hex"])
        doubled.wit.vtxinwit[0].scriptWitness.stack[2] = doubled.wit.vtxinwit[0].scriptWitness.stack[1]
        assert_equal(node.testmempoolaccept([doubled.serialize().hex()])[0]["allowed"], False)

        self.log.info("The real spend confirms, and the wallet can also spend the vault with a normal send")
        node.sendrawtransaction(signed["hex"])
        self.generatetoaddress(node, 1, everyday)
        assert_equal(node.getrawmempool(), [])

        second = wallet.getnewvaultaddress()
        assert_equal(second, wallet.deriveaddresses(vault, [1, 1])[0])
        wallet.sendtoaddress(second, 5)
        self.generatetoaddress(node, 1, everyday)
        utxo = next(u for u in wallet.listunspent() if u["address"] == second)
        txid = wallet.send(outputs=[{everyday: 4}], inputs=[{"txid": utxo["txid"], "vout": utxo["vout"]}], add_inputs=False)["txid"]
        vsize = wallet.gettransaction(txid=txid, verbose=True)["decoded"]["vsize"]
        # Both signatures are paid for: far larger than a one-signature spend.
        assert_greater_than(vsize, (ML_DSA_87_SIG + SLH_DSA_128S_SIG) // 4)
        self.generatetoaddress(node, 1, everyday)
        assert_equal(node.getrawmempool(), [])


        self.log.info("Vault addresses survive a restart, and a locked wallet does not issue them")
        third = wallet.getnewvaultaddress()
        self.restart_node(0)
        wallet = node.get_wallet_rpc(self.default_wallet_name)
        assert_equal(wallet.getaddressinfo(third)["ismine"], True)
        assert_equal(wallet.getnewvaultaddress(), wallet.deriveaddresses(vault, [3, 3])[0])
        # Encrypting gives the wallet a new seed, as for every other address
        # type. Vault addresses made before stay in the wallet.
        wallet.encryptwallet("pass")
        assert_raises_rpc_error(-13, "Please enter the wallet passphrase", wallet.getnewvaultaddress)
        wallet.walletpassphrase("pass", 60)
        after = wallet.getnewvaultaddress()
        assert after not in wallet.deriveaddresses(vault, [0, 10])
        info = wallet.getaddressinfo(after)
        assert_equal(info["ismine"], True)
        assert_equal(info["witness_version"], 1)
        # An ML-DSA-87 key (scheme byte 0b) and an SLH-DSA key (scheme byte 0c).
        assert info["desc"].startswith("wsh512(multi(2,0b") and ",0c" in info["desc"], info["desc"][:60]
        assert_equal(wallet.getaddressinfo(third)["ismine"], True)


if __name__ == '__main__':
    WalletVaultTest(__file__).main()
