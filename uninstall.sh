#!/bin/sh
# Remove the QuidPay hashrate monitor's timer and program. The website page
# and the menu links stay; the installer printed the commands that undo those
# (backups end in .before-hashrate-page).
set -eu
[ "$(id -u)" -eq 0 ] || { echo "Run with sudo."; exit 1; }
systemctl disable --now quidpay-hashrate.timer 2>/dev/null || true
rm -f /etc/systemd/system/quidpay-hashrate.service /etc/systemd/system/quidpay-hashrate.timer
systemctl daemon-reload
rm -rf /opt/quidpay/hashrate
echo "Removed the timer and /opt/quidpay/hashrate."
echo "Kept: /etc/quidpay/hashrate.json, /etc/quidpay/miner-labels.conf, /etc/quidpay/hashrate-telegram.json,"
echo "      /var/lib/quidpay-hashrate, /var/log/quidpay-hashrate and the website page."
