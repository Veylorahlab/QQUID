#!/usr/bin/env python3
"""QuidPay hashrate and miner-share monitor.

Every run (started by the systemd timer, every 5 minutes) it:
  1. asks the local node for the chain tip and the network hashrate,
  2. reads the coinbase outputs (value > 0) of the last 1000 blocks, keeping
     what it has already read, and groups them by payout address,
  3. works out each address's share of the last 200 and the last 1000 blocks,
  4. writes a public JSON file for the website page /hashrate.html, with
     addresses shortened and nothing from the private labels file,
  5. raises an alert (journal, log file, optional Telegram) when one address,
     one labelled group of addresses or the pool has more than the limit of
     the last 200 blocks, when the chain reorganises 3 blocks or deeper, or
     when the node does not answer.

Python 3 standard library only.

  quidpay_hashrate.py                 one run with /etc/quidpay/hashrate.json
  quidpay_hashrate.py --config FILE   one run with another config file
  quidpay_hashrate.py --check         read the node and show the result; write and send nothing
  quidpay_hashrate.py --report        private report: full addresses and labels (run as root)
  quidpay_hashrate.py --peers         the node's peers, newest block relay first
  quidpay_hashrate.py --test-alert    send a test message through the alert path
"""
import argparse
import base64
import datetime as _dt
import decimal
import json
import os
import re
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

VERSION = "1.0.0"
DEFAULT_CONFIG = "/etc/quidpay/hashrate.json"
USER_AGENT = "quidpay-hashrate/" + VERSION
COIN = 100_000_000

DEFAULTS = {
    "rpc_url": "http://127.0.0.1:7585",
    "rpc_cookie": "/opt/quidpay/data/.cookie",
    "rpc_user": "",
    "rpc_password": "",
    "rpc_timeout_seconds": 30,
    "pool_wallet": "pool",                 # the node wallet the pool is paid into; "" for none
    "pool_name": "QuidPay pool",
    "windows": [200, 1000],
    "alert_window": 200,
    "share_alert_percent": 40.0,
    "min_blocks_for_share_alert": 100,     # no share alerts while the chain is shorter than this
    "reorg_alert_depth": 3,
    "alert_cooldown_minutes": 360,
    "public_rows": 25,
    "output_json": "/opt/quidpay/website/public/hashrate-data/hashrate.json",
    "state_file": "/var/lib/quidpay-hashrate/state.json",
    "alert_log": "/var/log/quidpay-hashrate/alerts.log",
    "labels_file": "/etc/quidpay/miner-labels.conf",
    "telegram_file": "/etc/quidpay/hashrate-telegram.json",
}

KEEP_EXTRA_BLOCKS = 200        # blocks kept beyond the largest window, to measure reorgs
ISMINE_RECHECK_SECONDS = 86400
LABEL_RE = re.compile(r"^[A-Za-z0-9][A-Za-z0-9 _.\-]{0,39}$")


# --------------------------------------------------------------------------- helpers

