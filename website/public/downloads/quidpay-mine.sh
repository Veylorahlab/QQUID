#!/usr/bin/env bash
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
#
# Quidpay CPU miner helper.
#
# Mines with the node's built-in yespower miner. Each thread uses its own
# address from your wallet, so the threads never repeat each other's work.
# Every round tries a limited number of hashes and then asks the node for a
# fresh block template, so a thread never keeps working on an old block.
#
# It uses quidpay-cli from your PATH (the release package or your own build).
# Set QPAY_CLI to use another one. Rewards go to new addresses from your own
# wallet; the script contains no address.
#
# Usage:  ./quidpay-mine.sh [threads] [wallet-name]
# Stop:   press Ctrl+C
export LC_ALL=C
set -euo pipefail

THREADS="${1:-$(nproc)}"
WALLET="${2:-main}"
TRIES="${QPAY_TRIES_PER_ROUND:-20000}"
CLI="${QPAY_CLI:-quidpay-cli}"

if ! "$CLI" getblockchaininfo >/dev/null 2>&1; then
  echo "Cannot reach quidpayd. Start it first with: quidpayd -daemon" >&2
  exit 1
fi
# A brand-new chain has no recent block, so the node reports that it is still
# syncing until the first blocks exist. Set QPAY_SKIP_SYNC_CHECK=1 only then.
if [ "${QPAY_SKIP_SYNC_CHECK:-0}" != "1" ] &&
   [ "$("$CLI" getblockchaininfo | grep -c '"initialblockdownload": false')" -eq 0 ]; then
  echo "Your node is still syncing. Wait until it has caught up, then run this again." >&2
  exit 1
fi

echo "Mining with $THREADS threads into wallet '$WALLET'. Press Ctrl+C to stop."
pids=()
cleanup() { echo; echo "Stopping miners..."; kill "${pids[@]}" 2>/dev/null || true; wait 2>/dev/null || true; }
trap cleanup INT TERM

for ((i = 1; i <= THREADS; i++)); do
  addr="$("$CLI" -rpcwallet="$WALLET" getnewaddress "miner-thread-$i")"
  (
    while true; do
      out="$("$CLI" generatetoaddress 1 "$addr" "$TRIES" 2>&1 || true)"
      if [[ "$out" =~ [0-9a-f]{64} ]]; then
        echo "$(date '+%H:%M:%S') thread $i found block ${BASH_REMATCH[0]}"
      elif [[ "$out" == *error* ]]; then
        echo "$(date '+%H:%M:%S') thread $i: $out" >&2
        sleep 5
      fi
    done
  ) &
  pids+=("$!")
done
wait
