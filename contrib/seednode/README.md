# Quidpay seed node kit

Scripts that install a public Quidpay node on a server running Ubuntu 26.04
(24.04 also works). A seed node is an ordinary node that is always online, so
new nodes have someone to connect to.

The kit is safe to use on a server that already runs other services:

- It adds one user (`quidpay`), one folder (`/opt/quidpay`), one service
  (`quidpayd`), one log rotation rule and, if `ufw` is active, one firewall
  rule for TCP port 41410.
- It never resets or enables a firewall and never touches other services.
- It listens on TCP 41410 (peer-to-peer, public) and 127.0.0.1:7585 (RPC,
  local only). Before it changes anything it checks that both ports are free
  and stops if another program uses one of them.

| Path | Content |
|---|---|
| `/opt/quidpay/bin` | `quidpayd` and `quidpay-cli` |
| `/opt/quidpay/data` | blockchain data, `quidpay.conf`, `debug.log` |
| `/opt/quidpay/cli` | shortcut for `quidpay-cli` with the right settings |

## Install

Run one command at a time. Every command below is typed **on the server**,
in a terminal connected to it.

1. Set the release version (on the server):

       VERSION=1.0.0

2. Download the Linux package (on the server):

       curl -fsSLO "https://github.com/Veylorahlab/QQUID/releases/download/v${VERSION}/quidpay-${VERSION}-x86_64-pc-linux-gnu.tar.gz"

3. Download the checksums (on the server):

       curl -fsSLO "https://github.com/Veylorahlab/QQUID/releases/download/v${VERSION}/SHA256SUMS"

4. Check the package against the checksums (on the server). It must print
   `OK`. Stop if it does not.

       sha256sum --ignore-missing -c SHA256SUMS

5. Download the kit (on the server):

       curl -fsSL "https://github.com/Veylorahlab/QQUID/archive/refs/tags/v${VERSION}.tar.gz" | tar -xz --strip-components=2 "QQUID-${VERSION}/contrib/seednode"

6. Install the node (on the server). Add the IP addresses of your other seed
   nodes at the end, separated by spaces, or leave them out:

       sudo bash seednode/install.sh "quidpay-${VERSION}-x86_64-pc-linux-gnu.tar.gz" 203.0.113.10 203.0.113.11

   The two addresses above are placeholders. Replace them with your own.

7. Check it (on the server):

       sudo bash seednode/status.sh

The service starts by itself after a reboot.

## Testnet node

Add `--testnet` as the first argument of every script. A testnet node is kept
apart from a mainnet node and both can run on the same server:

| | Mainnet | Testnet |
|---|---|---|
| Folder | `/opt/quidpay` | `/opt/quidpay-testnet` |
| User | `quidpay` | `quidpay-testnet` |
| Service | `quidpayd` | `quidpayd-testnet` |
| Peer-to-peer port (public) | TCP 41410 | TCP 41420 |
| RPC port (127.0.0.1 only) | 7585 | 17585 |
| Log | `/opt/quidpay/data/debug.log` | `/opt/quidpay-testnet/data/testnet/debug.log` |

Install (on the server):

    sudo bash seednode/install.sh --testnet "quidpay-${VERSION}-x86_64-pc-linux-gnu.tar.gz" 203.0.113.10 203.0.113.11

Status, stop and remove (on the server):

    sudo bash seednode/status.sh --testnet

    sudo bash seednode/stop.sh --testnet

    sudo bash seednode/uninstall.sh --testnet --purge

Node commands go through `/opt/quidpay-testnet/cli`, for example
`/opt/quidpay-testnet/cli getpeerinfo`. The two-day public testnet is described
step by step in [doc/testnet-2day.md](/doc/testnet-2day.md).

## Everyday commands

All typed on the server.

| What | Command |
|---|---|
| Status | `sudo bash seednode/status.sh` |
| Stop | `sudo bash seednode/stop.sh` |
| Start | `sudo systemctl start quidpayd` |
| Restart | `sudo systemctl restart quidpayd` |
| Any node command | `/opt/quidpay/cli getpeerinfo` |
| Follow the log | `sudo tail -f /opt/quidpay/data/debug.log` |

## Update to a newer release

Download and check the new package as in steps 1 to 4, then run the install
command again. It stops the node, replaces the two programs, keeps
`quidpay.conf` and the blockchain data, and starts the node again.

## Remove

    sudo bash seednode/uninstall.sh

This removes the service, the log rotation rule, the firewall rule and the
programs. The blockchain data stays in `/opt/quidpay/data`. To delete the data
and the `quidpay` user as well:

    sudo bash seednode/uninstall.sh --purge

## Notes

- A seed node does not hold coins: the wallet is switched off.
- The website's explorer needs a transaction index. On the server that runs
  the website, add `txindex=1` to `/opt/quidpay/data/quidpay.conf` and restart
  the node, or install that node with `website/deploy/install-node.sh`.
- If your provider has its own firewall (a cloud panel), open TCP 41410 there
  too. Do not open 7585.
