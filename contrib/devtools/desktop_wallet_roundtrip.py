#!/usr/bin/env python3
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Round trip of the desktop wallet against a separate node on a private chain.

Starts quidpay-qt without a screen, connects it to a quidpayd that is already
running, and drives the desktop wallet's own wallet through its RPC server:
receive on an everyday, a large-amount and a vault address, pay back, spend
the vault coin, and check change, fees and the used-address warning. Both
programs must run the real network's wallet rules.

Start the other node first:

    quidpayd -regtest -pqrecoverykeys=1 -pqstrongschemes=1 -pqaddressesonly=1 \
        -rpcuser=dev -rpcpassword=devpass

    QT_QPA_PLATFORM=offscreen contrib/devtools/desktop_wallet_roundtrip.py \
        --qt build/bin/quidpay-qt
"""

import argparse
import base64
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request

COIN = 100_000_000


class Rpc:
    def __init__(self, url, user, password):
        self.url, self.auth = url, base64.b64encode(("%s:%s" % (user, password)).encode()).decode()

    def call(self, method, *params, wallet=None):
        req = urllib.request.Request(
            self.url + ("/wallet/" + wallet if wallet else ""),
            json.dumps({"id": 1, "method": method, "params": list(params)}).encode(),
            {"Authorization": "Basic " + self.auth, "Content-Type": "application/json"})
        try:
            body = json.loads(urllib.request.urlopen(req, timeout=600).read())
        except urllib.error.HTTPError as e:
            body = json.loads(e.read())
        if body.get("error"):
            raise RuntimeError("%s: %s" % (method, body["error"]["message"]))
        return body["result"]


def check(cond, what):
    print(("ok    " if cond else "FAIL  ") + what)
    if not cond:
        raise SystemExit(1)


def wait_for(fn, what, seconds=120):
    for _ in range(seconds * 4):
        try:
            if fn():
                return
        except (OSError, RuntimeError, ValueError):
            pass
        time.sleep(0.25)
    check(False, what)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--qt", required=True, help="path to quidpay-qt")
    ap.add_argument("--rpc", default="http://127.0.0.1:17595", help="RPC address of the node already running")
    ap.add_argument("--rpcuser", default="dev")
    ap.add_argument("--rpcpassword", default="devpass")
    args = ap.parse_args()

    ref = Rpc(args.rpc, args.rpcuser, args.rpcpassword)
    check(ref.call("getblockchaininfo")["chain"] == "regtest", "the other node is on a private chain")
    datadir = tempfile.mkdtemp(prefix="qpay-desktop-")
    port, rpcport = 28000 + os.getpid() % 1000, 29000 + os.getpid() % 1000
    env = dict(os.environ, QT_QPA_PLATFORM=os.environ.get("QT_QPA_PLATFORM", "offscreen"))
    env.setdefault("XDG_RUNTIME_DIR", datadir)
    qt_proc = subprocess.Popen([
        args.qt, "-regtest", "-datadir=" + datadir, "-server", "-rpcuser=qt", "-rpcpassword=qtpass",
        "-rpcport=%d" % rpcport, "-port=%d" % port, "-bind=127.0.0.1", "-listen=1",
        "-pqrecoverykeys=1", "-pqstrongschemes=1", "-pqaddressesonly=1", "-choosedatadir=0", "-splash=0", "-min",
    ], env=env)
    qt = Rpc("http://127.0.0.1:%d" % rpcport, "qt", "qtpass")
    try:
        wait_for(lambda: qt.call("getblockcount") >= 0, "the desktop wallet answers")
        check(qt_proc.poll() is None, "the desktop wallet is running")
        ref.call("addnode", "127.0.0.1:%d" % port, "onetry")
        tip = ref.call("getblockcount")
        wait_for(lambda: qt.call("getblockcount") == tip, "the desktop wallet synced to height %d from the other node" % tip)
        check(True, "the desktop wallet synced to height %d from the other node" % tip)
        # On an empty chain there is nothing to sync, so the connection may
        # still be starting: wait until it has settled on a transport.
        wait_for(lambda: any(p.get("transport_protocol_type") in ("v1", "v2") and p.get("version", 0) > 0
                             for p in qt.call("getpeerinfo")), "the two nodes finish connecting")
        peer = qt.call("getpeerinfo")[0]
        check(peer.get("transport_protocol_type") == "v2", "the two connect over the encrypted transport")

        qt.call("createwallet", "desk")
        w = "desk"
        funder = "funder"
        if funder not in ref.call("listwallets"):
            try:
                ref.call("loadwallet", funder)
            except RuntimeError:
                ref.call("createwallet", funder)
        miner = ref.call("getnewaddress", wallet=funder)
        if ref.call("getbalance", wallet=funder) < 30:
            ref.call("generatetoaddress", 110, miner)

        everyday = qt.call("getnewaddress", wallet=w)
        large = qt.call("getnewaddress", "", "bech32pq", "ml-dsa-87", wallet=w)
        vault = qt.call("getnewvaultaddress", wallet=w)
        info = qt.call("getaddressinfo", everyday, wallet=w)
        check(everyday.startswith("rq1p") and info["witness_version"] == 1 and len(info["witness_program"]) == 128,
              "the default address is bech32pq (SHA-512 script hash)")
        check(info["script"] == "multisig" and info["sigsrequired"] == 1 and info["pubkeys"][0].startswith("0a")
              and info["pubkeys"][1].startswith("0c"), "it is ML-DSA-65 with an SLH-DSA recovery key")
        check(qt.call("getaddressinfo", large, wallet=w)["pubkeys"][0].startswith("0b"), "the large-amount address is ML-DSA-87")
        vinfo = qt.call("getaddressinfo", vault, wallet=w)
        check(vinfo["sigsrequired"] == 2 and vinfo["pubkeys"][0].startswith("0b") and vinfo["pubkeys"][1].startswith("0c"),
              "the vault address needs an ML-DSA-87 and an SLH-DSA signature")
        for kind in ("legacy", "p2sh-segwit", "bech32"):
            try:
                qt.call("getnewaddress", "", kind, wallet=w)
                check(False, "an old-style %s address is refused" % kind)
            except RuntimeError:
                check(True, "an old-style %s address is refused" % kind)

        for address, amount in ((everyday, 5), (large, 4), (vault, 3)):
            ref.call("sendtoaddress", address, amount, wallet=funder)
        ref.call("generatetoaddress", 1, miner)
        wait_for(lambda: float(qt.call("getbalance", wallet=w)) == 12.0, "the desktop wallet received 12 QPAY in three payments")
        check(True, "the desktop wallet received 12 QPAY in three payments")
        warned = qt.call("getaddressinfo", everyday, wallet=w).get("warnings", [])
        check(len(warned) == 1 and "already received" in warned[0], "the used address carries a warning")

        # An everyday payment back to the other node.
        back = ref.call("getnewaddress", wallet=funder)
        sent = qt.call("send", {back: 1}, wallet=w)
        tx = qt.call("gettransaction", sent["txid"], True, True, wallet=w)
        fee = round(-tx["fee"] * COIN)
        vsize = tx["decoded"]["vsize"]
        check(len(tx["decoded"]["vin"]) == 1, "it spends one coin (as few as possible)")
        check(fee == vsize * 2, "the fee is 2 quidlets per virtual byte: %d quidlets for %d vB" % (fee, vsize))
        change = [o for o in tx["decoded"]["vout"] if o["scriptPubKey"]["address"] != back]
        check(len(change) == 1 and change[0]["scriptPubKey"]["address"].startswith("rq1p")
              and change[0]["scriptPubKey"]["address"] not in (everyday, large, vault),
              "change goes to a fresh bech32pq address")
        cinfo = qt.call("getaddressinfo", change[0]["scriptPubKey"]["address"], wallet=w)
        check(cinfo["ischange"] and cinfo["sigsrequired"] == 1, "the change address has a recovery key too")
        again = qt.call("send", {back: 0.5}, wallet=w)
        check(any("paid address" in x for x in again.get("warnings", [])), "paying the same address again is warned about")
        wait_for(lambda: ref.call("getmempoolentry", again["txid"]), "the other node relays the desktop wallet's payments")
        check(True, "the other node accepts the desktop wallet's payments")
        ref.call("generatetoaddress", 1, miner)
        wait_for(lambda: qt.call("gettransaction", sent["txid"], wallet=w)["confirmations"] >= 1, "the payments confirm")

        # Spend the vault coin by itself: both signatures.
        unspent = [u for u in qt.call("listunspent", 1, 9999999, [vault], wallet=w)]
        check(len(unspent) == 1, "the vault coin is in the wallet")
        vsent = qt.call("send", {back: 2}, None, None, None,
                        {"inputs": [{"txid": unspent[0]["txid"], "vout": unspent[0]["vout"]}], "add_inputs": False}, wallet=w)
        vtx = qt.call("gettransaction", vsent["txid"], True, True, wallet=w)
        witness = vtx["decoded"]["vin"][0]["txinwitness"]
        check(len(witness) == 4 and witness[0] == "" and len(witness[1]) == 2 * 4628 and len(witness[2]) == 2 * 7857,
              "the vault spend carries an ML-DSA-87 and an SLH-DSA signature")
        check(round(-vtx["fee"] * COIN) == vtx["decoded"]["vsize"] * 2,
              "its fee follows its size: %d vB" % vtx["decoded"]["vsize"])
        wait_for(lambda: ref.call("getmempoolentry", vsent["txid"]), "the other node accepts the vault spend")
        check(True, "the other node accepts the vault spend")
        ref.call("generatetoaddress", 1, miner)
        wait_for(lambda: qt.call("gettransaction", vsent["txid"], wallet=w)["confirmations"] >= 1, "the vault spend confirms")
        check(True, "the vault spend is in a block")

        # The Mining tab's commands, paying a bech32pq address of this wallet.
        mine_to = qt.call("getnewaddress", "Mining", "bech32pq", wallet=w)
        before = qt.call("getblockcount")
        check(qt.call("startmining", mine_to, 1)["state"] == "mining", "the built-in miner starts")
        wait_for(lambda: qt.call("getblockcount") >= before + 2, "the built-in miner finds blocks")
        qt.call("stopmining")
        height = qt.call("getblockcount")
        wait_for(lambda: ref.call("getblockcount") >= height, "the other node follows the desktop wallet's blocks")
        check(True, "the other node accepts blocks mined by the desktop wallet")
        print("all checks passed")
    finally:
        try:
            qt.call("stop")
            qt_proc.wait(timeout=120)
        except Exception:
            qt_proc.kill()
        shutil.rmtree(datadir, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
