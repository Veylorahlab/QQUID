#!/usr/bin/env python3
# Copyright (c) 2026 The QQuid developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Test QQuid's consensus scriptSig rules (-scriptsigrulesheight).

On mainnet and testnet, from genesis, a block is invalid if any input's
scriptSig is not push-only, uses a non-minimal push, or leaves more than one
item on the stack. These rules stop a third party (such as a miner) from
changing a transaction's txid. Regtest enables them with -scriptsigrulesheight.
"""
import copy

from test_framework.blocktools import (
    NORMAL_GBT_REQUEST_PARAMS,
    add_witness_commitment,
    create_block,
)
from test_framework.script import (
    CScript,
    OP_1,
    OP_NOP,
)
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import assert_equal
from test_framework.wallet import (
    MiniWallet,
    MiniWalletMode,
)


class QQuidScriptSigRulesTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 2
        self.setup_clean_chain = True
        # node0 enforces the rules from genesis, node1 uses the regtest default (off).
        self.extra_args = [["-scriptsigrulesheight=0"], []]

    def setup_network(self):
        self.setup_nodes()

    def propose(self, node, tx):
        tmpl = node.getblocktemplate(NORMAL_GBT_REQUEST_PARAMS)
        block = create_block(tmpl=tmpl, txlist=[tx])
        add_witness_commitment(block)
        return node.getblocktemplate(template_request={
            'data': block.serialize().hex(),
            'mode': 'proposal',
            'rules': ['segwit'],
        })

    def run_test(self):
        for node in self.nodes:
            wallet = MiniWallet(node, mode=MiniWalletMode.RAW_OP_TRUE)
            self.generate(wallet, 101, sync_fun=self.no_op)
            base = wallet.create_self_transfer()["tx"]
            base.vin[0].scriptSig = CScript()  # MiniWallet pads raw spends with OP_NOPs
            enforced = node is self.nodes[0]

            self.log.info(f"node{self.nodes.index(node)}: empty scriptSig is valid")
            assert_equal(self.propose(node, base), None)

            cases = [
                ("non-push opcode", CScript([OP_NOP])),
                ("extra stack item", CScript([OP_1])),
                ("non-minimal push", CScript(bytes([0x4c, 0x00]))),
            ]
            for name, script_sig in cases:
                tx = copy.deepcopy(base)
                tx.vin[0].scriptSig = script_sig
                result = self.propose(node, tx)
                self.log.info(f"node{self.nodes.index(node)}: {name}: {result}")
                if enforced:
                    assert result is not None and result.startswith("block-script-verify-flag-failed"), result
                else:
                    assert_equal(result, None)


if __name__ == '__main__':
    QQuidScriptSigRulesTest(__file__).main()
