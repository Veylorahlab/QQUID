#!/usr/bin/env python3
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Quidpay mining pool server.

One program, Python standard library only:

  quidpay_pool.py serve  pool.conf    the stratum server (miners connect here)
  quidpay_pool.py pay    pool.conf    credit matured blocks and pay miners
  quidpay_pool.py status pool.conf    balances, blocks and payments

It follows a quidpayd node over RPC. Miners log in with a Quidpay address as
the user name ("qp1...", or "qp1....rig1" to name a machine) and are paid to
it. Shares are checked with the node's own yespower code (libqpaypow, built
from contrib/pool/pow), and blocks are handed to the node with submitblock.

Blocks carry full signatures. The pool never asks the node for a proved
block (makeprovedblock): proving is optional on the network, and a block
without a proof is valid everywhere.

Rewards are split pay-per-last-N-shares when a block is found, credited when
the block has matured, and sent with the node wallet's sendmany. See
docs/pool/INSTALL.md for the setup and contrib/pool/README.md for the design.
"""

import argparse
import asyncio
import base64
import binascii
import configparser
import ctypes
import hashlib
import json
import logging
import os
import secrets
import sqlite3
import struct
import time
import urllib.error
import urllib.request

log = logging.getLogger("pool")

COIN = 100_000_000
#: Share difficulty 1 is this target. It is the convention of yespower pools
#: and miners (cpuminer-opt multiplies Bitcoin's difficulty-1 target by 65536).
DIFF1_TARGET = 0xFFFF << 224
#: Hashes a miner tries, on average, for one share of difficulty 1.
HASHES_PER_DIFF1 = 65536
EXTRANONCE2_SIZE = 4
MAX_LINE = 16 * 1024


# ---- small helpers -------------------------------------------------------

def sha256d(data):
    return hashlib.sha256(hashlib.sha256(data).digest()).digest()


def compact_size(n):
    if n < 253:
        return bytes([n])
    if n <= 0xFFFF:
        return b"\xfd" + struct.pack("<H", n)
    if n <= 0xFFFFFFFF:
        return b"\xfe" + struct.pack("<I", n)
    return b"\xff" + struct.pack("<Q", n)


def push(data):
    """A minimal script push of data (1 to 75 bytes here)."""
    if not 1 <= len(data) <= 75:
        raise ValueError("push of %d bytes" % len(data))
    return bytes([len(data)]) + data


def script_number(n):
    """`CScript() << n`: how the block height stands in a coinbase."""
    if n == 0:
        return b"\x00"
    if 1 <= n <= 16:
        return bytes([0x50 + n])
    out = bytearray()
    v = n
    while v:
        out.append(v & 0xFF)
        v >>= 8
    if out[-1] & 0x80:
        out.append(0)
    return push(bytes(out))


def bits_to_target(bits_hex):
    bits = int(bits_hex, 16)
    exponent, mantissa = bits >> 24, bits & 0x007FFFFF
    if exponent <= 3:
        return mantissa >> (8 * (3 - exponent))
    return mantissa << (8 * (exponent - 3))


def difficulty_to_target(difficulty):
    return min(int(DIFF1_TARGET / difficulty), (1 << 256) - 1)


def format_amount(quidlets):
    return "%d.%08d" % (quidlets // COIN, quidlets % COIN)


def swap_words(data):
    """Reverse the bytes of every 4-byte word (stratum's previous-hash form)."""
    return b"".join(data[i:i + 4][::-1] for i in range(0, len(data), 4))


def merkle_branch(txids):
    """The hashes a miner needs to get from the coinbase to the merkle root.

    txids are the other transactions of the block, in block order, as bytes in
    hashing order.
    """
    branch = []
    level = [None] + list(txids)
    while len(level) > 1:
        branch.append(level[1])
        if len(level) % 2:
            level.append(level[-1])
        level = [None] + [sha256d(level[i] + level[i + 1]) for i in range(2, len(level), 2)]
    return branch


def merkle_root(coinbase_hash, branch):
    root = coinbase_hash
    for h in branch:
        root = sha256d(root + h)
    return root


# ---- configuration -------------------------------------------------------

class Config:
    def __init__(self, path):
        cp = configparser.ConfigParser(interpolation=None)
        if not cp.read(path):
            raise SystemExit("Cannot read the configuration file %s" % path)
        node, pool, pay = cp["node"], cp["pool"], cp["payments"]
        self.rpc_url = node.get("rpc_url", "http://127.0.0.1:7585")
        self.rpc_user = node.get("rpc_user", "")
        self.rpc_password = node.get("rpc_password", "")
        self.rpc_cookie = node.get("rpc_cookie", "")
        self.wallet = node.get("wallet", "pool")
        self.rpc_timeout = node.getfloat("rpc_timeout", 300.0)

        self.listen_host = pool.get("listen_host", "0.0.0.0")
        self.listen_port = pool.getint("listen_port", 3333)
        self.stats_host = pool.get("stats_host", "127.0.0.1")
        self.stats_port = pool.getint("stats_port", 0)
        self.database = pool.get("database", "pool.sqlite3")
        self.pow_library = pool.get("pow_library", "libqpaypow.so")
        # For the pool's own tests on a private chain only (see test_pool.py).
        self.test_scrypt_pow = pool.getboolean("test_scrypt_pow", False)
        self.test_any_address = pool.getboolean("test_any_address", False)
        self.coinbase_tag = pool.get("coinbase_tag", "/quidpay-pool/").encode()
        self.start_difficulty = pool.getfloat("start_difficulty", 0.05)
        self.min_difficulty = pool.getfloat("min_difficulty", 0.005)
        self.max_difficulty = pool.getfloat("max_difficulty", 1000.0)
        self.share_seconds = pool.getfloat("share_seconds", 15.0)
        self.template_seconds = pool.getfloat("template_seconds", 30.0)
        self.tip_poll_seconds = pool.getfloat("tip_poll_seconds", 1.0)
        self.max_connections = pool.getint("max_connections", 2000)
        self.max_connections_per_address = pool.getint("max_connections_per_address", 32)
        # Blocks are submitted with their signatures. Proved blocks are a
        # separate, optional step of the network that this pool does not take.
        if pool.getboolean("proved_blocks", False):
            raise SystemExit("proved_blocks = true is not supported: the pool submits ordinary blocks.")

        self.fee_percent = pay.getfloat("fee_percent", 1.0)
        self.pplns_factor = pay.getfloat("pplns_factor", 2.0)
        self.confirmations = pay.getint("confirmations", 101)
        self.min_payout = int(round(pay.getfloat("min_payout", 1.0) * COIN))
        self.max_recipients = pay.getint("max_recipients", 50)
        if not 0 <= self.fee_percent < 100:
            raise SystemExit("fee_percent must be from 0 to below 100")
        if self.confirmations < 101:
            raise SystemExit("confirmations must be at least 101: mined coins cannot be spent earlier")
        if not 1 <= len(self.coinbase_tag) <= 40:
            raise SystemExit("coinbase_tag must be 1 to 40 characters")


# ---- node ----------------------------------------------------------------

class RpcError(Exception):
    def __init__(self, code, message):
        super().__init__(message)
        self.code = code


class Node:
    """Blocking JSON-RPC to quidpayd. Called from worker threads."""

    def __init__(self, cfg):
        self.cfg = cfg

    def _auth(self):
        if self.cfg.rpc_cookie:
            with open(self.cfg.rpc_cookie, encoding="utf8") as f:
                userpass = f.read().strip()
        else:
            userpass = "%s:%s" % (self.cfg.rpc_user, self.cfg.rpc_password)
        return "Basic " + base64.b64encode(userpass.encode()).decode()

    def call(self, method, *params, wallet=None):
        url = self.cfg.rpc_url + ("/wallet/" + wallet if wallet else "")
        body = json.dumps({"jsonrpc": "1.0", "id": "pool", "method": method, "params": list(params)}).encode()
        req = urllib.request.Request(url, body, {"Authorization": self._auth(), "Content-Type": "application/json"})
        try:
            with urllib.request.urlopen(req, timeout=getattr(self.cfg, "rpc_timeout", 300.0)) as res:
                answer = json.loads(res.read())
        except urllib.error.HTTPError as e:
            try:
                answer = json.loads(e.read())
            except ValueError:
                raise RpcError(-1, "node answered HTTP %d" % e.code) from None
        if answer.get("error"):
            raise RpcError(answer["error"].get("code", -1), answer["error"].get("message", "error"))
        return answer["result"]

    def wcall(self, method, *params):
        return self.call(method, *params, wallet=self.cfg.wallet)


# ---- proof of work -------------------------------------------------------

class Pow:
    def __init__(self, path, test_scrypt=False):
        self.test_scrypt = test_scrypt
        if test_scrypt:
            return
        self.lib = ctypes.CDLL(path)
        self.lib.qpay_pow_hash.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_char_p]
        self.lib.qpay_pow_hash.restype = ctypes.c_int

    def hash_int(self, header):
        if self.test_scrypt:
            # A private test chain checks its blocks with scrypt once its
            # post-quantum rules are on. Never used on a public network.
            return int.from_bytes(hashlib.scrypt(header, salt=header, n=1024, r=1, p=1, dklen=32), "little")
        out = ctypes.create_string_buffer(32)
        if self.lib.qpay_pow_hash(header, len(header), out) != 1:
            raise RuntimeError("proof-of-work hash failed")
        return int.from_bytes(out.raw, "little")


