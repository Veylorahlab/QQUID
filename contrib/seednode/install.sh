#!/usr/bin/env bash
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
#
# Installs a public Quidpay seed node on Ubuntu from a release package.
# It only adds its own user, folder, service, firewall rule and log
# rotation; nothing else on the server is changed.
#
#   /opt/quidpay/bin       quidpayd and quidpay-cli
#   /opt/quidpay/data      blockchain data and quidpay.conf
#   /opt/quidpay/cli       shortcut for quidpay-cli with the right settings
#
# Usage:
#   sudo bash install.sh [--testnet] <release-package.tar.gz> [peer-ip ...]
# The optional peer IPs are your other seed nodes; the node keeps a
# connection to each of them.
#
# Add --testnet as the first argument for a testnet node. It gets its own
# user, folder (/opt/quidpay-testnet), service (quidpayd-testnet) and ports,
# so it can run next to a mainnet node on the same server.
export LC_ALL=C
set -euo pipefail

NETWORK="main"
if [ "${1:-}" = "--testnet" ]; then NETWORK="test"; shift; fi
if [ "$NETWORK" = "test" ]; then
  ROOT=/opt/quidpay-testnet
  RUN_USER=quidpay-testnet
  SERVICE=quidpayd-testnet
  P2P_PORT=41420
  RPC_PORT=17585
  LOG_FILE="$ROOT/data/testnet/debug.log"
else
  ROOT=/opt/quidpay
  RUN_USER=quidpay
  SERVICE=quidpayd
  P2P_PORT=41410
  RPC_PORT=7585
  LOG_FILE="$ROOT/data/debug.log"
fi

if [ "$(id -u)" -ne 0 ]; then echo "Run this with sudo." >&2; exit 1; fi
if [ "$#" -lt 1 ]; then
  echo "Usage: sudo bash install.sh [--testnet] <release-package.tar.gz> [peer-ip ...]" >&2
  exit 1
fi
PACKAGE="$1"
shift
if [ ! -f "$PACKAGE" ]; then echo "Package not found: $PACKAGE" >&2; exit 1; fi
for peer in "$@"; do
  if ! [[ "$peer" =~ ^[0-9]{1,3}(\.[0-9]{1,3}){3}$ ]]; then
    echo "Not an IPv4 address: $peer" >&2
    exit 1
  fi
done
for tool in ss tar systemctl; do
  if ! command -v "$tool" >/dev/null; then echo "Missing tool: $tool" >&2; exit 1; fi
done

echo "== Checking that the Quidpay ports are free =="
for port in $P2P_PORT $RPC_PORT; do
  if ss -tlnH "sport = :$port" | grep -q .; then
    if ! ss -tlnpH "sport = :$port" | grep -q quidpayd; then
      echo "Port $port is already used by another program. Stopping so nothing is disturbed." >&2
      ss -tlnpH "sport = :$port" >&2 || true
      exit 1
    fi
  fi
done

echo "== Unpacking the release package =="
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
tar -xzf "$PACKAGE" -C "$WORK"
QUIDPAYD="$(find "$WORK" -maxdepth 3 -type f -name quidpayd -print -quit)"
BIN_DIR="$(dirname "${QUIDPAYD:-/nonexistent/quidpayd}")"
if [ -z "$BIN_DIR" ] || [ ! -f "$BIN_DIR/quidpay-cli" ]; then
  echo "The package does not contain quidpayd and quidpay-cli." >&2
  exit 1
fi
if ! "$BIN_DIR/quidpayd" -version >/dev/null; then
  echo "quidpayd from the package does not run on this server." >&2
  exit 1
fi

echo "== Creating the $RUN_USER user and folders =="
id "$RUN_USER" >/dev/null 2>&1 || useradd --system --home-dir "$ROOT" --shell /usr/sbin/nologin "$RUN_USER"
mkdir -p "$ROOT/bin" "$ROOT/data"
if systemctl is-active --quiet "$SERVICE"; then systemctl stop "$SERVICE"; fi
install -m 755 "$BIN_DIR/quidpayd" "$BIN_DIR/quidpay-cli" "$ROOT/bin/"

