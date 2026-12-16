#!/usr/bin/env bash
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
#
# Removes the Quidpay seed node: service, log rotation, firewall rule and
# programs. The blockchain data is kept unless you add --purge.
# Usage: sudo bash uninstall.sh [--testnet] [--purge]
export LC_ALL=C
set -euo pipefail

NETWORK="main"
if [ "${1:-}" = "--testnet" ]; then NETWORK="test"; shift; fi
if [ "$NETWORK" = "test" ]; then
  ROOT=/opt/quidpay-testnet
  RUN_USER=quidpay-testnet
  SERVICE=quidpayd-testnet
  P2P_PORT=41420
else
  ROOT=/opt/quidpay
  RUN_USER=quidpay
  SERVICE=quidpayd
  P2P_PORT=41410
fi
PURGE=0
if [ "${1:-}" = "--purge" ]; then PURGE=1; fi
if [ "$(id -u)" -ne 0 ]; then echo "Run this with sudo." >&2; exit 1; fi

if [ -f "/etc/systemd/system/$SERVICE.service" ]; then
  systemctl disable --now "$SERVICE" || true
  rm -f "/etc/systemd/system/$SERVICE.service"
  systemctl daemon-reload
fi
rm -f "/etc/logrotate.d/$SERVICE"
# Mainnet nodes installed by an earlier version of this kit.
if [ "$NETWORK" = "main" ]; then rm -f /etc/logrotate.d/quidpay; fi

if command -v ufw >/dev/null && ufw status | grep -q "Status: active"; then
  ufw delete allow "$P2P_PORT/tcp" || true
fi

rm -f "$ROOT/bin/quidpayd" "$ROOT/bin/quidpay-cli" "$ROOT/cli"
rmdir "$ROOT/bin" 2>/dev/null || true

if [ "$PURGE" -eq 1 ]; then
  rm -rf "$ROOT/data"
  rmdir "$ROOT" 2>/dev/null || true
  if id "$RUN_USER" >/dev/null 2>&1; then userdel "$RUN_USER" || true; fi
  echo "Removed the node and its data."
else
  echo "Removed the node. The data is kept in $ROOT/data."
  echo "Run again with --purge to delete the data and the $RUN_USER user."
fi