# ---- database ------------------------------------------------------------

SCHEMA = """
CREATE TABLE IF NOT EXISTS shares (
    id INTEGER PRIMARY KEY, ts REAL NOT NULL, address TEXT NOT NULL, worker TEXT NOT NULL, difficulty REAL NOT NULL);
CREATE INDEX IF NOT EXISTS shares_ts ON shares (ts);
CREATE TABLE IF NOT EXISTS blocks (
    hash TEXT PRIMARY KEY, height INTEGER NOT NULL, ts REAL NOT NULL, reward INTEGER NOT NULL,
    finder TEXT NOT NULL, status TEXT NOT NULL);
CREATE TABLE IF NOT EXISTS block_weights (
    hash TEXT NOT NULL, address TEXT NOT NULL, weight REAL NOT NULL, PRIMARY KEY (hash, address));
CREATE TABLE IF NOT EXISTS balances (address TEXT PRIMARY KEY, amount INTEGER NOT NULL);
CREATE TABLE IF NOT EXISTS pool_income (id INTEGER PRIMARY KEY, ts REAL NOT NULL, hash TEXT NOT NULL, amount INTEGER NOT NULL);
CREATE TABLE IF NOT EXISTS payouts (
    id INTEGER PRIMARY KEY, ts REAL NOT NULL, status TEXT NOT NULL, txid TEXT, total INTEGER NOT NULL);
CREATE TABLE IF NOT EXISTS payout_items (
    payout_id INTEGER NOT NULL, address TEXT NOT NULL, amount INTEGER NOT NULL, PRIMARY KEY (payout_id, address));
CREATE TABLE IF NOT EXISTS settings (key TEXT PRIMARY KEY, value TEXT NOT NULL);
"""


