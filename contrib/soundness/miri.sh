#!/usr/bin/env bash
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or https://opensource.org/license/mit/.
#
# Runs Miri on the tests of the proof library's C interface, the only place
# in the library with `unsafe` code (src/ffi.rs). Miri interprets the program
# and reports undefined behaviour: reads through bad pointers, leaks, a
# buffer released with the wrong size.
#
#   contrib/soundness/miri.sh
#
# Only tests/ffi_miri.rs is run. The proving tests are left out: under Miri
# a single proof would take days. Exit status: 0 pass, 1 fail, 3 if Miri is
# not installed (the commands to install it are printed).
export LC_ALL=C
set -u
# shellcheck disable=SC1091
. "$(dirname "$0")/lib.sh"

if ! have_nightly || ! cargo +nightly miri --version >/dev/null 2>&1; then
    say "Miri is not installed. Install it with:"
    say "    rustup toolchain install nightly --component miri --component rust-src"
    say "nightly Rust with Miri is not installed"
    exit 3
fi
mkdir -p "$OUT"
cd "$CRATE" || exit 2
say "== Miri on tests/ffi_miri.rs (several minutes)"
cargo +nightly miri test --no-default-features --test ffi_miri 2>&1 | tee "$OUT/miri.log"
rc=${PIPESTATUS[0]}
if [ "$rc" -eq 0 ] && grep -q 'test result: ok' "$OUT/miri.log"; then
    say "Miri: PASS"
    exit 0
fi
say "Miri: FAIL (see $OUT/miri.log)"
exit 1
