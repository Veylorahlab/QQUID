#!/usr/bin/env python3
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Test that everyday addresses get a hash-based recovery key by default.

The node runs the wallet rules mainnet has (-pqrecoverykeys among them). Every
new ML-DSA address, for receiving and for change, then accepts an SLH-DSA key
as a second way to spend. The test checks the addresses, that a normal spend
carries only the ML-DSA signature and pays only for that, how an encrypted
wallet behaves, and that a backup of a new wallet finds everything again.
"""

from test_framework.messages import COIN, tx_from_hex
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import (
    assert_equal,
    assert_greater_than,
    assert_raises_rpc_error,
)

ML_DSA_65_SIG = 3309
FEE_RATE = 20
RULES = ["-pqstrongschemes", "-pqaddressesonly", "-pqrecoverykeys", "-addresstype=bech32pq", "-walletdefaultscheme=ml-dsa-65"]


class WalletRecoveryDefaultTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 1
        self.setup_clean_chain = True
        self.extra_args = [RULES + ["-keypool=5"]]

    def skip_test_if_missing_module(self):
        self.skip_if_no_wallet()

    def keys(self, wallet, address):
        """Public keys of a 1-of-2 address."""
        desc = wallet.getaddressinfo(address)["desc"].split("#")[0]
        assert desc.startswith("wsh512(multi(1,"), desc[:40]
        keys = desc[len("wsh512(multi(1,"):-2].split(",")
        assert_equal(len(keys), 2)
        return keys

    def run_test(self):
        node = self.nodes[0]
        miner = node.get_wallet_rpc(self.default_wallet_name)
        mining_address = miner.getnewaddress()
        self.generatetoaddress(node, 120, mining_address)

        node.createwallet("user")
        user = node.get_wallet_rpc("user")
        early_backup = node.datadir_path / "early.bak"
        user.backupwallet(str(early_backup))

        self.log.info("Every new address has an ML-DSA key and an SLH-DSA key of its own")
        everyday = [user.getnewaddress() for _ in range(3)]
        large = user.getnewaddress("", "bech32pq", "ml-dsa-87")
        change = user.getrawchangeaddress()
        seen = set()
        for address, scheme in [(a, "0a") for a in everyday] + [(large, "0b"), (change, "0a")]:
            first, second = self.keys(user, address)
            assert_equal(first[:2], scheme)
            assert_equal(second[:2], "0c")
            assert not seen & {first, second}
            seen |= {first, second}
        # The address is described by its everyday key.
        info = user.getaddressinfo(everyday[0])
        assert_equal(info["pqhd_path"].split("/")[3], "10h")

        self.log.info("getnewrecoveryaddress gives the next everyday address")
        asked = user.getnewrecoveryaddress()
        assert_equal(user.getaddressinfo(asked)["parent_desc"], info["parent_desc"])
        assert asked not in everyday

        self.log.info("SLH-DSA and vault addresses stay as they were, and share no key")
        savings = user.getnewaddress("", "bech32pq", "slh-dsa-128s")
        assert user.getaddressinfo(savings)["desc"].startswith("wsh512(pk(0c")
        vault = user.getaddressinfo(user.getnewvaultaddress())["desc"]
        assert vault.startswith("wsh512(multi(2,0b")
        assert not any(key in vault or key in user.getaddressinfo(savings)["desc"] for key in seen)

        self.log.info("A normal spend has one ML-DSA signature, and the fee is for that size")
        miner.sendtoaddress(everyday[0], 10)
        miner.sendtoaddress(asked, 2)
        miner.sendtoaddress(large, 3)
        self.generatetoaddress(node, 1, mining_address)
        assert_equal(user.getbalance(), 15)
        txid = user.send(outputs={mining_address: 9}, fee_rate=FEE_RATE)["txid"]
        details = user.gettransaction(txid)
        tx = tx_from_hex(details["hex"])
        assert_equal(len(tx.vin), 1)
        stack = tx.wit.vtxinwit[0].scriptWitness.stack
        assert_equal([len(item) for item in stack[:-1]], [0, ML_DSA_65_SIG + 1])
        vsize = node.getmempoolentry(txid)["vsize"]
        fee = int(-details["fee"] * COIN)
        assert_greater_than(fee + 1, vsize * FEE_RATE)
        assert_greater_than(vsize * FEE_RATE * 101 // 100 + 1, fee)
        # Change went to a new address with a recovery key.
        change_out = next(out for out in node.decoderawtransaction(details["hex"])["vout"] if out["scriptPubKey"]["address"] != mining_address)
        change_keys = self.keys(user, change_out["scriptPubKey"]["address"])
        assert_equal([key[:2] for key in change_keys], ["0a", "0c"])
        self.generatetoaddress(node, 1, mining_address)

        self.log.info("The backup made before any address was used finds every coin")
        node.restorewallet("restored", str(early_backup))
        restored = node.get_wallet_rpc("restored")
        restored.rescanblockchain()
        assert_equal(restored.getbalance(), user.getbalance())
        node.unloadwallet("restored")

        self.log.info("An encrypted wallet gives such addresses while locked, and needs the passphrase to spend")
        node.createwallet("locked", passphrase="test")
        locked = node.get_wallet_rpc("locked")
        address = locked.getnewaddress()
        assert_equal([key[:2] for key in self.keys(locked, address)], ["0a", "0c"])
        miner.sendtoaddress(address, 1)
        self.generatetoaddress(node, 1, mining_address)
        assert_equal(locked.getbalance(), 1)
        assert_raises_rpc_error(-13, "passphrase", locked.sendtoaddress, mining_address, 0.5)
        locked.walletpassphrase("test", 60)
        locked.sendtoaddress(mining_address, 0.5)
        self.generatetoaddress(node, 1, mining_address)
        assert_equal(node.getrawmempool(), [])

        self.log.info("A restart keeps the same descriptors")
        before = {d["desc"] for d in user.listdescriptors()["descriptors"]}
        self.restart_node(0)
        node.loadwallet("user")
        user = node.get_wallet_rpc("user")
        assert_equal({d["desc"] for d in user.listdescriptors()["descriptors"]}, before)
        self.keys(user, user.getnewaddress())

        self.log.info("With the default pool size a new wallet looks 20 addresses ahead, and 50 once in use")
        self.restart_node(0, extra_args=RULES + ["-keypool=1000"])
        node.createwallet("full")
        full = node.get_wallet_rpc("full")

        def active_range():
            entry = next(d for d in full.listdescriptors()["descriptors"] if d["active"] and not d["internal"] and d["desc"].startswith("wsh512("))
            return entry["range"][1] + 1
        assert_equal(active_range(), 20)
        full.getnewaddress()
        full.getnewaddress()
        assert_greater_than(active_range(), 49)


if __name__ == '__main__':
    WalletRecoveryDefaultTest(__file__).main()
