#!/usr/bin/env python3
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or https://opensource.org/license/mit/.
"""SMT checks of the small gadgets of the signature proof's constraints.

Each gadget of contrib/signature-aggregation/src/airs.rs is written out here
as constraints over the Goldilocks field, and the Z3 solver is asked for a
counterexample: a witness that satisfies the constraints but breaks the
property the gadget is there for, or two different witnesses for the same
input. The expected answer is UNSAT (no such witness exists).

What "modelled faithfully" means here, and where it stops:

* A trace cell is an integer in [0, p), p = 2^64 - 2^32 + 1. A constraint
  `a = b` of the AIR is `a - b = k * p` for some integer k.
* A cell that the AIR sends to a range table is taken to lie in that range.
  This relies on the lookup argument of the proof system, which is not
  modelled (it is a probabilistic argument over an extension field).
* Where the AIR sends an expression to a range table and not a cell (the
  comparison of a remainder with Q), the value of the expression as a field
  element, that is the expression minus a multiple of p, is taken to lie in
  that range.
* `x * (x - 1) = 0` is taken to mean x is 0 or 1, and
  `x * (x - 16) * (x + 16) = 0` to mean x is 0, 16 or -16. That holds
  because p is prime, which this script checks.
* A product of a public value and a witness value is replaced by a fresh
  integer in the range such a product can take. That is all the wrap-around
  questions need, and it keeps the problems linear.

Not modelled, and why (see doc/audit/SOUNDNESS-KIT.md):

* The lookup and bus argument, FRI, and the Fiat-Shamir transcript: these
  are the proof system's, not small gadgets.
* That the transform table's wiring and twiddles compute the FIPS 204
  transform: 1,024 butterflies per transform, checked instead by the tests
  (every bus address written once and read once; honest traces agree with
  the reference transform).
* Hash rounds: there are none in the proof. Hashing is done outside it.

Usage: z3_gadgets.py [--timeout SECONDS] [--json FILE]
Exit status 0 only if every check gives its expected answer.
"""

import argparse
import hashlib
import json
import os
import re
import sys
import time

try:
    import z3
except ImportError:
    print("The z3-solver package is missing. Install it with:")
    print("    python3 -m pip install --user z3-solver")
    sys.exit(2)

HERE = os.path.dirname(os.path.abspath(__file__))
CRATE = os.path.join(HERE, "..", "signature-aggregation")

P = 2**64 - 2**32 + 1

# The constraint source this model was written against. If airs.rs changes,
# the model has to be read against it again and this value updated.
AIRS_SHA256 = "67867c870b919364cbdee7600d13fbf808b486db78ba8409b89c74a815a1d6d5"


def is_prime(n):
    """Deterministic Miller-Rabin for n < 3.3e24."""
    if n < 2:
        return False
    small = [2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37, 41]
    for q in small:
        if n % q == 0:
            return n == q
    d, s = n - 1, 0
    while d % 2 == 0:
        d //= 2
        s += 1
    for a in small:
        x = pow(a, d, n)
        if x in (1, n - 1):
            continue
        for _ in range(s - 1):
            x = x * x % n
            if x == n - 1:
                break
        else:
            return False
    return True


