#!/usr/bin/env bash
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or https://opensource.org/license/mit/.
#
# Soundness kit for the aggregate signature proof: runs every check and
# prints one PASS/FAIL table. See doc/audit/SOUNDNESS-KIT.md.
#
#   contrib/soundness/run-all.sh quick     minutes
#   contrib/soundness/run-all.sh full      hours to days: larger tests, long
#                                          fuzzing, every mutant
#
# Results go to soundness-results/ in the repository root (or $SOUNDNESS_OUT).
#
# Environment:
#   FUZZ_SECONDS    seconds of fuzzing per target (quick: 60, full: 28800,
#                   which is 24 hours over the three targets)
#   FUZZ_JOBS       fuzzing processes per target (default 1)
#   MUTANTS_ARGS    extra arguments for cargo-mutants in full mode,
#                   e.g. "--jobs 4" or "--shard 0/8"
#   QUIDPAY_BUILD   build directory of the node (default: build/), for the
#                   node's own proof tests
#   SKIP            names of steps to leave out, separated by spaces
#
# Exit status: 0 if nothing failed, 1 if a check failed, 2 if a tool that
# the chosen mode needs is missing.
export LC_ALL=C
set -u
# shellcheck disable=SC1091
. "$(dirname "$0")/lib.sh"

MODE="${1:-}"
case "$MODE" in
    quick) FUZZ_SECONDS="${FUZZ_SECONDS:-60}"; REF_SIGS=8 ;;
    full) FUZZ_SECONDS="${FUZZ_SECONDS:-28800}"; REF_SIGS=64 ;;
    *) sed -n '6,27p' "$0" | sed 's/^# \{0,1\}//'; exit 2 ;;
esac
SKIP=" ${SKIP:-} "
BUILD="${QUIDPAY_BUILD:-$REPO/build}"

mkdir -p "$OUT"
SUMMARY="$OUT/summary.txt"
: > "$OUT/steps.tsv"
START=$(date +%s)

# --------------------------------------------------------------------------
# Prerequisites
# --------------------------------------------------------------------------
missing=0
need() { # need <what> <test command> <install command...>
    local what="$1" test="$2"; shift 2
    if ! eval "$test" >/dev/null 2>&1; then
        say "MISSING: $what. Install with:"
        for c in "$@"; do say "    $c"; done
        missing=1
    fi
}
optional() { # optional <what> <test command> <install command...>
    local what="$1" test="$2"; shift 2
    if ! eval "$test" >/dev/null 2>&1; then
        say "not installed (its step will be skipped): $what. Install with:"
        for c in "$@"; do say "    $c"; done
        return 1
    fi
}
say "== prerequisites"
need "a C compiler" "cc --version" "sudo apt-get install -y build-essential"
need "Rust 1.88 or later (cargo)" "cargo --version" \
    "curl --proto '=https' --tlsv1.2 -sSf https://sh.rustup.rs | sh -s -- -y" ". \"\$HOME/.cargo/env\""
need "Python 3" "python3 --version" "sudo apt-get install -y python3 python3-pip"
need "the z3-solver Python package" "python3 -c 'import z3'" \
    "python3 -m pip install --user --break-system-packages z3-solver"
HAVE_FUZZ=1
if [ "$MODE" = full ]; then
    need "cargo-fuzz" "cargo fuzz --version" "cargo install cargo-fuzz"
    need "cargo-mutants" "cargo mutants --version" "cargo install cargo-mutants"
    need "nightly Rust with Miri" "have_nightly && cargo +nightly miri --version" \
        "rustup toolchain install nightly --component miri --component rust-src"
else
    optional "cargo-fuzz" "cargo fuzz --version" "cargo install cargo-fuzz" || HAVE_FUZZ=0
    optional "nightly Rust with Miri" "have_nightly && cargo +nightly miri --version" \
        "rustup toolchain install nightly --component miri --component rust-src" || true
fi
if [ "$missing" -ne 0 ]; then
    say "Install what is missing and run this again."
    exit 2
fi
if command -v rustc >/dev/null; then
    v=$(rustc --version | sed -E 's/rustc ([0-9]+)\.([0-9]+).*/\1 \2/')
    read -r major minor <<< "$v"
    if [ "$major" -lt 1 ] || { [ "$major" -eq 1 ] && [ "$minor" -lt 88 ]; }; then
        say "MISSING: Rust 1.88 or later (found $(rustc --version)). Update with:"
        say "    rustup update stable"
        exit 2
    fi
fi

COMMIT=$(git -C "$REPO" rev-parse HEAD 2>/dev/null || echo unknown)
DIRTY=$(git -C "$REPO" status --porcelain 2>/dev/null | grep -v '^??' | head -n 1)
{
    echo "Soundness kit, mode: $MODE"
    echo "commit:  $COMMIT${DIRTY:+ (with local changes)}"
    echo "date:    $(date -u '+%Y-%m-%d %H:%M UTC')"
    echo "rustc:   $(rustc --version)"
    echo "machine: $(nproc) cores, $(awk '/MemTotal/ {printf "%.1f GB", $2/1048576}' /proc/meminfo 2>/dev/null) memory, $(uname -sm)"
} | tee "$SUMMARY"

