#!/usr/bin/env python3
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Test that the wallet pays with as few coins as possible."""

from test_framework.messages import tx_from_hex
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import assert_equal, assert_greater_than

AMOUNTS = [1] * 12 + [2] * 6 + [5, 5, 8]


class WalletFewestInputsTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 1
        self.setup_clean_chain = True
        # A high rate for later consolidation makes the older rule want to
        # spend many coins now. It must not matter here.
        self.extra_args = [["-consolidatefeerate=0.01"]]

    def skip_test_if_missing_module(self):
        self.skip_if_no_wallet()

    def inputs(self, wallet, amount, **options):
        """Values of the coins the wallet takes for a payment that is not sent."""
        result = wallet.send(outputs={self.destination: amount}, options={"add_to_wallet": False, **options})
        tx = tx_from_hex(result["hex"])
        return sorted((int(wallet.gettransaction(f"{txin.prevout.hash:064x}")["details"][0]["amount"]) for txin in tx.vin), reverse=True)

    def run_test(self):
        node = self.nodes[0]
        miner = node.get_wallet_rpc(self.default_wallet_name)
        self.destination = miner.getnewaddress()
        self.generatetoaddress(node, 110, self.destination)
        node.createwallet("user")
        user = node.get_wallet_rpc("user")
        for amount in AMOUNTS:
            miner.sendtoaddress(user.getnewaddress(), amount)
        self.generatetoaddress(node, 6, self.destination)

        self.log.info("One coin when one is enough, otherwise the smallest number that covers it")
        for amount, count in [(0.5, 1), (4, 1), (7, 1), (9, 2), (12.5, 2), (17, 3), (19, 4), (23, 6), (29, 9)]:
            for _ in range(3):  # parts of the choice are random
                values = self.inputs(user, amount)
                assert_greater_than(sum(values), amount)
                assert_equal((amount, len(values)), (amount, count))

        self.log.info("Coins picked by hand are kept")
        ones = [u for u in user.listunspent() if u["amount"] == 1][:3]
        picked = [{"txid": u["txid"], "vout": u["vout"]} for u in ones]
        assert_equal(self.inputs(user, 2.5, inputs=picked, add_inputs=False), [1, 1, 1])
        assert_equal(self.inputs(user, 9, inputs=picked, add_inputs=True), [8, 1, 1, 1])

        self.log.info("The fee can come out of the amount")
        values = self.inputs(user, 8, subtract_fee_from_outputs=[0])
        assert_equal(values, [8])

        self.log.info("-fewestinputs=0 gives the older rule back, which here takes more coins")
        self.restart_node(0, extra_args=["-consolidatefeerate=0.01", "-fewestinputs=0"])
        node.loadwallet("user")
        user = node.get_wallet_rpc("user")
        assert_greater_than(max(len(self.inputs(user, 7)) for _ in range(5)), 1)


if __name__ == '__main__':
    WalletFewestInputsTest(__file__).main()
