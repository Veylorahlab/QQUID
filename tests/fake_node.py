"""A stand-in for quidpayd's JSON-RPC, for the tests: a chain in memory that
can be mined on, reorganised, stopped, and asked the same questions."""
import base64
import hashlib
import http.server
import json
import threading


class FakeChain:
    def __init__(self, cookie="__cookie__:secret", pool_addresses=(), wallet="pool"):
        self.cookie = cookie
        self.wallet = wallet            # None: the node has no such wallet
        self.pool_addresses = set(pool_addresses)
        self.blocks = []                # index = height; block 0 is the genesis block
        self.warmup = False
        self.broken_json = False
        self.peers = []
        self.calls = []
        self.salt = 0
        self.mine("genesis", time=1_798_761_600)

    def _hash(self, height, payouts):
        self.salt += 1
        return hashlib.sha256(f"{height}|{payouts}|{self.salt}".encode()).hexdigest()

    def mine(self, payouts, time=None, count=1):
        """payouts: an address, or [(address, QPAY)], for each new block."""
        for _ in range(count):
            h = len(self.blocks)
            pay = [(payouts, 50.0)] if isinstance(payouts, str) else list(payouts)
            t = time if time is not None else self.blocks[-1]["time"] + 60
            self.blocks.append({"height": h, "hash": self._hash(h, pay), "time": t, "pay": pay})

    def reorg(self, depth, payouts, new_blocks=None):
        """Replaces the last `depth` blocks with `new_blocks` (default depth) others."""
        del self.blocks[len(self.blocks) - depth:]
        self.mine(payouts, count=depth if new_blocks is None else new_blocks)

    @property
    def tip(self):
        return len(self.blocks) - 1

    def rpc(self, method, params, wallet):
        self.calls.append(method)
        if self.warmup:
            return None, {"code": -28, "message": "Loading block index…"}
        if method == "getblockchaininfo":
            b = self.blocks[-1]
            return {"chain": "main", "blocks": b["height"], "headers": b["height"], "bestblockhash": b["hash"],
                    "difficulty": 0.0123456, "initialblockdownload": False}, None
        if method == "getblockcount":
            return self.tip, None
        if method == "getnetworkhashps":
            return 52345.678, None
        if method == "getblockhash":
            h = params[0]
            if not isinstance(h, int) or h < 0 or h > self.tip:
                return None, {"code": -8, "message": "Block height out of range"}
            return self.blocks[h]["hash"], None
        if method == "getblock":
            for b in self.blocks:
                if b["hash"] == params[0]:
                    vout = [{"value": v, "n": i, "scriptPubKey": {"address": a, "type": "witness_v1_taproot"}}
                            for i, (a, v) in enumerate(b["pay"])]
                    # the witness commitment: a second output that pays nothing
                    vout.append({"value": 0.0, "n": len(vout), "scriptPubKey": {"type": "nulldata", "asm": "OP_RETURN aa21a9ed"}})
                    return {"hash": b["hash"], "height": b["height"], "time": b["time"],
                            "tx": [{"txid": "cb" + b["hash"][:10], "vin": [{"coinbase": "00"}], "vout": vout},
                                   {"txid": "ordinary", "vin": [], "vout": [{"value": 999.0, "n": 0, "scriptPubKey": {"address": "qp1notacoinbase"}}]}]}, None
            return None, {"code": -5, "message": "Block not found"}
        if method == "getaddressinfo":
            if wallet is None:
                return None, {"code": -19, "message": "Wallet file not specified"}
            if self.wallet is None or wallet != self.wallet:
                return None, {"code": -18, "message": "Requested wallet does not exist or is not loaded"}
            return {"address": params[0], "ismine": params[0] in self.pool_addresses, "iswatchonly": False}, None
        if method == "getpeerinfo":
            return self.peers, None
        return None, {"code": -32601, "message": "Method not found"}


class Handler(http.server.BaseHTTPRequestHandler):
    chain = None

    def log_message(self, *a):
        pass

    def do_POST(self):
        chain = self.chain
        body = self.rfile.read(int(self.headers.get("Content-Length", 0)))
        expected = "Basic " + base64.b64encode(chain.cookie.encode()).decode()
        if self.headers.get("Authorization") != expected:
            self.send_response(401)
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        if chain.broken_json:
            raw, status = b"<html>502 Bad Gateway</html>", 200
        else:
            req = json.loads(body)
            wallet = self.path[len("/wallet/"):] if self.path.startswith("/wallet/") else None
            result, error = chain.rpc(req["method"], req.get("params", []), wallet)
            raw = json.dumps({"result": result, "error": error, "id": req.get("id")}).encode()
            status = 200 if error is None else (404 if error["code"] in (-18, -19, -32601) else 500)
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(raw)))
        self.end_headers()
        self.wfile.write(raw)


class FakeNode:
    """The chain behind an HTTP port on 127.0.0.1."""
    def __init__(self, chain):
        self.chain = chain
        self.server = None
        self.port = None

    def start(self, port=0):
        handler = type("H", (Handler,), {"chain": self.chain})
        self.server = http.server.ThreadingHTTPServer(("127.0.0.1", port), handler)
        self.port = self.server.server_address[1]
        threading.Thread(target=self.server.serve_forever, daemon=True).start()
        return self

    def stop(self):
        if self.server:
            self.server.shutdown()
            self.server.server_close()
            self.server = None

    @property
    def url(self):
        return f"http://127.0.0.1:{self.port}"


if __name__ == "__main__":
    # A node to try things against by hand:  python3 tests/fake_node.py 17585 /tmp/fake.cookie
    import sys
    import time
    chain = FakeChain(pool_addresses={"qp1ppoolpoolpoolpoolpoolpoolpoolpoolpoolpoolpoolpool0001"})
    for i in range(1200):
        who = ["qp1paaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa0001", "qp1pbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb0002",
               "qp1pcccccccccccccccccccccccccccccccccccccccccccccccccccc0003", "qp1ppoolpoolpoolpoolpoolpoolpoolpoolpoolpoolpoolpool0001"][i % 7 % 4]
        chain.mine(who)
    chain.peers = [
        {"addr": "203.0.113.7:41410", "subver": "/Quidpay:1.1.0/", "inbound": False, "last_block": int(time.time()) - 20, "startingheight": 1100, "synced_blocks": 1200, "conntime": int(time.time()) - 5000},
        {"addr": "198.51.100.23:51822", "subver": "/Quidpay:1.1.0/", "inbound": True, "last_block": 0, "startingheight": 900, "synced_blocks": 1199, "conntime": int(time.time()) - 300},
    ]
    node = FakeNode(chain).start(int(sys.argv[1]) if len(sys.argv) > 1 else 17585)
    if len(sys.argv) > 2:
        open(sys.argv[2], "w").write(chain.cookie)
    print("fake node on", node.url, flush=True)
    while True:
        time.sleep(3600)
