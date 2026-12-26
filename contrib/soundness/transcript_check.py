#!/usr/bin/env python3
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or https://opensource.org/license/mit/.
"""Code-level check of the Fiat-Shamir transcript order.

A proof made non-interactive is only sound if everything the prover commits
to is hashed into the transcript before the challenge that depends on it is
drawn. This script reads the source that is actually built (the pinned
Plonky3 crates, found through `cargo metadata`, and the proof library) and
checks that the order the reviewer was shown is still the order in the code:

    table sizes
    commitment to the tables, then the public values (digest of all claims)
    commitment to the fixed columns
    -> bus challenges alpha, beta
    commitment to the bus columns, bus totals
    -> constraint challenge
    commitment to the quotient
    -> evaluation point zeta
    opening argument (FRI), on the same transcript

It is a text check. It shows that the code has the shape that was reviewed;
it does not replace reading the code. If Plonky3 is upgraded, read
p3-batch-stark's src/transcript.rs again and update this script.

Exit status 0 only if every check passes.
"""

import json
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
CRATE = os.path.join(HERE, "..", "signature-aggregation")

# The versions this check was written against, with the checksums of
# Cargo.lock. Other versions have to be read again.
PINNED = {
    "p3-batch-stark": "0.8.0",
    "p3-uni-stark": "0.8.0",
    "p3-fri": "0.8.0",
    "p3-lookup": "0.8.0",
    "p3-challenger": "0.8.0",
    "p3-merkle-tree": "0.8.0",
    "p3-keccak": "0.8.0",
}

results = []


def record(ok, what, detail=""):
    results.append(ok)
    print(f"  [{'PASS' if ok else 'FAIL'}] {what}" + (f": {detail}" if detail else ""))


def ordered(text, anchors, what):
    """Each anchor occurs, and in the given order."""
    at, pos, missing = -1, [], []
    for a in anchors:
        i = text.find(a, at + 1)
        if i < 0:
            missing.append(a)
        else:
            at = i
        pos.append(i)
    record(not missing, what, "" if not missing else f"not found in order: {missing}")


def between(text, start, end):
    i = text.index(start)
    j = text.index(end, i) if end else len(text)
    return text[i:j]


