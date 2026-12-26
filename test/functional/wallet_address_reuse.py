#!/usr/bin/env python3
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Test the warnings about addresses that were used before."""

from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import assert_equal

PAID = "You have paid address"
RECEIVED = "has already received a payment"
SPENT = "has already been spent from"


class WalletAddressReuseTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 1
        self.setup_clean_chain = True

    def skip_test_if_missing_module(self):
        self.skip_if_no_wallet()

    def check(self, result, *texts):
        warnings = result.get("warnings", [])
        assert_equal(len(warnings), len(texts))
        for text in texts:
            assert any(text in warning for warning in warnings), f"{text!r} not in {warnings}"

    def run_test(self):
        node = self.nodes[0]
        alice = node.get_wallet_rpc(self.default_wallet_name)
        mining_address = alice.getnewaddress()
        self.generatetoaddress(node, 110, mining_address)
        node.createwallet("bob")
        bob = node.get_wallet_rpc("bob")

        self.log.info("A first payment gives no warning, a second one to the same address does")
        address = bob.getnewaddress()
        self.check(alice.getaddressinfo(address))
        self.check(bob.getaddressinfo(address))
        self.check(alice.sendtoaddress(address=address, amount=5, verbose=True))
        node.syncwithvalidationinterfacequeue()  # Bob's wallet sees the payment a moment later.
        self.check(alice.getaddressinfo(address), PAID)
        self.check(bob.getaddressinfo(address), RECEIVED)
        self.check(alice.sendtoaddress(address=address, amount=1, verbose=True), PAID)
        self.check(alice.send(outputs={address: 1}), PAID)
        self.check(alice.send(outputs={address: 1}, options={"psbt": True}), PAID)
        fresh = bob.getnewaddress()
        self.check(alice.sendmany(amounts={address: 1, fresh: 1}, verbose=True), PAID)
        self.generatetoaddress(node, 1, mining_address)

        self.log.info("An own address that was spent from gets the stronger warning")
        self.check(bob.getaddressinfo(address), RECEIVED)
        bob.sendall([alice.getnewaddress()])
        node.syncwithvalidationinterfacequeue()
        self.check(bob.getaddressinfo(address), SPENT)
        # It is still there after the spend confirms and the wallet is loaded again.
        self.generatetoaddress(node, 1, mining_address)
        self.restart_node(0)
        node.loadwallet("bob")
        alice = node.get_wallet_rpc(self.default_wallet_name)
        bob = node.get_wallet_rpc("bob")
        self.check(bob.getaddressinfo(address), SPENT)

        self.log.info("Paying an own address counts as use of it")
        own = alice.getnewaddress()
        self.check(alice.sendtoaddress(address=own, amount=1, verbose=True))
        node.syncwithvalidationinterfacequeue()
        self.check(alice.sendtoaddress(address=own, amount=1, verbose=True), RECEIVED)

        self.log.info("An abandoned payment does not count")
        self.restart_node(0, extra_args=["-blocksonly", "-walletbroadcast=0", "-persistmempool=0"])
        node.loadwallet("bob")
        alice = node.get_wallet_rpc(self.default_wallet_name)
        bob = node.get_wallet_rpc("bob")
        other = bob.getnewaddress()
        txid = alice.sendtoaddress(other, 1)
        self.check(alice.getaddressinfo(other), PAID)
        alice.abandontransaction(txid)
        self.check(alice.getaddressinfo(other))


if __name__ == '__main__':
    WalletAddressReuseTest(__file__).main()