def open_db(path):
    db = sqlite3.connect(path, timeout=60, isolation_level=None)
    db.execute("PRAGMA journal_mode=WAL")
    db.execute("PRAGMA synchronous=FULL")
    db.executescript(SCHEMA)
    return db


def record_block(db, block_hash, height, reward, finder, network_difficulty, pplns_factor, now=None):
    """Store a found block with each miner's part of the last shares.

    The window is the newest shares whose difficulty adds up to pplns_factor
    times the network difficulty; the oldest share in it counts in part.
    """
    now = now or time.time()
    window = max(pplns_factor * network_difficulty, 0.0)
    weights, left = {}, window
    for address, difficulty in db.execute("SELECT address, difficulty FROM shares ORDER BY id DESC"):
        take = min(difficulty, left)
        if take <= 0:
            break
        weights[address] = weights.get(address, 0.0) + take
        left -= take
    if not weights:
        weights[finder] = 1.0
    db.execute("BEGIN IMMEDIATE")
    try:
        db.execute("INSERT OR IGNORE INTO blocks VALUES (?, ?, ?, ?, ?, 'immature')",
                   (block_hash, height, now, reward, finder))
        db.executemany("INSERT OR IGNORE INTO block_weights VALUES (?, ?, ?)",
                       [(block_hash, a, w) for a, w in weights.items()])
        db.execute("COMMIT")
    except Exception:
        db.execute("ROLLBACK")
        raise
    return weights


def split_reward(reward, weights, fee_percent):
    """Whole quidlets for each miner; what is left over is the pool's."""
    payable = reward * (10000 - int(round(fee_percent * 100))) // 10000
    total = sum(weights.values())
    parts = {a: int(payable * w / total) for a, w in weights.items()} if total > 0 else {}
    # Rounding must never hand out more than there is.
    while sum(parts.values()) > payable:
        top = max(parts, key=parts.get)
        parts[top] -= 1
    return parts, reward - sum(parts.values())


def settle_blocks(db, node, cfg):
    """Credit blocks that have matured; drop blocks that left the chain."""
    done = []
    for block_hash, height, reward in db.execute(
            "SELECT hash, height, reward FROM blocks WHERE status = 'immature' ORDER BY height").fetchall():
        try:
            confirmations = node.call("getblockheader", block_hash)["confirmations"]
        except RpcError:
            confirmations = -1
        if confirmations < 0:
            # Not in the best chain. It may come back after a reorganisation,
            # so it is only dropped once the chain is well past it.
            tip = node.call("getblockcount")
            if tip >= height + cfg.confirmations:
                db.execute("UPDATE blocks SET status = 'orphaned' WHERE hash = ?", (block_hash,))
                done.append((height, block_hash, "orphaned"))
            continue
        if confirmations < cfg.confirmations:
            continue
        weights = dict(db.execute("SELECT address, weight FROM block_weights WHERE hash = ?", (block_hash,)))
        parts, pool_part = split_reward(reward, weights, cfg.fee_percent)
        db.execute("BEGIN IMMEDIATE")
        try:
            for address, amount in parts.items():
                if amount > 0:
                    db.execute("INSERT INTO balances VALUES (?, ?) ON CONFLICT(address) DO UPDATE SET "
                               "amount = amount + excluded.amount", (address, amount))
            db.execute("INSERT INTO pool_income (ts, hash, amount) VALUES (?, ?, ?)", (time.time(), block_hash, pool_part))
            db.execute("UPDATE blocks SET status = 'confirmed' WHERE hash = ?", (block_hash,))
            db.execute("COMMIT")
        except Exception:
            db.execute("ROLLBACK")
            raise
        done.append((height, block_hash, "confirmed"))
    return done


