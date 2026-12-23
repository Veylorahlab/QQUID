#!/usr/bin/env bash
# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
#
# Quidpay CPU miner helper for Linux and macOS.
#
# Mines with the node's built-in yespower miner. Each thread uses its own
# address from your wallet, so the threads never repeat each other's work.
# Every round tries a limited number of hashes and then asks the node for a
# fresh block template, so a thread never keeps working on an old block.
#
# The script starts the node (quidpayd) if it is not running yet, loads the
# wallet or creates it the first time, waits until the node has caught up with
# the network and then mines. Rewards go to addresses from your own wallet; the
# script contains no address.
#
# It uses quidpay-cli and quidpayd from the folder of this script or its bin
# folder if they are there, and from your PATH otherwise. Set QPAY_BIN to use
# the programs in another folder.
#
# Usage:  ./quidpay-mine.sh [threads] [wallet-name]
# Stop:   press Ctrl+C
export LC_ALL=C
set -euo pipefail

cpu_count() {
  nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || getconf _NPROCESSORS_ONLN 2>/dev/null || echo 1
}

HERE="$(cd "$(dirname "$0")" && pwd)"
CORES="$(cpu_count)"
# Without a number, one thread is left free so the computer stays usable.
THREADS="${1:-$((CORES > 1 ? CORES - 1 : 1))}"
WALLET="${2:-main}"
TRIES="${QPAY_TRIES_PER_ROUND:-20000}"

find_program() {
  local folder
  for folder in "${QPAY_BIN:-}" "$HERE" "$HERE/bin"; do
    if [ -n "$folder" ] && [ -x "$folder/$1" ]; then
      echo "$folder/$1"
      return
    fi
  done
  echo "$1"
}
CLI="${QPAY_CLI:-$(find_program quidpay-cli)}"
DAEMON="$(find_program quidpayd)"

if ! [[ "$THREADS" =~ ^[1-9][0-9]*$ ]]; then
  echo "The number of threads must be a whole number, for example: ./quidpay-mine.sh 4" >&2
  exit 1
fi

if ! command -v "$CLI" >/dev/null 2>&1; then
  echo "Cannot find quidpay-cli. Keep this script in the unpacked Quidpay folder, next to the bin folder." >&2
  exit 1
fi

# Start the node if it is not running.
if ! "$CLI" getblockchaininfo >/dev/null 2>&1; then
  if ! command -v "$DAEMON" >/dev/null 2>&1; then
    echo "The node is not running and quidpayd was not found. Keep this script in the unpacked Quidpay folder." >&2
    exit 1
  fi
  echo "Starting the Quidpay node. It keeps running in the background."
  "$DAEMON" -daemon -rpcthreads="$((THREADS + 8 > 16 ? THREADS + 8 : 16))" >/dev/null
  waited=0
  until "$CLI" getblockchaininfo >/dev/null 2>&1; do
    sleep 3
    waited=$((waited + 3))
    if [ "$waited" -ge 180 ]; then
      echo "The node did not start. If the Quidpay wallet program is open, close it and try again." >&2
      exit 1
    fi
  done
elif [ "$THREADS" -gt 12 ]; then
  echo "Note: the node was already running. If you see 'work queue depth exceeded', stop the node with 'quidpay-cli stop' and start this script again, so it can start the node with room for $THREADS threads."
fi

# Read one number from the node's getblockchaininfo answer.
chain_number() {
  sed -n "s/^ *\"$1\": *\([0-9][0-9]*\).*/\1/p" <<<"$2" | head -n 1
}

# The node is ready when it has caught up with the network. A brand-new chain
# has no recent block, so every node reports that it is still syncing until the
# first blocks exist. In that case the node is ready when it has peers and
# nobody has shown it a block yet.
node_ready() {
  local info blocks headers peers
  info="$("$CLI" getblockchaininfo 2>/dev/null)" || return 1
  if grep -q '"initialblockdownload": false' <<<"$info"; then return 0; fi
  blocks="$(chain_number blocks "$info")"
  headers="$(chain_number headers "$info")"
  peers="$("$CLI" getconnectioncount 2>/dev/null || echo 0)"
  [ "$blocks" = "0" ] && [ "$headers" = "0" ] && [ "$peers" -gt 0 ]
}

if [ "${QPAY_SKIP_SYNC_CHECK:-0}" != "1" ]; then
  told=0
  while true; do
    # Two checks half a minute apart, so a node that has only just started
    # gets time to hear about existing blocks from its peers.
    if node_ready; then
      if "$CLI" getblockchaininfo | grep -q '"initialblockdownload": false'; then break; fi
      sleep 30
      if node_ready; then break; fi
    fi
    if [ "$told" = "0" ]; then
      echo "Your node is still syncing or has no connections yet. Mining starts by itself when it has caught up."
      told=1
    fi
    sleep 10
  done
fi

# Load the wallet, or create it the first time.
if ! "$CLI" listwallets | grep -q "\"$WALLET\""; then
  if ! "$CLI" loadwallet "$WALLET" >/dev/null 2>&1; then
    "$CLI" createwallet "$WALLET" >/dev/null
    echo "Created a new wallet called '$WALLET'. Protect it with a password and back it up (see the mining guide)."
  fi
fi

# One address per thread. A thread keeps its address between runs.
thread_address() {
  local label="miner-thread-$1" addr
  addr="$("$CLI" -rpcwallet="$WALLET" getaddressesbylabel "$label" 2>/dev/null | sed -n 's/^ *"\([A-Za-z0-9]\{20,\}\)": *{.*/\1/p' | head -n 1)"
  if [ -z "$addr" ]; then
    addr="$("$CLI" -rpcwallet="$WALLET" getnewaddress "$label")"
  fi
  echo "$addr"
}

echo "Mining with $THREADS of $CORES threads into wallet '$WALLET'. Press Ctrl+C to stop."
pids=()
# Stop every miner thread together with the command it is running at that
# moment, so nothing is left behind after Ctrl+C.
cleanup() {
  trap - INT TERM
  echo
  echo "Stopping miners..."
  local pid
  for pid in "${pids[@]}"; do
    if command -v pkill >/dev/null 2>&1; then pkill -P "$pid" 2>/dev/null || true; fi
    kill "$pid" 2>/dev/null || true
  done
  wait 2>/dev/null || true
}
trap cleanup INT TERM

for ((i = 1; i <= THREADS; i++)); do
  addr="$(thread_address "$i")"
  (
    while true; do
      out="$("$CLI" generatetoaddress 1 "$addr" "$TRIES" 2>&1 || true)"
      if [[ "$out" =~ [0-9a-f]{64} ]]; then
        echo "$(date '+%H:%M:%S') thread $i found block ${BASH_REMATCH[0]}"
      elif [[ "$out" == *time-before-launch* ]]; then
        if [ "$i" = "1" ]; then
          echo "$(date '+%H:%M:%S') The network has not launched yet. Mining starts by itself at the launch time."
        fi
        sleep 30
      elif [[ "$out" == *error* ]]; then
        echo "$(date '+%H:%M:%S') thread $i: $out" >&2
        sleep 5
      fi
    done
  ) &
  pids+=("$!")
done

# A sign of life every ten minutes.
(
  while sleep 600; do
    height="$(chain_number blocks "$("$CLI" getblockchaininfo 2>/dev/null || true)")"
    echo "$(date '+%H:%M:%S') still mining, network height ${height:-unknown}"
  done
) &
pids+=("$!")
wait
