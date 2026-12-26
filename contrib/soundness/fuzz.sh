#!/usr/bin/env bash
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or https://opensource.org/license/mit/.
#
# Fuzzes the proof checker with cargo-fuzz (libFuzzer, address sanitizer).
#
#   contrib/soundness/fuzz.sh [seconds per target] [target ...]
#
# Targets (contrib/signature-aggregation/fuzz/fuzz_targets):
#   verify_arbitrary  the checker on arbitrary bytes
#   verify_mutated    the checker on an honest proof with edits applied
#   decode            the proof decoder and the claim and input parsers
#
# A target fails if the checker panics, if the sanitizer reports a memory
# error, or if anything but the honest proof is accepted for the fixed
# statement. Findings are kept in fuzz/artifacts/<target>/.
#
# FUZZ_JOBS=<n> runs n fuzzing processes per target (default 1).
export LC_ALL=C
set -u
# shellcheck disable=SC1091
. "$(dirname "$0")/lib.sh"

SECONDS_EACH="${1:-180}"
shift 2>/dev/null || true
TARGETS=("$@")
[ ${#TARGETS[@]} -eq 0 ] && TARGETS=(verify_arbitrary verify_mutated decode)
JOBS="${FUZZ_JOBS:-1}"
LOGS="$OUT/fuzz"
mkdir -p "$LOGS"

if ! cargo fuzz --version >/dev/null 2>&1; then
    say "cargo-fuzz is missing. Install it with:"
    say "    cargo install cargo-fuzz"
    exit 2
fi
if have_nightly; then
    FUZZ=(cargo +nightly fuzz)
else
    say "note: no nightly Rust toolchain; using the stable compiler with RUSTC_BOOTSTRAP=1."
    say "      For the reference setup install nightly: rustup toolchain install nightly"
    export RUSTC_BOOTSTRAP=1
    FUZZ=(cargo fuzz)
fi

cd "$CRATE" || exit 2
say "== fixed statement and honest proofs"
cargo run --release --quiet --example kit_fixture -- fuzz/fixture || exit 2

say "== building the fuzz targets"
"${FUZZ[@]}" build 2>&1 | tail -n 3
[ "${PIPESTATUS[0]}" -eq 0 ] || { say "build failed"; exit 2; }

status=0
printf '%s\n' "target executions seconds crashes result" > "$LOGS/summary.txt"
for t in "${TARGETS[@]}"; do
    corpus="fuzz/corpus/$t"
    mkdir -p "$corpus" "fuzz/artifacts/$t"
    cp -n fuzz/seeds/"$t"/* "$corpus"/ 2>/dev/null
    case "$t" in
        verify_arbitrary)
            # The honest proofs themselves, so that the fuzzer starts from
            # bytes that decode.
            cp -n fuzz/fixture/proof0.bin "$corpus/honest0" 2>/dev/null
            cp -n fuzz/fixture/proof1.bin "$corpus/honest1" 2>/dev/null
            maxlen=1000000 ;;
        verify_mutated) maxlen=129 ;;
        *) maxlen=16384 ;;
    esac
    before=$(find "fuzz/artifacts/$t" -type f | wc -l)
    say "== fuzzing $t for ${SECONDS_EACH}s"
    extra=()
    [ "$JOBS" -gt 1 ] && extra=(-fork="$JOBS" -ignore_crashes=0)
    "${FUZZ[@]}" run "$t" "$corpus" -- \
        -max_total_time="$SECONDS_EACH" -max_len="$maxlen" -timeout=120 \
        -rss_limit_mb=6000 -print_final_stats=1 "${extra[@]}" \
        > "$LOGS/$t.log" 2>&1
    rc=$?
    after=$(find "fuzz/artifacts/$t" -type f | wc -l)
    execs=$(grep -a -o 'stat::number_of_executed_units: *[0-9]*' "$LOGS/$t.log" | grep -o '[0-9]*$' | tail -n 1)
    [ -z "$execs" ] && execs=$(grep -a -o '^#[0-9]*' "$LOGS/$t.log" | tr -d '#' | sort -n | tail -n 1)
    crashes=$((after - before))
    if [ "$rc" -eq 0 ] && [ "$crashes" -eq 0 ]; then
        result=PASS
    else
        result=FAIL
        status=1
        say "   $t FAILED (exit $rc, $crashes new finding(s)); last lines of $LOGS/$t.log:"
        tail -n 25 "$LOGS/$t.log" | sed 's/^/      /'
    fi
    printf '%s %s %s %s %s\n' "$t" "${execs:-0}" "$SECONDS_EACH" "$crashes" "$result" >> "$LOGS/summary.txt"
    say "   $t: ${execs:-0} executions, $crashes finding(s): $result"
done
say
column -t "$LOGS/summary.txt" 2>/dev/null || cat "$LOGS/summary.txt"
exit $status