# --------------------------------------------------------------------------
# Steps
# --------------------------------------------------------------------------
# step <name> <description> <command...>: runs the command with its output in
# $OUT/<name>.log. Exit status 0 is PASS, 3 is SKIP, anything else is FAIL.
step() {
    local name="$1" desc="$2"; shift 2
    case "$SKIP" in *" $name "*) row "$name" SKIP 0 "$desc" "left out by SKIP"; return 0 ;; esac
    say
    say "== $name: $desc"
    local t0 rc; t0=$(date +%s)
    "$@" > "$OUT/$name.log" 2>&1
    rc=$?
    local dt=$(( $(date +%s) - t0 ))
    local detail; detail=$(grep -a -E '^(KIT-RESULT|DETAIL) ' "$OUT/$name.log" | tail -n 1 | sed -E 's/^(KIT-RESULT|DETAIL) //')
    [ -z "$detail" ] && detail=$(grep -a -v '^ *$' "$OUT/$name.log" | tail -n 1 | cut -c1-160)
    case $rc in
        0) row "$name" PASS "$dt" "$desc" "$detail" ;;
        3) row "$name" SKIP "$dt" "$desc" "$(tail -n 1 "$OUT/$name.log")" ;;
        *) row "$name" FAIL "$dt" "$desc" "$detail"
           say "   FAILED; last lines of $OUT/$name.log:"
           grep -a -E 'KIT-MISSED|FAIL|panicked|error' "$OUT/$name.log" | head -n 20 | sed 's/^/      /'
           tail -n 8 "$OUT/$name.log" | sed 's/^/      /' ;;
    esac
}
row() { # row <name> <result> <seconds> <description> <detail>
    printf '%s\t%s\t%s\t%s\t%s\n' "$1" "$2" "$3" "$4" "$5" >> "$OUT/steps.tsv"
    say "   $2 (${3}s) $5"
}
skip() { row "$1" SKIP 0 "$2" "$3"; }

# One test of the kit, with its output and result line.
kit_test() {
    cd "$CRATE" && QSAGG_KIT_MODE="$MODE" QSAGG_KIT_OUT="$OUT/signatures" \
        cargo test --release --test soundness_kit "$1" -- --exact --nocapture
}

build_all() {
    cd "$CRATE" || return 1
    cargo test --release --no-run || return 1
    cargo build --release --bin security || return 1
    mkdir -p "$OUT/signatures"
    cc -O2 -I "$REPO/src/pq" -I "$REPO/src" "$KIT_DIR/mldsa_ref.c" \
        "$REPO"/src/pq/ml-dsa-65/[a-z]*.c "$REPO"/src/pq/ml-dsa-87/[a-z]*.c "$REPO/src/pq/fips202.c" \
        -o "$OUT/mldsa_ref" || return 1
    # Valid signatures by the node's code; the kit's tests pick them up.
    "$OUT/mldsa_ref" gen "$OUT/signatures/ref_valid.bin" "$REF_SIGS"
}

existing_suite() {
    cd "$CRATE" && cargo test --release --test soundness -- --nocapture || return 1
    echo "DETAIL the 16 tests of tests/soundness.rs"
}

node_code_agrees() {
    local d="$OUT/signatures"
    [ -f "$d/sig_cases.bin" ] || { echo "the signature cases were not written"; return 1; }
    "$OUT/mldsa_ref" verify "$d/sig_cases.bin" > "$d/node_verdicts.txt" || return 1
    python3 - "$d/sig_verdicts.txt" "$d/node_verdicts.txt" <<'PY'
import sys
ours = [l.split(" ", 2) for l in open(sys.argv[1]).read().splitlines()]
node = [l.split() for l in open(sys.argv[2]).read().splitlines()]
bad = 0
if len(ours) != len(node):
    print(f"FAIL: {len(ours)} cases but {len(node)} verdicts from the node's code")
    bad = 1
for (i, r, name), (j, n) in zip(ours, node):
    assert i == j
    if r != n:
        bad += 1
        print(f"FAIL case {i} {name}: proof library's reference says {r}, node's code says {n}")
acc = sum(n == "1" for _, n in node)
print(f"DETAIL cases={len(node)} accepted_by_the_node_code={acc} refused={len(node) - acc} disagreements={bad}")
sys.exit(1 if bad else 0)
PY
}

ffi_tests() {
    cd "$CRATE" && cargo test --release --test ffi_miri || return 1
    echo "DETAIL the C interface refuses null, empty and malformed input"
}

node_tests() {
    if [ ! -x "$BUILD/bin/test_sigagg" ] || [ ! -x "$BUILD/bin/test_quidpay" ]; then
        echo "node not built in $BUILD (build it as in doc/audit/REVIEW-PACK.md section 7, or set QUIDPAY_BUILD)"
        return 3
    fi
    "$BUILD/bin/test_sigagg" || return 1
    "$BUILD/bin/test_quidpay" --run_test=sigagg_block_tests || return 1
    echo
    echo "DETAIL test_sigagg and sigagg_block_tests: proof bound to the block's claims, commitment and coinbase"
}

