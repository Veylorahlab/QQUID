#!/usr/bin/env bash
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
#
# Installs the Quidpay website next to a Quidpay node set up with
# install-node.sh. Everything goes in /opt/quidpay/website.
#
#   sudo bash website/deploy/install-website.sh          first run (before HTTPS)
#   sudo bash website/deploy/install-website.sh https    after the certificates exist
export LC_ALL=C
set -euo pipefail

if [ "$(id -u)" -ne 0 ]; then echo "Run this with sudo." >&2; exit 1; fi
SRC="$(cd "$(dirname "$0")/.." && pwd)"
ROOT=/opt/quidpay
MODE="${1:-first}"

if ! id quidpay >/dev/null 2>&1; then echo "Run install-node.sh first." >&2; exit 1; fi

if [ "$MODE" = "https" ]; then
  if [ ! -f /etc/letsencrypt/live/quidpay.org/fullchain.pem ]; then
    echo "No certificate yet. Run the certbot step first." >&2; exit 1
  fi
  cp "$SRC/deploy/nginx-quidpay.conf" /etc/nginx/sites-available/quidpay
  nginx -t
  systemctl reload nginx
  echo "HTTPS is on. Open https://quidpay.org"
  exit 0
fi

for port in 80 443 8090; do
  if ss -tlnH "sport = :$port" | grep -q . && ! ss -tlnpH "sport = :$port" | grep -qE 'nginx|node'; then
    echo "Port $port is already used by another program. Stopping so nothing is disturbed." >&2
    exit 1
  fi
done

echo "== Installing nginx, Node.js and certbot =="
apt-get update -q
DEBIAN_FRONTEND=noninteractive apt-get install -y -q nginx nodejs certbot
node -e 'if (+process.versions.node.split(".")[0] < 18) { console.error("Node.js 18 or newer is needed"); process.exit(1) }'

echo "== Copying the website =="
rm -rf "$ROOT/website"
cp -a "$SRC" "$ROOT/website"
chown -R root:root "$ROOT/website"
chmod -R a+rX "$ROOT/website"

echo "== Starting the website as a service =="
cp "$SRC/deploy/quidpay-website.service" /etc/systemd/system/quidpay-website.service
systemctl daemon-reload
systemctl enable --now quidpay-website
systemctl restart quidpay-website

echo "== Setting up nginx =="
mkdir -p /var/www/html
cp "$SRC/deploy/nginx-quidpay-first-run.conf" /etc/nginx/sites-available/quidpay
ln -sf /etc/nginx/sites-available/quidpay /etc/nginx/sites-enabled/quidpay
rm -f /etc/nginx/sites-enabled/default
nginx -t
systemctl reload nginx || systemctl restart nginx

if command -v ufw >/dev/null && ufw status | grep -q "Status: active"; then
  ufw allow 80/tcp comment "Quidpay website"
  ufw allow 443/tcp comment "Quidpay website"
fi

sleep 2
echo
echo "== Done =="
curl -s http://127.0.0.1:8090/api/health | head -c 200; echo