def pay_miners(db, node, cfg, dry_run=False):
    """Send every balance at or above the minimum. Returns the payouts made.

    A payout is written down as 'sending' before the node is asked, and
    'sent' after it answered. If the program stops in between, nobody is paid
    twice: the balances are already reduced, and the payout stays 'sending'
    until the operator has looked at the wallet and run `resolve`.
    """
    stuck = db.execute("SELECT id FROM payouts WHERE status = 'sending'").fetchall()
    if stuck:
        raise SystemExit("Payout %s was started and never finished. Check the wallet's transactions, then run "
                         "'resolve %s sent <txid>' or 'resolve %s failed'." % (stuck[0][0], stuck[0][0], stuck[0][0]))
    due = db.execute("SELECT address, amount FROM balances WHERE amount >= ? ORDER BY amount DESC",
                     (cfg.min_payout,)).fetchall()
    made = []
    for start in range(0, len(due), cfg.max_recipients):
        batch = due[start:start + cfg.max_recipients]
        total = sum(a for _, a in batch)
        if dry_run:
            made.append((None, None, batch))
            continue
        db.execute("BEGIN IMMEDIATE")
        try:
            cur = db.execute("INSERT INTO payouts (ts, status, total) VALUES (?, 'sending', ?)", (time.time(), total))
            payout_id = cur.lastrowid
            for address, amount in batch:
                db.execute("INSERT INTO payout_items VALUES (?, ?, ?)", (payout_id, address, amount))
                db.execute("UPDATE balances SET amount = amount - ? WHERE address = ?", (amount, address))
            db.execute("COMMIT")
        except Exception:
            db.execute("ROLLBACK")
            raise
        amounts = {address: format_amount(amount) for address, amount in batch}
        try:
            # The network fee comes out of the amounts paid, in equal parts.
            txid = node.wcall("sendmany", "", amounts, 1, "pool payout %d" % payout_id, [a for a, _ in batch])
        except OSError as e:
            # No answer at all (for example a timeout): it may have gone out.
            raise SystemExit("Payout %d: no answer from the node (%s). Check the wallet, then run "
                             "'resolve'." % (payout_id, e)) from None
        except RpcError as e:
            if e.code in (-1, -28):
                # No clear answer: the payment may or may not have gone out.
                raise SystemExit("Payout %d: the node gave no clear answer (%s). Check the wallet, then run "
                                 "'resolve'." % (payout_id, e)) from None
            # The node refused, so nothing was sent: give the balances back.
            resolve_payout(db, payout_id, "failed")
            raise SystemExit("Payout %d was refused by the node and has been undone: %s" % (payout_id, e)) from None
        db.execute("UPDATE payouts SET status = 'sent', txid = ? WHERE id = ?", (txid, payout_id))
        made.append((payout_id, txid, batch))
    return made


def resolve_payout(db, payout_id, outcome, txid=None):
    row = db.execute("SELECT status FROM payouts WHERE id = ?", (payout_id,)).fetchone()
    if not row or row[0] != "sending":
        raise SystemExit("Payout %s is not waiting to be resolved." % payout_id)
    db.execute("BEGIN IMMEDIATE")
    try:
        if outcome == "sent":
            db.execute("UPDATE payouts SET status = 'sent', txid = ? WHERE id = ?", (txid, payout_id))
        else:
            for address, amount in db.execute(
                    "SELECT address, amount FROM payout_items WHERE payout_id = ?", (payout_id,)).fetchall():
                db.execute("UPDATE balances SET amount = amount + ? WHERE address = ?", (amount, address))
            db.execute("UPDATE payouts SET status = 'failed' WHERE id = ?", (payout_id,))
        db.execute("COMMIT")
    except Exception:
        db.execute("ROLLBACK")
        raise


# ---- jobs ----------------------------------------------------------------

class Job:
    """One block template, in the pieces stratum miners need."""

    def __init__(self, job_id, template, payout_script, tag):
        self.id = job_id
        self.height = template["height"]
        self.prev_hash = template["previousblockhash"]
        self.version = template["version"]
        self.bits = template["bits"]
        self.target = bits_to_target(template["bits"])
        self.curtime = template["curtime"]
        self.mintime = template.get("mintime", template["curtime"])
        self.reward = template["coinbasevalue"]
        self.tx_data = [bytes.fromhex(t["data"]) for t in template["transactions"]]
        self.branch = merkle_branch([bytes.fromhex(t["txid"])[::-1] for t in template["transactions"]])
        self.seen = set()

        outputs = struct.pack("<q", self.reward) + compact_size(len(payout_script)) + payout_script
        n_out = 1
        commitment = template.get("default_witness_commitment")
        if commitment:
            script = bytes.fromhex(commitment)
            outputs += struct.pack("<q", 0) + compact_size(len(script)) + script
            n_out += 1
        self.has_witness_commitment = bool(commitment)

        # scriptSig: <height> <extranonce1 extranonce2> <tag>, all plain pushes.
        extranonce_len = 4 + EXTRANONCE2_SIZE
        sig_head = script_number(self.height) + bytes([extranonce_len])
        sig_tail = push(tag)
        sig_len = len(sig_head) + extranonce_len + len(sig_tail)
        self.coinb1 = (struct.pack("<i", 2) + b"\x01" + b"\x00" * 32 + b"\xff\xff\xff\xff" +
                       compact_size(sig_len) + sig_head)
        self.coinb2 = sig_tail + b"\xff\xff\xff\xff" + compact_size(n_out) + outputs + b"\x00\x00\x00\x00"

    def notify_params(self, clean):
        return [
            self.id,
            swap_words(bytes.fromhex(self.prev_hash)[::-1]).hex(),
            self.coinb1.hex(),
            self.coinb2.hex(),
            [h.hex() for h in self.branch],
            "%08x" % self.version,
            self.bits,
            "%08x" % self.curtime,
            clean,
        ]

    def coinbase(self, extranonce1, extranonce2):
        return self.coinb1 + extranonce1 + extranonce2 + self.coinb2

    def header(self, coinbase, ntime, nonce):
        root = merkle_root(sha256d(coinbase), self.branch)
        return (struct.pack("<i", self.version) + bytes.fromhex(self.prev_hash)[::-1] + root +
                struct.pack("<I", ntime) + bytes.fromhex(self.bits)[::-1] + struct.pack("<I", nonce))

    def block(self, header, coinbase):
        if self.has_witness_commitment:
            # The coinbase carries the witness reserved value: 32 zero bytes.
            coinbase = (coinbase[:4] + b"\x00\x01" + coinbase[4:-4] + b"\x01\x20" + b"\x00" * 32 + coinbase[-4:])
        return header + compact_size(1 + len(self.tx_data)) + coinbase + b"".join(self.tx_data)


