#!/usr/bin/env python3
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Tests for the pool server.

Without arguments it runs the checks that need nothing else (rewards split,
scripts, merkle branches). With --node it also runs a whole round on a private
chain: two miners connect over stratum, find blocks, the blocks mature, and the
pool pays them with the node's wallet.

The node's private chain uses the real yespower proof of work only while its
post-quantum rules are off, and scrypt once they are on. So the round is run
twice:

  yespower   quidpayd -regtest -auxpowactivationheight=never -keypool=5
             Real proof of work through libqpaypow. Old-style addresses.
  pq         quidpayd -regtest -pqrecoverykeys=1 -pqstrongschemes=1 -pqaddressesonly=1
             The real network's addresses (bech32pq with recovery keys) and
             payments. Scrypt proof of work, computed here.

    python3 contrib/pool/test_pool.py
    python3 contrib/pool/test_pool.py --node yespower --rpc http://127.0.0.1:18595 \
        --rpcuser pool --rpcpassword poolpass --lib /tmp/qpaypow/libqpaypow.so
    python3 contrib/pool/test_pool.py --node pq --rpc http://127.0.0.1:17595 --rpcuser dev --rpcpassword devpass
"""

import argparse
import asyncio
import hashlib
import json
import os
import struct
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import quidpay_pool as qp  # noqa: E402


def check(cond, what):
    print(("ok    " if cond else "FAIL  ") + what)
    if not cond:
        sys.exit(1)


# ---- checks that need no node --------------------------------------------

def unit_checks():
    check(qp.script_number(1) == b"\x51" and qp.script_number(16) == b"\x60", "heights 1 to 16 are one opcode")
    check(qp.script_number(17) == b"\x01\x11" and qp.script_number(128) == b"\x02\x80\x00"
          and qp.script_number(65536) == b"\x03\x00\x00\x01", "larger heights are minimal number pushes")
    check(qp.bits_to_target("200f0f0f") == 0x0f0f0f << 232, "compact target")
    check(qp.difficulty_to_target(1) == 0xFFFF << 224, "share difficulty 1")
    check(qp.format_amount(4000000001) == "40.00000001", "amounts are written without rounding")

    # Merkle branch against a root worked out the long way.
    def root_of(hashes):
        level = list(hashes)
        while len(level) > 1:
            if len(level) % 2:
                level.append(level[-1])
            level = [qp.sha256d(level[i] + level[i + 1]) for i in range(0, len(level), 2)]
        return level[0]
    for n in (0, 1, 2, 3, 4, 5, 8, 13):
        txids = [hashlib.sha256(bytes([i])).digest() for i in range(n)]
        cb = hashlib.sha256(b"coinbase").digest()
        check(qp.merkle_root(cb, qp.merkle_branch(txids)) == root_of([cb] + txids), "merkle branch, %d transactions" % n)

    parts, pool = qp.split_reward(4000000000, {"a": 3.0, "b": 1.0}, 1.0)
    check(parts == {"a": 2970000000, "b": 990000000} and pool == 40000000, "reward split with a 1% fee")
    parts, pool = qp.split_reward(4000000001, {"a": 1.0, "b": 1.0, "c": 1.0}, 0.0)
    check(sum(parts.values()) + pool == 4000000001 and pool >= 0, "nothing is lost or made up in rounding")

    # The reward window: newest shares up to twice the network difficulty.
    with tempfile.TemporaryDirectory() as d:
        db = qp.open_db(os.path.join(d, "t.sqlite3"))
        for address, diff in (("old", 5.0), ("a", 1.0), ("b", 2.0), ("a", 1.0)):
            db.execute("INSERT INTO shares (ts, address, worker, difficulty) VALUES (?, ?, '', ?)", (time.time(), address, diff))
        w = qp.record_block(db, "h1", 10, 4000000000, "a", network_difficulty=2.5, pplns_factor=2.0)
        check(w == {"a": 2.0, "b": 2.0, "old": 1.0}, "the oldest share in the window counts in part")
        db.execute("INSERT INTO balances VALUES ('a', 500000000)")
        db.execute("INSERT INTO balances VALUES ('b', 50000000)")
        cfg = argparse.Namespace(min_payout=100000000, max_recipients=50)

        class Refusing:
            def wcall(self, *a):
                raise qp.RpcError(-6, "Insufficient funds")
        try:
            qp.pay_miners(db, Refusing(), cfg)
            check(False, "a refused payout stops the run")
        except SystemExit:
            pass
        check(dict(db.execute("SELECT address, amount FROM balances")) == {"a": 500000000, "b": 50000000},
              "a payout the node refused gives the balances back")

        class Silent:
            def wcall(self, *a):
                raise qp.RpcError(-1, "timed out")
        try:
            qp.pay_miners(db, Silent(), cfg)
        except SystemExit:
            pass
        check(dict(db.execute("SELECT address, amount FROM balances"))["a"] == 0, "an unclear payout keeps the balance held")
        try:
            qp.pay_miners(db, Silent(), cfg)
            check(False, "no new payout while one is unresolved")
        except SystemExit as e:
            check("never finished" in str(e), "no new payout while one is unresolved")
        qp.resolve_payout(db, 2, "failed")
        check(dict(db.execute("SELECT address, amount FROM balances"))["a"] == 500000000, "resolve failed gives it back")


# ---- a small stratum miner -----------------------------------------------

class TestMiner:
    """Mines as a stratum miner does, from what the server sends only."""

    def __init__(self, host, port, user, pow_fn):
        self.host, self.port, self.user, self.pow_fn = host, port, user, pow_fn
        self.difficulty, self.job, self.next_id = None, None, 10
        self.accepted = self.refused = 0
        self.answers = {}

    async def connect(self):
        self.reader, self.writer = await asyncio.open_connection(self.host, self.port)
        sub = await self.request("mining.subscribe", ["test-miner/1.0"])
        self.extranonce1, self.extranonce2_size = bytes.fromhex(sub["result"][1]), sub["result"][2]
        auth = await self.request("mining.authorize", [self.user, "x"])
        return auth["result"] is True

    async def send(self, method, params):
        self.next_id += 1
        self.writer.write((json.dumps({"id": self.next_id, "method": method, "params": params}) + "\n").encode())
        await self.writer.drain()
        return self.next_id

    async def read(self, timeout=30):
        line = await asyncio.wait_for(self.reader.readline(), timeout)
        if not line:
            raise ConnectionError("closed")
        msg = json.loads(line)
        if msg.get("method") == "mining.set_difficulty":
            self.difficulty = msg["params"][0]
        elif msg.get("method") == "mining.notify":
            self.job = msg["params"]
        elif msg.get("id") is not None:
            self.answers[msg["id"]] = msg
        return msg

    async def request(self, method, params):
        msg_id = await self.send(method, params)
        while msg_id not in self.answers:
            await self.read()
        return self.answers.pop(msg_id)

    def header(self, extranonce2, ntime_hex, nonce):
        job_id, prev, coinb1, coinb2, branch, version, nbits, _ntime, _clean = self.job
        coinbase = bytes.fromhex(coinb1) + self.extranonce1 + extranonce2 + bytes.fromhex(coinb2)
        root = qp.sha256d(coinbase)
        for h in branch:
            root = qp.sha256d(root + bytes.fromhex(h))
        prev_bytes = b"".join(bytes.fromhex(prev)[i:i + 4][::-1] for i in range(0, 32, 4))
        return (bytes.fromhex(version)[::-1] + prev_bytes + root + bytes.fromhex(ntime_hex)[::-1] +
                bytes.fromhex(nbits)[::-1] + struct.pack("<I", nonce))

    async def mine_share(self, tries=200000):
        """Find and submit one share. Returns the server's answer."""
        while self.job is None or self.difficulty is None:
            await self.read()
        target = qp.difficulty_to_target(self.difficulty)
        job = self.job
        extranonce2 = os.urandom(self.extranonce2_size)
        for nonce in range(tries):
            if self.pow_fn(self.header(extranonce2, job[7], nonce)) <= target:
                answer = await self.request("mining.submit", [self.user, job[0], extranonce2.hex(), job[7], "%08x" % nonce])
                if answer["result"] is True:
                    self.accepted += 1
                else:
                    self.refused += 1
                return answer, (job[0], extranonce2.hex(), job[7], "%08x" % nonce)
            if self.job is not job:
                return await self.mine_share(tries)
        raise RuntimeError("no share found")


