#!/usr/bin/env python3
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Test spending with the hash-based recovery keys (-spendwithrecoverykeys).

This is what owners do if ML-DSA is ever weakened or switched off: the wallet
signs for its everyday addresses with their SLH-DSA key, pays the fee for that
larger signature, and gives out SLH-DSA addresses.
"""

from test_framework.messages import COIN, tx_from_hex
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import (
    assert_equal,
    assert_greater_than,
)

SLH_DSA_128S_SIG = 7856
ML_DSA_65_SIG = 3309
ML_DSA_87_SIG = 4627
FEE_RATE = 20
RULES = ["-pqstrongschemes", "-pqaddressesonly", "-addresstype=bech32pq", "-walletdefaultscheme=ml-dsa-65", "-keypool=5"]
RECOVERY_KEYS = RULES + ["-pqrecoverykeys"]


class WalletRecoverySpendTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 1
        self.setup_clean_chain = True
        self.rpc_timeout = 120  # SLH-DSA signing takes about a second per coin
        self.extra_args = [RULES]

    def skip_test_if_missing_module(self):
        self.skip_if_no_wallet()

    def signatures(self, tx_hex):
        """Lengths of the signatures of each input, without the sighash byte."""
        tx = tx_from_hex(tx_hex)
        return [[len(item) - 1 for item in wit.scriptWitness.stack[:-1] if item] for wit in tx.wit.vtxinwit]

    def check_fee(self, wallet, txid):
        vsize = self.nodes[0].getmempoolentry(txid)["vsize"]
        fee = int(-wallet.gettransaction(txid)["fee"] * COIN)
        assert_greater_than(fee + 1, vsize * FEE_RATE)
        assert_greater_than(vsize * FEE_RATE * 101 // 100 + 1, fee)

    def confirm(self):
        self.generatetoaddress(self.nodes[0], 1, self.mining_address)
        assert_equal(self.nodes[0].getrawmempool(), [])

    def run_test(self):
        node = self.nodes[0]
        miner = node.get_wallet_rpc(self.default_wallet_name)
        self.mining_address = miner.getnewaddress()
        self.generatetoaddress(node, 120, self.mining_address)

        self.log.info("Fund a wallet without recovery keys, one with them, and an encrypted one")
        node.createwallet("old")
        old_address = node.get_wallet_rpc("old").getnewaddress()
        self.restart_node(0, extra_args=RECOVERY_KEYS)
        miner = node.get_wallet_rpc(self.default_wallet_name)
        node.createwallet("user")
        node.createwallet("locked", passphrase="test")
        user = node.get_wallet_rpc("user")
        everyday = [user.getnewaddress() for _ in range(3)]
        large = user.getnewaddress("", "bech32pq", "ml-dsa-87")
        vault = user.getnewvaultaddress()
        locked_address = node.get_wallet_rpc("locked").getnewaddress()
        for address in everyday + [large, vault, locked_address, old_address]:
            miner.sendtoaddress(address, 10)
        self.confirm()

        self.log.info("Off by default")
        assert_equal(user.getwalletinfo()["spend_with_recovery_keys"], False)
        result = user.send(outputs={self.mining_address: 9}, options={"add_to_wallet": False, "inputs": [self.coin(user, everyday[0])]})
        assert_equal(self.signatures(result["hex"]), [[ML_DSA_65_SIG]])

        self.log.info("With the option, new addresses and change are SLH-DSA addresses")
        self.restart_node(0, extra_args=RECOVERY_KEYS + ["-spendwithrecoverykeys"])
        for name in ["user", "locked", "old"]:
            node.loadwallet(name)
        miner = node.get_wallet_rpc(self.default_wallet_name)
        user = node.get_wallet_rpc("user")
        assert_equal(user.getwalletinfo()["spend_with_recovery_keys"], True)
        savings = user.getnewaddress()
        assert user.getaddressinfo(savings)["desc"].startswith("wsh512(pk(0c")
        # Another type can still be asked for by name.
        assert user.getaddressinfo(user.getnewaddress("", "bech32pq", "ml-dsa-65"))["desc"].startswith("wsh512(multi(1,0a")

        self.log.info("An everyday coin is spent with the recovery key only, for the right fee")
        txid = user.send(outputs={self.mining_address: 9}, fee_rate=FEE_RATE, options={"inputs": [self.coin(user, everyday[0])]})["txid"]
        tx_hex = user.gettransaction(txid)["hex"]
        assert_equal(self.signatures(tx_hex), [[SLH_DSA_128S_SIG]])
        self.check_fee(user, txid)
        change = next(out["scriptPubKey"]["address"] for out in node.decoderawtransaction(tx_hex)["vout"] if out["scriptPubKey"]["address"] != self.mining_address)
        assert user.getaddressinfo(change)["desc"].startswith("wsh512(pk(0c")

        self.log.info("The other ways to pay do the same")
        txid = user.sendtoaddress(address=self.mining_address, amount=9.5, fee_rate=FEE_RATE)
        sizes = self.signatures(user.gettransaction(txid)["hex"])
        assert_equal(len(sizes), 1)
        assert SLH_DSA_128S_SIG in sizes[0]
        self.check_fee(user, txid)
        bumped = user.bumpfee(txid, fee_rate=FEE_RATE * 2)["txid"]
        assert all(SLH_DSA_128S_SIG in sizes for sizes in self.signatures(user.gettransaction(bumped)["hex"]))
        self.confirm()
        raw = node.createrawtransaction([self.coin(user, large)], {self.mining_address: 9.99})
        signed = user.signrawtransactionwithwallet(raw)
        assert_equal(signed["complete"], True)
        assert_equal(self.signatures(signed["hex"]), [[SLH_DSA_128S_SIG]])
        psbt = user.walletcreatefundedpsbt([self.coin(user, large)], {self.mining_address: 9}, 0, {"add_inputs": False})["psbt"]
        processed = user.walletprocesspsbt(psbt)
        assert_equal(processed["complete"], True)
        assert_equal(self.signatures(processed["hex"]), [[SLH_DSA_128S_SIG]])

        self.log.info("Everything can be moved to one SLH-DSA address")
        txid = user.sendall([savings], fee_rate=FEE_RATE)["txid"]
        sizes = self.signatures(user.gettransaction(txid)["hex"])
        # Every input has a hash-based signature. Only the vault, which needs
        # both keys, still has a lattice signature beside it.
        assert all(SLH_DSA_128S_SIG in item for item in sizes)
        assert_equal([item for item in sizes if len(item) > 1], [[ML_DSA_87_SIG, SLH_DSA_128S_SIG]])
        self.check_fee(user, txid)
        self.confirm()
        coins = user.listunspent()
        assert_equal([coin["address"] for coin in coins], [savings])

        self.log.info("An encrypted wallet works the same once unlocked")
        locked = node.get_wallet_rpc("locked")
        locked.walletpassphrase("test", 100)
        txid = locked.sendall([self.mining_address], fee_rate=FEE_RATE)["txid"]
        assert_equal(self.signatures(locked.gettransaction(txid)["hex"]), [[SLH_DSA_128S_SIG]])

        self.log.info("Coins at an address without a recovery key are signed for as before")
        old = node.get_wallet_rpc("old")
        txid = old.sendall([self.mining_address], fee_rate=FEE_RATE)["txid"]
        assert_equal(self.signatures(old.gettransaction(txid)["hex"]), [[ML_DSA_65_SIG]])
        self.check_fee(old, txid)
        self.confirm()

        self.log.info("Without the option the wallet goes back to its normal addresses")
        self.restart_node(0, extra_args=RECOVERY_KEYS)
        node.loadwallet("user")
        user = node.get_wallet_rpc("user")
        assert user.getaddressinfo(user.getnewaddress())["desc"].startswith("wsh512(multi(1,0a")

    def coin(self, wallet, address):
        utxo = wallet.listunspent(addresses=[address])[0]
        return {"txid": utxo["txid"], "vout": utxo["vout"]}


if __name__ == '__main__':
    WalletRecoverySpendTest(__file__).main()
