# Quidpay release notes

## Quidpay 1.1.0

Quidpay 1.1.0 starts the Quidpay main network on a new chain. It replaces
version 1.0.0, which has been withdrawn.

Version 1.1.0 has a new genesis block and a new network identifier. Nodes
running 1.0.0 cannot connect to it, and blocks and coins from the 1.0.0 chain
do not exist on it. Everyone starts from block zero.

If you ran 1.0.0: stop it, keep your wallet, and delete the `blocks` and
`chainstate` folders in the data folder before starting 1.1.0. Your wallet and
its addresses keep working. Coins mined with 1.0.0 are not carried over.

Quidpay is a CPU-mined, peer-to-peer currency designed to resist known quantum
attacks from its first block. It is a public ledger, not a privacy coin. The
independent audit is complete.

### Launch

- No block above the genesis block is valid with a timestamp before the
  launch time.
- No premine. The genesis block pays nobody, and every coin is mined in public
  from block 1.
- Slow start: the block reward rises in equal steps over the first 1,440
  blocks, from 0.02777777 QPAY at block 1 to the full 40 QPAY at block 1,440.
- Block 1 starts at a raised difficulty, and the first 1,440 blocks retarget
  over a shorter window.

### Network

| Item | Value |
|---|---|
| Ticker | QPAY (smallest unit: quidlet, 0.00000001 QPAY) |
| Proof of work | yespower, mined on ordinary processors |
| Block time | 1 minute, difficulty retargeted every block |
| Block reward | 40, 10 and 2.5 QPAY per block, then a permanent 0.625 QPAY tail |
| Peer-to-peer port | TCP 41410 |
| RPC port (local only) | 7585 |
| Minimum fee | 1 quidlet per virtual byte |

### Cryptography

- Every spend is signed with a NIST post-quantum scheme. New wallets use
  ML-DSA-87 by default. SLH-DSA (hash-based) and Falcon-1024 are available from
  block 0, and the wallet lets you choose the scheme for each address.
- Default `bech32pq` addresses commit to a SHA-512 script hash.
- Change always goes to a `bech32pq` address when that is the wallet's default
  type, whatever address type the recipient uses.
- Encrypted peer-to-peer connections use ML-KEM-1024.
- Falcon-512 and ML-DSA-44, the two weakest parameter sets, are not accepted
  on mainnet. The wallet does not create or offer them, and the network
  rejects signatures for such keys from block 0.
- No ECDSA, Schnorr or secp256k1 code is present.

### Blocks

- The block size limit adapts to demand: a 4M floor, a weekly median, growth of
  at most 10% a day and a 16M ceiling, with a reward penalty for blocks above
  the normal size.

### Programs

- `quidpayd` (node), `quidpay-cli` (command line), `quidpay-qt` (desktop
  wallet), `quidpay-wallet` and `quidpay-tx`.
- Packages: Linux x86_64, Windows x64 and macOS arm64, with `SHA256SUMS`.
  The packages are not code-signed, so Windows and macOS show a warning the
  first time the programs are opened. Check the download against `SHA256SUMS`
  before running it.

### More

Every change from the base code is listed in [quidpay.md](quidpay.md). The
launch steps are in [launch-checklist.md](launch-checklist.md).
