# Quidpay wallet server

The phone wallet is a light wallet: it asks this server for the history of
its own addresses and gives it signed payments to broadcast. The server is
the stock [ElectrumX](https://github.com/spesmilo/electrumx) (package `e-x`,
MIT licence), unmodified. `quidpay_wallet_server.py` only tells it about the
Quidpay networks and starts it. It follows a `quidpayd` node over RPC and
never sees a key.

## Install

The app connects to `wallet.quidpay.org`. On a server that already runs the
Quidpay node (installed in `/opt/quidpay` by `website/deploy/install-node.sh`):

1. At the company where the domain is registered, add a DNS record of type
   `A`, name `wallet`, value the server's public IP address. If the domain is
   behind a proxy service, set this record to "DNS only": the phones connect
   to ports 50002 and 50012 directly.
2. Get the certificate the phones will check. With nginx running on the
   server:

   ```
   sudo certbot certonly --nginx -d wallet.quidpay.org
   ```

   Without a web server on it (port 80 must be open while this runs):

   ```
   sudo certbot certonly --standalone -d wallet.quidpay.org
   ```

3. Install the wallet server:

   ```
   sudo bash mobile/server/install-wallet-server.sh practice
   ```

   `practice` sets up a private practice chain (its own small node, coins
   with no value) so the app can be tried before launch. Phones connect to
   `wallet.quidpay.org:50012`.

   ```
   sudo bash mobile/server/install-wallet-server.sh main
   ```

   `main` serves the real network on `wallet.quidpay.org:50002`. It restarts
   the node once to add a login for the wallet server.

Both use that certificate and follow its renewals. The script does not change
nginx. It stops if a port it needs is taken, and opens its own port in the
firewall when ufw is on.

For another name, run the script with `CERT_NAME=<name>` in front and build
the app with that name in `mobile/app/lib/core/network.dart` (or type it
under Settings, Wallet server, in the app).

## Practice coins

```
sudo /opt/quidpay/practice-coins <address from the phone> 25
```

The first run mines the coins (about a minute). Each run also mines one
block so the payment confirms. To confirm a payment sent *from* the phone:

```
sudo /opt/quidpay/practice-coins block
```

## Day to day

| | Practice | Real network |
| --- | --- | --- |
| Service | `quidpay-wallet-practice` | `quidpay-wallet-main` |
| Port (TLS) | 50012 | 50002 |
| Status | `systemctl status quidpay-wallet-practice` | `systemctl status quidpay-wallet-main` |
| Log | `journalctl -u quidpay-wallet-practice -n 50` | `journalctl -u quidpay-wallet-main -n 50` |

Files live in `/opt/quidpay/wallet-server`. The index (`db-*`) can be
deleted while the service is stopped; it is rebuilt from the node.

The node must keep `txindex=1` (the node install script sets it).

## Moving to version 1.1.0

Version 1.1.0 of the node starts a new main chain and changes the wallet's
addresses, so a wallet server installed for an earlier version has to be
rebuilt. Stop the service, delete its `db-main` folder and start it again once the
node runs 1.1.0.

A practice chain made by an earlier version of this script does not have the
real network's wallet rules. Add these three lines under `[regtest]` in
`/opt/quidpay/practice-data/quidpay.conf`, then delete the `regtest` folder
next to it and the wallet server's `db-practice` folder, and restart both
services:

```
pqrecoverykeys=1
pqstrongschemes=1
pqaddressesonly=1
```

The practice coins start again from nothing; run `practice-coins` as before.