def main():
    meta = json.loads(subprocess.run(["cargo", "metadata", "--format-version", "1", "--locked"],
                                     cwd=CRATE, capture_output=True, text=True, check=True).stdout)
    pkgs = {p["name"]: p for p in meta["packages"]}
    lock = open(os.path.join(CRATE, "Cargo.lock"), encoding="utf8").read()

    print("Pinned versions (Cargo.lock):")
    for name, version in PINNED.items():
        got = pkgs.get(name, {}).get("version")
        m = re.search(rf'name = "{re.escape(name)}"\nversion = "([^"]+)"\nsource = "[^"]+"\nchecksum = "([0-9a-f]+)"', lock)
        record(got == version and m and m.group(1) == version, f"{name} {version}",
               f"checksum {m.group(2)[:16]}..." if m else f"found {got}")

    src = os.path.join(os.path.dirname(pkgs["p3-batch-stark"]["manifest_path"]), "src")
    transcript = open(os.path.join(src, "transcript.rs"), encoding="utf8").read()
    verifier = open(os.path.join(src, "verifier", "mod.rs"), encoding="utf8").read()
    prover = open(os.path.join(src, "prover.rs"), encoding="utf8").read()

    print("Order of the phases in the checker (p3-batch-stark, verifier/mod.rs, verify_batch):")
    phases = ["transcript.instance_bindings(", "transcript.main_phase(", "transcript.preprocessed_phase(",
              "transcript.lookup_phase(", "transcript.permutation_phase(", "transcript.quotient_phase(",
              "transcript.ood_phase(", "transcript.delegate("]
    body = between(verifier, "pub fn verify_batch<", None)
    ordered(body, phases, "sizes, tables, fixed columns, bus challenges, bus columns, quotient, zeta, openings")
    record(all(body.count(p) == 1 for p in phases), "each phase is played exactly once")
    record("commitments.main.clone(), public_values" in body, "the public values are passed with the table commitment")
    record("transcript.finish()" in body, "the transcript is closed, so a skipped step is an error")

    print("Order of the phases in the prover (prover.rs):")
    ordered(between(prover, "transcript.instance_bindings(", None), phases[1:], "the prover plays the same phases in the same order")

    print("Inside each phase of the checker (transcript.rs, BatchVerifierTranscript):")
    v = between(transcript, "> BatchVerifierTranscript<'a, C, F, EF, Com>\nwhere", None)

    def fn(name):
        return between(v, f"pub fn {name}", "\n    }\n")

    ordered(fn("instance_bindings"), ["DEGREE_BITS"], "table sizes are absorbed")
    ordered(fn("main_phase"), ["observe_opaque(MAIN_COMMITMENT", "PUBLIC_VALUES"],
            "table commitment, then public values, are absorbed")
    ordered(fn("preprocessed_phase"), ["observe_opaque(PREPROCESSED_COMMITMENT"], "fixed-column commitment is absorbed")
    lp = fn("lookup_phase")
    ordered(lp, ["observe_pow(LOOKUP_POW", "(LOOKUP_ALPHA)", "(LOOKUP_BETA)"],
            "bus challenges are drawn in the lookup phase, after its proof of work")
    record("observe_opaque" not in lp, "nothing is absorbed between the table commitments and the bus challenges")
    ordered(fn("permutation_phase"), ["observe_opaque(PERMUTATION_COMMITMENT", "LOOKUP_TERMINAL, terminal", "(CONSTRAINT_CHALLENGE)"],
            "bus-column commitment and bus totals are absorbed before the constraint challenge")
    ordered(fn("quotient_phase"), ["observe_opaque(QUOTIENT_COMMITMENT"], "quotient commitment is absorbed")
    ordered(fn("ood_phase"), ["observe_pow(OOD_POW", "(ZETA)"], "zeta is drawn last, after its proof of work")
    record(v.count("challenge_extension") == 4, "exactly four challenges are drawn before the opening argument",
           f"found {v.count('challenge_extension')}")
    sep = between(transcript, "pub fn domain_separator<", "\n    }\n")
    record("num_instances()" in sep and "trace_widths" in sep and "preprocessed_widths" in sep,
           "the number of tables and their widths are in the transcript's seed")

    print("What the proof library puts in (contrib/signature-aggregation/src):")
    lib = open(os.path.join(CRATE, "src", "lib.rs"), encoding="utf8").read()
    airs = open(os.path.join(CRATE, "src", "airs.rs"), encoding="utf8").read()
    ffi = open(os.path.join(CRATE, "src", "ffi.rs"), encoding="utf8").read()
    digest = between(lib, "pub fn claims_digest", "\n}\n")
    ordered(digest, ['b"quidpay-sigagg-claims"', "&count", "parts.push(tag)", "parts.push(&c.st.pk)",
                     "parts.push(&c.st.mu)", "parts.push(w1)"],
            "the digest covers a label, the number of claims and, per claim, parameter set, key, message digest and commitment")
    record("for ((c, w1), tag) in claims.iter()" in digest, "the digest runs over every claim, in order")
    record(re.search(r"fn public_values\(claims: &\[Claim\], tables: usize\).*?v\[0\] = claims_digest\(claims\);", lib, re.S) is not None,
           "the digest is the public value of the first table")
    vf = between(lib, "pub fn verify(", "\n}\n")
    record("QAir::<Val>::all(claims)" in vf and "public_values(claims, airs.len())" in vf and "verify_batch(config, &airs, proof, &pv, common)" in vf,
           "the checker rebuilds tables and digest from the claims it was given, not from the proof")
    record(re.search(r"Self::Sig \{ digest: true, \.\. \} => DIGEST_LEN", airs) is not None
           and "out.push(Self::Sig { s, n, digest: out.is_empty(), periodic: p });" in airs,
           "the first table declares the digest as its public values")
    record('from_hasher(b"quidpay-sigagg-proto-3".to_vec(), Keccak256Hash {})' in lib,
           "the transcript starts from the library's own label")
    vb = between(ffi, "pub fn verify_bytes", "\n}\n")
    ordered(vb, ["parse_claims(claims)", "proof.split_first()", "PROFILES.get(id as usize)", "postcard::from_bytes::<Proof>",
                 "crate::setup(params, &cfg, &claims)", "crate::verify(&cfg, &data.common, &claims, &proof)"],
            "the byte interface takes the settings from the proof's first byte and only from the fixed list")
    record("catch_unwind" in vb, "a panic inside the checker is turned into a refusal")

    ok = all(results)
    print()
    print(f"Transcript order: {sum(results)} of {len(results)} checks: " + ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
