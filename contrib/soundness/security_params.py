#!/usr/bin/env python3
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or https://opensource.org/license/mit/.
"""Security level of the proof system's settings, recomputed from the code.

Reads the settings the network accepts (`PROFILES` in
contrib/signature-aggregation/src/ffi.rs) and the field, extension and hash
(src/lib.rs), computes the soundness level in bits with the published
formulas below, and compares the result with the level the documents claim.

Symbols: rho = 1/blowup; s = number of queries; g = proof-of-work bits before
the queries; |F| = size of the challenge field; N = size of the largest
evaluation domain (largest table times the blowup); L = number of columns
batched into one FRI instance; a = folding arity.

1. Conjectured.
   ethSTARK documentation, eprint 2021/582, section 5.10.1: each query gives
   log2(1/rho) bits, so the level is  g + s * log2(1/rho), capped by the
   field and by the hash. This rests on the conjecture that Reed-Solomon
   codes have proximity gaps up to capacity. In its strongest form that
   conjecture does not hold (eprint 2025/2010, "On the Distribution of the
   Distances of Random Words", which proposes a weaker replacement), so this
   figure is an upper bound on what anyone may claim, not a security level.

2. Proven, unique-decoding radius, delta = (1 - rho) / 2.
   Each query gives log2(2 / (1 + rho)) bits. Commit phase: about
   log2|F| - log2(N * L * a) bits (Ben-Sasson, Carmon, Ishai, Kopparty,
   Saraf, "Proximity Gaps for Reed-Solomon Codes", eprint 2020/654,
   Theorems 1.2 and 1.4 in the unique-decoding case).

3. Proven, list decoding up to the Johnson bound,
   delta = 1 - sqrt(rho) * (1 + 1/(2m)), for an integer m >= 3.
   Each query gives -log2(sqrt(rho) * (1 + 1/(2m))) bits. The commit phase
   pays for the proximity gap, with one of two bounds:
     (a) eprint 2020/654, Theorem 1.2 / 1.5: an error of
         (m + 1/2)^7 * N^2 * max(L, a - 1) / (3 * rho^(3/2) * |F|).
     (b) the bound in the security calculator of the proof library
         (crate p3-security 0.8, which cites eprint 2026/2056, Theorem 5.12):
         8 * N * (m + 1/2)^3 * max(L, a - 1) / (3 * rho * |F|).
         It is copied here from that calculator's source. It is recent; a
         reviewer should confirm it against the paper.
   plus the out-of-domain sampling term with list size
   l = (m + 1/2) / sqrt(rho):  l^2 * d * N / |F|  (eprint 2024/1553, Thm 2).
   m is chosen to make the smaller of query and commit level as large as
   possible, as a prover-independent analysis may.

Every figure is capped by the hash: a 256-bit digest gives 128 bits against
collisions.

The claim is "128 bits by the library's proven estimate" (README of the
proof library, doc/stark-aggregation-design.md, ffi.rs). So the check is:
PASS if, for every setting the network accepts, formula 1 and formula 3(b)
reach the claimed level. Formula 2 and 3(a) are printed for the reviewer and
do not decide the result; a note is printed where they fall short.

Usage: security_params.py [--log-rows N ...] [--columns L] [--library]
  --library also runs the library's own calculator (cargo run --bin security)
  and checks the lines for the network's settings.
"""

import argparse
import json
import math
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.join(HERE, "..", "..")
CRATE = os.path.join(REPO, "contrib", "signature-aggregation")

GOLDILOCKS = 2**64 - 2**32 + 1


def read_code():
    ffi = open(os.path.join(CRATE, "src", "ffi.rs"), encoding="utf8").read()
    lib = open(os.path.join(CRATE, "src", "lib.rs"), encoding="utf8").read()
    block = re.search(r"pub const PROFILES: \[Params; (\d+)\] = \[(.*?)\];", ffi, re.S)
    if not block:
        raise SystemExit("cannot find PROFILES in ffi.rs")
    profiles = []
    for m in re.finditer(
        r"Params \{ log_blowup: (\d+), queries: (\d+), query_pow: (\d+), log_arity: (\d+), log_final: (\d+) \}",
        block.group(2),
    ):
        profiles.append(dict(zip(("log_blowup", "queries", "query_pow", "log_arity", "log_final"),
                                 map(int, m.groups()))))
    if len(profiles) != int(block.group(1)):
        raise SystemExit("could not read every entry of PROFILES")
    default = int(re.search(r"pub const DEFAULT_PROFILE: u8 = (\d+);", ffi).group(1))

    if "pub type Val = Goldilocks;" not in lib:
        raise SystemExit("the base field is no longer Goldilocks: update this script")
    ext = re.search(r"pub type Challenge = (\w+)<Val>;", lib).group(1)
    degree = {"CubicTrinomialExtensionField": 3, "BinomialExtensionField": None}.get(ext)
    if degree is None:
        raise SystemExit(f"unknown extension field {ext}: update this script")
    if "Keccak256Hash" not in lib or "KeccakF, 25, 17, 4" not in lib:
        raise SystemExit("the hash settings changed: update this script")
    digest_bits = 4 * 64  # MerkleTreeMmcs<..., 2, 4> of u64 words
    other_pow = {k: int(re.search(rf"{k}: (\d+),", lib).group(1))
                 for k in ("batch_proof_of_work_bits", "commit_proof_of_work_bits")}
    separator = re.search(r'from_hasher\(b"([^"]+)"', lib).group(1)
    return dict(profiles=profiles, default=default, extension=ext, degree=degree,
                field_bits=degree * math.log2(GOLDILOCKS), digest_bits=digest_bits,
                other_pow=other_pow, separator=separator)