echo "== Writing the node settings =="
CONF="$ROOT/data/quidpay.conf"
if [ ! -f "$CONF" ]; then
  {
    echo "# Quidpay seed node settings"
    echo "server=1"
    echo "listen=1"
    echo "disablewallet=1"
    echo "maxconnections=256"
    echo "shrinkdebugfile=0"
    if [ "$NETWORK" = "test" ]; then
      echo "testnet=1"
      echo "[test]"
    fi
    echo "port=$P2P_PORT"
    echo "rpcport=$RPC_PORT"
    echo "rpcbind=127.0.0.1"
    echo "rpcallowip=127.0.0.1"
    for peer in "$@"; do echo "addnode=$peer:$P2P_PORT"; done
  } > "$CONF"
else
  echo "Keeping the existing $CONF"
fi
chown -R "$RUN_USER:$RUN_USER" "$ROOT"
chmod 750 "$ROOT/data"
chmod 640 "$CONF"

cat > "$ROOT/cli" <<CLI
#!/usr/bin/env bash
exec sudo -u $RUN_USER $ROOT/bin/quidpay-cli -datadir=$ROOT/data "\$@"
CLI
chmod 755 "$ROOT/cli"

echo "== Installing the service =="
cat > "/etc/systemd/system/$SERVICE.service" <<UNIT
[Unit]
Description=Quidpay seed node ($NETWORK)
After=network-online.target
Wants=network-online.target

[Service]
Type=simple
User=$RUN_USER
Group=$RUN_USER
ExecStart=$ROOT/bin/quidpayd -datadir=$ROOT/data -conf=$CONF -printtoconsole=0
ExecStop=$ROOT/bin/quidpay-cli -datadir=$ROOT/data stop
ExecReload=/bin/kill -HUP \$MAINPID
Restart=on-failure
RestartSec=30
TimeoutStartSec=infinity
TimeoutStopSec=600
LimitNOFILE=8192

# Hardening
NoNewPrivileges=true
PrivateTmp=true
PrivateDevices=true
ProtectSystem=strict
ProtectHome=true
ReadWritePaths=$ROOT/data
ProtectKernelTunables=true
ProtectKernelModules=true
ProtectControlGroups=true
RestrictAddressFamilies=AF_INET AF_INET6 AF_UNIX AF_NETLINK
RestrictNamespaces=true
RestrictRealtime=true
RestrictSUIDSGID=true
LockPersonality=true
MemoryDenyWriteExecute=true
SystemCallArchitectures=native
CapabilityBoundingSet=
AmbientCapabilities=

[Install]
WantedBy=multi-user.target
UNIT

echo "== Installing log rotation =="
cat > "/etc/logrotate.d/$SERVICE" <<ROTATE
$LOG_FILE {
    weekly
    rotate 8
    compress
    delaycompress
    missingok
    notifempty
    su $RUN_USER $RUN_USER
    create 640 $RUN_USER $RUN_USER
    postrotate
        systemctl kill --signal=HUP $SERVICE.service >/dev/null 2>&1 || true
    endscript
}
ROTATE

systemctl daemon-reload
systemctl enable --now "$SERVICE"

echo "== Firewall =="
if command -v ufw >/dev/null && ufw status | grep -q "Status: active"; then
  ufw allow "$P2P_PORT/tcp" comment "Quidpay node ($NETWORK)"
else
  echo "ufw is not active, so no firewall rule was added."
  echo "If this server has another firewall, open TCP port $P2P_PORT there."
fi

sleep 5
echo
echo "== Done =="
"$ROOT/cli" getnetworkinfo | grep -E '"subversion"|"connections"' || true
if [ "$NETWORK" = "test" ]; then
  echo "Check the node any time with:  sudo bash status.sh --testnet"
else
  echo "Check the node any time with:  sudo bash status.sh"
fi
