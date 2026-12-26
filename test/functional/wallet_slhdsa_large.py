#!/usr/bin/env python3
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Test SLH-DSA-192s and SLH-DSA-256s addresses in the wallet.

Their signatures (16,224 and 29,792 bytes) are over the general limit on
script elements, which is raised for them in bech32pq addresses only.
"""

from decimal import Decimal

from test_framework.descriptors import descsum_create
from test_framework.messages import COIN, tx_from_hex
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import (
    assert_equal,
    assert_greater_than,
    assert_raises_rpc_error,
)
from test_framework.wallet_util import generate_keypair

SIGNATURE_SIZE = {"slh-dsa-192s": 16224, "slh-dsa-256s": 29792}
PREFIX = {"slh-dsa-192s": "0d", "slh-dsa-256s": "0e"}
FEE_RATE = 20


class WalletSLHDSALargeTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 1
        self.setup_clean_chain = True
        self.extra_args = [["-keypool=2"]]

    def skip_test_if_missing_module(self):
        self.skip_if_no_wallet()

    def run_test(self):
        node = self.nodes[0]
        miner = node.get_wallet_rpc(self.default_wallet_name)
        mining_address = miner.getnewaddress()
        self.generatetoaddress(node, 110, mining_address)
        node.createwallet("user")
        user = node.get_wallet_rpc("user")
        early_backup = node.datadir_path / "early.bak"
        user.backupwallet(str(early_backup))

        self.log.info("Only bech32pq addresses can have these keys")
        for scheme in SIGNATURE_SIZE:
            for old_type in ("legacy", "p2sh-segwit", "bech32"):
                assert_raises_rpc_error(None, "can only be used with bech32pq addresses", user.getnewaddress, "", old_type, scheme)
                assert_raises_rpc_error(None, "can only be used with bech32pq addresses", user.getrawchangeaddress, old_type, scheme)

        self.log.info("Receive and spend with each of them; the fee is for the real size")
        for scheme, size in SIGNATURE_SIZE.items():
            address = user.getnewaddress("", "bech32pq", scheme)
            assert user.getaddressinfo(address)["desc"].startswith(f"wsh512(pk({PREFIX[scheme]}")
            miner.sendtoaddress(address, 10)
            self.generatetoaddress(node, 1, mining_address)
            coin = user.listunspent(1, 9999999, [address])[0]
            result = user.send(outputs={mining_address: 4}, fee_rate=FEE_RATE,
                               options={"inputs": [{"txid": coin["txid"], "vout": coin["vout"]}], "add_inputs": False})
            details = user.gettransaction(result["txid"])
            tx = tx_from_hex(details["hex"])
            assert_equal(len(tx.wit.vtxinwit[0].scriptWitness.stack[0]), size + 1)
            vsize = node.getmempoolentry(result["txid"])["vsize"]
            fee = int(-details["fee"] * COIN)
            assert_greater_than(fee + 1, vsize * FEE_RATE)
            assert_greater_than(vsize * FEE_RATE * 101 // 100 + 1, fee)

            self.log.info(f"  {scheme}: a damaged signature is refused")
            damaged = tx_from_hex(details["hex"])
            sig = bytearray(damaged.wit.vtxinwit[0].scriptWitness.stack[0])
            sig[-100] ^= 1
            damaged.wit.vtxinwit[0].scriptWitness.stack[0] = bytes(sig)
            block = self.generateblock(node, mining_address, [details["hex"]])
            assert_equal(user.gettransaction(result["txid"])["confirmations"], 1)
            node.invalidateblock(block["hash"])
            assert_raises_rpc_error(-25, "script-verify-flag-failed", self.generateblock, node, mining_address, [damaged.serialize().hex()], sync_fun=self.no_op)
            node.reconsiderblock(block["hash"])

        self.log.info("Change can go to such an address")
        change = user.getrawchangeaddress("bech32pq", "slh-dsa-256s")
        assert user.getaddressinfo(change)["desc"].startswith("wsh512(pk(0e")

        self.log.info("They can be the wallet's default")
        node.createwallet("strong")
        strong = node.get_wallet_rpc("strong")
        strong.setpqhdpolicy("slh-dsa-256s", "slh-dsa-192s")
        assert strong.getaddressinfo(strong.getnewaddress("", "bech32pq"))["desc"].startswith("wsh512(pk(0e")
        assert strong.getaddressinfo(strong.getrawchangeaddress("bech32pq"))["desc"].startswith("wsh512(pk(0d")

        self.log.info("Scripts that could never be spent are refused")
        _, public_key = generate_keypair(scheme="slh-dsa-192s")
        for template in ("pkh({})", "wpkh({})", "wsh(pk({}))", "sh(wsh(multi(1,{})))"):
            assert_raises_rpc_error(-5, "can only be used inside wsh512()", node.getdescriptorinfo, template.format(public_key.hex()))
        for old_type in ("legacy", "p2sh-segwit", "bech32"):
            assert_raises_rpc_error(-8, 'can only be used with the address type "bech32pq"', node.createmultisig, 1, [public_key.hex()], old_type)
        multisig = node.createmultisig(1, [public_key.hex()], "bech32pq")
        assert_equal(multisig["address"], node.deriveaddresses(descsum_create(f"wsh512(multi(1,{public_key.hex()}))"))[0])

        self.log.info("A backup from before: ask for one address of the type, then rescan")
        kept = Decimal(user.getbalance())
        extra = user.getnewaddress("", "bech32pq", "slh-dsa-192s")
        miner.sendtoaddress(extra, 1)
        self.generatetoaddress(node, 1, mining_address)
        node.restorewallet("restored", str(early_backup))
        restored = node.get_wallet_rpc("restored")
        assert_greater_than(kept + 1, restored.getbalance())
        for scheme in SIGNATURE_SIZE:
            restored.getnewaddress("", "bech32pq", scheme)
        restored.rescanblockchain()
        assert_equal(restored.getbalance(), kept + 1)


if __name__ == '__main__':
    WalletSLHDSALargeTest(__file__).main()
