#!/bin/sh
# QuidPay hashrate dashboard and alerts: installer for the pool server.
#   sudo sh install.sh            install (or update) and run once
#   sudo sh install.sh --check    show what would happen, change nothing
# It adds its own files, its own systemd timer, one page and a menu link on
# the website. The node, the pool and the website service are not touched
# or restarted.
#
# Other places, if this server differs (set before the command):
#   QPAY_WEBROOT   the website's public folder   (/opt/quidpay/website/public)
#   QPAY_COOKIE    the node's RPC cookie          (/opt/quidpay/data/.cookie)
#   QPAY_RPC_URL   the node's RPC address         (http://127.0.0.1:7585)
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
WEBROOT=${QPAY_WEBROOT:-/opt/quidpay/website/public}
COOKIE=${QPAY_COOKIE:-/opt/quidpay/data/.cookie}
RPC_URL=${QPAY_RPC_URL:-http://127.0.0.1:7585}
# Only for trying the installer somewhere harmless: a folder to install under.
R=${QPAY_INSTALL_ROOT:-}
CHECK=0; [ "${1:-}" = "--check" ] && CHECK=1
[ "${1:-}" = "" ] || [ "$CHECK" -eq 1 ] || { echo "Usage: sudo sh install.sh [--check]"; exit 1; }

[ "$(id -u)" -eq 0 ] || { echo "Run with sudo."; exit 1; }
command -v python3 >/dev/null || { echo "python3 is needed."; exit 1; }
command -v systemctl >/dev/null || { echo "systemd is needed."; exit 1; }
command -v sha256sum >/dev/null || { echo "sha256sum is needed."; exit 1; }
SYSTEMD_VERSION=$(systemctl --version 2>/dev/null | sed -n '1s/^systemd \([0-9][0-9]*\).*/\1/p')
[ "${SYSTEMD_VERSION:-0}" -ge 247 ] || { echo "systemd 247 or newer is needed (this is ${SYSTEMD_VERSION:-unknown}). Nothing changed."; exit 1; }
python3 -c 'import sys; sys.exit(0 if sys.version_info >= (3, 8) else 1)' || { echo "Python 3.8 or newer is needed."; exit 1; }
[ -f "$WEBROOT/index.html" ] || { echo "Website not found at $WEBROOT (set QPAY_WEBROOT). Nothing changed."; exit 1; }
[ -f "$COOKIE" ] || { echo "The node's cookie is not at $COOKIE (is quidpayd running? set QPAY_COOKIE). Nothing changed."; exit 1; }

echo "== Checking files"
( cd "$HERE" && sha256sum -c SHA256SUMS ) || { echo "Checksum mismatch. Nothing changed."; exit 1; }

# The monitor runs as the user that owns the node's cookie: the only user,
# besides root, that can talk to the node.
RUN_USER=$(stat -c %U "$COOKIE")
RUN_GROUP=$(stat -c %G "$COOKIE")
case "$RUN_USER" in UNKNOWN|"") echo "Cannot tell which user owns $COOKIE. Nothing changed."; exit 1;; esac
echo "== The monitor will run as $RUN_USER:$RUN_GROUP (owner of the node's cookie)"

DATA_DIR="$WEBROOT/hashrate-data"
CONF="$R/etc/quidpay/hashrate.json"
TMPCONF=$(mktemp)
trap 'rm -f "$TMPCONF"' EXIT
if [ -f "$CONF" ]; then
  cp "$CONF" "$TMPCONF"
else
  sed -e "s#http://127.0.0.1:7585#$RPC_URL#" -e "s#/opt/quidpay/data/.cookie#$COOKIE#" \
      -e "s#/opt/quidpay/website/public/hashrate-data#$DATA_DIR#" "$HERE/config.example.json" > "$TMPCONF"
fi

echo "== Node check (reads the chain; writes and sends nothing)"
if python3 -I "$HERE/quidpay_hashrate.py" --config "$TMPCONF" --check; then :; else
  echo "The node did not answer as needed (see above). Nothing changed."
  echo "If the node is still starting or catching up, wait and run this again."
  exit 1
