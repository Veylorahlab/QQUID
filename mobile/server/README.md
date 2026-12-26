# Quidpay wallet server

The phone wallet is a light wallet: it asks this server for the history of
its own addresses and gives it signed payments to broadcast. The server is
the stock [ElectrumX](https://github.com/spesmilo/electrumx) (package `e-x`,
MIT licence), unmodified. `quidpay_wallet_server.py` only tells it about the
Quidpay networks and starts it. It follows a `quidpayd` node over RPC and
never sees a key.

## Install

On the server that already runs the Quidpay node and website:

```
sudo bash mobile/server/install-wallet-server.sh practice
```

`practice` sets up a private practice chain (its own small node, coins with
no value) so the app can be tried before launch. Phones connect to
`quidpay.org:50012`.

```
sudo bash mobile/server/install-wallet-server.sh main
```

`main` serves the real network on `quidpay.org:50002`. It restarts the node
once to add a login for the wallet server.

Both use the website's existing HTTPS certificate and renew with it. The
script does not change nginx. It stops if a port it needs is taken.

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
