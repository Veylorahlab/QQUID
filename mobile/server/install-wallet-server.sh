#!/usr/bin/env bash
# Copyright (c) 2026-present The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or https://opensource.org/license/mit/.
#
# Installs the wallet server that the Quidpay phone wallet talks to.
#
#   sudo bash install-wallet-server.sh practice    private practice chain
#   sudo bash install-wallet-server.sh main        the real network
#
# "practice" also sets up its own small node on a private chain with
# worthless coins, so the phone wallet can be tried before launch. It does
# not touch the real node. "main" attaches to the node installed by
# website/deploy/install-node.sh and restarts it once to add a login for the
# wallet server.
#
# The script leaves nginx and every other program alone. It stops if a port
# it needs is already in use by something else.

export LC_ALL=C
set -euo pipefail

if [ "$(id -u)" -ne 0 ]; then echo "Run this with sudo." >&2; exit 1; fi

MODE="${1:-}"
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT=/opt/quidpay
WS="$ROOT/wallet-server"
# The name phones connect to, and the Let's Encrypt certificate they check.
# The certificate must already exist (mobile/server/README.md shows how to
# get it). Override with CERT_NAME=... if yours is named differently.
CERT_NAME="${CERT_NAME:-wallet.quidpay.org}"
CERT_DIR="/etc/letsencrypt/live/$CERT_NAME"

case "$MODE" in
  practice)
    NET=regtest; PUBLIC_PORT=50012; ADMIN_PORT=8432
    NODE_RPC_PORT=17595; NODE_DATA="$ROOT/practice-data"; NODE_SERVICE=quidpayd-practice
    ;;
  main)
    NET=mainnet; PUBLIC_PORT=50002; ADMIN_PORT=8431
    NODE_RPC_PORT=7585; NODE_DATA="$ROOT/data"; NODE_SERVICE=quidpayd
    ;;
  *)
    echo "Usage: sudo bash $0 practice|main" >&2; exit 1
    ;;
esac
SERVICE="quidpay-wallet-$MODE"
CONF="$NODE_DATA/quidpay.conf"

if [ ! -x "$ROOT/bin/quidpayd" ]; then
  echo "The Quidpay node is not installed in $ROOT yet. Run website/deploy/install-node.sh first." >&2
  exit 1
fi
if [ ! -f "$CERT_DIR/fullchain.pem" ] || [ ! -f "$CERT_DIR/privkey.pem" ]; then
  echo "No certificate found in $CERT_DIR. Get one first (mobile/server/README.md)," >&2
  echo "or run again with CERT_NAME=<name of your certificate>." >&2
  exit 1
fi

port_busy_by_other() { # port, name of the program allowed to hold it
  ss -tlnH "sport = :$1" | grep -q . && ! ss -tlnpH "sport = :$1" | grep -q "$2"
}
for port in $PUBLIC_PORT $ADMIN_PORT; do
  if port_busy_by_other "$port" python; then
    echo "Port $port is already used by another program. Stopping so nothing is disturbed." >&2
    exit 1
  fi
done
if [ "$MODE" = practice ] && port_busy_by_other "$NODE_RPC_PORT" quidpayd; then
  echo "Port $NODE_RPC_PORT is already used by another program. Stopping so nothing is disturbed." >&2
  exit 1
fi

echo "== Installing Python tools =="
apt-get update -q
DEBIAN_FRONTEND=noninteractive apt-get install -y -q python3 python3-venv python3-dev build-essential libleveldb-dev

echo "== Installing the wallet server =="
mkdir -p "$WS/tls" "$WS/db-$MODE"
if [ ! -x "$WS/venv/bin/python" ]; then python3 -m venv "$WS/venv"; fi
"$WS/venv/bin/pip" install --quiet --upgrade pip
"$WS/venv/bin/pip" install --quiet "e-x==2.0.1" plyvel
install -m 644 "$HERE/quidpay_wallet_server.py" "$WS/quidpay_wallet_server.py"

echo "== Copying the certificate =="
cat > "$WS/copy-cert.sh" <<COPY
#!/usr/bin/env bash
# Copies the HTTPS certificate to where the wallet server can read it.
# Runs at install time and after every certificate renewal.
set -euo pipefail
install -m 644 -o quidpay -g quidpay "$CERT_DIR/fullchain.pem" "$WS/tls/fullchain.pem"
install -m 600 -o quidpay -g quidpay "$CERT_DIR/privkey.pem" "$WS/tls/privkey.pem"
for unit in quidpay-wallet-practice quidpay-wallet-main; do
  if systemctl is-active --quiet "\$unit"; then systemctl restart "\$unit"; fi
done
COPY
chmod 755 "$WS/copy-cert.sh"
"$WS/copy-cert.sh"
mkdir -p /etc/letsencrypt/renewal-hooks/deploy
ln -sf "$WS/copy-cert.sh" /etc/letsencrypt/renewal-hooks/deploy/quidpay-wallet-server.sh