def read_constants():
    """Constants from the Rust source, so the model cannot drift from them."""
    ml = open(os.path.join(CRATE, "src", "mldsa.rs"), encoding="utf8").read()
    airs_src = open(os.path.join(CRATE, "src", "airs.rs"), encoding="utf8").read()

    def one(pattern, text):
        m = re.search(pattern, text)
        if not m:
            raise SystemExit(f"cannot find {pattern!r} in the source")
        return m

    q = int(one(r"pub const Q: u64 = (\d+);", ml).group(1))
    d = int(one(r"pub const D: u32 = (\d+);", ml).group(1))
    g1 = 1 << int(one(r"pub const GAMMA1: i64 = 1 << (\d+);", ml).group(1))
    one(r"pub const GAMMA2: i64 = \(Q as i64 - 1\) / 32;", ml)
    one(r"pub const ALPHA: i64 = 2 \* GAMMA2;", ml)
    kappa = 1 << int(one(r"pub const KAPPA_OFF: u64 = 1 << (\d+);", airs_src).group(1))
    one(r"pub const T_HI_MAX: u64 = \(Q - 1\) >> 12;", airs_src)
    one(r"k::<AB>\(4096\) \* \(AB::Expr::ONE - z\.clone\(\)\) - l\[0\]\.clone\(\)", airs_src)
    one(r"k::<AB>\(T_HI_MAX - 1\) \+ z - l\[1\]\.clone\(\)", airs_src)
    schemes = {}
    for m in re.finditer(
        r'Scheme \{ name: "(\d+)", k: (\d+), l: (\d+), tau: (\d+), beta: (\d+), omega: (\d+)', ml
    ):
        name, k, l, tau, beta, omega = m.groups()
        schemes[name] = dict(k=int(k), l=int(l), tau=int(tau), beta=int(beta), omega=int(omega))
    assert set(schemes) == {"65", "87"}, schemes
    digest = hashlib.sha256(re.sub(r"\s+", " ", airs_src).encode()).hexdigest()
    return dict(Q=q, D=d, GAMMA1=g1, GAMMA2=(q - 1) // 32, ALPHA=2 * ((q - 1) // 32),
                KAPPA_OFF=kappa, T_HI_MAX=(q - 1) >> 12, schemes=schemes, airs_sha256=digest)


C = read_constants()
Q, ALPHA, GAMMA2, GAMMA1, KAPPA_OFF = C["Q"], C["ALPHA"], C["GAMMA2"], C["GAMMA1"], C["KAPPA_OFF"]
T_HI_MAX = C["T_HI_MAX"]

RESULTS = []
TIMEOUT_MS = 120_000


class Gadget:
    """One solver context with helpers that mirror the AIR's building blocks."""

    def __init__(self, name):
        self.name = name
        self.cons = []
        self.n = 0

    def fresh(self, prefix):
        self.n += 1
        return z3.Int(f"{prefix}_{self.n}")

    def cell(self, name):
        """An unconstrained trace cell: any field element."""
        x = z3.Int(name)
        self.cons += [x >= 0, x < P]
        return x

    def ranged(self, name, bits):
        """A cell sent to the range table with `bits` bits."""
        x = z3.Int(name)
        self.cons += [x >= 0, x < 2**bits]
        return x

    def ranged_expr(self, expr, bits):
        """An expression sent to the range table with `bits` bits: its value
        as a field element is in the table."""
        e = self.fresh("looked_up")
        self.cons += [e >= 0, e < 2**bits, expr - e == self.k() * P]
        return e

    def boolean(self, name):
        """A cell under `assert_bool`."""
        x = z3.Int(name)
        self.cons += [z3.Or(x == 0, x == 1)]
        return x

    def k(self):
        """The multiple of p by which the two sides of one equation differ.

        Every equation in this file has, on each side, at most a few cells
        below p plus small terms, so the two sides differ by less than 8 p.
        Stating that bound loses no solutions and keeps the solver fast.
        """
        k = self.fresh("k")
        self.cons += [k >= -8, k <= 8]
        return k

    def eq(self, a, b):
        """`assert_eq(a, b)` in the field."""
        self.cons.append(a - b == self.k() * P)

    def eq_term(self, a, b):
        """The field equation as a term, for use inside Or."""
        return a - b == self.k() * P

    def mod_q(self, x, name):
        """x modulo Q as a fresh integer, with the quotient explicit."""
        r, d = z3.Int(name), self.fresh("div")
        self.cons += [r >= 0, r < Q, x == d * Q + r]
        return r

    def add(self, *c):
        self.cons += list(c)


def check(gadget, what, extra, expect="unsat", note=""):
    s = z3.Solver()
    s.set("timeout", TIMEOUT_MS)
    s.add(*gadget.cons)
    s.add(*extra)
    t = time.time()
    r = str(s.check())
    dt = time.time() - t
    ok = r == expect
    model = ""
    if r == "sat" and expect == "unsat":
        m = s.model()
        model = ", ".join(f"{d.name()}={m[d]}" for d in sorted(m.decls(), key=lambda d: d.name())
                          if not d.name().startswith("k_"))
    RESULTS.append(dict(gadget=gadget.name, check=what, expect=expect, got=r, ok=ok,
                        seconds=round(dt, 2), note=note, counterexample=model))
    flag = "ok  " if ok else "FAIL"
    print(f"  [{flag}] {what}: {r.upper()} (expected {expect.upper()}, {dt:.1f}s)"
          + (f"  -- {note}" if note else ""))
    if model:
        print(f"         counterexample: {model}")
    return ok