# ---- stratum -------------------------------------------------------------

class Miner:
    def __init__(self, server, reader, writer):
        self.server, self.reader, self.writer = server, reader, writer
        self.peer = writer.get_extra_info("peername")
        self.extranonce1 = secrets.token_bytes(4)
        self.subscribed = False
        self.address = None
        self.worker = ""
        self.difficulty = server.cfg.start_difficulty
        self.previous_difficulty = None
        self.window_start = time.time()
        self.window_shares = 0
        self.bad_shares = 0
        self.accepted = 0.0

    def send(self, obj):
        try:
            self.writer.write((json.dumps(obj) + "\n").encode())
        except Exception:  # the connection is going away
            pass

    def reply(self, msg_id, result=None, error=None):
        self.send({"id": msg_id, "result": result, "error": error})

    def set_difficulty(self, difficulty):
        self.previous_difficulty = self.difficulty
        self.difficulty = difficulty
        self.send({"id": None, "method": "mining.set_difficulty", "params": [difficulty]})

    def notify(self, job, clean):
        self.send({"id": None, "method": "mining.notify", "params": job.notify_params(clean)})


class PoolServer:
    def __init__(self, cfg):
        self.cfg = cfg
        self.node = Node(cfg)
        self.pow = Pow(cfg.pow_library, cfg.test_scrypt_pow)
        self.db = open_db(cfg.database)
        self.miners = set()
        self.jobs = {}
        self.job = None
        self.job_counter = 0
        self.payout_script = None
        self.payout_address = None
        self.valid_addresses = {}
        self.started = time.time()
        self.blocks_found = 0

    # -- node side --

    async def rpc(self, method, *params, wallet=False):
        fn = self.node.wcall if wallet else self.node.call
        return await asyncio.get_running_loop().run_in_executor(None, lambda: fn(method, *params))

    async def new_payout_address(self):
        """A fresh address of the pool wallet for the next block the pool finds."""
        kind = [] if self.cfg.test_any_address else ["bech32pq"]
        address = await self.rpc("getnewaddress", "pool block reward", *kind, wallet=True)
        info = await self.rpc("getaddressinfo", address, wallet=True)
        if not info.get("ismine") or (info.get("witness_version") != 1 and not self.cfg.test_any_address):
            raise SystemExit("The pool wallet did not give a bech32pq address of its own.")
        self.payout_address, self.payout_script = address, bytes.fromhex(info["scriptPubKey"])
        log.info("Block rewards go to %s", address)

    async def check_address(self, address):
        """True for a bech32pq address of this network. Answers are remembered."""
        if address in self.valid_addresses:
            return self.valid_addresses[address]
        ok = False
        if 8 <= len(address) <= 130 and address.isalnum():
            try:
                info = await self.rpc("validateaddress", address)
                ok = bool(info.get("isvalid")) and (self.cfg.test_any_address or (
                    info.get("witness_version") == 1 and len(info.get("witness_program", "")) == 128))
            except RpcError:
                ok = False
        if len(self.valid_addresses) > 100000:
            self.valid_addresses.clear()
        self.valid_addresses[address] = ok
        return ok

    async def refresh_job(self, clean):
        template = await self.rpc("getblocktemplate", {"rules": ["segwit"]})
        self.job_counter += 1
        job = Job("%x" % self.job_counter, template, self.payout_script, self.cfg.coinbase_tag)
        if clean:
            self.jobs.clear()
        self.jobs[job.id] = job
        while len(self.jobs) > 8:
            del self.jobs[next(iter(self.jobs))]
        self.job = job
        for miner in list(self.miners):
            if miner.subscribed:
                miner.notify(job, clean)
        if clean:
            log.info("New work at height %d (%d transactions, %d miners)",
                     job.height, len(job.tx_data), len(self.miners))

    async def follow_chain(self):
        """Give miners new work when the chain moves, and fresh transactions in between."""
        last_template = 0.0
        while True:
            try:
                tip = await self.rpc("getbestblockhash")
                now = time.time()
                if self.job is None or tip != self.job.prev_hash:
                    await self.refresh_job(clean=True)
                    last_template = now
                elif now - last_template >= self.cfg.template_seconds:
                    await self.refresh_job(clean=False)
                    last_template = now
            except RpcError as e:
                # For example before the launch time, or while the node starts.
                log.warning("No work from the node: %s", e)
                await asyncio.sleep(5)
            except (OSError, ValueError) as e:
                log.warning("Cannot reach the node: %s", e)
                await asyncio.sleep(5)
            await asyncio.sleep(self.cfg.tip_poll_seconds)

    # -- miner side --

    async def handle(self, reader, writer):
        miner = Miner(self, reader, writer)
        if len(self.miners) >= self.cfg.max_connections:
            writer.close()
            return
        self.miners.add(miner)
        try:
            while True:
                try:
                    line = await asyncio.wait_for(reader.readline(), timeout=600)
                except (asyncio.TimeoutError, ValueError, ConnectionError):
                    break
                if not line or len(line) > MAX_LINE:
                    break
                try:
                    msg = json.loads(line)
                    method, params, msg_id = msg.get("method"), msg.get("params") or [], msg.get("id")
                    if not isinstance(method, str) or not isinstance(params, list):
                        raise ValueError
                except (ValueError, AttributeError):
                    break
                await self.dispatch(miner, msg_id, method, params)
                await writer.drain()
                if miner.bad_shares > 200:
                    log.info("Dropping %s after too many refused shares", miner.peer)
                    break
        except (ConnectionError, asyncio.CancelledError):
            pass
        finally:
            self.miners.discard(miner)
            try:
                writer.close()
            except Exception:
                pass

    async def dispatch(self, miner, msg_id, method, params):
        if method == "mining.subscribe":
            miner.subscribed = True
            miner.reply(msg_id, [[["mining.set_difficulty", "1"], ["mining.notify", "1"]],
                                 miner.extranonce1.hex(), EXTRANONCE2_SIZE])
        elif method == "mining.authorize":
            user = str(params[0]) if params else ""
            address, _, worker = user.partition(".")
            if not await self.check_address(address):
                miner.reply(msg_id, False, [24, "The user name must be a Quidpay address (qp1...)", None])
                return
            same = sum(1 for m in self.miners if m.address == address)
            if same >= self.cfg.max_connections_per_address:
                miner.reply(msg_id, False, [24, "Too many connections for this address", None])
                return
            miner.address, miner.worker = address, worker[:32]
            miner.reply(msg_id, True)
            miner.set_difficulty(self.fixed_difficulty(params) or miner.difficulty)
            if self.job:
                miner.notify(self.job, True)
        elif method == "mining.submit":
            await self.submit(miner, msg_id, params)
        elif method == "mining.extranonce.subscribe":
            miner.reply(msg_id, True)
        elif method in ("mining.configure", "mining.suggest_difficulty", "mining.suggest_target",
                        "mining.get_transactions", "mining.multi_version"):
            miner.reply(msg_id, {} if method == "mining.configure" else True)
        else:
            miner.reply(msg_id, None, [20, "Unknown method", None])

    def fixed_difficulty(self, params):
        """A miner may ask for a fixed difficulty with the password "d=0.5"."""
        password = str(params[1]) if len(params) > 1 else ""
        for part in password.split(","):
            if part.startswith("d="):
                try:
                    value = float(part[2:])
                except ValueError:
                    return None
                if self.cfg.min_difficulty <= value <= self.cfg.max_difficulty:
                    return value
        return None

    async def submit(self, miner, msg_id, params):
        def refuse(code, text):
            miner.bad_shares += 1
            miner.reply(msg_id, None, [code, text, None])

        if not miner.address:
            return refuse(24, "Not authorized")
        try:
            job_id, extranonce2, ntime_hex, nonce_hex = (str(p) for p in params[1:5])
            extranonce2 = bytes.fromhex(extranonce2)
            ntime, nonce = int(ntime_hex, 16), int(nonce_hex, 16)
            if len(extranonce2) != EXTRANONCE2_SIZE or len(ntime_hex) != 8 or len(nonce_hex) != 8:
                raise ValueError
        except (ValueError, IndexError, binascii.Error):
            return refuse(20, "Malformed share")
        job = self.jobs.get(job_id)
        if job is None:
            return refuse(21, "Job not found (stale)")
        if not job.mintime <= ntime <= job.curtime + 7200:
            return refuse(20, "Time out of range")
        key = (miner.extranonce1, extranonce2, ntime, nonce)
        if key in job.seen:
            return refuse(22, "Duplicate share")
        job.seen.add(key)

        coinbase = job.coinbase(miner.extranonce1, extranonce2)
        header = job.header(coinbase, ntime, nonce)
        value = await asyncio.get_running_loop().run_in_executor(None, self.pow.hash_int, header)
        difficulty = miner.difficulty
        if value > difficulty_to_target(difficulty):
            # A share found just before a difficulty change still counts at the old one.
            if miner.previous_difficulty and value <= difficulty_to_target(miner.previous_difficulty):
                difficulty = miner.previous_difficulty
            else:
                return refuse(23, "Low difficulty share")

        now = time.time()
        self.db.execute("INSERT INTO shares (ts, address, worker, difficulty) VALUES (?, ?, ?, ?)",
                        (now, miner.address, miner.worker, difficulty))
        miner.accepted += difficulty
        miner.bad_shares = max(0, miner.bad_shares - 1)
        miner.reply(msg_id, True)

        if value <= job.target:
            await self.found_block(miner, job, header, coinbase)
        self.retarget(miner, now)

    async def found_block(self, miner, job, header, coinbase):
        block_hash = sha256d(header)[::-1].hex()
        try:
            answer = await self.rpc("submitblock", job.block(header, coinbase).hex())
        except (RpcError, OSError) as e:
            log.error("Block %s at height %d could not be submitted: %s", block_hash, job.height, e)
            return
        if answer not in (None, "duplicate"):
            log.warning("The node refused block %s at height %d: %s", block_hash, job.height, answer)
            return
        self.blocks_found += 1
        network_difficulty = DIFF1_TARGET / job.target
        weights = record_block(self.db, block_hash, job.height, job.reward, miner.address,
                               network_difficulty, self.cfg.pplns_factor)
        log.info("BLOCK %s at height %d found by %s, shared between %d miners",
                 block_hash, job.height, miner.address, len(weights))
        # The next block the pool finds pays a new address, and miners get
        # work on top of this block at once.
        try:
            await self.new_payout_address()
        except (RpcError, OSError) as e:
            log.warning("Keeping the reward address: %s", e)
        try:
            await self.refresh_job(clean=True)
        except (RpcError, OSError, ValueError) as e:
            log.warning("No new work yet: %s", e)

    def retarget(self, miner, now):
        """Aim for one share every share_seconds from each connection."""
        miner.window_shares += 1
        elapsed = now - miner.window_start
        if elapsed < 60 and miner.window_shares < 12:
            return
        rate = miner.window_shares / max(elapsed, 1.0)
        wanted = miner.difficulty * rate * self.cfg.share_seconds
        wanted = min(max(wanted, miner.difficulty / 4, self.cfg.min_difficulty), miner.difficulty * 4,
                     self.cfg.max_difficulty)
        miner.window_start, miner.window_shares = now, 0
        if wanted > miner.difficulty * 1.3 or wanted < miner.difficulty / 1.3:
            miner.set_difficulty(float("%.6g" % wanted))
            if self.job:
                miner.notify(self.job, False)

    # -- statistics --

    def stats(self):
        now = time.time()
        since = now - 600
        work = self.db.execute("SELECT COALESCE(SUM(difficulty), 0) FROM shares WHERE ts >= ?", (since,)).fetchone()[0]
        span = max(min(600.0, now - self.started), 1.0)
        return {
            "miners": len({m.address for m in self.miners if m.address}),
            "connections": len(self.miners),
            "hashrate": work * HASHES_PER_DIFF1 / span,
            "height": self.job.height if self.job else None,
            "network_difficulty": DIFF1_TARGET / self.job.target if self.job else None,
            "blocks": [dict(zip(("hash", "height", "time", "reward", "status"), row)) for row in self.db.execute(
                "SELECT hash, height, ts, reward, status FROM blocks ORDER BY height DESC LIMIT 20")],
            "fee_percent": self.cfg.fee_percent,
            "min_payout": format_amount(self.cfg.min_payout),
            "confirmations": self.cfg.confirmations,
            "stratum_port": self.cfg.listen_port,
        }

    def miner_stats(self, address):
        """What the pool holds for one address. Reads the database only."""
        now = time.time()
        work, shares, last = self.db.execute(
            "SELECT COALESCE(SUM(difficulty), 0), COUNT(*), MAX(ts) FROM shares WHERE address = ? AND ts >= ?",
            (address, now - 600)).fetchone()
        span = max(min(600.0, now - self.started), 1.0)
        balance = self.db.execute("SELECT amount FROM balances WHERE address = ?", (address,)).fetchone()
        paid = self.db.execute(
            "SELECT COALESCE(SUM(i.amount), 0) FROM payout_items i JOIN payouts p ON p.id = i.payout_id "
            "WHERE i.address = ? AND p.status = 'sent'", (address,)).fetchone()[0]
        return {
            "address": address,
            "workers": sorted({m.worker for m in self.miners if m.address == address})[:64],
            "hashrate": work * HASHES_PER_DIFF1 / span,
            "shares_10min": shares,
            "last_share": last,
            "balance": format_amount(balance[0] if balance else 0),
            "paid": format_amount(paid),
            "payouts": [dict(zip(("time", "txid", "amount"), (ts, txid, format_amount(amount))))
                        for ts, txid, amount in self.db.execute(
                            "SELECT p.ts, p.txid, i.amount FROM payout_items i JOIN payouts p ON p.id = i.payout_id "
                            "WHERE i.address = ? AND p.status = 'sent' ORDER BY p.id DESC LIMIT 10", (address,))],
        }

    async def handle_stats(self, reader, writer):
        """GET / gives the pool's figures, GET /miner/<address> one miner's."""
        try:
            request = await asyncio.wait_for(reader.readline(), timeout=10)
            parts = request.decode("latin1").split()
            path = parts[1].split("?")[0] if len(parts) >= 2 else "/"
            status = b"200 OK"
            if path.startswith("/miner/"):
                address = path[len("/miner/"):]
                if 8 <= len(address) <= 130 and address.isascii() and address.isalnum():
                    answer = self.miner_stats(address)
                else:
                    status, answer = b"400 Bad Request", {"error": "not an address"}
            elif path in ("/", "/stats"):
                answer = self.stats()
            else:
                status, answer = b"404 Not Found", {"error": "not found"}
            body = json.dumps(answer).encode()
            writer.write(b"HTTP/1.1 " + status + b"\r\nContent-Type: application/json\r\nCache-Control: no-store\r\n"
                         b"Connection: close\r\nContent-Length: %d\r\n\r\n" % len(body) + body)
            await writer.drain()
        except (asyncio.TimeoutError, ConnectionError, UnicodeError):
            pass
        finally:
            writer.close()

    async def housekeeping(self):
        while True:
            await asyncio.sleep(3600)
            # Shares older than a week can no longer be in any reward window.
            self.db.execute("DELETE FROM shares WHERE ts < ?", (time.time() - 7 * 86400,))

    async def run(self):
        info = await self.rpc("getblockchaininfo")
        log.info("Node is on chain '%s' at height %d", info["chain"], info["blocks"])
        if (self.cfg.test_scrypt_pow or self.cfg.test_any_address) and info["chain"] != "regtest":
            raise SystemExit("The test_ settings are for a private test chain only.")
        await self.new_payout_address()
        server = await asyncio.start_server(self.handle, self.cfg.listen_host, self.cfg.listen_port, limit=MAX_LINE)
        log.info("Miners connect to stratum+tcp://%s:%d", self.cfg.listen_host, self.cfg.listen_port)
        tasks = [asyncio.create_task(self.follow_chain()), asyncio.create_task(self.housekeeping())]
        if self.cfg.stats_port:
            stats = await asyncio.start_server(self.handle_stats, self.cfg.stats_host, self.cfg.stats_port)
            tasks.append(asyncio.create_task(stats.serve_forever()))
        async with server:
            await asyncio.gather(server.serve_forever(), *tasks)


