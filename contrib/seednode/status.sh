#!/usr/bin/env bash
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
#
# Shows whether the Quidpay seed node is running and what it sees.
# Usage: sudo bash status.sh
export LC_ALL=C
set -uo pipefail

ROOT=/opt/quidpay
if [ "$(id -u)" -ne 0 ]; then echo "Run this with sudo." >&2; exit 1; fi

echo "== Service =="
systemctl is-active quidpayd || true
systemctl is-enabled quidpayd 2>/dev/null || true

echo "== Listening ports =="
ss -tlnpH | grep quidpayd || echo "quidpayd is not listening."

if [ -x "$ROOT/cli" ]; then
  echo "== Chain =="
  "$ROOT/cli" getblockchaininfo | grep -E '"chain"|"blocks"|"headers"|"initialblockdownload"' || true
  echo "== Peers =="
  "$ROOT/cli" getconnectioncount || true
  "$ROOT/cli" getnetworkinfo | grep -E '"subversion"|"connections_in"|"connections_out"' || true
fi

echo "== Last log lines =="
tail -n 10 "$ROOT/data/debug.log" 2>/dev/null || echo "No log yet."