def compose(bits_, base):
    return sum(b * base**i for i, b in enumerate(bits_))


# ---------------------------------------------------------------------------
# Gadget 1: |z| <= gamma1 - beta - 1   (eval_sig, the loop over `sc.l`)
# ---------------------------------------------------------------------------

def z_cells(g, tag):
    lo = g.ranged(f"z_lo{tag}", 16)
    b = [g.boolean(f"z_b{i}{tag}") for i in range(4)]
    lo2 = g.ranged(f"z_lo2{tag}", 16)
    b2 = [g.boolean(f"z_c{i}{tag}") for i in range(4)]
    return lo, b, lo2, b2


def z_range(scheme):
    zb = GAMMA1 - C["schemes"][scheme]["beta"] - 1
    slack = (1 << 20) - 1 - 2 * zb
    print(f"z range, ML-DSA-{scheme} (bound {zb})")

    def build(g, tag=""):
        lo, b, lo2, b2 = z_cells(g, tag)
        z = lo + 65536 * compose(b, 2)
        g.eq(z + slack, lo2 + 65536 * compose(b2, 2))
        return z, [lo, *b, lo2, *b2]

    g = Gadget(f"z_range_{scheme}")
    z, cells = build(g)
    check(g, "the constraints can be satisfied at all", [], expect="sat")
    check(g, "z + bound = 0 has a witness", [z == 0], expect="sat")
    check(g, "z + bound = 2*bound has a witness", [z == 2 * zb], expect="sat")
    check(g, "no witness with z above the bound", [z > 2 * zb])
    check(g, "the value sent to the transform is in [Q - bound, Q + bound]",
          [z3.Or(z + Q - zb < Q - zb, z + Q - zb > Q + zb)])
    g2 = Gadget(f"z_range_{scheme}")
    za, ca = build(g2, "_a")
    zb_, cb = build(g2, "_b")
    check(g2, "one value, one witness",
          [g2.eq_term(za, zb_), z3.Or(*[x != y for x, y in zip(ca, cb)])])
    return 2 * zb + Q - zb  # largest value sent to the transform


# ---------------------------------------------------------------------------
# Gadget 2 and 3: decomposition of w and UseHint   (eval_sig, loop over `sc.k`)
# ---------------------------------------------------------------------------

def w_cells(g, tag="", weakened=False):
    c = {}
    c["slo"] = g.ranged(f"w_slo{tag}", 16)
    c["sb"] = [g.boolean(f"w_sb{i}{tag}") for i in range(2)]
    c["clo"] = g.ranged(f"w_clo{tag}", 16)
    c["cb"] = [g.boolean(f"w_cb{i}{tag}") for i in range(2)]
    c["pos"] = g.boolean(f"w_pos{tag}")
    c["r"] = [g.boolean(f"w_r{i}{tag}") for i in range(4)]
    c["e1"] = g.cell(f"w_e1{tag}")
    c["e"] = g.cell(f"w_e{tag}")
    c["h"] = g.boolean(f"w_h{tag}")
    c["hd"] = g.cell(f"w_hd{tag}")
    r, pos = c["r"], c["pos"]
    s = c["slo"] + 65536 * compose(c["sb"], 2)
    chk = c["clo"] + 65536 * compose(c["cb"], 2)
    # e1 = (1 - r0)(1 - r1);  e = e1 (1 - r2)(1 - r3)
    g.eq(c["e1"], z3.If(z3.And(r[0] == 0, r[1] == 0), 1, 0))
    g.eq(c["e"], z3.If(z3.And(r[2] == 0, r[3] == 0), c["e1"], 0))
    # s + 256 - e (1 - pos) = chk
    if weakened:
        g.eq(s + 255, chk)  # control only: lets s reach gamma2 in every case
    else:
        g.eq(s + 256 - z3.If(pos == 1, 0, c["e"]), chk)
    r1 = compose(r, 2)
    # w = r1 alpha + pos (2 s + 1) - s
    w = r1 * ALPHA + z3.If(pos == 1, 2 * s + 1, 0) - s
    # hd = h (2 pos - 1)
    g.eq(c["hd"], z3.If(c["h"] == 1, 2 * pos - 1, 0))
    c.update(s=s, r1=r1, w=w)
    c["all"] = [c["slo"], *c["sb"], c["clo"], *c["cb"], pos, *r, c["e1"], c["e"], c["h"], c["hd"]]
    return c