def iso(ts=None):
    ts = time.time() if ts is None else ts
    return _dt.datetime.fromtimestamp(ts, _dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def log(msg):
    print(f"{iso()} {msg}", flush=True)


def atomic_write(path, text, mode=0o644):
    d = os.path.dirname(path) or "."
    os.makedirs(d, exist_ok=True)
    tmp = f"{path}.tmp-{os.getpid()}"
    with open(tmp, "w", encoding="utf-8") as f:
        f.write(text)
    os.chmod(tmp, mode)
    os.replace(tmp, path)


def short(addr):
    """An address shortened for the public page."""
    if len(addr) <= 18:
        return addr
    return addr[:8] + "…" + addr[-6:]


def pct(x):
    return f"{x:.1f}%"


def hashrate_text(h):
    if not h:
        return "n/a"
    units = ["H/s", "kH/s", "MH/s", "GH/s", "TH/s", "PH/s"]
    i = 0
    h = float(h)
    while h >= 1000 and i < len(units) - 1:
        h /= 1000
        i += 1
    return f"{h:.2f} {units[i]}"


# --------------------------------------------------------------------------- node

class NodeDown(Exception):
    """The node did not answer, or is still starting."""


class RpcError(Exception):
    def __init__(self, code, message):
        super().__init__(f"{message} ({code})")
        self.code = code
        self.message = message


class Node:
    def __init__(self, cfg):
        self.url = cfg["rpc_url"].rstrip("/")
        self.cookie = cfg["rpc_cookie"]
        self.user = cfg["rpc_user"]
        self.password = cfg["rpc_password"]
        self.timeout = cfg["rpc_timeout_seconds"]
        self.calls = 0

    def _auth(self):
        if self.user:
            pair = f"{self.user}:{self.password}"
        else:
            try:
                with open(self.cookie, encoding="utf-8") as f:
                    pair = f.read().strip()
            except OSError as e:
                raise NodeDown(f"cannot read the node's cookie {self.cookie}: {e.strerror or e}") from None
            if ":" not in pair:
                raise NodeDown(f"the cookie file {self.cookie} is not a node cookie")
        return "Basic " + base64.b64encode(pair.encode()).decode()

    def call(self, method, params=None, wallet=None):
        url = self.url + ("/wallet/" + urllib.parse.quote(wallet, safe="") if wallet else "/")
        body = json.dumps({"jsonrpc": "1.0", "id": "qh", "method": method, "params": params or []}).encode()
        req = urllib.request.Request(url, data=body, headers={
            "Content-Type": "application/json", "User-Agent": USER_AGENT, "Authorization": self._auth()})
        self.calls += 1
        try:
            with urllib.request.urlopen(req, timeout=self.timeout) as r:
                raw = r.read()
        except urllib.error.HTTPError as e:
            raw = e.read()
            if e.code == 401:
                raise NodeDown("the node refused the login (cookie or user/password)") from None
            if not raw.strip().startswith(b"{"):
                raise NodeDown(f"the node answered HTTP {e.code}") from None
        except (urllib.error.URLError, OSError, ValueError) as e:
            reason = getattr(e, "reason", e)
            raise NodeDown(f"no answer from {self.url}: {reason}") from None
        try:
            answer = json.loads(raw.decode("utf-8", "replace"), parse_float=decimal.Decimal)
        except ValueError:
            raise NodeDown("the node's answer is not JSON") from None
        err = answer.get("error") if isinstance(answer, dict) else None
        if err:
            code, message = err.get("code", 0), str(err.get("message", "error"))
            if code == -28:                      # still loading
                raise NodeDown(f"the node is starting: {message}")
            raise RpcError(code, message)
        if not isinstance(answer, dict) or "result" not in answer:
            raise NodeDown("the node's answer has no result")
        return answer["result"]


def coinbase_payouts(block):
    """[(address, quidlets)] for the coinbase outputs of a block that pay something."""
    txs = block.get("tx") or []
    if not txs or not isinstance(txs[0], dict):
        return []
    out = []
    for vout in txs[0].get("vout") or []:
        try:
            value = int((decimal.Decimal(str(vout.get("value", 0))) * COIN).to_integral_value())
        except (decimal.InvalidOperation, ValueError):
            continue
        if value <= 0:
            continue
        spk = vout.get("scriptPubKey") or {}
        addr = spk.get("address")
        if not addr:
            many = spk.get("addresses") or []
            addr = many[0] if many else "script:" + str(spk.get("type", "unknown"))
        out.append([str(addr), value])
    return out


# --------------------------------------------------------------------------- state, labels

def load_state(path):
    try:
        with open(path, encoding="utf-8") as f:
            state = json.load(f)
        if not isinstance(state, dict) or not isinstance(state.get("blocks", {}), dict):
            raise ValueError("unexpected content")
    except FileNotFoundError:
        state = {}
    except (OSError, ValueError) as e:
        log(f"state file {path} unusable ({e}); starting again")
        state = {}
    state.setdefault("blocks", {})
    state.setdefault("ismine", {})
    state.setdefault("conditions", {})
    state.setdefault("reorgs", [])
    return state


def load_labels(cfg, quiet=False):
    """address -> label from the private labels file. It is given to the timer
    by systemd as a credential; a root shell reads the file itself."""
    paths = []
    cred = os.environ.get("CREDENTIALS_DIRECTORY")
    if cred:
        paths.append(os.path.join(cred, "labels"))
    paths.append(cfg["labels_file"])
    for p in paths:
        try:
            with open(p, encoding="utf-8") as f:
                text = f.read()
        except OSError:
            continue
        labels, bad = {}, 0
        for line in text.splitlines():
            line = line.split("#", 1)[0].strip()
            if not line:
                continue
            if "=" in line:
                addr, label = (x.strip() for x in line.split("=", 1))
            else:
                parts = line.split(None, 1)
                addr, label = parts[0], (parts[1].strip() if len(parts) > 1 else "")
            if not addr or not LABEL_RE.match(label):
                bad += 1
                continue
            labels[addr] = label
        if not quiet:
            groups = len(set(labels.values()))
            log(f"labels: {len(labels)} address(es) in {groups} group(s)" + (f", {bad} line(s) not understood" if bad else ""))
        return labels
    return {}


# --------------------------------------------------------------------------- alerts

class Alerter:
    def __init__(self, cfg, state, dry=False, now=None):
        self.cfg, self.state, self.dry = cfg, state, dry
        self.now = now if now is not None else time.time()
        self.sent = []
        self.tg = None if dry else self._load_telegram()

    def _load_telegram(self):
        paths = []
        cred = os.environ.get("CREDENTIALS_DIRECTORY")
        if cred:
            paths.append(os.path.join(cred, "telegram"))
        paths.append(self.cfg["telegram_file"])
        for p in paths:
            try:
                with open(p, encoding="utf-8") as f:
                    t = json.load(f)
            except (OSError, ValueError):
                continue
            if isinstance(t, dict) and t.get("bot_token") and t.get("chat_id"):
                return {"bot_token": str(t["bot_token"]), "chat_id": str(t["chat_id"])}
            return None
        return None

    def _telegram(self, text):
        if not self.tg:
            return
        url = f"https://api.telegram.org/bot{self.tg['bot_token']}/sendMessage"
        data = urllib.parse.urlencode({"chat_id": self.tg["chat_id"], "text": text,
                                       "disable_web_page_preview": "true"}).encode()
        try:
            with urllib.request.urlopen(urllib.request.Request(url, data=data), timeout=15) as r:
                r.read()
        except Exception as e:                      # never let Telegram break a run, never print the URL
            log(f"telegram send failed: {e.__class__.__name__}")

    def _emit(self, text):
        self.sent.append(text)
        if self.dry:
            log(f"(check) would alert: {text}")
            return
        log(f"ALERT {text}")
        try:
            path = self.cfg["alert_log"]
            os.makedirs(os.path.dirname(path) or ".", exist_ok=True)
            with open(path, "a", encoding="utf-8") as f:
                f.write(f"{iso(self.now)} {text}\n")
        except OSError as e:
            log(f"could not write the alert log: {e.strerror or e}")
        self._telegram(f"QuidPay monitor: {text}")

    def event(self, text):
        """Something that happened once."""
        self._emit(text)

    def conditions(self, family, active):
        """Conditions that last. active: {key: text} of this family that hold now.
        A new one is sent at once, a lasting one again after the cooldown, and
        one that has ended is reported as cleared."""
        conds = self.state["conditions"]
        cooldown = float(self.cfg["alert_cooldown_minutes"]) * 60
        for key, text in active.items():
            c = conds.get(key)
            if c is None:
                conds[key] = {"since": self.now, "last": self.now, "text": text}
                self._emit(text)
            else:
                c["text"] = text
                if self.now - c.get("last", 0) >= cooldown:
                    c["last"] = self.now
                    self._emit(f"{text} (since {iso(c.get('since', self.now))})")
        for key in [k for k in conds if k.startswith(family + ":") and k not in active]:
            c = conds.pop(key)
            self._emit(f"Cleared: {c.get('text', key)}")


# --------------------------------------------------------------------------- chain scan

def check_reorg(node, state, tip, best_hash):
    """Compares the blocks read before with the chain now. Returns the number
    of blocks that were replaced (0 if none) and forgets them."""
    blocks = state["blocks"]
    if not blocks:
        return 0, None
    heights = sorted((int(h) for h in blocks), reverse=True)
    replaced, fork = 0, None
    for h in heights:
        if h > tip:
            # The chain is shorter than it was: this block is gone.
            replaced += 1
            fork = h
            del blocks[str(h)]
            continue
        now_hash = best_hash if h == tip else node.call("getblockhash", [h])
        if now_hash == blocks[str(h)]["hash"]:
            break
        replaced += 1
        fork = h
        del blocks[str(h)]
    return replaced, fork


def scan(node, state, cfg, tip, best_hash):
    """Brings the store of coinbase payouts up to the tip."""
    blocks = state["blocks"]
    span = max(cfg["windows"])
    first = max(1, tip - span + 1)
    fetched = 0
    for h in range(first, tip + 1):
        if str(h) in blocks:
            continue
        bhash = best_hash if h == tip else node.call("getblockhash", [h])
        block = node.call("getblock", [bhash, 2])
        blocks[str(h)] = {"hash": bhash, "time": int(block.get("time", 0)), "pay": coinbase_payouts(block)}
        fetched += 1
    keep_from = tip - span - KEEP_EXTRA_BLOCKS
    for h in [h for h in blocks if int(h) <= keep_from]:
        del blocks[h]
    return fetched


def find_pool_addresses(node, state, cfg, addresses, now):
    """Which payout addresses belong to the pool's wallet on this node."""
    wallet = cfg["pool_wallet"]
    known = state["ismine"]
    if not wallet:
        return set()
    problem = None
    for addr in sorted(addresses):
        if addr.startswith("script:"):
            continue
        entry = known.get(addr)
        if entry and (entry.get("mine") or now - entry.get("t", 0) < ISMINE_RECHECK_SECONDS):
            continue
        try:
            info = node.call("getaddressinfo", [addr], wallet=wallet)
            known[addr] = {"mine": bool(info.get("ismine")), "t": now}
        except RpcError as e:
            if e.code in (-18, -19, -32601, -35):    # wallet not found / not given / no wallet support / not loaded
                problem = e.message
                break
            known[addr] = {"mine": False, "t": now}  # not a valid address for the wallet
    if problem:
        log(f"pool wallet \"{wallet}\" not available on the node ({problem}); the pool is not singled out this run")
    for addr in [a for a in known if a not in addresses and not known[a].get("mine")]:
        del known[addr]
    return {a for a in addresses if known.get(a, {}).get("mine")}


def window_stats(state, tip, size):
    """Per-address share of the last `size` blocks. A block with several paid
    outputs is split between them by value."""
    blocks = state["blocks"]
    first = max(1, tip - size + 1)
    per, count, t_first, t_last = {}, 0, None, None
    for h in range(first, tip + 1):
        b = blocks.get(str(h))
        if not b:
            continue
        count += 1
        t_first = b["time"] if t_first is None else t_first
        t_last = b["time"]
        total = sum(v for _, v in b["pay"])
        if total <= 0:
            continue
        for addr, value in b["pay"]:
            e = per.setdefault(addr, {"blocks": 0.0, "value": 0})
            e["blocks"] += value / total
            e["value"] += value
    return {"size": size, "blocks": count, "from_height": first, "to_height": tip,
            "seconds": (t_last - t_first) if count > 1 else 0, "per_address": per}


def group(per_address, count, labels, pool, pool_name):
    """Two views of one window.
    private: labelled groups, the pool, and every other address on its own.
    public:  the pool, and every other address on its own. No labels."""
    def rows(assign):
        ents = {}
        for addr, e in per_address.items():
            kind, key, name = assign(addr)
            r = ents.setdefault((kind, key), {"kind": kind, "key": key, "name": name, "blocks": 0.0, "value": 0, "addresses": []})
            r["blocks"] += e["blocks"]
            r["value"] += e["value"]
            r["addresses"].append(addr)
        out = list(ents.values())
        for r in out:
            r["share"] = 100.0 * r["blocks"] / count if count else 0.0
            r["addresses"].sort()
        out.sort(key=lambda r: (-r["blocks"], r["key"]))
        return out

    def private(addr):
        if addr in labels:
            return "label", labels[addr], labels[addr]
        if addr in pool:
            return "pool", "pool", pool_name
        return "address", addr, addr

    def public(addr):
        if addr in pool:
            return "pool", "pool", pool_name
        return "address", addr, short(addr)

    return rows(private), rows(public)


def public_window(win, rows, net_hashps, limit):
    out_rows = []
    for r in rows[:limit]:
        out_rows.append({
            "kind": r["kind"],
            "name": r["name"],
            "blocks": round(r["blocks"], 2),
            "share_percent": round(r["share"], 2),
            "hashps_estimate": (float(net_hashps) * r["share"] / 100.0) if net_hashps else None,
        })
    rest = rows[limit:]
    if rest:
        out_rows.append({
            "kind": "others",
            "name": f"{len(rest)} other addresses",
            "blocks": round(sum(r["blocks"] for r in rest), 2),
            "share_percent": round(sum(r["share"] for r in rest), 2),
            "hashps_estimate": (float(net_hashps) * sum(r["share"] for r in rest) / 100.0) if net_hashps else None,
        })
    return {
        "window": win["size"], "blocks": win["blocks"], "from_height": win["from_height"], "to_height": win["to_height"],
        "seconds": win["seconds"], "payout_addresses": len(win["per_address"]),
        "top_share_percent": round(rows[0]["share"], 2) if rows else 0.0,
        "miners": out_rows,
    }


# --------------------------------------------------------------------------- one run

def run(cfg, dry=False, now=None):
    """One pass. Returns (exit code, public document or None, private tables)."""
    now = time.time() if now is None else now
    state = load_state(cfg["state_file"])
    alerter = Alerter(cfg, state, dry=dry, now=now)
    node = Node(cfg)
    windows = sorted(set(int(w) for w in cfg["windows"]))
    limit = float(cfg["share_alert_percent"])

    try:
        info = node.call("getblockchaininfo")
        tip, best = int(info["blocks"]), info["bestblockhash"]
        try:
            net_hashps = node.call("getnetworkhashps")
        except RpcError:
            net_hashps = None
        replaced, fork = check_reorg(node, state, tip, best)
        fetched = scan(node, state, cfg, tip, best)
        wins = {w: window_stats(state, tip, w) for w in windows}
        addresses = set()
        for w in wins.values():
            addresses.update(w["per_address"])
        pool = find_pool_addresses(node, state, cfg, addresses, now)
    except (NodeDown, RpcError, KeyError, TypeError, ValueError) as e:
        reason = str(e) if isinstance(e, (NodeDown, RpcError)) else f"unexpected answer from the node ({e.__class__.__name__}: {e})"
        log(f"node problem: {reason}")
        alerter.conditions("node", {"node:down": f"The QuidPay node is not answering: {reason}"})
        if not dry:
            mark_stale(cfg, now)
            save_state(cfg, state)
        return 1, None, {}

    alerter.conditions("node", {})

    # Reorganisations
    if replaced:
        entry = {"time": iso(now), "depth": replaced, "height": fork}
        state["reorgs"] = (state["reorgs"] + [entry])[-20:]
        text = f"Chain reorganisation: {replaced} block(s) replaced from height {fork}"
        if replaced >= int(cfg["reorg_alert_depth"]):
            alerter.event(text + f" (alert depth is {cfg['reorg_alert_depth']})")
        else:
            log(text + " (below the alert depth)")

    labels = load_labels(cfg, quiet=dry)
    tables, public_windows = {}, {}
    for w in windows:
        private, public = group(wins[w]["per_address"], wins[w]["blocks"], labels, pool, cfg["pool_name"])
        tables[w] = {"win": wins[w], "rows": private}
        public_windows[str(w)] = public_window(wins[w], public, net_hashps, int(cfg["public_rows"]))

    # Share alerts, on the short window. Labelled groups are private: they go
    # to the owner's alerts and never into the public file.
    aw = int(cfg["alert_window"]) if int(cfg["alert_window"]) in tables else windows[0]
    active, public_alerts = {}, []
    enough = tables[aw]["win"]["blocks"] >= int(cfg["min_blocks_for_share_alert"])
    if enough:
        for r in tables[aw]["rows"]:
            if r["share"] <= limit:
                continue
            n = tables[aw]["win"]["blocks"]
            if r["kind"] == "label":
                active["share:label:" + r["key"]] = (
                    f"Miner group \"{r['name']}\" ({len(r['addresses'])} address(es)) has {pct(r['share'])} "
                    f"of the last {n} blocks, above {limit:g}%")
            elif r["kind"] == "pool":
                active["share:pool"] = f"{cfg['pool_name']} has {pct(r['share'])} of the last {n} blocks, above {limit:g}%"
                public_alerts.append(f"{cfg['pool_name']} found {pct(r['share'])} of the last {n} blocks.")
            else:
                active["share:addr:" + r["key"]] = f"Address {r['key']} has {pct(r['share'])} of the last {n} blocks, above {limit:g}%"
                public_alerts.append(f"One address ({short(r['key'])}) found {pct(r['share'])} of the last {n} blocks.")
    alerter.conditions("share", active)

    tip_block = state["blocks"].get(str(tip), {})
    doc = {
        "generated": iso(now),
        "node_ok": True,
        "chain": info.get("chain"),
        "height": tip,
        "tip_time": iso(tip_block["time"]) if tip_block.get("time") else None,
        "difficulty": float(info["difficulty"]) if info.get("difficulty") is not None else None,
        "network_hashps": float(net_hashps) if net_hashps is not None else None,
        "share_alert_percent": limit,
        "alert_window": aw,
        "windows": public_windows,
        "alerts": public_alerts,
        "recent_reorgs": state["reorgs"][-5:],
    }
    top = tables[aw]["rows"][0] if tables[aw]["rows"] else None
    log(f"height {tip}, {fetched} new block(s) read, {node.calls} RPC call(s), "
        f"network {hashrate_text(net_hashps)}, "
        f"{len(tables[aw]['rows'])} miner(s) in the last {tables[aw]['win']['blocks']} blocks"
        + (f", largest {pct(top['share'])}" if top else ""))
    if not dry:
        save_state(cfg, state)
        try:
            atomic_write(cfg["output_json"], json.dumps(doc, indent=1) + "\n", 0o644)
        except OSError as e:
            log(f"ERROR: could not write {cfg['output_json']}: {e.strerror or e}. "
                "Is the website's hashrate-data folder there and owned by this user? Running install.sh again puts it back.")
            return 2, doc, tables
    return 0, doc, tables


def mark_stale(cfg, now):
    """Keeps the last published figures but says the node is not answering."""
    path = cfg["output_json"]
    try:
        with open(path, encoding="utf-8") as f:
            doc = json.load(f)
        if not isinstance(doc, dict):
            raise ValueError
    except (OSError, ValueError):
        doc = {"windows": {}, "alerts": [], "recent_reorgs": []}
    doc["node_ok"] = False
    doc["checked"] = iso(now)
    try:
        atomic_write(path, json.dumps(doc, indent=1) + "\n", 0o644)
    except OSError as e:
        log(f"could not write {path}: {e.strerror or e}")


def save_state(cfg, state):
    try:
        atomic_write(cfg["state_file"], json.dumps(state, separators=(",", ":")), 0o600)
    except OSError as e:
        log(f"could not write the state file {cfg['state_file']}: {e.strerror or e}")


# --------------------------------------------------------------------------- reports

def report(cfg):
    """The owner's view: full addresses and labels. Not for publishing."""
    code, doc, tables = run(cfg, dry=True)
    if code:
        return code
    print()
    print(f"QuidPay miner shares at height {doc['height']} ({doc['generated']}), network {hashrate_text(doc['network_hashps'])}")
    print("PRIVATE: full addresses and your own labels. Do not publish.")
    for w, t in tables.items():
        print()
        print(f"Last {t['win']['blocks']} blocks (heights {t['win']['from_height']} to {t['win']['to_height']}):")
        print(f"  {'share':>7}  {'blocks':>8}  {'QPAY':>14}  who")
        for r in t["rows"]:
            who = r["name"]
            if r["kind"] == "label":
                who = f"[{r['name']}] {len(r['addresses'])} address(es)"
            elif r["kind"] == "pool":
                who = f"[{r['name']}] {len(r['addresses'])} address(es) of the pool wallet"
            print(f"  {pct(r['share']):>7}  {r['blocks']:>8.2f}  {r['value'] / COIN:>14.4f}  {who}")
            if r["kind"] != "address":
                for a in r["addresses"]:
                    print(f"  {'':>7}  {'':>8}  {'':>14}    {a}")
    return 0


def peers(cfg):
    """The node's peers. The peer with the newest "last block" is the one that
    handed this node a new block most recently; watch which peer that is as
    blocks arrive to see where they come from first."""
    node = Node(cfg)
    try:
        plist = node.call("getpeerinfo")
        tip = node.call("getblockcount")
    except (NodeDown, RpcError) as e:
        print(f"node problem: {e}", file=sys.stderr)
        return 1
    now = time.time()

    def age(t):
        if not t:
            return "never"
        s = max(0, int(now - int(t)))
        if s < 120:
            return f"{s}s ago"
        if s < 7200:
            return f"{s // 60}m ago"
        return f"{s // 3600}h ago"

    plist = sorted(plist, key=lambda p: -int(p.get("last_block") or 0))
    print(f"{len(plist)} peer(s); this node is at height {tip}. Sorted by who last gave this node a new block.")
    print(f"{'last block':>11}  {'dir':<3}  {'start':>8}  {'synced':>8}  {'conn':>8}  {'addr':<47}  subver")
    for p in plist:
        synced = p.get("synced_blocks")
        print(f"{age(p.get('last_block')):>11}  {'in' if p.get('inbound') else 'out':<3}  "
              f"{str(p.get('startingheight', '')):>8}  {str(synced if synced is not None else ''):>8}  "
              f"{age(p.get('conntime')):>8}  {str(p.get('addr', '')):<47}  {p.get('subver', '')}")
    print()
    print("last block: when this peer last sent a block this node did not have yet (the first relay of it).")
    print("start: the peer's height when it connected. dir: in = it connected to this node, out = this node connected to it.")
    print("Run this a few times as blocks arrive: the peer that keeps showing the newest \"last block\" is where new blocks reach this node from first.")
    return 0


# --------------------------------------------------------------------------- main

def load_config(path):
    cfg = dict(DEFAULTS)
    try:
        with open(path, encoding="utf-8") as f:
            user = json.load(f)
    except FileNotFoundError:
        if path != DEFAULT_CONFIG:
            sys.exit(f"config file {path} not found")
        return cfg
    except (OSError, ValueError) as e:
        sys.exit(f"config file {path} cannot be read: {e}")
    if not isinstance(user, dict):
        sys.exit(f"config file {path} must be a JSON object")
    unknown = sorted(set(user) - set(DEFAULTS))
    if unknown:
        log(f"config: ignoring unknown setting(s) {', '.join(unknown)}")
    cfg.update({k: v for k, v in user.items() if k in DEFAULTS})
    try:
        cfg["windows"] = sorted(set(int(w) for w in cfg["windows"]))
        if not cfg["windows"] or min(cfg["windows"]) < 10 or max(cfg["windows"]) > 20000:
            raise ValueError("windows must be between 10 and 20000 blocks")
        for key in ("share_alert_percent", "alert_cooldown_minutes", "rpc_timeout_seconds"):
            cfg[key] = float(cfg[key])
        for key in ("alert_window", "min_blocks_for_share_alert", "reorg_alert_depth", "public_rows"):
            cfg[key] = int(cfg[key])
        if not 1 <= cfg["share_alert_percent"] <= 100 or cfg["reorg_alert_depth"] < 1 or cfg["public_rows"] < 1:
            raise ValueError("share_alert_percent, reorg_alert_depth or public_rows out of range")
    except (TypeError, ValueError) as e:
        sys.exit(f"config file {path}: {e}")
    return cfg


def main(argv=None):
    ap = argparse.ArgumentParser(description="QuidPay hashrate and miner-share monitor")
    ap.add_argument("--config", default=DEFAULT_CONFIG)
    ap.add_argument("--check", action="store_true", help="read the node and show the result; write and send nothing")
    ap.add_argument("--report", action="store_true", help="private report with full addresses and labels")
    ap.add_argument("--peers", action="store_true", help="list the node's peers, newest block relay first")
    ap.add_argument("--test-alert", action="store_true", help="send a test message through the alert path")
    ap.add_argument("--version", action="version", version=VERSION)
    args = ap.parse_args(argv)
    cfg = load_config(args.config)
    if args.peers:
        return peers(cfg)
    if args.report:
        return report(cfg)
    if args.test_alert:
        a = Alerter(cfg, {"conditions": {}})
        a.event("test alert. If you can read this, alerts work.")
        print("Telegram: " + ("sent (check the chat)" if a.tg else "not set up (no bot_token and chat_id); the alert went to the log only"))
        return 0
    code, doc, tables = run(cfg, dry=args.check)
    if args.check and doc:
        for w, pw in doc["windows"].items():
            print(f"  last {pw['blocks']} blocks: {pw['payout_addresses']} payout address(es), largest share {pw['top_share_percent']}%")
        print("CHECK OK: the node answers and the figures can be worked out. Nothing was written or sent.")
    return code


if __name__ == "__main__":
    sys.exit(main())
