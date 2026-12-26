#!/usr/bin/env python3
# Copyright (c) 2026-present The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or https://opensource.org/license/mit/.
"""Round trip of the phone wallet's rules against a real node.

It drives libqpwallet (the library the app uses for keys and signatures)
through the same steps as mobile/app/lib/core: derive the addresses of a seed,
build a payment, compute the signature hash, sign, and hand the payment to a
node on a private chain. Nothing here comes from the node's wallet except the
answers it is compared with, so it shows that the address and witness formats
the app uses are the ones the node accepts.

Covered: everyday (ML-DSA-65) and large-amount (ML-DSA-87) addresses with
their recovery key, SLH-DSA savings addresses, vault addresses (both must
sign), a spend with the recovery key alone, change to a fresh address, and
the refusal of a vault spend with one signature.

Start a node first:

    quidpayd -regtest -pqrecoverykeys=1 -pqstrongschemes=1 -pqaddressesonly=1 \
        -rpcuser=dev -rpcpassword=devpass -txindex=1

    cmake -G Ninja -S mobile/native/src -B /tmp/qpwallet && cmake --build /tmp/qpwallet
    python3 mobile/native/test/regtest_roundtrip.py --lib /tmp/qpwallet/libqpwallet.so

With --vectors it prints the addresses pinned in mobile/app/test/core_test.dart
and needs no node.
"""

import argparse
import base64
import ctypes
import hashlib
import json
import os
import struct
import sys
import urllib.request

H = 0x80000000
ML_DSA_65, ML_DSA_87, SLH_DSA_128S = 0x0A, 0x0B, 0x0C
PURPOSE_WSH512, PURPOSE_GENERIC = 10087, 10007
SIGHASH_ALL = 1


# ---- libqpwallet ---------------------------------------------------------

