#!/usr/bin/env python3
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Test choosing the signature scheme per address in the wallet.

The wallet here has ML-DSA-87 as its default. An address can ask for another
scheme, here ML-DSA-65 (smaller) and SLH-DSA (hash-based). The test receives and spends
with each scheme, checks that the fee follows the real size of each kind of
input, spends all three kinds in one transaction, and restores the wallet from
a backup taken after the other schemes were used and from one taken before.
A new wallet already holds the descriptors of all three schemes, so both
backups bring every coin back without any further step.
"""

from decimal import Decimal
import re

from test_framework.messages import COIN
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import (
    assert_equal,
    assert_greater_than,
)

# Scheme argument, and the scheme byte that starts the public key.
SCHEMES = {
    "default": (None, "0b"),          # ML-DSA-87
    "ml-dsa-65": ("ml-dsa-65", "0a"),
    "slh-dsa-128s": ("slh-dsa-128s", "0c"),
}
FEE_RATE = 20  # quidlets per virtual byte


class WalletSchemeChoiceTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 1
        self.setup_clean_chain = True
        # The test framework makes Falcon-512 the wallet default for speed; this
        # test sets ML-DSA-87 and asks for the other schemes by name.
        self.extra_args = [["-keypool=3", "-walletdefaultscheme=ml-dsa-87"]]

    def skip_test_if_missing_module(self):
        self.skip_if_no_wallet()

    def new_address(self, wallet, name):
        scheme = SCHEMES[name][0]
        if scheme is None:
            return wallet.getnewaddress("", "bech32pq")
        return wallet.getnewaddress("", "bech32pq", scheme)

    def key_prefix(self, wallet, address):
        desc = wallet.getaddressinfo(address)["desc"]
        return re.search(r"\(([0-9a-f]{2})[0-9a-f]{60,}", desc).group(1)

    def run_test(self):
        node = self.nodes[0]
        miner = node.get_wallet_rpc(self.default_wallet_name)
        self.generate(node, 120)

        node.createwallet("user")
        user = node.get_wallet_rpc("user")
        self.log.info("A new wallet has receive and change descriptors for all three schemes")
        offered = {"0b": set(), "0a": set(), "0c": set()}
        for entry in user.listdescriptors()["descriptors"]:
            match = re.search(r"/(\d+)h/0h/([01])h/\*h", entry["desc"])
            if entry["desc"].startswith("wsh512(") and match and f"{int(match.group(1)):02x}" in offered:
                offered[f"{int(match.group(1)):02x}"].add(match.group(2))
        assert_equal(offered, {"0b": {"0", "1"}, "0a": {"0", "1"}, "0c": {"0", "1"}})
        early_backup = node.datadir_path / "user-early.bak"
        user.backupwallet(str(early_backup))

        self.log.info("Addresses of each scheme use that scheme's key")
        addresses = {}
        for name, (_, prefix) in SCHEMES.items():
            first = self.new_address(user, name)
            second = self.new_address(user, name)
            kept = self.new_address(user, name)
            assert_equal(len({first, second, kept}), 3)
            for address in (first, second, kept):
                assert address.startswith("rq1")
                assert_equal(self.key_prefix(user, address), prefix)
            addresses[name] = (first, second, kept)
        # A change address can ask for a scheme too.
        change = user.getrawchangeaddress("bech32pq", "ml-dsa-65")
        assert_equal(self.key_prefix(user, change), "0a")
        # The wallet default did not change.
        assert_equal(self.key_prefix(user, user.getnewaddress()), "0b")

        self.log.info("Receive with each scheme")
        for first, second, kept in addresses.values():
            miner.sendtoaddress(first, 10)
            miner.sendtoaddress(second, 7)
            miner.sendtoaddress(kept, 3)  # stays unspent, for the restore checks
        self.generate(node, 1)
        assert_equal(user.getbalance(), 60)
        late_backup = node.datadir_path / "user-late.bak"
        user.backupwallet(str(late_backup))

        def coin(address):
            unspent = user.listunspent(1, 9999999, [address])
            assert_equal(len(unspent), 1)
            return {"txid": unspent[0]["txid"], "vout": unspent[0]["vout"]}

        self.log.info("Spend each scheme on its own; the fee follows the input's real size")
        destination = miner.getnewaddress()
        vsizes = {}
        for name, (first, _, _) in addresses.items():
            txid = user.send(outputs={destination: 4}, fee_rate=FEE_RATE,
                             options={"inputs": [coin(first)], "add_inputs": False})["txid"]
            fee = int(-user.gettransaction(txid)["fee"] * COIN)
            vsize = node.getmempoolentry(txid)["vsize"]
            vsizes[name] = vsize
            self.log.info(f"  {name}: {vsize} vB, fee {fee} quidlets")
            # The wallet sizes the transaction before signing; these schemes
            # have fixed-size signatures, so the estimate is the real size.
            assert_greater_than(fee + 1, vsize * FEE_RATE)
            assert_greater_than(vsize * FEE_RATE * 101 // 100 + 1, fee)
        # ML-DSA-65 is the smallest, SLH-DSA the largest.
        assert_greater_than(vsizes["default"], vsizes["ml-dsa-65"] + 400)
        assert_greater_than(vsizes["slh-dsa-128s"], vsizes["default"])
        self.generate(node, 1)

        self.log.info("Spend all three schemes in one transaction")
        inputs = [coin(second) for _, second, _ in addresses.values()]
        txid = user.send(outputs={destination: 20}, fee_rate=FEE_RATE,
                         options={"inputs": inputs, "add_inputs": False})["txid"]
        mixed = node.getrawtransaction(txid, True)
        assert_equal(len(mixed["vin"]), 3)
        fee = int(-user.gettransaction(txid)["fee"] * COIN)
        assert_greater_than(fee + 1, mixed["vsize"] * FEE_RATE)
        assert_greater_than(mixed["vsize"] * FEE_RATE * 101 // 100 + 1, fee)
        self.generate(node, 1)
        balance = user.getbalance()
        assert_greater_than(balance, Decimal("27.9"))
        assert_greater_than(Decimal("28"), balance)

        self.log.info("A backup made after the schemes were used restores everything")
        node.restorewallet("late", str(late_backup))
        late = node.get_wallet_rpc("late")
        assert_equal(late.getbalance(), balance)
        for first, second, kept in addresses.values():
            for address in (first, second, kept):
                assert late.getaddressinfo(address)["ismine"]
            assert_equal(len(late.listunspent(1, 9999999, [kept])), 1)

        self.log.info("A backup made before any scheme was used restores everything too")
        node.restorewallet("early", str(early_backup))
        early = node.get_wallet_rpc("early")
        # No address is requested and no rescan is asked for.
        assert_equal(early.getbalance(), balance)
        for first, second, kept in addresses.values():
            for address in (first, second, kept):
                assert early.getaddressinfo(address)["ismine"]
            assert_equal(len(early.listunspent(1, 9999999, [kept])), 1)
        # New addresses continue after the ones already used.
        for name in addresses:
            assert self.new_address(early, name) not in addresses[name]
        # And it can spend them.
        early.sendall(recipients=[destination], fee_rate=FEE_RATE)
        self.generate(node, 1)
        assert_equal(early.getbalance(), 0)


if __name__ == '__main__':
    WalletSchemeChoiceTest(__file__).main()