fi

echo "== Website page (dry run)"
if [ "$CHECK" -eq 1 ]; then
  QPAY_WEBROOT="$WEBROOT" python3 -I "$HERE/make-hashrate-page.py" --check
  echo; echo "CHECK done. Nothing changed."; exit 0
fi
PAGELOG=$(mktemp)
trap 'rm -f "$TMPCONF" "$PAGELOG"' EXIT
if QPAY_WEBROOT="$WEBROOT" python3 -I "$HERE/make-hashrate-page.py" --check > "$PAGELOG" 2>&1; then
  echo "   the page can be built"
else
  cat "$PAGELOG"; echo "The website page cannot be built (see above). Nothing changed."; exit 1
fi

echo "== Installing the program"
install -d -m 0755 "$R/opt/quidpay/hashrate"
install -m 0755 "$HERE/quidpay_hashrate.py" "$R/opt/quidpay/hashrate/quidpay_hashrate.py"
install -d -m 0755 "$R/etc/quidpay"
if [ ! -f "$CONF" ]; then
  install -m 0644 "$TMPCONF" "$CONF"
  echo "   wrote $CONF"
else
  echo "   kept existing $CONF"
fi
LABELS="$R/etc/quidpay/miner-labels.conf"
if [ ! -f "$LABELS" ]; then
  install -m 0600 -o root -g root "$HERE/miner-labels.example.conf" "$LABELS"
  echo "   wrote $LABELS (root only, no addresses in it yet)"
else
  chown root:root "$LABELS"; chmod 0600 "$LABELS"
  echo "   kept existing $LABELS (root only)"
fi
TG="$R/etc/quidpay/hashrate-telegram.json"
if [ ! -f "$TG" ]; then
  install -m 0600 -o root -g root "$HERE/telegram.example.json" "$TG"
  echo "   wrote empty $TG (root only). Add bot_token and chat_id to get Telegram alerts."
else
  chown root:root "$TG"; chmod 0600 "$TG"
  echo "   kept existing $TG (root only)"
fi

echo "== Website page"
QPAY_WEBROOT="$WEBROOT" python3 -I "$HERE/make-hashrate-page.py"
install -d -m 0755 -o "$RUN_USER" -g "$RUN_GROUP" "$DATA_DIR"

echo "== Installing the systemd timer"
install -d -m 0755 "$R/etc/systemd/system"
sed -e "s#@RUN_USER@#$RUN_USER#" -e "s#@RUN_GROUP@#$RUN_GROUP#" -e "s#@DATA_DIR@#$DATA_DIR#" \
  "$HERE/systemd/quidpay-hashrate.service" > "$R/etc/systemd/system/quidpay-hashrate.service"
chmod 0644 "$R/etc/systemd/system/quidpay-hashrate.service"
install -m 0644 "$HERE/systemd/quidpay-hashrate.timer" "$R/etc/systemd/system/quidpay-hashrate.timer"
systemctl daemon-reload

echo "== First run (the first one reads 1000 blocks and can take a minute)"
systemctl start quidpay-hashrate.service || true
systemctl enable --now quidpay-hashrate.timer
journalctl -u quidpay-hashrate.service -n 12 --no-pager || true
echo
if [ -s "$DATA_DIR/hashrate.json" ]; then
  echo "Installed. The figures are written: $DATA_DIR/hashrate.json"
else
  echo "Installed, but the first run wrote no figures yet. See: journalctl -u quidpay-hashrate.service -n 30"
fi
echo "Page:            https://quidpay.org/hashrate.html"
echo "Logs:            journalctl -u quidpay-hashrate.service -n 50"
echo "Alerts:          /var/log/quidpay-hashrate/alerts.log"
echo "Private report:  sudo python3 -I /opt/quidpay/hashrate/quidpay_hashrate.py --report"
echo "Peers:           sudo python3 -I /opt/quidpay/hashrate/quidpay_hashrate.py --peers"
echo "Your addresses:  sudo nano /etc/quidpay/miner-labels.conf"
