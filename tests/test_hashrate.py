"""Tests of the monitor against a fake node.  python3 -m unittest discover -s tests -v"""
import contextlib
import io
import json
import os
import stat
import sys
import tempfile
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)

import quidpay_hashrate as qh            # noqa: E402
from fake_node import FakeChain, FakeNode  # noqa: E402

# Made-up addresses of the right shape. None of them is anyone's.
def _addr(tag):
    return "qp1p" + (tag * 26)[:100] + tag[:4]


A, B, C, D = _addr("aaaa"), _addr("bbbb"), _addr("cccc"), _addr("dddd")
POOL1, POOL2 = _addr("pool"), _addr("poo2")


class Base(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = self.tmp.name
        self.chain = FakeChain(pool_addresses={POOL1, POOL2})
        self.node = FakeNode(self.chain).start()
        self.cookie = os.path.join(self.dir, ".cookie")
        with open(self.cookie, "w") as f:
            f.write(self.chain.cookie)
        self.cfg = dict(qh.DEFAULTS)
        self.cfg.update({
            "rpc_url": self.node.url, "rpc_cookie": self.cookie, "rpc_timeout_seconds": 5,
            "output_json": os.path.join(self.dir, "public", "hashrate-data", "hashrate.json"),
            "state_file": os.path.join(self.dir, "state", "state.json"),
            "alert_log": os.path.join(self.dir, "log", "alerts.log"),
            "labels_file": os.path.join(self.dir, "miner-labels.conf"),
            "telegram_file": os.path.join(self.dir, "telegram.json"),
        })
        self.now = 1_800_000_000
        os.environ.pop("CREDENTIALS_DIRECTORY", None)

    def tearDown(self):
        self.node.stop()
        self.tmp.cleanup()

    def run_once(self, dry=False, minutes=5):
        self.now += minutes * 60
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code, doc, tables = qh.run(self.cfg, dry=dry, now=self.now)
        self.out = out.getvalue()
        return code, doc, tables

    def public(self):
        with open(self.cfg["output_json"]) as f:
            return f.read()

    def alerts(self):
        try:
            with open(self.cfg["alert_log"]) as f:
                return f.read().splitlines()
        except FileNotFoundError:
            return []

    def state(self):
        with open(self.cfg["state_file"]) as f:
            return json.load(f)

    def labels(self, text):
        with open(self.cfg["labels_file"], "w") as f:
            f.write(text)
        os.chmod(self.cfg["labels_file"], 0o600)


class Shares(Base):
    def test_shares_of_both_windows(self):
        # 1000 old blocks: A 500, B 300, pool 200. Then the last 200: A 40, B 60, C 50, pool 50.
        for who, n in ((A, 400), (B, 240), (POOL1, 160)):
            self.chain.mine(who, count=n)
        for who, n in ((A, 40), (B, 60), (C, 50), (POOL1, 30), (POOL2, 20)):
            self.chain.mine(who, count=n)
        code, doc, tables = self.run_once()
        self.assertEqual(code, 0)
        self.assertEqual(doc["height"], 1000)
        w200, w1000 = doc["windows"]["200"], doc["windows"]["1000"]
        self.assertEqual((w200["blocks"], w200["from_height"], w200["to_height"]), (200, 801, 1000))
        self.assertEqual(w1000["blocks"], 1000)
        got = {m["name"]: (m["blocks"], m["share_percent"]) for m in w200["miners"]}
        self.assertEqual(got, {qh.short(B): (60.0, 30.0), qh.short(C): (50.0, 25.0), "QuidPay pool": (50.0, 25.0), qh.short(A): (40.0, 20.0)})
        got = {m["name"]: m["share_percent"] for m in w1000["miners"]}
        self.assertEqual(got, {qh.short(A): 44.0, qh.short(B): 30.0, "QuidPay pool": 21.0, qh.short(C): 5.0})
        self.assertAlmostEqual(sum(m["share_percent"] for m in w200["miners"]), 100.0)
        # The estimate of each one's hashrate is its share of the network's.
        self.assertAlmostEqual(w200["miners"][0]["hashps_estimate"], 52345.678 * 0.30, places=3)
        self.assertEqual(doc["network_hashps"], 52345.678)
        # Nobody is above 40% of the last 200: no alert, although A has 44% of the last 1000.
        self.assertEqual(doc["alerts"], [])
        self.assertEqual(self.alerts(), [])
        # The genesis block and ordinary transactions are not counted.
        self.assertNotIn("genesis", self.public())
        self.assertNotIn("notacoinbase", self.public())

    def test_only_new_blocks_are_read_again(self):
        self.chain.mine(A, count=300)
        self.run_once()
        first = len(self.chain.calls)
        self.assertGreaterEqual(self.chain.calls.count("getblock"), 300)
        self.chain.calls.clear()
        self.run_once()
        self.assertEqual(self.chain.calls.count("getblock"), 0)
        self.chain.mine(B, count=3)
        self.chain.calls.clear()
        code, doc, _ = self.run_once()
        self.assertEqual(self.chain.calls.count("getblock"), 3)
        self.assertLess(len(self.chain.calls), 15)
        self.assertLess(len(self.chain.calls), first)
        self.assertEqual(doc["height"], 303)

    def test_short_chain_and_empty_chain(self):
        code, doc, _ = self.run_once()              # only the genesis block
        self.assertEqual(code, 0)
        self.assertEqual(doc["windows"]["200"]["blocks"], 0)
        self.assertEqual(doc["windows"]["200"]["miners"], [])
        self.chain.mine(A, count=30)
        code, doc, _ = self.run_once()
        self.assertEqual(doc["windows"]["200"]["blocks"], 30)
        self.assertEqual(doc["windows"]["1000"]["blocks"], 30)
        self.assertEqual(doc["windows"]["200"]["miners"][0]["share_percent"], 100.0)
        # 100% of 30 blocks is not yet an alert: the chain is younger than the minimum.
        self.assertEqual(self.alerts(), [])
        self.assertEqual(doc["alerts"], [])

    def test_a_block_paying_two_addresses_is_split_by_value(self):
        self.chain.mine(A, count=99)
        self.chain.mine([(B, 37.5), (C, 12.5)])
        _, doc, _ = self.run_once()
        got = {m["name"]: m["blocks"] for m in doc["windows"]["200"]["miners"]}
        self.assertEqual(got, {qh.short(A): 99.0, qh.short(B): 0.75, qh.short(C): 0.25})

    def test_many_addresses_are_summed_as_others(self):
        for i in range(60):
            self.chain.mine(f"qp1p{i:056d}", count=2)
        _, doc, _ = self.run_once()
        miners = doc["windows"]["200"]["miners"]
        self.assertEqual(len(miners), 26)
        self.assertEqual(miners[-1]["kind"], "others")
        self.assertEqual(miners[-1]["name"], "35 other addresses")
        self.assertAlmostEqual(sum(m["share_percent"] for m in miners), 100.0, delta=0.2)   # each is rounded to 0.01
        self.assertEqual(doc["windows"]["200"]["payout_addresses"], 60)


class Labels(Base):
    def setUp(self):
        super().setUp()
        # The owner mines to three addresses: 15% + 15% + 15% = 45% of the last 200.
        for who, n in ((A, 30), (B, 30), (C, 30), (D, 60), (POOL1, 50)):
            self.chain.mine(who, count=n)

    def test_without_labels_nobody_is_over_the_limit(self):
        _, doc, _ = self.run_once()
        self.assertEqual(self.alerts(), [])
        self.assertEqual(doc["alerts"], [])

    def test_labelled_group_alerts_privately_and_never_shows_publicly(self):
        self.labels(f"# my own machines\n{A} = owner\n{B}   owner\n{C}=owner   # the laptop\n")
        code, doc, tables = self.run_once()
        self.assertEqual(code, 0)
        top = tables[200]["rows"][0]
        self.assertEqual((top["kind"], top["name"], round(top["share"], 1), len(top["addresses"])), ("label", "owner", 45.0, 3))
        alerts = self.alerts()
        self.assertEqual(len(alerts), 1)
        self.assertIn('Miner group "owner" (3 address(es)) has 45.0% of the last 200 blocks', alerts[0])
        # The public file: three separate shortened addresses, no label, no
        # grouping, no full address, and no public warning drawn from the labels.
        public = self.public()
        self.assertNotIn("owner", public)
        self.assertNotIn("label", public)
        for full in (A, B, C, D, POOL1):
            self.assertNotIn(full, public)
        self.assertEqual(doc["alerts"], [])
        names = [m["name"] for m in doc["windows"]["200"]["miners"]]
        for addr in (A, B, C):
            self.assertIn(qh.short(addr), names)
        self.assertEqual(len(names), 5)
        # Nor does the journal line of a run carry the label.
        self.assertNotIn("owner", self.out.replace('ALERT Miner group "owner"', ""))

    def test_labels_come_from_the_systemd_credential(self):
        cred = os.path.join(self.dir, "cred")
        os.makedirs(cred)
        with open(os.path.join(cred, "labels"), "w") as f:
            f.write(f"{A} = owner\n{B} = owner\n{C} = owner\n")
        self.cfg["labels_file"] = "/nonexistent/miner-labels.conf"
        os.environ["CREDENTIALS_DIRECTORY"] = cred
        try:
            _, _, tables = self.run_once()
        finally:
            del os.environ["CREDENTIALS_DIRECTORY"]
        self.assertEqual(tables[200]["rows"][0]["name"], "owner")

    def test_bad_label_lines_are_skipped(self):
        self.labels(f"{A} = owner\n{B} = <script>\nnonsense line here = = =\n{C}\n\n{D} = friend 2\n")
        _, _, tables = self.run_once()
        kinds = {(r["kind"], r["name"]) for r in tables[200]["rows"]}
        self.assertIn(("label", "owner"), kinds)
        self.assertIn(("label", "friend 2"), kinds)
        self.assertIn(("address", B), kinds)
        self.assertIn("3 line(s) not understood", self.out)

    def test_a_label_wins_over_the_pool_wallet(self):
        self.labels(f"{POOL1} = owner\n{A} = owner\n")
        _, doc, tables = self.run_once()
        owner = [r for r in tables[200]["rows"] if r["kind"] == "label"][0]
        self.assertEqual(round(owner["share"], 1), 40.0)      # 25% + 15%: at the limit, not over it
        self.assertEqual(self.alerts(), [])
        self.assertIn("QuidPay pool", [m["name"] for m in doc["windows"]["200"]["miners"]])


class PoolWallet(Base):
    def test_pool_addresses_are_one_public_entry(self):
        for who, n in ((POOL1, 60), (POOL2, 50), (A, 90)):
            self.chain.mine(who, count=n)
        _, doc, _ = self.run_once()
        pool = [m for m in doc["windows"]["200"]["miners"] if m["kind"] == "pool"]
        self.assertEqual(len(pool), 1)
        self.assertEqual((pool[0]["name"], pool[0]["share_percent"]), ("QuidPay pool", 55.0))
        self.assertEqual(doc["alerts"], ["QuidPay pool found 55.0% of the last 200 blocks.",
                                         f"One address ({qh.short(A)}) found 45.0% of the last 200 blocks."][:len(doc["alerts"])])
        self.assertEqual(len(self.alerts()), 2)
        # ismine is asked once per address, not every run.
        self.chain.calls.clear()
        self.run_once()
        self.assertEqual(self.chain.calls.count("getaddressinfo"), 0)

    def test_no_pool_wallet_on_the_node(self):
        self.chain.wallet = None
        self.chain.mine(POOL1, count=60)
        self.chain.mine(A, count=140)
        code, doc, _ = self.run_once()
        self.assertEqual(code, 0)
        self.assertEqual([m["kind"] for m in doc["windows"]["200"]["miners"]], ["address", "address"])
        self.assertIn("not available on the node", self.out)
        # The wallet appears later: the pool is picked up without a restart.
        self.chain.wallet = "pool"
        _, doc, _ = self.run_once()
        self.assertIn("pool", [m["kind"] for m in doc["windows"]["200"]["miners"]])

    def test_pool_wallet_switched_off_in_the_settings(self):
        self.cfg["pool_wallet"] = ""
        self.chain.mine(POOL1, count=120)
        _, doc, _ = self.run_once()
        self.assertEqual(self.chain.calls.count("getaddressinfo"), 0)
        self.assertEqual(doc["windows"]["200"]["miners"][0]["kind"], "address")


class Alerts(Base):
    def test_single_address_over_the_limit_then_cleared(self):
        self.chain.mine(A, count=90)
        self.chain.mine(B, count=110)
        _, doc, _ = self.run_once()
        # Both are over: one line each, the larger first.
        self.assertEqual(len(self.alerts()), 2)
        self.assertIn(f"Address {B} has 55.0% of the last 200 blocks, above 40%", self.alerts()[0])
        self.assertIn(f"Address {A} has 45.0% of the last 200 blocks, above 40%", self.alerts()[1])
        lines = [l for l in self.out.splitlines() if "ALERT" in l]
        self.assertEqual(len(lines), 2)
        self.assertEqual(len(doc["alerts"]), 2)
        self.assertIn(qh.short(A), " ".join(doc["alerts"]))
        self.assertNotIn(A, " ".join(doc["alerts"]))
        # The same state five minutes later: nothing new is sent.
        before = len(self.alerts())
        self.run_once()
        self.assertEqual(len(self.alerts()), before)
        # Six hours on it is said again, once.
        self.run_once(minutes=361)
        self.assertEqual(len(self.alerts()), before + 2)
        self.assertIn("(since ", self.alerts()[-1])
        self.run_once()
        self.assertEqual(len(self.alerts()), before + 2)
        # Others mine 60 blocks: A falls to 15%, B stays over. One "Cleared".
        self.chain.mine(C, count=60)
        _, doc, _ = self.run_once()
        cleared = [l for l in self.alerts() if "Cleared" in l]
        self.assertEqual(len(cleared), 1)
        self.assertIn(A, cleared[0])
        self.assertEqual(len(doc["alerts"]), 1)

    def test_exactly_at_the_limit_is_not_an_alert(self):
        self.chain.mine(A, count=80)
        self.chain.mine(B, count=60)
        self.chain.mine(C, count=60)
        _, doc, _ = self.run_once()
        self.assertEqual(doc["windows"]["200"]["miners"][0]["share_percent"], 40.0)
        self.assertEqual(self.alerts(), [])

    def test_reorg_of_three_blocks_alerts_and_two_does_not(self):
        for i in range(100):
            self.chain.mine([A, B, C, D][i % 4])
        self.run_once()
        self.chain.reorg(2, D)
        code, doc, _ = self.run_once()
        self.assertEqual(code, 0)
        self.assertEqual(self.alerts(), [])
        self.assertIn("2 block(s) replaced from height 99 (below the alert depth)", self.out)
        self.assertEqual(doc["recent_reorgs"][-1]["depth"], 2)
        self.chain.reorg(3, C, new_blocks=5)
        _, doc, _ = self.run_once()
        self.assertEqual(len(self.alerts()), 1)
        self.assertIn("Chain reorganisation: 3 block(s) replaced from height 98", self.alerts()[0])
        self.assertEqual(doc["height"], 102)
        self.assertEqual([r["depth"] for r in doc["recent_reorgs"]], [2, 3])
        # The replaced blocks are no longer counted: the figures are those of the new chain.
        self.assertEqual(doc["windows"]["200"]["blocks"], 102)
        total = sum(m["blocks"] for m in doc["windows"]["200"]["miners"])
        self.assertAlmostEqual(total, 102.0)
        # Ordinary growth afterwards is not a reorg.
        self.chain.mine(A, count=4)
        self.run_once()
        self.assertEqual(len(self.alerts()), 1)

    def test_reorg_to_a_shorter_chain(self):
        self.chain.mine(A, count=50)
        self.run_once()
        self.chain.reorg(6, B, new_blocks=4)      # six blocks gone, four came: the tip is lower
        _, doc, _ = self.run_once()
        self.assertEqual(doc["height"], 48)
        self.assertIn("6 block(s) replaced from height 45", self.alerts()[0])

    def test_node_down_alert_cooldown_and_recovery(self):
        self.chain.mine(A, count=50)
        self.chain.mine(B, count=70)
        self.chain.mine(C, count=80)
        code, doc, _ = self.run_once()
        self.assertEqual(code, 0)
        good = json.loads(self.public())
        port = self.node.port
        self.node.stop()
        code, doc, _ = self.run_once()
        self.assertEqual(code, 1)
        self.assertEqual(len(self.alerts()), 1)
        self.assertIn("The QuidPay node is not answering", self.alerts()[0])
        # The page keeps the last figures and is told the node is away.
        stale = json.loads(self.public())
        self.assertFalse(stale["node_ok"])
        self.assertEqual(stale["windows"], good["windows"])
        self.assertEqual(stale["height"], good["height"])
        self.run_once()
        self.run_once()
        self.assertEqual(len(self.alerts()), 1)
        self.run_once(minutes=360)
        self.assertEqual(len(self.alerts()), 2)
        # Back again, with two new blocks.
        self.chain.mine(A, count=2)
        self.node = FakeNode(self.chain).start(port)
        self.cfg["rpc_url"] = self.node.url
        code, doc, _ = self.run_once()
        self.assertEqual(code, 0)
        self.assertIn("Cleared: The QuidPay node is not answering", self.alerts()[-1])
        self.assertTrue(json.loads(self.public())["node_ok"])
        self.assertEqual(doc["height"], 202)

    def test_other_node_troubles_count_as_down_and_never_crash(self):
        self.chain.mine(A, count=20)
        for trouble in ("warmup", "cookie_wrong", "cookie_missing", "not_json"):
            if trouble == "warmup":
                self.chain.warmup = True
            elif trouble == "cookie_wrong":
                with open(self.cookie, "w") as f:
                    f.write("__cookie__:old")
            elif trouble == "cookie_missing":
                os.remove(self.cookie)
            else:
                self.chain.broken_json = True
            code, doc, _ = self.run_once()
            self.assertEqual(code, 1, trouble)
            self.assertIsNone(doc)
            self.chain.warmup = self.chain.broken_json = False
            with open(self.cookie, "w") as f:
                f.write(self.chain.cookie)
        # One lasting condition, said once; then cleared.
        self.assertEqual(len(self.alerts()), 1)
        code, _, _ = self.run_once()
        self.assertEqual(code, 0)
        self.assertIn("Cleared", self.alerts()[-1])

    def test_user_and_password_instead_of_the_cookie(self):
        self.chain.cookie = "monitor:s3cret"
        self.cfg.update({"rpc_user": "monitor", "rpc_password": "s3cret", "rpc_cookie": "/nonexistent"})
        self.chain.mine(A, count=5)
        code, doc, _ = self.run_once()
        self.assertEqual((code, doc["height"]), (0, 5))


class Files(Base):
    def test_check_writes_and_sends_nothing(self):
        self.chain.mine(A, count=200)
        code, doc, _ = self.run_once(dry=True)
        self.assertEqual(code, 0)
        self.assertEqual(doc["windows"]["200"]["miners"][0]["share_percent"], 100.0)
        self.assertIn("(check) would alert", self.out)
        for path in (self.cfg["output_json"], self.cfg["state_file"], self.cfg["alert_log"]):
            self.assertFalse(os.path.exists(path), path)
        self.node.stop()
        code, _, _ = self.run_once(dry=True)
        self.assertEqual(code, 1)
        self.assertFalse(os.path.exists(self.cfg["output_json"]))

    def test_file_modes_and_a_damaged_state_file(self):
        self.chain.mine(A, count=10)
        self.run_once()
        self.assertEqual(stat.S_IMODE(os.stat(self.cfg["state_file"]).st_mode), 0o600)
        self.assertEqual(stat.S_IMODE(os.stat(self.cfg["output_json"]).st_mode), 0o644)
        self.assertEqual([f for f in os.listdir(os.path.dirname(self.cfg["output_json"]))], ["hashrate.json"])
        with open(self.cfg["state_file"], "w") as f:
            f.write("{ not json")
        code, doc, _ = self.run_once()
        self.assertEqual((code, doc["height"]), (0, 10))
        self.state()

    def test_public_folder_missing_is_an_error_not_a_crash(self):
        self.chain.mine(A, count=10)
        blocker = os.path.join(self.dir, "public")
        with open(blocker, "w") as f:           # a file where the folder should be
            f.write("x")
        code, doc, _ = self.run_once()
        self.assertEqual(code, 2)
        self.assertIn("ERROR: could not write", self.out)
        self.assertEqual(len(self.state()["blocks"]), 10)

    def test_the_state_stays_small(self):
        self.chain.mine(A, count=1500)
        self.run_once()
        state = self.state()
        self.assertEqual(len(state["blocks"]), 1000)
        self.chain.mine(B, count=400)
        self.run_once()
        state = self.state()
        self.assertEqual(len(state["blocks"]), 1200)
        self.assertEqual(min(int(h) for h in state["blocks"]), 701)

    def test_telegram_token_is_read_from_the_credential_and_not_logged(self):
        cred = os.path.join(self.dir, "cred")
        os.makedirs(cred)
        with open(os.path.join(cred, "telegram"), "w") as f:
            json.dump({"bot_token": "123456:SECRET-TOKEN", "chat_id": "42"}, f)
        os.environ["CREDENTIALS_DIRECTORY"] = cred
        sent = []
        real = qh.urllib.request.urlopen

        def fake(req, timeout=None):
            if "api.telegram.org" in req.full_url:
                sent.append((req.full_url, req.data.decode()))
                raise OSError("no network in tests")
            return real(req, timeout=timeout)
        qh.urllib.request.urlopen = fake
        try:
            self.chain.mine(A, count=200)
            self.run_once()
        finally:
            qh.urllib.request.urlopen = real
            del os.environ["CREDENTIALS_DIRECTORY"]
        self.assertEqual(len(sent), 1)
        self.assertIn("bot123456:SECRET-TOKEN/sendMessage", sent[0][0])
        self.assertIn("chat_id=42", sent[0][1])
        self.assertIn("QuidPay+monitor", sent[0][1])
        self.assertIn("telegram send failed: OSError", self.out)
        with open(self.cfg["state_file"]) as f:
            state_text = f.read()
        for text in (self.out, self.public(), state_text, "\n".join(self.alerts())):
            self.assertNotIn("SECRET-TOKEN", text)

    def test_empty_telegram_file_means_no_telegram(self):
        with open(self.cfg["telegram_file"], "w") as f:
            json.dump({"bot_token": "", "chat_id": ""}, f)
        self.chain.mine(A, count=200)
        code, _, _ = self.run_once()
        self.assertEqual(code, 0)
        self.assertNotIn("telegram", self.out)


class CommandLine(Base):
    def cli(self, *args):
        cfgfile = os.path.join(self.dir, "hashrate.json")
        with open(cfgfile, "w") as f:
            json.dump({k: v for k, v in self.cfg.items()}, f)
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            try:
                code = qh.main(["--config", cfgfile, *args])
            except SystemExit as e:
                code = e.code
        return code, out.getvalue(), err.getvalue()

    def test_timer_run_check_report_and_test_alert(self):
        for who, n in ((A, 30), (B, 30), (C, 30), (D, 60), (POOL1, 50)):
            self.chain.mine(who, count=n)
        self.labels(f"{A} = owner\n{B} = owner\n{C} = owner\n")
        code, out, _ = self.cli("--check")
        self.assertEqual(code, 0)
        self.assertIn("CHECK OK", out)
        self.assertFalse(os.path.exists(self.cfg["output_json"]))
        code, out, _ = self.cli()
        self.assertEqual(code, 0)
        self.assertTrue(os.path.exists(self.cfg["output_json"]))
        code, out, _ = self.cli("--report")
        self.assertEqual(code, 0)
        self.assertIn("PRIVATE", out)
        self.assertIn("45.0%", out)
        self.assertIn("[owner] 3 address(es)", out)
        self.assertIn(A, out)
        self.assertIn("[QuidPay pool] 1 address(es) of the pool wallet", out)
        code, out, _ = self.cli("--test-alert")
        self.assertEqual(code, 0)
        self.assertIn("not set up", out)
        self.assertIn("test alert", self.alerts()[-1])

    def test_peers_report(self):
        t = int(time.time())
        self.chain.mine(A, count=7)
        self.chain.peers = [
            {"addr": "198.51.100.23:51822", "subver": "/Quidpay:1.1.0/", "inbound": True, "last_block": 0, "startingheight": 3, "synced_blocks": 7, "conntime": t - 300},
            {"addr": "203.0.113.7:41410", "subver": "/Quidpay:1.1.0/", "inbound": False, "last_block": t - 20, "startingheight": 5, "synced_blocks": 7, "conntime": t - 9000},
            {"addr": "[2001:db8::1]:41410", "subver": "/Quidpay:1.0.0/", "inbound": False, "last_block": t - 4000, "startingheight": 1},
        ]
        code, out, _ = self.cli("--peers")
        self.assertEqual(code, 0)
        lines = out.splitlines()
        self.assertIn("3 peer(s); this node is at height 7", lines[0])
        rows = lines[2:5]
        self.assertIn("203.0.113.7:41410", rows[0])       # newest block relay first
        self.assertIn("out", rows[0])
        self.assertIn("/Quidpay:1.1.0/", rows[0])
        self.assertIn("[2001:db8::1]:41410", rows[1])
        self.assertIn("198.51.100.23:51822", rows[2])
        self.assertIn("never", rows[2])
        self.assertIn(" in ", rows[2])
        self.chain.peers = []
        code, out, _ = self.cli("--peers")
        self.assertEqual(code, 0)
        self.node.stop()
        code, out, err = self.cli("--peers")
        self.assertEqual(code, 1)
        self.assertIn("node problem", err)

    def test_bad_settings_are_refused_with_a_reason(self):
        self.cfg["windows"] = [5]
        code, _, _ = self.cli()
        self.assertIn("windows must be between", str(code))
        self.cfg["windows"] = [200, 1000]
        self.cfg["share_alert_percent"] = "lots"
        code, _, _ = self.cli()
        self.assertIn("could not convert", str(code))

    def test_other_windows(self):
        self.cfg.update({"windows": [50, 300], "alert_window": 50, "min_blocks_for_share_alert": 20})
        self.chain.mine(A, count=280)
        self.chain.mine(B, count=20)
        self.chain.mine(C, count=30)
        code, out, _ = self.cli()
        self.assertEqual(code, 0)
        doc = json.loads(self.public())
        self.assertEqual(sorted(doc["windows"]), ["300", "50"])
        self.assertEqual(doc["windows"]["50"]["miners"][0]["share_percent"], 60.0)
        self.assertEqual(doc["alert_window"], 50)
        self.assertEqual(len(self.alerts()), 1)


if __name__ == "__main__":
    unittest.main()
