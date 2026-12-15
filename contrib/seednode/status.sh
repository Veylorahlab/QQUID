#!/usr/bin/env bash
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
#
# Shows whether the Quidpay seed node is running and what it sees.
# Usage: sudo bash status.sh [--testnet]
export LC_ALL=C
set -uo pipefail

NETWORK="main"
if [ "${1:-}" = "--testnet" ]; then NETWORK="test"; shift; fi
if [ "$NETWORK" = "test" ]; then
  ROOT=/opt/quidpay-testnet
  SERVICE=quidpayd-testnet
  P2P_PORT=41420
  RPC_PORT=17585
  LOG_FILE="$ROOT/data/testnet/debug.log"
else
  ROOT=/opt/quidpay
  SERVICE=quidpayd
  P2P_PORT=41410
  RPC_PORT=7585
  LOG_FILE="$ROOT/data/debug.log"
fi
if [ "$(id -u)" -ne 0 ]; then echo "Run this with sudo." >&2; exit 1; fi

echo "== Service =="
systemctl is-active "$SERVICE" || true
systemctl is-enabled "$SERVICE" 2>/dev/null || true

echo "== Listening ports =="
ss -tlnH "sport = :$P2P_PORT" | grep . || echo "Nothing is listening on port $P2P_PORT."
ss -tlnH "sport = :$RPC_PORT" | grep . || echo "Nothing is listening on port $RPC_PORT."

if [ -x "$ROOT/cli" ]; then
  echo "== Chain =="
  "$ROOT/cli" getblockchaininfo | grep -E '"chain"|"blocks"|"headers"|"difficulty"|"initialblockdownload"' || true
  echo "== Peers =="
  "$ROOT/cli" getconnectioncount || true
  "$ROOT/cli" getnetworkinfo | grep -E '"subversion"|"connections_in"|"connections_out"' || true
fi

echo "== Last log lines =="
tail -n 10 "$LOG_FILE" 2>/dev/null || echo "No log yet."
