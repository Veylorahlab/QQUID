#!/usr/bin/env python3
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Test Quidpay's consensus scriptSig rules (-scriptsigrulesheight).

On mainnet and testnet, from genesis, a block is invalid if any input's
scriptSig is not push-only, uses a non-minimal push, or leaves more than one
item on the stack. The mempool applies the same rules, even with
-acceptnonstdtxn. They stop the common ways a third party (such as a miner)
could change a transaction's txid. Regtest enables them with
-scriptsigrulesheight.
"""
import copy

from test_framework.blocktools import (
    NORMAL_GBT_REQUEST_PARAMS,
    add_witness_commitment,
    create_block,
)
from test_framework.messages import CTxOut
from test_framework.script import (
    CScript,
    OP_1,
    OP_NOP,
    OP_RETURN,
)
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import (
    assert_equal,
    assert_raises_rpc_error,
)
from test_framework.wallet import (
    MiniWallet,
    MiniWalletMode,
)


ACTIVATION = 115


class QuidpayScriptSigRulesTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 3
        self.setup_clean_chain = True
        # node0 enforces the rules from genesis, node1 uses the regtest default (off).
        # node0 also relays non-standard transactions, so only the scriptSig
        # rules can reject them from its mempool.
        # node2 turns the rules on at height ACTIVATION, to test the mempool
        # at activation.
        self.extra_args = [
            ["-scriptsigrulesheight=0", "-acceptnonstdtxn=1"],
            [],
            [f"-scriptsigrulesheight={ACTIVATION}", "-acceptnonstdtxn=1"],
        ]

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
        for node in self.nodes[:2]:
            wallet = MiniWallet(node, mode=MiniWalletMode.RAW_OP_TRUE)
            self.generate(wallet, 110, sync_fun=self.no_op)
            base = wallet.create_self_transfer()["tx"]
            base.vin[0].scriptSig = CScript()  # MiniWallet pads raw spends with OP_NOPs
            # Pad with an output instead, so the mempool's minimum size check passes.
            base.vout.append(CTxOut(0, CScript([OP_RETURN, b"\x00" * 40])))
            enforced = node is self.nodes[0]

            self.log.info(f"node{self.nodes.index(node)}: empty scriptSig is valid")
            assert_equal(self.propose(node, base), None)

            cases = [
                ("non-push opcode", CScript([OP_NOP]), "Only push operators allowed in signatures"),
                ("extra stack item", CScript([OP_1]), "Stack size must be exactly one after execution"),
                ("non-minimal push", CScript(bytes([0x4c, 0x00])), "Data push larger than necessary"),
            ]
            for name, script_sig, reason in cases:
                tx = copy.deepcopy(base)
                tx.vin[0].scriptSig = script_sig
                result = self.propose(node, tx)
                self.log.info(f"node{self.nodes.index(node)}: {name}: {result}")
                if enforced:
                    assert result is not None and result.startswith("block-script-verify-flag-failed"), result
                    assert reason in result, result
                    # The mempool must reject it too, both alone and in a package.
                    single = node.testmempoolaccept([tx.serialize().hex()])[0]
                    assert_equal(single["allowed"], False)
                    assert "mempool-script-verify-flag-failed" in single["reject-reason"], single
                    other = wallet.create_self_transfer()["hex"]
                    package = node.testmempoolaccept([tx.serialize().hex(), other])
                    assert not package[0].get("allowed", False), package
                    assert_raises_rpc_error(-26, None, node.sendrawtransaction, tx.serialize().hex())
                else:
                    assert_equal(result, None)

        self.test_mempool_at_activation()

    def test_mempool_at_activation(self):
        node = self.nodes[2]
        wallet = MiniWallet(node, mode=MiniWalletMode.RAW_OP_TRUE)
        self.generate(wallet, ACTIVATION - 2, sync_fun=self.no_op)
        assert_equal(node.getblockcount(), ACTIVATION - 2)

        self.log.info("node2: a non-push scriptSig is accepted before activation")
        tx = wallet.create_self_transfer()["tx"]
        tx.vin[0].scriptSig = CScript([OP_NOP])
        tx.vout.append(CTxOut(0, CScript([OP_RETURN, b"\x00" * 40])))
        txid = node.sendrawtransaction(tx.serialize().hex())
        assert txid in node.getrawmempool()

        self.log.info("node2: it leaves the mempool when the next block activates the rules")
        self.generateblock(node, "raw(51)", [], sync_fun=self.no_op)
        assert_equal(node.getblockcount(), ACTIVATION - 1)
        assert txid not in node.getrawmempool()
        # Block templates no longer include it.
        tmpl = node.getblocktemplate(NORMAL_GBT_REQUEST_PARAMS)
        assert txid not in [t["txid"] for t in tmpl["transactions"]]
        self.generate(node, 1, sync_fun=self.no_op)


if __name__ == '__main__':
    QuidpayScriptSigRulesTest(__file__).main()
