#!/usr/bin/env bash
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or https://opensource.org/license/mit/.
#
# Mutation testing of the checker and the constraints with cargo-mutants.
#
#   contrib/soundness/mutants.sh                 every mutant (about 720;
#                                                roughly 30 hours on 2 cores)
#   contrib/soundness/mutants.sh --shard 0/60    one sixtieth of them
#   contrib/soundness/mutants.sh --jobs 4        four at a time (needs about
#                                                3 GB of memory per job)
#
# Any other argument is passed on to cargo-mutants. Settings are in
# contrib/signature-aggregation/.cargo/mutants.toml. The test command is the
# existing soundness suite plus the kit's tests in their smallest size.
#
# Result: PASS if no mutant timed out and every mutant the tests missed is
# listed with a reason in contrib/soundness/mutants-accepted.txt.
export LC_ALL=C
set -u
# shellcheck disable=SC1091
. "$(dirname "$0")/lib.sh"

if ! cargo mutants --version >/dev/null 2>&1; then
    say "cargo-mutants is missing. Install it with:"
    say "    cargo install cargo-mutants"
    exit 2
fi
mkdir -p "$OUT"
cd "$CRATE" || exit 2
export QSAGG_KIT_MODE=mutants
unset QSAGG_KIT_OUT
say "== cargo-mutants (output in $OUT/mutants.out)"
cargo mutants --profile release --no-shuffle -o "$OUT" \
    --cargo-test-arg=--test --cargo-test-arg=soundness \
    --cargo-test-arg=--test --cargo-test-arg=soundness_kit \
    --cargo-test-arg=--test --cargo-test-arg=ffi_miri \
    "$@" 2>&1 | tee "$OUT/mutants.log" | grep -v -E '^(ok|caught) '
M="$OUT/mutants.out"
if [ ! -f "$M/outcomes.json" ]; then
    say "cargo-mutants did not finish; see $OUT/mutants.log"
    exit 1
fi
count() { if [ -f "$M/$1.txt" ]; then grep -c . "$M/$1.txt"; else echo 0; fi; }
caught=$(count caught); missed=$(count missed); timeout=$(count timeout); unviable=$(count unviable)
unexplained=0
: > "$OUT/mutants-missed-unexplained.txt"
if [ "$missed" -gt 0 ]; then
    while IFS= read -r line; do
        # "src/airs.rs:12:5: replace ..." -> "src/airs.rs: replace ..."
        plain=$(printf '%s' "$line" | sed -E 's/^([^:]+):[0-9]+:[0-9]+:/\1:/')
        found=0
        while IFS='|' read -r key _; do
            key=$(printf '%s' "$key" | sed -E 's/^ +| +$//g')
            case "$key" in ''|'#'*) continue ;; esac
            # A key that names a line and column is looked for in the line as
            # cargo-mutants printed it; any other key in the line without them.
            case "$line" in *"$key"*) found=1; break ;; esac
            case "$plain" in *"$key"*) found=1; break ;; esac
        done < "$KIT_DIR/mutants-accepted.txt"
        if [ "$found" -eq 0 ]; then
            unexplained=$((unexplained + 1))
            printf '%s\n' "$line" >> "$OUT/mutants-missed-unexplained.txt"
        fi
    done < "$M/missed.txt"
fi
say
say "mutants: caught $caught, missed $missed (not explained: $unexplained), timed out $timeout, did not build $unviable"
if [ "$unexplained" -gt 0 ]; then
    say "missed and not explained:"
    sed 's/^/    /' "$OUT/mutants-missed-unexplained.txt"
fi
if [ "$timeout" -gt 0 ]; then
    say "timed out:"
    sed 's/^/    /' "$M/timeout.txt"
fi
printf 'caught %s\nmissed %s\nunexplained %s\ntimeout %s\nunviable %s\n' "$caught" "$missed" "$unexplained" "$timeout" "$unviable" > "$OUT/mutants-summary.txt"
if [ "$unexplained" -eq 0 ] && [ "$timeout" -eq 0 ] && [ "$caught" -gt 0 ]; then
    say "Mutation testing: PASS"
    exit 0
fi
say "Mutation testing: FAIL"
exit 1