def fips_decompose(g, r, tag=""):
    """FIPS 204 Algorithm 36 for gamma2 = (q - 1) / 32, as Z3 terms.

    Division and remainder are written with explicit integers, which is the
    same thing and much faster for the solver.
    """
    a, b = z3.Int(f"spec_div{tag}"), z3.Int(f"spec_rem{tag}")
    g.add(b >= 0, b < ALPHA, a >= 0, a <= 16, r == a * ALPHA + b)  # b = r mod alpha
    r0 = z3.If(b > GAMMA2, b - ALPHA, b)
    hi = z3.If(b > GAMMA2, a + 1, a)  # (r - r0) / alpha
    wrap = hi == 16  # r - r0 = q - 1
    return z3.If(wrap, 0, hi), z3.If(wrap, r0 - 1, r0)


def decomposition():
    print("decomposition of w = r1 * alpha + r0")
    g = Gadget("decomposition")
    c = w_cells(g)
    r = g.mod_q(c["w"], "r")
    r1s, r0s = fips_decompose(g, r)
    r0c = z3.If(c["pos"] == 1, c["s"] + 1, -c["s"])
    check(g, "the constraints can be satisfied at all", [], expect="sat")
    check(g, "r1 is the one FIPS 204 Decompose gives", [c["r1"] != r1s])
    check(g, "r0 is the one FIPS 204 Decompose gives", [r0c != r0s])
    check(g, "the sign bit says whether r0 > 0", [(c["pos"] == 1) != (r0s > 0)])
    check(g, "e1 and e are bits, and e says whether r1 = 0",
          [z3.Or(z3.And(c["e1"] != 0, c["e1"] != 1), z3.And(c["e"] != 0, c["e"] != 1),
                 (c["e"] == 1) != (c["r1"] == 0))])
    top = Q + 15 * ALPHA + GAMMA2
    check(g, f"the value sent to the transform is in [1, {top}]",
          [z3.Or(c["w"] + Q < 1, c["w"] + Q > top)])
    for name, val in [("0", 0), ("Q - 1", Q - 1), ("gamma2", GAMMA2), ("gamma2 + 1", GAMMA2 + 1),
                      ("Q - gamma2 - 1", Q - GAMMA2 - 1), ("Q - gamma2", Q - GAMMA2)]:
        check(g, f"residue {name} has a witness", [r == val], expect="sat")
    g2 = Gadget("decomposition")
    a, b = w_cells(g2, "_a"), w_cells(g2, "_b")
    g2.add(a["h"] == b["h"])
    check(g2, "one residue modulo Q (and one hint bit), one witness",
          [a["w"] - b["w"] == g2.fresh("div") * Q, z3.Or(*[x != y for x, y in zip(a["all"], b["all"])])])
    return top


def use_hint():
    print("UseHint against the public commitment nibble")
    g = Gadget("use_hint")
    c = w_cells(g)
    w1 = z3.Int("w1_public")
    g.add(w1 >= 0, w1 < 16)
    x = c["r1"] + c["hd"] - w1
    # x (x - 16)(x + 16) = 0
    g.add(z3.Or(g.eq_term(x, 0), g.eq_term(x, 16), g.eq_term(x, -16)))
    r = g.mod_q(c["w"], "r")
    r1s, r0s = fips_decompose(g, r)
    up = z3.If(r1s == 15, 0, r1s + 1)  # (r1 + 1) mod 16
    down = z3.If(r1s == 0, 15, r1s - 1)  # (r1 - 1) mod 16
    spec = z3.If(c["h"] == 0, r1s, z3.If(r0s > 0, up, down))
    check(g, "the constraints can be satisfied at all", [], expect="sat")
    check(g, "the public nibble is FIPS 204 UseHint(h, r)", [w1 != spec])
    check(g, "a hint that wraps 15 -> 0 has a witness", [c["h"] == 1, c["r1"] == 15, w1 == 0], expect="sat")
    check(g, "a hint that wraps 0 -> 15 has a witness", [c["h"] == 1, c["r1"] == 0, w1 == 15], expect="sat")
    check(g, "without a hint the nibble is r1", [c["h"] == 0, w1 != c["r1"]])


