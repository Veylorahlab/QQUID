#!/usr/bin/env bash
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
#
# Stops the Quidpay seed node. It stays installed and starts again after a
# reboot; start it by hand with: sudo systemctl start quidpayd
# Usage: sudo bash stop.sh
export LC_ALL=C
set -euo pipefail

if [ "$(id -u)" -ne 0 ]; then echo "Run this with sudo." >&2; exit 1; fi
systemctl stop quidpayd
systemctl is-active quidpayd || true
echo "Stopped. Start it again with: sudo systemctl start quidpayd"
