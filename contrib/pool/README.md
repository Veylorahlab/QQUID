# Quidpay mining pool

A small pool server for Quidpay: miners connect over stratum, the pool follows
a `quidpayd` node, and rewards are shared and paid from a node wallet.
Step-by-step installation is in [docs/pool/INSTALL.md](../../docs/pool/INSTALL.md).

**Status: new code, not reviewed, never run on a public network.** It has only
been run on private test chains (see "Tests"). Run it on the test network and
have it reviewed before it handles coins of value.

| File | What it is |
| --- | --- |
| `quidpay_pool.py` | The pool: stratum server, share checking, accounting, payments. Python 3 standard library only. |
| `pow/` | `libqpaypow`: the node's yespower code (`src/crypto/yespower`) behind one C function. |
| `pool.conf.example` | Every setting, with comments. |
| `quidpay.conf.example` | Node settings for a pool server. |
| `systemd/` | Service files for the node, the pool and the payments. |
| `web/` | The pool's web page, in the colours of quidpay.org. Static files; they read the figures from `/api/`. |
| `nginx/` | nginx settings that serve the page and pass `/api/` on to the pool. |
| `test_pool.py` | Tests, including whole rounds on a private chain. |

## How it works

- **Work.** The pool asks the node for a block template (`getblocktemplate`
  with the `segwit` rule), builds the coinbase transaction and sends miners the
  usual stratum job. It asks again when the chain's tip changes (checked every
  second) and every 30 seconds for new transactions. The node never builds
  above the penalty-free block weight, so pool blocks earn the full reward.
- **Proof of work.** yespower 1.0, N=2048, r=8, personalization
  `Quidpay-yespower-v1`, computed by the node's own code. Share difficulty 1 is
  the target `0x0000ffff00…00`, the convention of yespower miners.
- **Blocks.** A share that meets the network target is sent to the node with
  `submitblock`, signatures included. **Signature proofs are off**: the pool
  never calls `makeprovedblock`, and `proved_blocks = true` is refused.
  Proving is optional on the network (a block without a proof commitment is
  checked as before), so nothing is lost.
- **Addresses.** A miner's user name is the Quidpay address it is paid to.
  Only `bech32pq` addresses (`qp1…`, SHA-512 script hash) are accepted, checked
  with the node's `validateaddress`. Each block the pool finds pays a new
  `bech32pq` address of the pool wallet, so no reward address is used twice.
- **Sharing (PPLNS).** When a block is found, the newest shares, up to
  `pplns_factor` times the network difficulty, are written down with the
  block. Nothing is owed yet.
- **Maturity.** `pay` credits a block once it has 101 confirmations: the
  reward less `fee_percent`, split by those shares in whole quidlets, the
  remainder to the pool. A block that left the chain is marked orphaned and
  credits nobody.
- **Payments.** Balances of `min_payout` or more are sent with the wallet's
  `sendmany`, at most `max_recipients` per transaction. The network fee comes
  out of the amounts paid, in equal parts. A payout is recorded as `sending`
  before the node is asked and `sent` after it answers. If that step is
  interrupted, no further payout starts until the operator has checked the
  wallet and run `resolve`, so nobody is paid twice.
- **Wallet.** The pool wallet is an ordinary node wallet. It is a hot wallet:
  whoever controls the server controls it. Keep it encrypted, unlock it only
  to pay, and move the pool's own income to a wallet kept elsewhere.

## Web page and figures

The pool answers on `stats_host:stats_port` (localhost) with JSON: `/stats`
for the pool's figures and `/miner/<address>` for one address (hash rate,
machines connected, balance owed, payments sent). `web/` is a page that shows
both; `nginx/pool.quidpay.org.conf` serves it and passes only those two paths
on. The artwork in `web/assets` is the site's logo and the Quidpay coin;
`make_coin_sizes.py` made the smaller coin images from `qpay-coin.png`.
Anyone can look up any address: balances in a pool are not private.

## Miners

Any stratum miner that lets the yespower parameters be set. With cpuminer-opt:

```
cpuminer -a yespower -N 2048 -R 8 -K "Quidpay-yespower-v1" -o stratum+tcp://POOL_HOST:3333 -u YOUR_QP1_ADDRESS.rig1 -p x
```

The password `d=0.5` asks for a fixed share difficulty of 0.5.

## Commands

```
quidpay_pool.py serve  pool.conf         # the server
quidpay_pool.py pay    pool.conf --dry-run
quidpay_pool.py pay    pool.conf         # credit matured blocks, pay miners
quidpay_pool.py status pool.conf         # blocks, balances, payouts
quidpay_pool.py resolve pool.conf 7 sent <txid>   # after an interrupted payout
quidpay_pool.py resolve pool.conf 7 failed
```

## Tests

```
cmake -S contrib/pool/pow -B /tmp/qpaypow && cmake --build /tmp/qpaypow
python3 contrib/pool/test_pool.py
```

The whole rounds need a node on a private chain. The private chain uses the
real yespower proof of work only while its post-quantum rules are off, and
scrypt once they are on, so the round is run on both:

```
quidpayd -regtest -auxpowactivationheight=never -keypool=5 -rpcport=18595 -rpcuser=pool -rpcpassword=poolpass
python3 contrib/pool/test_pool.py --node yespower --rpc http://127.0.0.1:18595 --rpcuser pool --rpcpassword poolpass --lib /tmp/qpaypow/libqpaypow.so

quidpayd -regtest -pqrecoverykeys=1 -pqstrongschemes=1 -pqaddressesonly=1 -rpcuser=dev -rpcpassword=devpass
python3 contrib/pool/test_pool.py --node pq --rpc http://127.0.0.1:17595 --rpcuser dev --rpcpassword devpass
```

The first shows real yespower blocks found through stratum and accepted by the
node. The second shows the real network's addresses: rewards to `bech32pq`
addresses with recovery keys, blocks without a signature proof, and payments
to miners' `bech32pq` addresses. Both check that credits, the pool's part and
the network fee add up to the rewards exactly.

## Known limits

- Not reviewed, and not tried with real mining programs yet. The job format
  follows cpuminer-opt's source; a run against it on the test network is the
  first thing to do.
- One process and one node. No failover, no TLS for miners.
- A connection is dropped once it has about 200 more refused than accepted
  shares, and each address may hold 32 connections; there is no other protection against floods. Put a firewall
  rate limit in front.
- Shares are kept for 7 days. A block found after a longer pause than that
  falls to the finder alone.
- The fee is taken from recipients in equal parts, so a small payout pays a
  larger share of it than a large one in the same transaction.
- Spending many block rewards at once makes a large payment (each reward coin
  carries a signature of about 3.3 kB). The wallet picks as few coins as
  possible.