# ---------------------------------------------------------------------------
# Gadget 4: at most omega hints, with the row selectors
# ---------------------------------------------------------------------------

def hint_count(scheme):
    k, omega = C["schemes"][scheme]["k"], C["schemes"][scheme]["omega"]
    print(f"hint count, ML-DSA-{scheme} (omega {omega})")
    g = Gadget(f"hint_count_{scheme}")
    total = z3.Int("hints_in_signature")
    g.add(total >= 0, total <= 256 * k)
    d = g.ranged("omega_minus_count", 12)
    g.eq(d, omega - total)
    check(g, f"exactly {omega} hints pass", [total == omega], expect="sat")
    check(g, "more than omega hints cannot pass the range check", [total > omega])

    # The running count over a table of two signatures of three rows each,
    # with the fixed selectors FIRST, LAST and ACT as the AIR uses them:
    #   when(FIRST):       hc = hsum
    #   when(ACT - LAST):  next.hc = hc + next.hsum
    #   range check of omega - hc, counted on LAST rows only
    g = Gadget(f"hint_count_{scheme}")
    rows, per = 6, 3
    h = [[g.boolean(f"h_{r}_{i}") for i in range(k)] for r in range(rows)]
    hc = [g.cell(f"hc_{r}") for r in range(rows)]
    hsum = [sum(h[r]) for r in range(rows)]
    for r in range(rows):
        first, last = r % per == 0, r % per == per - 1
        if first:
            g.eq(hc[r], hsum[r])
        if not last:  # ACT - LAST = 1
            g.eq(hc[r + 1], hc[r] + hsum[r + 1])
    sums = [sum(hsum[s * per:(s + 1) * per]) for s in range(2)]
    check(g, "the count on a signature's last row is the number of its own hints",
          [z3.Or(hc[per - 1] != sums[0], hc[2 * per - 1] != sums[1])])
    check(g, "the count does not run on from one signature into the next",
          [hc[per] != hsum[per]])


# ---------------------------------------------------------------------------
# Gadget 5 and 6: one modular product and one group of the transform table
# ---------------------------------------------------------------------------

def ntt_product(g, tag, x, xmax, compare=True, over_integers=False):
    """`mul` in eval_ntt: twiddle * x = q * Q + t, limbs range checked, and
    the remainder compared with Q through the zero flag and two lookups of
    expressions. `compare=False` leaves the comparison out (a control).
    `over_integers=True` states the product equation over the integers and
    not in the field; only for inputs for which the check "no wrap-around"
    has shown the two to be the same."""
    l = [g.ranged(f"limb{i}{tag}", 12) for i in range(3)] + [g.ranged(f"limb3{tag}", 16)]
    t = l[0] + 4096 * l[1]
    q = l[2] + 4096 * l[3]
    if compare:
        z = g.boolean(f"zero_flag{tag}")
        g.ranged_expr(4096 * (1 - z) - l[0], 12)
        g.ranged_expr(T_HI_MAX - 1 + z - l[1], 12)
        l.append(z)
    # The product of a fixed twiddle in [0, Q) and x in [0, xmax].
    prod = z3.Int(f"twiddle_times_x{tag}")
    g.add(prod >= 0, prod <= (Q - 1) * x, x >= 0, x <= xmax)
    if over_integers:
        g.add(prod == q * Q + t)
    else:
        g.eq(prod, q * Q + t)
    return prod, t, q, l