# ---- commands ------------------------------------------------------------

def cmd_serve(cfg, _args):
    try:
        asyncio.run(PoolServer(cfg).run())
    except KeyboardInterrupt:
        pass


def cmd_pay(cfg, args):
    db, node = open_db(cfg.database), Node(cfg)
    for height, block_hash, status in settle_blocks(db, node, cfg):
        print("Block %d %s: %s" % (height, block_hash, status))
    made = pay_miners(db, node, cfg, dry_run=args.dry_run)
    for payout_id, txid, batch in made:
        head = "Would pay" if args.dry_run else "Payout %d, transaction %s:" % (payout_id, txid)
        print(head)
        for address, amount in batch:
            print("  %s QPAY to %s" % (format_amount(amount), address))
    if not made:
        print("Nobody is owed the minimum payout of %s QPAY yet." % format_amount(cfg.min_payout))


def cmd_status(cfg, _args):
    db = open_db(cfg.database)
    print("Blocks:")
    for row in db.execute("SELECT height, hash, status, reward FROM blocks ORDER BY height DESC LIMIT 20"):
        print("  %d %s %s %s QPAY" % (row[0], row[1], row[2], format_amount(row[3])))
    print("Owed to miners:")
    for address, amount in db.execute("SELECT address, amount FROM balances WHERE amount > 0 ORDER BY amount DESC"):
        print("  %s QPAY %s" % (format_amount(amount), address))
    owed = db.execute("SELECT COALESCE(SUM(amount), 0) FROM balances").fetchone()[0]
    income = db.execute("SELECT COALESCE(SUM(amount), 0) FROM pool_income").fetchone()[0]
    print("Total owed: %s QPAY. Pool's part of matured blocks: %s QPAY." % (format_amount(owed), format_amount(income)))
    print("Payouts:")
    for row in db.execute("SELECT id, status, total, txid FROM payouts ORDER BY id DESC LIMIT 20"):
        print("  %d %s %s QPAY %s" % (row[0], row[1], format_amount(row[2]), row[3] or ""))


