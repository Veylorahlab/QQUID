#!/usr/bin/env bash
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
#
# Removes the Quidpay seed node: service, log rotation, firewall rule and
# programs. The blockchain data is kept unless you add --purge.
# Usage: sudo bash uninstall.sh [--purge]
export LC_ALL=C
set -euo pipefail

ROOT=/opt/quidpay
P2P_PORT=41410
PURGE=0
if [ "${1:-}" = "--purge" ]; then PURGE=1; fi
if [ "$(id -u)" -ne 0 ]; then echo "Run this with sudo." >&2; exit 1; fi

if [ -f /etc/systemd/system/quidpayd.service ]; then
  systemctl disable --now quidpayd || true
  rm -f /etc/systemd/system/quidpayd.service
  systemctl daemon-reload
fi
rm -f /etc/logrotate.d/quidpay

if command -v ufw >/dev/null && ufw status | grep -q "Status: active"; then
  ufw delete allow "$P2P_PORT/tcp" || true
fi

rm -f "$ROOT/bin/quidpayd" "$ROOT/bin/quidpay-cli" "$ROOT/cli"
rmdir "$ROOT/bin" 2>/dev/null || true

if [ "$PURGE" -eq 1 ]; then
  rm -rf "$ROOT/data"
  rmdir "$ROOT" 2>/dev/null || true
  if id quidpay >/dev/null 2>&1; then userdel quidpay || true; fi
  echo "Removed the node and its data."
else
  echo "Removed the node. The data is kept in $ROOT/data."
  echo "Run again with --purge to delete the data and the quidpay user."
fi