# ---- a whole round on a private chain ------------------------------------

async def round_trip(args):
    node_cfg = argparse.Namespace(rpc_url=args.rpc, rpc_user=args.rpcuser, rpc_password=args.rpcpassword,
                                  rpc_cookie="", rpc_timeout=900.0, wallet="pooltest-" + os.urandom(3).hex())
    node = qp.Node(node_cfg)
    info = node.call("getblockchaininfo")
    check(info["chain"] == "regtest", "the node is on a private chain")
    pq = args.node == "pq"
    node.call("createwallet", node_cfg.wallet)
    miners_wallet = "miners-" + os.urandom(3).hex()
    node.call("createwallet", miners_wallet)
    addr_a = node.call("getnewaddress", wallet=miners_wallet)
    addr_b = node.call("getnewaddress", wallet=miners_wallet)

    tmp = tempfile.mkdtemp(prefix="qpool-")
    conf = os.path.join(tmp, "pool.conf")
    port = 20000 + os.getpid() % 20000
    with open(conf, "w", encoding="utf8") as f:
        f.write("""[node]
rpc_url = %s
rpc_user = %s
rpc_password = %s
wallet = %s
[pool]
listen_host = 127.0.0.1
listen_port = %d
stats_port = %d
database = %s
pow_library = %s
start_difficulty = 0.0002
min_difficulty = 0.0001
template_seconds = 2
tip_poll_seconds = 0.2
test_scrypt_pow = %s
test_any_address = %s
[payments]
fee_percent = 1
pplns_factor = 2
confirmations = 101
min_payout = 1
""" % (args.rpc, args.rpcuser, args.rpcpassword, node_cfg.wallet, port, port + 1, os.path.join(tmp, "pool.sqlite3"),
       args.lib, "true" if pq else "false", "false" if pq else "true"))
    cfg = qp.Config(conf)
    server = qp.PoolServer(cfg)
    task = asyncio.create_task(server.run())
    for _ in range(100):
        await asyncio.sleep(0.1)
        if server.job is not None:
            break
    check(server.job is not None, "the pool has work from the node")
    start_height = server.job.height

    pow_fn = server.pow.hash_int
    a = TestMiner("127.0.0.1", port, addr_a + ".rig1", pow_fn)
    b = TestMiner("127.0.0.1", port, addr_b, pow_fn)
    check(await a.connect() and await b.connect(), "two miners log in with their addresses")
    bad = TestMiner("127.0.0.1", port, "not-an-address", pow_fn)
    check(not await bad.connect(), "a user name that is not an address is refused")
    if pq:
        old = TestMiner("127.0.0.1", port, "mipcBbFg9gMiCh81Kj8tqqdgoZub1ZJRfn", pow_fn)
        check(not await old.connect(), "an old-style address is refused as a user name")

    # Mine until the pool has found three blocks. On a private chain almost
    # every share is a block, so both miners take turns.
    answer, last = await a.mine_share()
    check(answer["result"] is True, "a share is accepted")
    dup = await a.request("mining.submit", [a.user, *last])
    # Refused as a duplicate, or as stale when the share was itself a block.
    check(dup["result"] is not True and dup["error"][0] in (21, 22), "the same share twice is refused")
    # A share that is certain to miss: about one hash in thirteen meets the
    # test's low difficulty, so pick a nonce whose hash does not.
    miss = next(n for n in range(0xffffffff, 0, -1)
                if pow_fn(a.header(bytes(a.extranonce2_size), last[2], n)) > qp.difficulty_to_target(a.difficulty))
    low = await a.request("mining.submit", [a.user, last[0], "00" * a.extranonce2_size, last[2], "%08x" % miss])
    check(low["result"] is not True, "a share that does not meet the difficulty is refused")
    stale = await a.request("mining.submit", [a.user, "ffff", last[1], last[2], last[3]])
    check(stale["result"] is not True and stale["error"][0] == 21, "a share for an unknown job is refused")

    deadline = time.time() + 300
    turn = 0
    while server.blocks_found < 3 and time.time() < deadline:
        await (a if turn % 2 == 0 else b).mine_share()
        turn += 1
        await asyncio.sleep(0.3)
    check(server.blocks_found >= 3, "the pool found %d blocks (%d shares from A, %d from B)"
          % (server.blocks_found, a.accepted, b.accepted))
    tip = node.call("getblockcount")
    check(tip >= start_height + 2, "the node's chain grew to height %d" % tip)
    blocks = server.db.execute("SELECT hash, height, reward, status FROM blocks ORDER BY height").fetchall()
    best = node.call("getblock", blocks[0][0], 2)
    cb = best["tx"][0]
    check(round(cb["vout"][0]["value"] * qp.COIN) == blocks[0][2], "the block pays the whole reward to the pool wallet")
    reward_addresses = {node.call("getblock", h, 2)["tx"][0]["vout"][0]["scriptPubKey"]["address"] for h, _, _, _ in blocks}
    check(len(reward_addresses) == len(blocks), "every pool block pays a new address")
    if pq:
        check(all(x.startswith("rq1p") for x in reward_addresses), "the reward addresses are bech32pq")
        witness = cb["vin"][0].get("txinwitness", [])
        check(len(witness) == 1 and witness[0] == "00" * 32, "the block carries no signature proof")

    stats = json.loads((await asyncio.get_running_loop().run_in_executor(
        None, lambda: __import__("urllib.request").request.urlopen("http://127.0.0.1:%d/" % (port + 1)).read())))
    check(stats["miners"] == 2 and len(stats["blocks"]) >= 3, "the statistics page answers")

    def fetch(path):
        import urllib.error
        import urllib.request
        try:
            with urllib.request.urlopen("http://127.0.0.1:%d%s" % (port + 1, path)) as r:
                return r.status, json.loads(r.read())
        except urllib.error.HTTPError as e:
            return e.code, json.loads(e.read())
    loop = asyncio.get_running_loop()
    code, mine = await loop.run_in_executor(None, fetch, "/miner/" + addr_a)
    check(code == 200 and mine["shares_10min"] >= 2 and mine["hashrate"] > 0 and mine["workers"] == ["rig1"]
          and mine["balance"] == "0.00000000" and mine["paid"] == "0.00000000",
          "a miner's own figures: shares and worker, nothing owed before maturity")
    code, _ = await loop.run_in_executor(None, fetch, "/miner/x'%20OR%201=1")
    check(code == 400, "the miner page refuses what is not an address")
    code, _ = await loop.run_in_executor(None, fetch, "/other")
    check(code == 404, "other paths are not found")

    # Nothing is paid before the blocks have matured.
    check(qp.settle_blocks(server.db, node, cfg) == [], "immature blocks are not credited")
    check(qp.pay_miners(server.db, node, cfg) == [], "nothing is paid yet")
    spare = node.call("getnewaddress", wallet=miners_wallet)
    # Stop serving so the test's own blocks do not race the pool's work.
    task.cancel()
    node.call("generatetoaddress", 101, spare)
    settled = qp.settle_blocks(server.db, node, cfg)
    check(len(settled) >= 3 and all(s[2] == "confirmed" for s in settled), "matured blocks are credited")
    balances = dict(server.db.execute("SELECT address, amount FROM balances"))
    income = server.db.execute("SELECT SUM(amount) FROM pool_income").fetchone()[0]
    total_reward = sum(r for _, _, r, _ in blocks)
    check(set(balances) <= {addr_a, addr_b} and sum(balances.values()) + income == total_reward,
          "miners' credits and the pool's part add up to the rewards exactly")
    check(abs(income - total_reward // 100) <= len(blocks) * 3, "the pool keeps its 1% fee")

    before = {x: node.call("getreceivedbyaddress", x, 0, wallet=miners_wallet) for x in (addr_a, addr_b)}
    made = qp.pay_miners(server.db, node, cfg, dry_run=True)
    check(len(made) == 1 and made[0][0] is None, "a dry run sends nothing")
    made = qp.pay_miners(server.db, node, cfg)
    check(len(made) == 1 and len(made[0][1]) == 64, "one payment transaction: %s" % made[0][1])
    tx = node.call("gettransaction", made[0][1], wallet=node_cfg.wallet)
    fee = round(-tx["fee"] * qp.COIN)
    got = {x: round((node.call("getreceivedbyaddress", x, 0, wallet=miners_wallet) - before[x]) * qp.COIN)
           for x in (addr_a, addr_b)}
    # Only a balance of the minimum payout or more is sent.
    due = {x: v for x, v in balances.items() if v >= cfg.min_payout}
    check(len(due) >= 1 and all(got[x] > 0 for x in due), "%d of 2 miners were due and received coins" % len(due))
    check(sum(got.values()) + fee == sum(due.values()), "paid amounts plus the network fee equal the credits")
    left = dict(server.db.execute("SELECT address, amount FROM balances"))
    check(all(left[x] == (0 if x in due else balances[x]) for x in balances),
          "paid balances are back to zero, smaller ones are kept")
    check(qp.pay_miners(server.db, node, cfg) == [], "a second run pays nothing more")
    shown = {x: server.miner_stats(x) for x in due}
    check(all(m["payouts"] and m["payouts"][0]["txid"] == made[0][1] and float(m["paid"]) > 0 for m in shown.values()),
          "a paid miner's figures show the payment")
    node.call("generatetoaddress", 1, spare)
    check(node.call("gettransaction", made[0][1], wallet=node_cfg.wallet)["confirmations"] == 1, "the payment is in a block")
    print("all checks passed (%s)" % args.node)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--node", choices=("yespower", "pq"))
    ap.add_argument("--rpc", default="http://127.0.0.1:17595")
    ap.add_argument("--rpcuser", default="dev")
    ap.add_argument("--rpcpassword", default="devpass")
    ap.add_argument("--lib", default=os.environ.get("QPAYPOW_LIB", "/tmp/qpaypow/libqpaypow.so"))
    args = ap.parse_args()
    unit_checks()
    if args.node:
        try:
            asyncio.run(round_trip(args))
        except asyncio.CancelledError:
            pass
    else:
        print("all checks passed (no node)")


if __name__ == "__main__":
    main()