def cmd_resolve(cfg, args):
    if args.outcome == "sent" and not args.txid:
        raise SystemExit("Give the transaction id: resolve <payout> sent <txid>")
    resolve_payout(open_db(cfg.database), args.payout, args.outcome, args.txid)
    print("Payout %d marked as %s." % (args.payout, args.outcome))


def main():
    ap = argparse.ArgumentParser(description="Quidpay mining pool server")
    sub = ap.add_subparsers(dest="command", required=True)
    for name, fn, text in (("serve", cmd_serve, "run the stratum server"),
                           ("pay", cmd_pay, "credit matured blocks and pay miners"),
                           ("status", cmd_status, "show blocks, balances and payouts"),
                           ("resolve", cmd_resolve, "settle a payout that was interrupted")):
        p = sub.add_parser(name, help=text)
        p.add_argument("config")
        p.set_defaults(fn=fn)
        if name == "pay":
            p.add_argument("--dry-run", action="store_true", help="show what would be paid, send nothing")
        if name == "resolve":
            p.add_argument("payout", type=int)
            p.add_argument("outcome", choices=("sent", "failed"))
            p.add_argument("txid", nargs="?")
    args = ap.parse_args()
    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(message)s")
    cfg = Config(args.config)
    args.fn(cfg, args)


if __name__ == "__main__":
    os.umask(0o077)
    main()
