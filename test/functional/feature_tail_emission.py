#!/usr/bin/env python3
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Check the permanent 0.625 tail emission on a chain with shortened stages.

Regtest uses a 20-block first stage, so the stages end at heights 20, 60 and
140 and the tail starts at height 140 (mainnet: 3,587,500). This mines well
past several later boundaries where the reward used to keep quartering and
checks that every block pays exactly the scheduled subsidy, that the tail
never drops, that the UTXO set total matches, and that a coinbase claiming
one quidlet more than the tail is rejected.
"""

from decimal import Decimal

from test_framework.blocktools import (
    TAIL_EMISSION,
    QUIDPAY_SUBSIDY_INTERVAL,
    _quidpay_subsidy,
    create_block,
    create_coinbase,
)
from test_framework.messages import COIN
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import assert_equal

# 20, 60, 140 are the stage ends; 300, 620 and 1260 are where a fourth, fifth
# and sixth quartering would have happened without the tail.
TAIL_START = 140
MINE_TO = 1300


class TailEmissionTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 1
        self.setup_clean_chain = True

    def run_test(self):
        node = self.nodes[0]
        assert_equal(TAIL_EMISSION, 62_500_000)
        address = node.get_deterministic_priv_key().address

        self.log.info("Mine through all stages and %d blocks of tail", MINE_TO - TAIL_START)
        self.generatetoaddress(node, MINE_TO, address, sync_fun=self.no_op)

        self.log.info("Check every block pays the scheduled subsidy")
        expected_rewards = {}
        total = 0
        for height in range(1, MINE_TO + 1):
            expected = _quidpay_subsidy(height, QUIDPAY_SUBSIDY_INTERVAL)
            total += expected
            if height in (1, 19, 20, 59, 60, 139, 140, 141, 299, 300, 619, 620, 1259, 1260, MINE_TO):
                stats = node.getblockstats(height, ["subsidy", "totalfee"])
                assert_equal(stats["totalfee"], 0)
                assert_equal(stats["subsidy"], expected)
                block = node.getblock(node.getblockhash(height), 2)
                paid = sum(Decimal(str(out["value"])) for out in block["tx"][0]["vout"])
                assert_equal(paid * COIN, expected)
                expected_rewards[height] = expected

        assert_equal(expected_rewards[1], 40 * COIN)
        assert_equal(expected_rewards[20], 10 * COIN)
        assert_equal(expected_rewards[60], 5 * COIN // 2)
        assert_equal(expected_rewards[139], 5 * COIN // 2)
        for height in (140, 141, 299, 300, 619, 620, 1259, 1260, MINE_TO):
            assert_equal(expected_rewards[height], TAIL_EMISSION)

        self.log.info("Check the UTXO set holds exactly the scheduled issuance")
        utxo = node.gettxoutsetinfo("none")
        assert_equal(utxo["height"], MINE_TO)
        assert_equal(utxo["total_amount"] * COIN, total)

        self.log.info("Reject a tail block claiming one quidlet too much")
        tip = node.getblockheader(node.getbestblockhash())
        height = MINE_TO + 1
        coinbase = create_coinbase(height)
        assert_equal(coinbase.vout[0].nValue, TAIL_EMISSION)
        coinbase.vout[0].nValue += 1
        block = create_block(int(tip["hash"], 16), coinbase, tip["time"] + 1)
        block.solve()
        assert_equal(node.submitblock(block.serialize().hex()), "bad-cb-amount")

        self.log.info("Accept a tail block claiming exactly 0.625")
        coinbase = create_coinbase(height)
        block = create_block(int(tip["hash"], 16), coinbase, tip["time"] + 1)
        block.solve()
        assert_equal(node.submitblock(block.serialize().hex()), None)
        assert_equal(node.getblockcount(), height)
        assert_equal(node.getblockstats(height, ["subsidy"])["subsidy"], TAIL_EMISSION)


if __name__ == '__main__':
    TailEmissionTest(__file__).main()
