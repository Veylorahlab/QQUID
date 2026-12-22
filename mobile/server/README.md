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
