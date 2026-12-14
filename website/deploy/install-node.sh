#!/usr/bin/env bash
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
#
# Builds and installs a Quidpay node in /opt/quidpay, run by its own
# "quidpay" user, without touching anything else on the server.
#
#   /opt/quidpay/src       source code (this repository)
#   /opt/quidpay/bin       quidpayd and quidpay-cli
#   /opt/quidpay/data      blockchain data and quidpay.conf
#   /opt/quidpay/cli       shortcut for quidpay-cli with the right settings
#
# Usage (from the top folder of the source code):
#   sudo bash website/deploy/install-node.sh [peer-ip ...]
# The optional peer IPs are your other Quidpay servers; the node keeps a
# connection to each of them.
export LC_ALL=C
set -euo pipefail

if [ "$(id -u)" -ne 0 ]; then echo "Run this with sudo." >&2; exit 1; fi
SRC="$(cd "$(dirname "$0")/../.." && pwd)"
ROOT=/opt/quidpay
P2P_PORT=41410

for port in $P2P_PORT 7585; do
  if ss -tlnH "sport = :$port" | grep -q .; then
    if ! ss -tlnpH "sport = :$port" | grep -q quidpayd; then
      echo "Port $port is already used by another program. Stopping so nothing is disturbed." >&2
      exit 1
    fi
  fi
done

echo "== Installing build tools =="
apt-get update -q
DEBIAN_FRONTEND=noninteractive apt-get install -y -q build-essential cmake ninja-build pkg-config git \
  libboost-dev libevent-dev libsqlite3-dev

echo "== Creating the quidpay user and folders =="
id quidpay >/dev/null 2>&1 || useradd --system --home-dir "$ROOT" --shell /usr/sbin/nologin quidpay
mkdir -p "$ROOT/bin" "$ROOT/data"
if [ "$SRC" != "$ROOT/src" ]; then
  rm -rf "$ROOT/src"
  cp -a "$SRC" "$ROOT/src"
fi

echo "== Building (this takes 20 to 40 minutes) =="
cmake -S "$ROOT/src" -B "$ROOT/src/build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_GUI=OFF -DENABLE_IPC=OFF -DBUILD_TESTS=OFF -DBUILD_BENCH=OFF -DBUILD_FUZZ_BINARY=OFF
cmake --build "$ROOT/src/build" -j"$(nproc)" --target quidpayd quidpay-cli
install -m 755 "$ROOT/src/build/bin/quidpayd" "$ROOT/src/build/bin/quidpay-cli" "$ROOT/bin/"

echo "== Writing the node settings =="
CONF="$ROOT/data/quidpay.conf"
if [ ! -f "$CONF" ]; then
  {
    echo "# Quidpay node settings"
    echo "server=1"
    echo "listen=1"
    echo "port=$P2P_PORT"
    echo "txindex=1"
    echo "rpcbind=127.0.0.1"
    echo "rpcallowip=127.0.0.1"
    echo "disablewallet=1"
    for peer in "$@"; do echo "addnode=$peer:$P2P_PORT"; done
  } > "$CONF"
fi
chown -R quidpay:quidpay "$ROOT"
chmod 750 "$ROOT/data"

cat > "$ROOT/cli" <<CLI
#!/usr/bin/env bash
exec sudo -u quidpay $ROOT/bin/quidpay-cli -datadir=$ROOT/data "\$@"
CLI
chmod 755 "$ROOT/cli"

echo "== Starting the node as a service =="
cat > /etc/systemd/system/quidpayd.service <<UNIT
[Unit]
Description=Quidpay node
After=network-online.target
Wants=network-online.target

[Service]
User=quidpay
Group=quidpay
ExecStart=$ROOT/bin/quidpayd -datadir=$ROOT/data -conf=$CONF -printtoconsole=0
ExecStop=$ROOT/bin/quidpay-cli -datadir=$ROOT/data stop
Restart=on-failure
TimeoutStopSec=300
NoNewPrivileges=true
ProtectSystem=full
PrivateTmp=true

[Install]
WantedBy=multi-user.target
UNIT
systemctl daemon-reload
systemctl enable --now quidpayd

if command -v ufw >/dev/null && ufw status | grep -q "Status: active"; then
  ufw allow $P2P_PORT/tcp comment "Quidpay node"
fi

sleep 5
echo
echo "== Done =="
"$ROOT/cli" getnetworkinfo | grep -E '"subversion"|"connections"' || true
echo "Check the node any time with:  $ROOT/cli getblockchaininfo"