full_block_proof() {
    local avail; avail=$(awk '/MemAvailable/ {print int($2/1024)}' /proc/meminfo 2>/dev/null || echo 0)
    if [ "$avail" -lt 8000 ]; then
        echo "needs about 7 GB of free memory, this machine has $avail MB free"
        return 3
    fi
    cd "$CRATE" && cargo run --release --bin qsagg -- 700 | tee /dev/stderr | grep -q 'verify: Ok' || return 1
    echo "DETAIL a full block of 700 signatures proves and verifies with the default setting"
}

fuzzing() {
    FUZZ_JOBS="${FUZZ_JOBS:-1}" "$KIT_DIR/fuzz.sh" "$FUZZ_SECONDS" || return 1
    echo "DETAIL $(awk 'NR>1 {printf "%s: %s runs; ", $1, $2}' "$OUT/fuzz/summary.txt")no crash, nothing forged accepted"
}

mutants() {
    # shellcheck disable=SC2086
    "$KIT_DIR/mutants.sh" ${MUTANTS_ARGS:-}
    local rc=$?
    echo "DETAIL $(tr '\n' ' ' < "$OUT/mutants-summary.txt" 2>/dev/null)"
    return $rc
}

step build "build the proof library, its tests and the node-code verifier" build_all
if [ "$(awk -F'\t' '$1=="build" {print $2}' "$OUT/steps.tsv")" != PASS ]; then
    say "The build failed; nothing else can run. See $OUT/build.log"
    exit 1
fi
step existing-suite "the existing Rust soundness suite" existing_suite
step mutation "1. every cell of the tables changed: is it noticed?" kit_test mutation_harness
step public-values "1. every public coefficient changed: is it noticed?" kit_test every_public_coefficient_matters
step bus-addresses "1. every bus address fixed, written once, read once" kit_test bus_addresses_are_fixed_and_used_once
step signatures "2. invalid signatures against the constraints" kit_test invalid_signatures_differential
step node-code "2. the same cases against the node's own ML-DSA code" node_code_agrees
step forging "2. real proofs with one bad signature in the batch" kit_test honest_prover_cannot_prove_a_bad_signature
step binding "3. every public input and every part of a proof changed" kit_test public_inputs_and_proof_parts_are_bound
step transcript "3. Fiat-Shamir order in the code" python3 "$KIT_DIR/transcript_check.py"
step z3 "4. SMT checks of the gadgets" python3 "$KIT_DIR/z3_gadgets.py" --json "$OUT/z3.json"
step security "7. security level of the settings against the claim" python3 "$KIT_DIR/security_params.py" --library --json "$OUT/security.json"
step ffi "8. C interface tests (the ones Miri runs)" ffi_tests
step miri "8. Miri on the C interface" "$KIT_DIR/miri.sh"
step node-tests "3. the node's own proof tests (block-level binding)" node_tests
if [ "$HAVE_FUZZ" -eq 1 ]; then
    step fuzz "6. fuzzing, ${FUZZ_SECONDS}s per target" fuzzing
else
    skip fuzz "6. fuzzing" "cargo-fuzz is not installed"
fi
if [ "$MODE" = full ]; then
    step full-block "a full block's proof (700 signatures)" full_block_proof
    step mutants "5. cargo-mutants on the checker and the constraints" mutants
else
    skip mutants "5. cargo-mutants on the checker and the constraints" "full mode only (or run contrib/soundness/mutants.sh)"
fi

# --------------------------------------------------------------------------
# Table
# --------------------------------------------------------------------------
{
    echo
    printf '%-15s %-6s %7s  %s\n' "step" "result" "seconds" "what"
    printf '%-15s %-6s %7s  %s\n' "---------------" "------" "-------" "----"
    while IFS=$'\t' read -r name result secs desc detail; do
        printf '%-15s %-6s %7s  %s\n' "$name" "$result" "$secs" "$desc"
        [ -n "$detail" ] && printf '%-15s %-6s %7s    %s\n' "" "" "" "$detail"
    done < "$OUT/steps.tsv"
    echo
    fails=$(awk -F'\t' '$2=="FAIL"' "$OUT/steps.tsv" | wc -l)
    skips=$(awk -F'\t' '$2=="SKIP"' "$OUT/steps.tsv" | wc -l)
    passes=$(awk -F'\t' '$2=="PASS"' "$OUT/steps.tsv" | wc -l)
    echo "passed $passes, failed $fails, skipped $skips, in $(( ($(date +%s) - START) / 60 )) minutes"
    if [ "$fails" -eq 0 ]; then
        if [ "$skips" -gt 0 ]; then
            echo "RESULT: PASS (with $skips step(s) skipped)"
        else
            echo "RESULT: PASS"
        fi
    else
        echo "RESULT: FAIL"
    fi
    echo
    echo "A PASS means these checks found no hole. It does not prove there is none."
} | tee -a "$SUMMARY"
say "Results: $OUT (summary.txt, one log per step)"
[ "$(awk -F'\t' '$2=="FAIL"' "$OUT/steps.tsv" | wc -l)" -eq 0 ]