if [ "$MODE" = practice ] && [ ! -f "$CONF" ]; then
  echo "== Creating the practice chain node =="
  mkdir -p "$NODE_DATA"
  {
    echo "# Quidpay practice chain: private, coins have no value"
    echo "regtest=1"
    echo "[regtest]"
    echo "server=1"
    echo "listen=0"
    echo "txindex=1"
    echo "rpcbind=127.0.0.1"
    echo "rpcallowip=127.0.0.1"
    echo "rpcport=$NODE_RPC_PORT"
    # The wallet rules of the real network, so the practice app behaves the
    # same: recovery keys on everyday addresses, only the accepted signature
    # schemes, and no old-style addresses.
    echo "pqrecoverykeys=1"
    echo "pqstrongschemes=1"
    echo "pqaddressesonly=1"
  } > "$CONF"
fi

echo "== Giving the wallet server a login on the node =="
ENV_FILE="$WS/$MODE.env"
if [ -f "$ENV_FILE" ] && grep -q '^rpcauth=walletserver:' "$CONF"; then
  echo "Login already present, keeping it."
  NODE_CHANGED=0
else
  PASS="$(head -c 32 /dev/urandom | od -An -tx1 | tr -d ' \n')"
  AUTH_LINE="$(python3 - "$PASS" <<'PY'
import hashlib, hmac, os, sys
salt = os.urandom(16).hex()
digest = hmac.new(salt.encode(), sys.argv[1].encode(), hashlib.sha256).hexdigest()
print("rpcauth=walletserver:%s$%s" % (salt, digest))
PY
)"
  sed -i '/^rpcauth=walletserver:/d' "$CONF"
  echo "$AUTH_LINE" >> "$CONF"
  umask 077
  cat > "$ENV_FILE" <<ENV
COIN=Quidpay
NET=$NET
DB_ENGINE=leveldb
DB_DIRECTORY=$WS/db-$MODE
DAEMON_URL=http://walletserver:$PASS@127.0.0.1:$NODE_RPC_PORT/
SERVICES=ssl://:$PUBLIC_PORT,rpc://127.0.0.1:$ADMIN_PORT
SSL_CERTFILE=$WS/tls/fullchain.pem
SSL_KEYFILE=$WS/tls/privkey.pem
PEER_DISCOVERY=off
ENV
  umask 022
  NODE_CHANGED=1
fi
chown -R quidpay:quidpay "$WS" "$NODE_DATA"
chmod 600 "$ENV_FILE"
chmod 750 "$NODE_DATA"

if [ "$MODE" = practice ]; then
  cat > /etc/systemd/system/$NODE_SERVICE.service <<UNIT
[Unit]
Description=Quidpay practice chain node
After=network-online.target
Wants=network-online.target

[Service]
User=quidpay
Group=quidpay
ExecStart=$ROOT/bin/quidpayd -datadir=$NODE_DATA -conf=$CONF -printtoconsole=0
ExecStop=$ROOT/bin/quidpay-cli -datadir=$NODE_DATA stop
Restart=on-failure
TimeoutStopSec=120
NoNewPrivileges=true
ProtectSystem=full
PrivateTmp=true

[Install]
WantedBy=multi-user.target
UNIT
  cat > "$ROOT/practice-cli" <<CLI
#!/bin/sh
exec sudo -u quidpay $ROOT/bin/quidpay-cli -datadir=$NODE_DATA "\$@"
CLI
  chmod 755 "$ROOT/practice-cli"
  install -m 755 "$HERE/practice-coins.sh" "$ROOT/practice-coins"
fi

cat > /etc/systemd/system/$SERVICE.service <<UNIT
[Unit]
Description=Quidpay wallet server ($MODE)
After=network-online.target $NODE_SERVICE.service
Wants=network-online.target $NODE_SERVICE.service

[Service]
User=quidpay
Group=quidpay
EnvironmentFile=$ENV_FILE
ExecStart=$WS/venv/bin/python $WS/quidpay_wallet_server.py
Restart=always
RestartSec=10
LimitNOFILE=8192
TimeoutStopSec=60
NoNewPrivileges=true
ProtectSystem=full
PrivateTmp=true

[Install]
WantedBy=multi-user.target
UNIT

echo "== Starting the services =="
systemctl daemon-reload
if [ "$NODE_CHANGED" = 1 ]; then
  systemctl enable "$NODE_SERVICE" >/dev/null 2>&1 || true
  systemctl restart "$NODE_SERVICE"
  echo "Waiting for the node to come back..."
  for _ in $(seq 1 60); do
    if sudo -u quidpay "$ROOT/bin/quidpay-cli" -datadir="$NODE_DATA" getblockcount >/dev/null 2>&1; then break; fi
    sleep 2
  done
fi
systemctl enable "$SERVICE" >/dev/null 2>&1
systemctl restart "$SERVICE"

if command -v ufw >/dev/null && ufw status | grep -q "Status: active"; then
  ufw allow $PUBLIC_PORT/tcp comment "Quidpay wallet server ($MODE)"
fi

sleep 8
echo
echo "== Done =="
if systemctl is-active --quiet "$SERVICE"; then
  echo "The wallet server is running. Phones connect to $CERT_NAME:$PUBLIC_PORT"
else
  echo "The wallet server did not start. Show the reason with:"
  echo "  sudo journalctl -u $SERVICE -n 40 --no-pager"
fi
if [ "$MODE" = practice ]; then
  echo "Send practice coins to a phone with:"
  echo "  sudo $ROOT/practice-coins <address from the phone> 25"
fi
