#!/usr/bin/env python3
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Test the mainnet signature scheme and address rules at node level.

Node 0 runs the rules mainnet has (-pqstrongschemes, -pqaddressesonly).
Node 1 runs plain regtest, where every scheme is accepted, and stands in for
software that does not follow the rules.

Scheme rule: a payment signed with a Falcon-512, Falcon-1024 or ML-DSA-44 key
is refused by node 0, in the mempool and in a block. Payments signed with
ML-DSA-65, ML-DSA-87 and SLH-DSA keys are accepted.

Address rule: the wallet of node 0 issues bech32pq addresses only and sends
change to bech32pq.
"""

from decimal import Decimal

from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import (
    assert_equal,
    assert_raises_rpc_error,
)

REFUSED = ["falcon-512", "falcon-1024", "ml-dsa-44"]
ACCEPTED = ["ml-dsa-65", "ml-dsa-87", "slh-dsa-128s", "slh-dsa-192s", "slh-dsa-256s"]


class PQMainnetRulesTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 2
        self.setup_clean_chain = True
        self.extra_args = [
            ["-pqstrongschemes", "-pqaddressesonly", "-addresstype=bech32pq", "-walletdefaultscheme=ml-dsa-65", "-keypool=3"],
            ["-addresstype=bech32pq", "-keypool=3"],
        ]

    def skip_test_if_missing_module(self):
        self.skip_if_no_wallet()

    def run_test(self):
        strict, loose = self.nodes
        strict_wallet = strict.get_wallet_rpc(self.default_wallet_name)
        loose_wallet = loose.get_wallet_rpc(self.default_wallet_name)

        self.log.info("The strict wallet issues bech32pq addresses only")
        default_address = strict_wallet.getnewaddress()
        assert_equal(strict_wallet.getaddressinfo(default_address)["witness_version"], 1)
        for old_type in ("legacy", "p2sh-segwit", "bech32"):
            assert_raises_rpc_error(None, "addresses are not available on this network", strict_wallet.getnewaddress, "", old_type)
            assert_raises_rpc_error(None, "addresses are not available on this network", strict_wallet.getrawchangeaddress, old_type)

        self.log.info("The strict wallet does not take a refused scheme as its policy")
        for scheme in REFUSED:
            assert_raises_rpc_error(None, "not allowed", strict_wallet.setpqhdpolicy, scheme, scheme)
            assert_raises_rpc_error(None, "", strict_wallet.getnewaddress, "", "bech32pq", scheme)

        self.log.info("Mine coins to the strict wallet (ML-DSA-65 coinbases) and share the chain")
        self.generatetoaddress(strict, 110, default_address)
        assert_equal(loose.getblockcount(), 110)

        self.log.info("Fund one address of every scheme in the loose wallet")
        addresses = {}
        for scheme in REFUSED + ACCEPTED:
            addresses[scheme] = loose_wallet.getnewaddress("", "bech32pq", scheme)
            strict_wallet.sendtoaddress(addresses[scheme], 5)
        self.generatetoaddress(strict, 1, default_address)
        assert_equal(loose_wallet.getbalance(), 5 * len(REFUSED + ACCEPTED))

        self.log.info("Change of the strict wallet went to bech32pq addresses")
        for utxo in strict_wallet.listunspent():
            assert_equal(strict_wallet.getaddressinfo(utxo["address"])["witness_version"], 1)

        self.log.info("Spends of the accepted schemes are valid on the strict node")
        utxos = {u["address"]: u for u in loose_wallet.listunspent()}

        def signed_spend(scheme):
            utxo = utxos[addresses[scheme]]
            raw = loose.createrawtransaction([{"txid": utxo["txid"], "vout": utxo["vout"]}], [{default_address: Decimal("4.99")}])
            signed = loose_wallet.signrawtransactionwithwallet(raw)
            assert signed["complete"]
            return signed["hex"]

        for scheme in ACCEPTED:
            tx = signed_spend(scheme)
            assert_equal(strict.testmempoolaccept([tx])[0]["allowed"], True)
            strict.sendrawtransaction(tx)
        self.sync_mempools()
        self.generatetoaddress(strict, 1, default_address)
        assert_equal(strict.getrawmempool(), [])

        self.log.info("Spends of the refused schemes are valid for the loose node and refused by the strict node")
        refused_txs = []
        for scheme in REFUSED:
            tx = signed_spend(scheme)
            assert_equal(loose.testmempoolaccept([tx])[0]["allowed"], True)
            result = strict.testmempoolaccept([tx])[0]
            assert_equal(result["allowed"], False)
            assert "Public key type is invalid" in result["reject-reason"], result
            assert_raises_rpc_error(-26, "", strict.sendrawtransaction, tx)
            refused_txs.append(tx)

        self.log.info("A block with such a spend is refused by the strict node")
        height = strict.getblockcount()
        tip = strict.getbestblockhash()
        self.disconnect_nodes(0, 1)
        for tx in refused_txs:
            loose.sendrawtransaction(tx)
        bad_block = self.generatetoaddress(loose, 1, addresses["ml-dsa-87"], sync_fun=self.no_op)[0]
        assert_equal(len(loose.getblock(bad_block)["tx"]), 1 + len(refused_txs))
        result = strict.submitblock(loose.getblock(bad_block, 0))
        assert "script-verify-flag-failed" in result, result
        assert_equal(strict.getblockcount(), height)
        assert_equal(strict.getbestblockhash(), tip)


if __name__ == '__main__':
    PQMainnetRulesTest(__file__).main()