def read_claim():
    """The level the documents state, and where."""
    found = []
    for rel in ("contrib/signature-aggregation/README.md", "doc/stark-aggregation-design.md",
                "contrib/signature-aggregation/src/ffi.rs", "doc/audit/REVIEW-PACK.md"):
        try:
            text = open(os.path.join(REPO, rel), encoding="utf8").read()
        except OSError:
            continue
        for m in re.finditer(r"(\d+)[- ]bit(?:s)?\b[^.\n]{0,60}", text):
            n = int(m.group(1))
            if n in (100, 128, 192, 256) and re.search(r"security|setting|estimate|proven|reach", m.group(0)):
                found.append((rel, n))
        for m in re.finditer(r"reach(?:es)? (\d+) bits", text):
            found.append((rel, int(m.group(1))))
    levels = sorted({n for _, n in found})
    return levels, found


def levels(p, c, log_rows, columns):
    rho_bits = p["log_blowup"]
    rho = 2.0 ** -rho_bits
    s, g = p["queries"], p["query_pow"]
    arity = 2 ** p["log_arity"]
    fbits = c["field_bits"]
    log_n = log_rows + rho_bits
    batch = math.log2(max(columns, arity - 1))
    hash_cap = c["digest_bits"] / 2
    out = {}

    conj_q = g + s * rho_bits
    conj_f = fbits - log_n - batch
    out["conjectured"] = dict(query=conj_q, commit=conj_f, level=min(conj_q, conj_f, hash_cap))

    ud_q = g + s * math.log2(2 / (1 + rho))
    ud_c = fbits - log_n - batch - math.log2(arity)
    out["unique_decoding"] = dict(query=ud_q, commit=ud_c, level=min(ud_q, ud_c, hash_cap))

    max_degree = 8  # the constraints are packed up to the blowup, at most 8
    for key, commit in (
        ("johnson_2020_654", lambda m: fbits - (7 * math.log2(m + 0.5) + 2 * log_n + batch
                                                - math.log2(3) + 1.5 * rho_bits)),
        ("johnson_library", lambda m: fbits - (3 + log_n + 3 * math.log2(m + 0.5) + batch
                                               - math.log2(3) + rho_bits)),
    ):
        best = None
        for m in range(3, 1001):
            q = g + s * -math.log2(math.sqrt(rho) * (1 + 1 / (2 * m)))
            cm = commit(m)
            ood = fbits - (2 * math.log2((m + 0.5) / math.sqrt(rho)) + math.log2(max_degree) + log_n)
            lvl = min(q, cm, ood)
            if best is None or lvl > best["raw"]:
                best = dict(m=m, query=q, commit=min(cm, ood), raw=lvl)
        best["level"] = min(best["raw"], hash_cap)
        out[key] = best
    return out


