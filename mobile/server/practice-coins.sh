#!/usr/bin/env bash
# Copyright (c) 2026-present The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or https://opensource.org/license/mit/.
#
# Sends practice coins to a phone wallet on the private practice chain.
#
#   sudo /opt/quidpay/practice-coins <address> [amount]
#   sudo /opt/quidpay/practice-coins block        mine one block
#
# The practice chain has no miners, so this script mines the blocks itself:
# enough to have coins to give at first, then one block after each payment
# so the payment confirms. Practice coins have no value.

export LC_ALL=C
set -euo pipefail

if [ "$(id -u)" -ne 0 ]; then echo "Run this with sudo." >&2; exit 1; fi

ROOT=/opt/quidpay
DATA="$ROOT/practice-data"
WALLET=practice

cli() { sudo -u quidpay "$ROOT/bin/quidpay-cli" -datadir="$DATA" "$@"; }
wcli() { cli -rpcwallet="$WALLET" "$@"; }

ADDRESS="${1:-}"
AMOUNT="${2:-25}"
if [ -z "$ADDRESS" ]; then
  echo "Usage: sudo $0 <address from the phone> [amount]" >&2
  exit 1
fi

if ! cli getblockcount >/dev/null 2>&1; then
  echo "The practice node is not running. Start it with: sudo systemctl start quidpayd-practice" >&2
  exit 1
fi

# Open (or create) the wallet that holds the mined practice coins.
if ! wcli getwalletinfo >/dev/null 2>&1; then
  cli loadwallet "$WALLET" >/dev/null 2>&1 || cli createwallet "$WALLET" >/dev/null
fi
MINER="$(wcli getnewaddress "" bech32pq)"

if [ "$ADDRESS" = block ]; then
  cli generatetoaddress 1 "$MINER" >/dev/null
  echo "Mined one block. Height is now $(cli getblockcount)."
  exit 0
fi

if ! [[ "$AMOUNT" =~ ^[0-9]+(\.[0-9]{1,8})?$ ]]; then
  echo "The amount must be a number such as 25 or 0.5" >&2
  exit 1
fi
if [ "$(cli validateaddress "$ADDRESS" | grep -c '"isvalid": true')" != 1 ]; then
  echo "That is not a practice network address. In the phone app choose" >&2
  echo "Settings > Network > Practice network; its addresses start with rq1." >&2
  exit 1
fi

# New coins can be spent after 100 more blocks, so the first run mines 101.
enough() { awk -v b="$(wcli getbalance)" -v a="$AMOUNT" 'BEGIN { exit !(b >= a + 1) }'; }
if ! enough; then
  echo "Mining practice coins first (about a minute)..."
  cli generatetoaddress 101 "$MINER" >/dev/null
  tries=0
  until enough; do
    tries=$((tries + 1))
    if [ "$tries" -gt 200 ]; then echo "Could not mine enough coins for that amount." >&2; exit 1; fi
    cli generatetoaddress 10 "$MINER" >/dev/null
  done
fi

TXID="$(wcli sendtoaddress "$ADDRESS" "$AMOUNT")"
cli generatetoaddress 1 "$MINER" >/dev/null
echo "Sent $AMOUNT practice QPAY."
echo "Transaction: $TXID"
echo "It is already in a block; the phone shows it within a few seconds."
