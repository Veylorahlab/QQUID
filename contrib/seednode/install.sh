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
#   sudo bash install.sh <release-package.tar.gz> [peer-ip ...]
# The optional peer IPs are your other seed nodes; the node keeps a
# connection to each of them.
export LC_ALL=C
set -euo pipefail

ROOT=/opt/quidpay
P2P_PORT=41410
RPC_PORT=7585
SERVICE=quidpayd

if [ "$(id -u)" -ne 0 ]; then echo "Run this with sudo." >&2; exit 1; fi
if [ "$#" -lt 1 ]; then
  echo "Usage: sudo bash install.sh <release-package.tar.gz> [peer-ip ...]" >&2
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

echo "== Creating the quidpay user and folders =="
id quidpay >/dev/null 2>&1 || useradd --system --home-dir "$ROOT" --shell /usr/sbin/nologin quidpay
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
    echo "port=$P2P_PORT"
    echo "rpcport=$RPC_PORT"
    echo "rpcbind=127.0.0.1"
    echo "rpcallowip=127.0.0.1"
    echo "disablewallet=1"
    echo "maxconnections=256"
    echo "shrinkdebugfile=0"
    for peer in "$@"; do echo "addnode=$peer:$P2P_PORT"; done
  } > "$CONF"
else
  echo "Keeping the existing $CONF"
fi
chown -R quidpay:quidpay "$ROOT"
chmod 750 "$ROOT/data"
chmod 640 "$CONF"

cat > "$ROOT/cli" <<CLI
#!/usr/bin/env bash
exec sudo -u quidpay $ROOT/bin/quidpay-cli -datadir=$ROOT/data "\$@"
CLI
chmod 755 "$ROOT/cli"

echo "== Installing the service =="
cat > "/etc/systemd/system/$SERVICE.service" <<UNIT
[Unit]
Description=Quidpay seed node
After=network-online.target
Wants=network-online.target

[Service]
Type=simple
User=quidpay
Group=quidpay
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
cat > /etc/logrotate.d/quidpay <<ROTATE
$ROOT/data/debug.log {
    weekly
    rotate 8
    compress
    delaycompress
    missingok
    notifempty
    su quidpay quidpay
    create 640 quidpay quidpay
    postrotate
        systemctl kill --signal=HUP $SERVICE.service >/dev/null 2>&1 || true
    endscript
}
ROTATE

systemctl daemon-reload
systemctl enable --now "$SERVICE"

echo "== Firewall =="
if command -v ufw >/dev/null && ufw status | grep -q "Status: active"; then
  ufw allow "$P2P_PORT/tcp" comment "Quidpay node"
else
  echo "ufw is not active, so no firewall rule was added."
  echo "If this server has another firewall, open TCP port $P2P_PORT there."
fi

sleep 5
echo
echo "== Done =="
"$ROOT/cli" getnetworkinfo | grep -E '"subversion"|"connections"' || true
echo "Check the node any time with:  sudo bash status.sh"