def library_estimate(profiles):
    """Runs the library's own calculator and returns its lines per setting."""
    r = subprocess.run(["cargo", "run", "--release", "--quiet", "--bin", "security"], cwd=CRATE,
                       capture_output=True, text=True)
    if r.returncode != 0:
        return None, r.stderr[-2000:]
    rows = {}
    for line in r.stdout.splitlines():
        m = re.match(r"blowup (\d+) queries (\d+) pow (\d+) signatures (\d+): proven ([\d.]+) bits "
                     r"\(limit: (.*)\), conjectured (\d+)", line)
        if not m:
            continue
        blowup, q, pow_, sigs, proven, limit, conj = m.groups()
        for i, p in enumerate(profiles):
            if (2 ** p["log_blowup"], p["queries"], p["query_pow"]) == (int(blowup), int(q), int(pow_)):
                rows.setdefault(i, []).append(dict(signatures=int(sigs), proven=float(proven),
                                                   limit=limit, conjectured=int(conj)))
    return rows, r.stdout


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--log-rows", type=int, nargs="*", default=[16, 19, 20],
                    help="log2 of the largest table's rows (16: all blocks have the 65,536-row range "
                         "table; 19: a full block of about 700 signatures; 20: 1,024 signatures)")
    ap.add_argument("--columns", type=int, default=2048, help="columns batched into FRI (an upper estimate)")
    ap.add_argument("--library", action="store_true", help="also run the library's calculator")
    ap.add_argument("--json", help="write the results to this file")
    args = ap.parse_args()

    c = read_code()
    claimed, where = read_claim()
    print("Read from the code:")
    print(f"  base field       Goldilocks, p = 2^64 - 2^32 + 1")
    print(f"  challenge field  {c['extension']}, degree {c['degree']}, about {c['field_bits']:.1f} bits")
    print(f"  hash             Keccak, {c['digest_bits']}-bit digests: {c['digest_bits'] // 2} bits against collisions")
    print(f"  transcript label {c['separator']!r}")
    print(f"  other proof of work  {c['other_pow']}")
    for i, p in enumerate(c["profiles"]):
        mark = " (default for provers)" if i == c["default"] else ""
        print(f"  setting {i}{mark}: blowup {2 ** p['log_blowup']}, {p['queries']} queries, "
              f"{p['query_pow']} bits of proof of work, folding by {2 ** p['log_arity']}, "
              f"final polynomial of {2 ** p['log_final']} coefficient(s)")
    if len(claimed) != 1:
        print(f"FAIL: the documents do not state one security level (found {claimed}): {where}")
        return 1
    claim = claimed[0]
    print(f"Claimed in the documents: {claim} bits ({len(where)} places)")
    print()

    ok = True
    notes = []
    thin = {}
    results = []
    names = [("conjectured", "1  conjectured (eprint 2021/582)", True),
             ("unique_decoding", "2  proven, unique decoding", False),
             ("johnson_2020_654", "3a proven, Johnson, eprint 2020/654", False),
             ("johnson_library", "3b proven, Johnson, library's bound", True)]
    for i, p in enumerate(c["profiles"]):
        for log_rows in args.log_rows:
            lv = levels(p, c, log_rows, args.columns)
            print(f"setting {i}, largest table 2^{log_rows} rows, {args.columns} columns:")
            for key, label, decides in names:
                r = lv[key]
                extra = f", m = {r['m']}" if "m" in r else ""
                if decides:
                    verdict = "PASS" if r["level"] >= claim - 0.05 else "FAIL"
                    ok &= verdict == "PASS"
                    if key == "johnson_library" and r["raw"] - claim < 2:
                        thin[i] = min(r["raw"] - claim, thin.get(i, 1e9))
                else:
                    verdict = "    " if r["level"] >= claim - 0.05 else "NOTE"
                    if verdict == "NOTE":
                        notes.append((i, log_rows, label, r["level"]))
                print(f"  {verdict}  {label:38} {r['level']:6.1f} bits "
                      f"(queries {r['query']:.1f}, commit phase {r['commit']:.1f}{extra})")
                results.append(dict(setting=i, log_rows=log_rows, formula=key, **r, decides=decides))
            print()

    lib_rows = None
    if args.library:
        lib_rows, raw = library_estimate(c["profiles"])
        if lib_rows is None:
            print("FAIL: the library's calculator did not run:\n" + raw)
            ok = False
        else:
            print("The library's own calculator (src/bin/security.rs):")
            for i, p in enumerate(c["profiles"]):
                rows = lib_rows.get(i, [])
                if not rows:
                    print(f"  FAIL  setting {i}: no line for it; add it to src/bin/security.rs")
                    ok = False
                for r in rows:
                    v = "PASS" if r["proven"] >= claim - 0.05 else "FAIL"
                    ok &= v == "PASS"
                    print(f"  {v}  setting {i}, {r['signatures']} signature(s): proven {r['proven']} bits "
                          f"(limit: {r['limit']}), conjectured {r['conjectured']}")
            print()

    print("Notes for the reviewer:")
    if notes:
        worst = {}
        for i, _, label, lvl in notes:
            worst[(i, label)] = min(lvl, worst.get((i, label), 1e9))
        for (i, label), lvl in sorted(worst.items()):
            print(f"  - setting {i}: formula {label.strip()} gives {lvl:.1f} bits, below the claimed {claim}.")
        print(f"    The claim of {claim} proven bits therefore rests on the newer bound (3b). With the")
        print("    2020 bound alone, or without list decoding, the proven level is lower.")
    for i, margin in sorted(thin.items()):
        print(f"  - setting {i}: even with the newer bound the margin over {claim} bits is {margin:.1f} bits,")
        print("    before the hash limit is applied. One query fewer would fall short.")
    print(f"  - {claim} bits is exactly the collision limit of the 256-bit hash: there is no margin, and")
    print("    against a quantum computer a 256-bit hash gives about 85 bits against collisions")
    print("    (Brassard-Hoyer-Tapp) and a search for a lucky transcript gains from Grover's algorithm.")
    print("  - ML-DSA-65 and ML-DSA-87 aim at NIST categories 3 and 5 (comparable to AES-192 and")
    print(f"    AES-256). A signature replaced by this proof is only as strong as the proof: {claim} bits.")
    print("  - The conjectured figure is not a security level (see the text at the top of this file).")
    print("  - Formulas give the soundness of the proof system for a correct constraint system. They")
    print("    say nothing about mistakes in the constraints.")
    print()
    print("Security settings against the claim: " + ("PASS" if ok else "FAIL"))
    if args.json:
        with open(args.json, "w", encoding="utf8") as f:
            json.dump(dict(code=c, claim=claim, results=results, library=lib_rows, ok=ok), f, indent=1)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
