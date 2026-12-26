# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or https://opensource.org/license/mit/.
#
# Shared by the soundness kit's scripts. Source it; do not run it.
# shellcheck shell=bash disable=SC2034

export LC_ALL=C
KIT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO="$(cd "$KIT_DIR/../.." && pwd)"
CRATE="$REPO/contrib/signature-aggregation"
OUT="${SOUNDNESS_OUT:-$REPO/soundness-results}"

# Nightly Rust is needed by cargo-fuzz and Miri. Where it is installed it is
# used; where it is not, the stable compiler is asked to allow the same
# switches, which is enough for cargo-fuzz but not for Miri.
have_nightly() {
    rustup toolchain list 2>/dev/null | grep -q '^nightly'
}

say() { printf '%s\n' "$*"; }