def transform(input_max):
    print(f"transform table: one product, inputs up to {input_max}")
    # Largest value in each double layer: a group adds at most 6 Q.
    bounds = [input_max + 6 * Q * i for i in range(5)]
    worst_x = bounds[3] + 3 * Q
    facts = [
        ("largest transform output fits the quotient's 28 bits", bounds[4] < 2**28),
        ("largest product twiddle * x is below the field size", (Q - 1) * worst_x < P),
        ("largest q * Q + t is below the field size", (2**28 - 1) * Q + Q - 1 < P),
        ("Q - 1 is the largest high limb times 2^12", T_HI_MAX * 4096 == Q - 1 and T_HI_MAX < 4096),
        ("largest honest quotient fits its limbs", (Q - 1) * worst_x // Q < 2**28),
        ("3 Q exceeds the largest remainder, so no value goes negative", 3 * Q >= Q - 1),
    ]
    g0 = Gadget("transform_bounds")
    for what, ok in facts:
        RESULTS.append(dict(gadget=g0.name, check=what, expect="true", got=str(ok).lower(), ok=ok,
                            seconds=0, note="integer arithmetic", counterexample=""))
        print(f"  [{'ok  ' if ok else 'FAIL'}] {what}: {ok}")

    g = Gadget("transform_product")
    x = z3.Int("x")
    prod, t, q, l = ntt_product(g, "", x, worst_x)
    check(g, "the constraints can be satisfied at all", [], expect="sat")
    check(g, "no wrap-around: the equation holds over the integers", [prod != q * Q + t])
    check(g, "the remainder is congruent to the product modulo Q", [g.mod_q(prod, "prod_mod_q") != g.mod_q(t, "t_mod_q")])
    g2 = Gadget("transform_product")
    x2 = z3.Int("x")
    # Two witnesses for one product. The equation is taken over the integers,
    # which the check just above allows for these inputs, and the difference
    # of the two quotients is given a name so the solver bounds it.
    pa, ta, qa, la = ntt_product(g2, "_a", x2, worst_x, over_integers=True)
    pb, tb, qb, lb = ntt_product(g2, "_b", x2, worst_x, over_integers=True)
    dq = z3.Int("quotient_difference")
    g2.add(pa == pb, dq == qa - qb)
    check(g2, "one product, one remainder modulo Q", [g2.mod_q(ta, "ta_mod_q") != g2.mod_q(tb, "tb_mod_q")])
    check(g2, "one remainder and quotient, one set of limbs",
          [ta == tb, qa == qb, z3.Or(*[a != b for a, b in zip(la, lb)])])
    check(g2, "one product, one remainder as an integer", [ta != tb])
    check(g2, "one product, one witness: limbs, quotient and zero flag",
          [z3.Or(*[a != b for a, b in zip(la, lb)])])

    print("transform table: the remainder is compared with Q")
    check(g, "the remainder is below Q", [t >= Q])
    check(g, "the zero flag is set exactly when the low limb is zero", [(l[4] == 1) != (l[0] == 0)])
    for what, val in (("0", 0), ("1", 1), ("4095", 4095), ("4096", 4096), ("Q - 4097", Q - 4097),
                      ("Q - 4096", Q - 4096), ("Q - 2", Q - 2), ("Q - 1", Q - 1)):
        check(g, f"remainder {what} has a witness", [t == val], expect="sat")
    for what, val in (("Q", Q), ("Q + 1", Q + 1), ("Q + 4095", Q + 4095), ("2^24 - 1", 2**24 - 1)):
        check(g, f"remainder {what} has no witness", [t == val])
    # Completeness: every remainder below Q has a zero flag that passes both
    # lookups. Asked as: is there a remainder below Q for which neither value
    # of the flag does?
    g3 = Gadget("transform_product")
    lo, hi = g3.ranged("limb0", 12), g3.ranged("limb1", 12)
    g3.add(lo + 4096 * hi < Q)

    def in_table(e):
        # e is an integer of absolute value far below p: as a field element
        # it is e, or e + p when negative, and only the first can be in the table.
        return z3.And(e >= 0, e < 4096)

    passes = [z3.And(in_table(4096 * (1 - z) - lo), in_table(T_HI_MAX - 1 + z - hi)) for z in (0, 1)]
    check(g3, "every remainder below Q passes with one value of the zero flag", [z3.Not(z3.Or(*passes))])
    check(g3, "no remainder below Q passes with both values of the zero flag", [z3.And(*passes)])

    print("transform table: one group of four butterflies")
    for layer in range(4):
        g = Gadget(f"transform_group_layer{layer}")
        b = bounds[layer]
        v = [z3.Int(f"v{i}") for i in range(4)]
        g.add(*[z3.And(x >= 0, x <= b) for x in v])
        up = 3 * Q
        _, t0, _, _ = ntt_product(g, "_0", v[2], b)
        _, t1, _, _ = ntt_product(g, "_1", v[3], b)
        y0, y1, y2, y3 = v[0] + t0, v[1] + t1, v[0] - t0 + up, v[1] - t1 + up
        _, t2, _, _ = ntt_product(g, "_2", y1, b + 3 * Q)
        _, t3, _, _ = ntt_product(g, "_3", y3, b + 3 * Q)
        outs = [y0 + t2, y0 - t2 + up, y2 + t3, y2 - t3 + up]
        check(g, f"double layer {layer}: inner values stay in [0, {b + 3 * Q}]",
              [z3.Or(*[z3.Or(y < 0, y > b + 3 * Q) for y in (y0, y1, y2, y3)])])
        check(g, f"double layer {layer}: outputs stay in [0, {bounds[layer + 1]}]",
              [z3.Or(*[z3.Or(o < 0, o > bounds[layer + 1]) for o in outs])])
    return bounds[4]


# ---------------------------------------------------------------------------
# Gadget 7: pointwise product in the transform domain
# ---------------------------------------------------------------------------

def pointwise(scheme, out_max):
    l_ = C["schemes"][scheme]["l"]
    print(f"pointwise product, ML-DSA-{scheme} ({l_} terms)")

    def build(g, tag=""):
        prods = []
        for i in range(l_):
            p_ = z3.Int(f"a{i}_times_zhat{i}{tag}")
            g.add(p_ >= 0, p_ <= (Q - 1) * out_max)
            prods.append(p_)
        u = z3.Int(f"u_public{tag}")
        wh = z3.Int(f"what{tag}")
        g.add(u >= 0, u < Q, wh >= 0, wh <= out_max)
        lo, hi = g.ranged(f"kappa_lo{tag}", 16), g.ranged(f"kappa_hi{tag}", 16)
        acc = sum(prods) - u - wh
        rhs = (lo + 65536 * hi - KAPPA_OFF) * Q
        g.eq(acc, rhs)
        return acc, rhs, lo, hi

    g = Gadget(f"pointwise_{scheme}")
    acc, rhs, lo, hi = build(g)
    check(g, "the constraints can be satisfied at all", [], expect="sat")
    check(g, "no wrap-around: the equation holds over the integers", [acc != rhs])
    check(g, "so A z^ - u - w^ is a multiple of Q", [g.mod_q(acc, "acc_mod_q") != 0])
    g2 = Gadget(f"pointwise_{scheme}")
    acc_a, _, lo_a, hi_a = build(g2, "_a")
    acc_b, _, lo_b, hi_b = build(g2, "_b")
    check(g2, "one sum, one quotient", [acc_a == acc_b, z3.Or(lo_a != lo_b, hi_a != hi_b)])
    lo_q = (-(Q - 1) - out_max) // Q + KAPPA_OFF
    hi_q = (l_ * (Q - 1) * out_max) // Q + KAPPA_OFF
    ok = 0 <= lo_q and hi_q < 2**32
    RESULTS.append(dict(gadget=g.name, check="every honest quotient fits its two 16-bit limbs",
                        expect="true", got=str(ok).lower(), ok=ok, seconds=0,
                        note="integer arithmetic", counterexample=""))
    print(f"  [{'ok  ' if ok else 'FAIL'}] every honest quotient fits its two 16-bit limbs: {ok}")


def controls():
    """Each gadget once more with one rule weakened. The solver must then
    find the hole: this shows the checks above are able to fail."""
    print("controls: deliberately weakened gadgets must be found broken")
    zb = GAMMA1 - C["schemes"]["65"]["beta"] - 1
    g = Gadget("control")
    lo, b, _, _ = z_cells(g, "")
    check(g, "z range without its second equation: z above the bound", [lo + 65536 * compose(b, 2) > 2 * zb],
          expect="sat")
    g = Gadget("control")
    a, b = w_cells(g, "_a", weakened=True), w_cells(g, "_b", weakened=True)
    g.add(a["h"] == b["h"])
    check(g, "decomposition with the remainder bound one too loose: two witnesses",
          [a["w"] - b["w"] == g.fresh("div") * Q, z3.Or(*[x != y for x, y in zip(a["all"], b["all"])])],
          expect="sat")
    g = Gadget("control")
    x = z3.Int("x")
    prod, t, q, _ = ntt_product(g, "", x, 2**42)
    check(g, "transform product with inputs up to 2^42: wrap-around", [prod != q * Q + t], expect="sat")
    g = Gadget("control")
    x = z3.Int("x")
    pa, ta, _, _ = ntt_product(g, "_a", x, 2**28, compare=False)
    pb, tb, _, _ = ntt_product(g, "_b", x, 2**28, compare=False)
    g.add(pa == pb)
    check(g, "transform product without the comparison with Q: two remainders", [ta != tb], expect="sat")
    g = Gadget("control")
    x = z3.Int("x")
    l = [g.ranged(f"limb{i}", 12) for i in range(2)]
    z = g.boolean("zero_flag")
    g.ranged_expr(T_HI_MAX - 1 + z - l[1], 12)
    check(g, "comparison with Q without the lookup of the low limb: remainder Q or more",
          [l[0] + 4096 * l[1] >= Q], expect="sat")
    g = Gadget("control")
    total = z3.Int("hints_in_signature")
    g.add(total >= 0, total <= 256 * 8)
    d = g.cell("omega_minus_count")
    g.eq(d, 55 - total)
    check(g, "hint count without its range check: more than omega hints", [total > 55], expect="sat")


def main():
    global TIMEOUT_MS
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--timeout", type=int, default=120, help="seconds per check")
    ap.add_argument("--json", help="write the results to this file")
    ap.add_argument("--print-source-hash", action="store_true")
    args = ap.parse_args()
    TIMEOUT_MS = args.timeout * 1000
    if args.print_source_hash:
        print(C["airs_sha256"])
        return 0

    print(f"z3 {z3.get_version_string()}; field p = 2^64 - 2^32 + 1; Q = {Q}")
    stale = C["airs_sha256"] != AIRS_SHA256
    prime = is_prime(P) and is_prime(Q)
    RESULTS.append(dict(gadget="setup", check="p and Q are prime", expect="true", got=str(prime).lower(),
                        ok=prime, seconds=0, note="", counterexample=""))
    print(f"  [{'ok  ' if prime else 'FAIL'}] p and Q are prime: {prime}")
    RESULTS.append(dict(gadget="setup", check="airs.rs is the version this model was written against",
                        expect="true", got=str(not stale).lower(), ok=not stale, seconds=0,
                        note="" if not stale else "re-read the model against airs.rs, then update AIRS_SHA256 "
                        "(z3_gadgets.py --print-source-hash)", counterexample=""))
    print(f"  [{'ok  ' if not stale else 'FAIL'}] airs.rs is the version this model was written against: {not stale}")

    z_top = max(z_range(s) for s in ("65", "87"))
    w_top = decomposition()
    use_hint()
    for s in ("65", "87"):
        hint_count(s)
    out_max = transform(max(z_top, w_top))
    for s in ("65", "87"):
        pointwise(s, out_max)
    controls()

    bad = [r for r in RESULTS if not r["ok"]]
    print()
    print(f"{'gadget':28} {'checks':>6} {'as expected':>11}")
    names = []
    for r in RESULTS:
        if r["gadget"] not in names:
            names.append(r["gadget"])
    for n in names:
        rs = [r for r in RESULTS if r["gadget"] == n]
        print(f"{n:28} {len(rs):6} {sum(r['ok'] for r in rs):11}")
    print()
    print(f"Z3 gadget checks: {len(RESULTS) - len(bad)} of {len(RESULTS)} as expected: "
          + ("PASS" if not bad else "FAIL"))
    for r in bad:
        print(f"  FAIL {r['gadget']}: {r['check']}: got {r['got']}, expected {r['expect']}")
    if args.json:
        with open(args.json, "w", encoding="utf8") as f:
            json.dump(dict(z3=z3.get_version_string(), airs_sha256=C["airs_sha256"], results=RESULTS), f, indent=1)
    return 0 if not bad else 1


if __name__ == "__main__":
    sys.exit(main())
