#!/usr/bin/env python3
"""Generate Quidpay launch vectors for test/functional/mining_mainnet.py.

This script mines blocks on a clean testnet datadir with deterministic
mocktime and stores full block hex + header fields: ON_TIME_BLOCKS blocks 60
seconds apart (difficulty stays at the starting value), then FAST_BLOCKS blocks
1 second apart (per-block retargeting raises difficulty). The functional test
replays those blocks through submitblock, so every block's nBits is checked
against the retarget rule, and verifies getmininginfo.next.

Testnet is used because it has mainnet's launch rules with an easier starting
difficulty, and because mainnet accepts no block before its launch time.
"""

from __future__ import annotations

import json
import pathlib
import sys

REPO_ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "test" / "functional"))

from test_framework.test_framework import BitcoinTestFramework  # noqa: E402


COINBASE_SCRIPT_PUBKEY = "76a914eadbac7f36c37e39361168b7aaee3cb24a25312d88ac"
ON_TIME_BLOCKS = 30
FAST_BLOCKS = 20
# 2100-01-01 plus 20 seconds: after every launch time testnet has had, so the
# stored blocks stay valid when the testnet launch time is set to an earlier date.
START_MOCKTIME = 4102444820


class GenerateMiningMainnetAlt(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 1
        self.setup_clean_chain = True
        # Testnet has the same launch rules as mainnet with a much easier start,
        # and is open for mining; mainnet is closed until its launch time.
        self.chain = "testnet"
        # Pruning keeps the node from warning about disk space on small machines.
        self.extra_args = [[f"-mocktime={START_MOCKTIME}", "-prune=550"]]

    def add_options(self, parser):
        parser.add_argument(
            "--output",
            default=str(pathlib.Path(__file__).resolve().parents[2] / "test" / "functional" / "data" / "mainnet_quidpay_alt.json"),
            help="Output JSON file path",
        )

    def run_test(self):
        node = self.nodes[0]
        genesis_hash = node.getblockhash(0)
        genesis_time = node.getblockheader(genesis_hash)["time"]
        descriptor = node.getdescriptorinfo(f"raw({COINBASE_SCRIPT_PUBKEY})")["descriptor"]

        blocks = []
        mocktime = START_MOCKTIME
        total = ON_TIME_BLOCKS + FAST_BLOCKS
        for height in range(1, total + 1):
            mocktime += 60 if height <= ON_TIME_BLOCKS else 1
            # setmocktime is regtest-only, so restart the node at each block time.
            self.restart_node(0, extra_args=[f"-mocktime={mocktime}", "-prune=550"])
            block_hash = node.generateblock(descriptor, [], called_by_framework=True)["hash"]
            header = node.getblockheader(block_hash)
            blocks.append({
                "hash": block_hash,
                "hex": node.getblock(block_hash, 0),
                "time": header["time"],
                "nonce": header["nonce"],
                "bits": header["bits"],
                "version": header["version"],
            })
            if height % 10 == 0:
                self.log.info(f"Generated {height}/{total} blocks")

        vectors = {
            "chain": "quidpay-test",
            "genesis_hash": genesis_hash,
            "on_time_blocks": ON_TIME_BLOCKS,
            "fast_blocks": FAST_BLOCKS,
            "initial_nbits": f"0x{blocks[0]['bits']}",
            "expected_next_bits": node.getmininginfo()["next"]["bits"],
            "block_version": hex(blocks[0]["version"]),
            "coinbase_script_pubkey": COINBASE_SCRIPT_PUBKEY,
            "genesis_time": genesis_time,
            "start_mocktime": START_MOCKTIME,
            "blocks": blocks,
        }

        output_path = pathlib.Path(self.options.output)
        output_path.parent.mkdir(parents=True, exist_ok=True)
        output_path.write_text(json.dumps(vectors, indent=2) + "\n", encoding="utf-8")
        self.log.info(f"Wrote vectors to {output_path}")


if __name__ == "__main__":
    GenerateMiningMainnetAlt(__file__).main()