class Native:
    def __init__(self, path):
        self.lib = ctypes.CDLL(path)
        self.lib.qpw_scheme_sizes.argtypes = [ctypes.c_uint8] + [ctypes.POINTER(ctypes.c_size_t)] * 3
        self.lib.qpw_derive_keypair.argtypes = [
            ctypes.c_char_p, ctypes.POINTER(ctypes.c_uint32),
            ctypes.c_char_p, ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t),
            ctypes.c_char_p, ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
        self.lib.qpw_sign64.argtypes = [
            ctypes.c_uint8, ctypes.c_char_p, ctypes.c_size_t, ctypes.c_char_p,
            ctypes.c_char_p, ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
        self.lib.qpw_verify64.argtypes = [
            ctypes.c_char_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_size_t]
        self.lib.qpw_seed_id.argtypes = [ctypes.c_char_p, ctypes.c_char_p]

    def sizes(self, scheme):
        a, b, c = ctypes.c_size_t(), ctypes.c_size_t(), ctypes.c_size_t()
        assert self.lib.qpw_scheme_sizes(scheme, a, b, c) == 1
        return a.value, b.value, c.value

    def seed_id(self, seed):
        out = ctypes.create_string_buffer(32)
        assert self.lib.qpw_seed_id(seed, out) == 1
        return out.raw

    def derive(self, seed, path):
        pk_len, sk_len, _ = self.sizes(path[2] & ~H)
        pk, sk = ctypes.create_string_buffer(pk_len), ctypes.create_string_buffer(sk_len)
        pk_n, sk_n = ctypes.c_size_t(), ctypes.c_size_t()
        arr = (ctypes.c_uint32 * 6)(*path)
        assert self.lib.qpw_derive_keypair(seed, arr, pk, pk_len, pk_n, sk, sk_len, sk_n) == 1
        return pk.raw[:pk_n.value], sk.raw[:sk_n.value]

    def sign(self, scheme, sk, msg64):
        cap = self.sizes(scheme)[2]
        sig, n = ctypes.create_string_buffer(cap), ctypes.c_size_t()
        assert self.lib.qpw_sign64(scheme, sk, len(sk), msg64, sig, cap, n) == 1
        return sig.raw[:n.value]

    def verify(self, pk, msg64, sig):
        return self.lib.qpw_verify64(pk, len(pk), msg64, sig, len(sig)) == 1


# ---- addresses (mobile/app/lib/core/keys.dart, address.dart) -------------

def path(purpose, coin, scheme, account, change, index):
    return [x | H for x in (purpose, coin, scheme, account, change, index)]


def push(data):
    n = len(data)
    if n <= 75:
        return bytes([n]) + data
    if n <= 0xff:
        return bytes([0x4c, n]) + data
    return bytes([0x4d, n & 0xff, n >> 8]) + data


class Script:
    """One wallet address: its witness script and the keys that sign for it."""

    def __init__(self, kind, witness_script, key_paths, required):
        self.kind = kind
        self.witness_script = witness_script
        self.key_paths = key_paths      # in script order
        self.required = required        # 0: single key, else m of the multisig
        self.program = hashlib.sha512(witness_script).digest()
        self.spk = bytes([0x51, 64]) + self.program


def single_script(native, seed, coin, scheme, change, index):
    p = path(PURPOSE_WSH512, coin, scheme, 0, change, index)
    pk, _ = native.derive(seed, p)
    return Script("single", push(pk) + b"\xac", [p], 0)


def recovery_script(native, seed, coin, scheme, change, index):
    """1-of-2: the everyday key, or the SLH-DSA recovery key."""
    main = path(PURPOSE_GENERIC, coin, scheme, scheme, change, index)
    rec = path(PURPOSE_GENERIC, coin, SLH_DSA_128S, scheme, change, index)
    ws = b"\x51" + push(native.derive(seed, main)[0]) + push(native.derive(seed, rec)[0]) + b"\x52\xae"
    return Script("recovery", ws, [main, rec], 1)


def vault_script(native, seed, coin, index):
    """2-of-2: an ML-DSA-87 key and an SLH-DSA key, both must sign."""
    a = path(PURPOSE_GENERIC, coin, ML_DSA_87, 0, 0, index)
    b = path(PURPOSE_GENERIC, coin, SLH_DSA_128S, 0, 0, index)
    ws = b"\x52" + push(native.derive(seed, a)[0]) + push(native.derive(seed, b)[0]) + b"\x52\xae"
    return Script("vault", ws, [a, b], 2)


CHARSET = "qpzry9x8gf2tvdw0s3jn54khce6mua7l"
BECH32M = 0x2bc830a3


def _polymod(values):
    gen = [0x3b6a57b2, 0x26508e6d, 0x1ea119fa, 0x3d4233dd, 0x2a1462b3]
    chk = 1
    for v in values:
        b = chk >> 25
        chk = (chk & 0x1ffffff) << 5 ^ v
        for i in range(5):
            chk ^= gen[i] if ((b >> i) & 1) else 0
    return chk


def address(hrp, program):
    data, acc, bits = [1], 0, 0
    for byte in program:
        acc = (acc << 8) | byte
        bits += 8
        while bits >= 5:
            bits -= 5
            data.append((acc >> bits) & 31)
    if bits:
        data.append((acc << (5 - bits)) & 31)
    hrp_exp = [ord(c) >> 5 for c in hrp] + [0] + [ord(c) & 31 for c in hrp]
    pm = _polymod(hrp_exp + data + [0] * 6) ^ BECH32M
    return hrp + "1" + "".join(CHARSET[d] for d in data + [(pm >> 5 * (5 - i)) & 31 for i in range(6)])


# ---- transactions (mobile/app/lib/core/tx.dart) --------------------------

def compact(n):
    if n < 253:
        return bytes([n])
    if n <= 0xffff:
        return b"\xfd" + struct.pack("<H", n)
    return b"\xfe" + struct.pack("<I", n)


def var_bytes(b):
    return compact(len(b)) + b


class Tx:
    def __init__(self, inputs, outputs):
        self.inputs = inputs        # (txid hex, vout)
        self.outputs = outputs      # (value, script)
        self.witness = [[] for _ in inputs]
        self.sequence = 0xfffffffd

    def outpoint(self, i):
        txid, vout = self.inputs[i]
        return bytes.fromhex(txid)[::-1] + struct.pack("<I", vout)

    def serialize(self, with_witness=True):
        wit = with_witness and any(self.witness)
        out = struct.pack("<I", 2) + (b"\x00\x01" if wit else b"") + compact(len(self.inputs))
        for i in range(len(self.inputs)):
            out += self.outpoint(i) + b"\x00" + struct.pack("<I", self.sequence)
        out += compact(len(self.outputs))
        for value, script in self.outputs:
            out += struct.pack("<q", value) + var_bytes(script)
        if wit:
            for items in self.witness:
                out += compact(len(items)) + b"".join(var_bytes(x) for x in items)
        return out + struct.pack("<I", 0)

    @property
    def txid(self):
        return hashlib.sha256(hashlib.sha256(self.serialize(False)).digest()).digest()[::-1].hex()

    @property
    def vsize(self):
        return (len(self.serialize(False)) * 3 + len(self.serialize()) + 3) // 4


def sha512(b):
    return hashlib.sha512(b).digest()


def sighash512(tx, index, script_code, spent):
    """Mirrors SignatureHash512() in src/script/interpreter.cpp (SIGHASH_ALL)."""
    tag = sha512(b"QuidpaySighashV1_512")
    prevouts = b"".join(tx.outpoint(i) for i in range(len(tx.inputs)))
    amounts = b"".join(struct.pack("<q", v) for v, _ in spent)
    scripts = b"".join(var_bytes(s) for _, s in spent)
    sequences = struct.pack("<I", tx.sequence) * len(tx.inputs)
    outputs = b"".join(struct.pack("<q", v) + var_bytes(s) for v, s in tx.outputs)
    msg = (tag + tag + struct.pack("<I", 2) + sha512(prevouts) + sha512(amounts) + sha512(scripts) +
           sha512(sequences) + tx.outpoint(index) + var_bytes(script_code) + struct.pack("<q", spent[index][0]) +
           struct.pack("<I", tx.sequence) + sha512(outputs) + struct.pack("<I", 0) + struct.pack("<i", SIGHASH_ALL))
    return sha512(msg)


def witness_item_sizes(native, script, with_recovery_key=False):
    """Sizes of the witness items of a spend, known before signing."""
    def sig(p):
        return native.sizes(p[2] & ~H)[2] + 1
    ws = len(script.witness_script)
    if script.required == 0:
        return [sig(script.key_paths[0]), ws]
    if script.required == 1:
        return [0, sig(script.key_paths[1 if with_recovery_key else 0]), ws]
    return [0] + [sig(p) for p in script.key_paths] + [ws]


def estimate_vsize(input_item_sizes, output_script_lens):
    n = len(input_item_sizes)
    base = 4 + len(compact(n)) + n * 41 + len(compact(len(output_script_lens))) + 4
    base += sum(8 + len(compact(x)) + x for x in output_script_lens)
    witness = 2
    for items in input_item_sizes:
        witness += len(compact(len(items))) + sum(len(compact(x)) + x for x in items)
    return (base * 4 + witness + 3) // 4


def sign_input(native, seed, tx, index, script, spent, with_recovery_key=False, drop_signature=None):
    msg = sighash512(tx, index, script.witness_script, spent)

    def sig(p):
        pk, sk = native.derive(seed, p)
        s = native.sign(p[2] & ~H, sk, msg)
        assert native.verify(pk, msg, s)
        return s + bytes([SIGHASH_ALL])

    if script.required == 0:
        items = [sig(script.key_paths[0])]
    elif script.required == 1:
        items = [b"", sig(script.key_paths[1 if with_recovery_key else 0])]
    else:
        sigs = [sig(p) for p in script.key_paths]
        if drop_signature is not None:
            del sigs[drop_signature]
        items = [b""] + sigs
    tx.witness[index] = items + [script.witness_script]


# ---- node ----------------------------------------------------------------

class Node:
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
        sys.exit(1)


def vectors(native):
    seed = bytes(range(32))
    print("seed id", native.seed_id(seed).hex())
    for name, hrp, coin in (("regtest", "rq", 1), ("main", "qp", 6868)):
        print(name)
        for label, s in (
            ("everyday 0/0", recovery_script(native, seed, coin, ML_DSA_65, 0, 0)),
            ("everyday 0/1", recovery_script(native, seed, coin, ML_DSA_65, 0, 1)),
            ("everyday 1/0", recovery_script(native, seed, coin, ML_DSA_65, 1, 0)),
            ("large 0/0", recovery_script(native, seed, coin, ML_DSA_87, 0, 0)),
            ("savings 0/0", single_script(native, seed, coin, SLH_DSA_128S, 0, 0)),
            ("vault 0", vault_script(native, seed, coin, 0)),
            ("vault 1", vault_script(native, seed, coin, 1)),
        ):
            print("  %-13s %s" % (label, address(hrp, s.program)))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--lib", default=os.environ.get("QPWALLET_LIB", "/tmp/qpwallet/libqpwallet.so"))
    ap.add_argument("--rpc", default="http://127.0.0.1:17595")
    ap.add_argument("--rpcuser", default="dev")
    ap.add_argument("--rpcpassword", default="devpass")
    ap.add_argument("--vectors", action="store_true", help="print the pinned addresses and stop")
    args = ap.parse_args()
    native = Native(args.lib)
    if args.vectors:
        vectors(native)
        return

    node = Node(args.rpc, args.rpcuser, args.rpcpassword)
    info = node.call("getblockchaininfo")
    check(info["chain"] == "regtest", "the node is on a private chain")
    hrp, coin = "rq", 1
    seed = os.urandom(32)
    tag = seed[:4].hex()

    # A node wallet restored from the same seed must agree on every address.
    twin = "twin-" + tag
    node.call("createwallet", twin, False, True)
    seed_id = node.call("importpqhdseed", seed.hex(), wallet=twin)["seed_id"]
    check(seed_id == native.seed_id(seed).hex(), "seed id matches the node")
    node.call("setpqhdseed", seed_id, wallet=twin)

    everyday = [recovery_script(native, seed, coin, ML_DSA_65, 0, i) for i in range(2)]
    large = recovery_script(native, seed, coin, ML_DSA_87, 0, 0)
    savings = single_script(native, seed, coin, SLH_DSA_128S, 0, 0)
    vault = vault_script(native, seed, coin, 0)
    change = [recovery_script(native, seed, coin, ML_DSA_65, 1, i) for i in range(3)]

    check(node.call("getnewaddress", wallet=twin) == address(hrp, everyday[0].program),
          "everyday address (ML-DSA-65 with recovery key) matches the node's default")
    check(node.call("getnewaddress", wallet=twin) == address(hrp, everyday[1].program), "second everyday address")
    check(node.call("getnewaddress", "", "bech32pq", "ml-dsa-87", wallet=twin) == address(hrp, large.program),
          "large-amount address (ML-DSA-87 with recovery key)")
    check(node.call("getnewaddress", "", "bech32pq", "slh-dsa-128s", wallet=twin) == address(hrp, savings.program),
          "savings address (SLH-DSA-128s)")
    check(node.call("getnewvaultaddress", wallet=twin) == address(hrp, vault.program),
          "vault address (both must sign)")
    check(node.call("getrawchangeaddress", wallet=twin) == address(hrp, change[0].program), "change address")
    try:
        node.call("getnewaddress", "", "legacy", wallet=twin)
        check(False, "the node refuses an old-style address")
    except RuntimeError:
        check(True, "the node refuses an old-style address")

    # Fund every kind from a node wallet.
    funder = "funder"
    if funder not in node.call("listwallets"):
        try:
            node.call("loadwallet", funder)
        except RuntimeError:
            node.call("createwallet", funder)
    mine_to = node.call("getnewaddress", wallet=funder)
    if node.call("getbalance", wallet=funder) < 50:
        node.call("generatetoaddress", 110, mine_to)
    coins = {}
    for name, s in (("everyday", everyday[0]), ("everyday2", everyday[1]), ("large", large),
                    ("savings", savings), ("vault", vault), ("vault2", vault)):
        txid = node.call("sendtoaddress", address(hrp, s.program), 5, wallet=funder)
        raw = node.call("getrawtransaction", txid, True)
        vout = next(o["n"] for o in raw["vout"] if o["scriptPubKey"]["hex"] == s.spk.hex())
        coins[name] = (txid, vout, 500000000, s)
    node.call("generatetoaddress", 1, mine_to)
    check(float(node.call("getbalance", wallet=twin)) == 30.0, "the restored node wallet sees all six payments")

    fee_rate = 2  # quidlets per virtual byte, the node's default without fee history
    dest = bytes.fromhex(node.call("getaddressinfo", mine_to, wallet=funder)["scriptPubKey"])

    def pay(names, change_script, with_recovery_key=False, drop_signature=None):
        ins = [coins[n] for n in names]
        sizes = [witness_item_sizes(native, c[3], with_recovery_key) for c in ins]
        vsize = estimate_vsize(sizes, [len(dest), len(change_script.spk)])
        fee = vsize * fee_rate
        total = sum(c[2] for c in ins)
        tx = Tx([(c[0], c[1]) for c in ins], [(100000000, dest), (total - 100000000 - fee, change_script.spk)])
        spent = [(c[2], c[3].spk) for c in ins]
        for i, c in enumerate(ins):
            sign_input(native, seed, tx, i, c[3], spent, with_recovery_key, drop_signature)
        return tx, vsize, fee

    def accepted(tx):
        res = node.call("testmempoolaccept", [tx.serialize().hex()])[0]
        return res["allowed"], res

    tx, vsize, fee = pay(["everyday"], change[0])
    ok, res = accepted(tx)
    check(ok, "everyday spend is accepted (%d vB, fee %d quidlets)" % (tx.vsize, fee))
    check(tx.vsize == vsize, "size worked out before signing is exact")
    check(res["vsize"] == vsize and round(res["fees"]["base"] * 1e8) == fee, "the node counts the same size and fee")
    check(node.call("sendrawtransaction", tx.serialize().hex()) == tx.txid, "broadcast returns the id worked out here")

    tx, vsize, fee = pay(["large", "savings"], change[1])
    ok, _ = accepted(tx)
    check(ok and tx.vsize == vsize, "ML-DSA-87 and SLH-DSA coins spent together (%d vB)" % vsize)
    node.call("sendrawtransaction", tx.serialize().hex())

    tx, vsize, fee = pay(["vault"], change[2])
    ok, _ = accepted(tx)
    check(ok and tx.vsize == vsize, "vault spend with both signatures is accepted (%d vB)" % vsize)
    node.call("sendrawtransaction", tx.serialize().hex())

    for drop, name in ((0, "ML-DSA-87"), (1, "SLH-DSA")):
        tx, _, _ = pay(["vault2"], change[2], drop_signature=drop)
        ok, _ = accepted(tx)
        check(not ok, "vault spend without the %s signature is refused" % name)

    tx, vsize, fee = pay(["everyday2"], change[2], with_recovery_key=True)
    ok, _ = accepted(tx)
    check(ok and tx.vsize == vsize, "everyday coin spent with its recovery key alone (%d vB)" % vsize)

    node.call("generatetoaddress", 1, mine_to)
    spent_ok = all(node.call("gettxout", coins[n][0], coins[n][1]) is None
                   for n in ("everyday", "large", "savings", "vault"))
    check(spent_ok, "the four payments are in a block")
    # 30 received, 4 coins of 5 spent with 1 sent away each time over 3 payments.
    balance = float(node.call("getbalance", wallet=twin))
    check(10.0 + 17.0 - 0.001 < balance < 27.0, "the restored node wallet sees the change (%s QPAY)" % balance)
    reuse = node.call("getaddressinfo", address(hrp, everyday[0].program), wallet=twin)
    warned = len(reuse.get("warnings", [])) > 0
    check(warned, "the node marks the spent address as used before")
    print("all checks passed")


if __name__ == "__main__":
    main()
