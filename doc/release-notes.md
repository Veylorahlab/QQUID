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
independent audit covered version 1.0.0; the changes since then are to be
reviewed before launch.

### Launch

- Mainnet launches on 1 January 2027 at 00:00:00 UTC. No block above the
  genesis block is valid with a timestamp before the launch time.
- No premine. The genesis block pays nobody, and every coin is mined in public
  from block 1.
- The block reward is the full 40 QPAY from block 1. There is no slow start.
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
  ML-DSA-65 by default. ML-DSA-87 (larger security margin) and SLH-DSA
  (hash-based) are available from block 0, and the wallet lets you choose the
  scheme for each address.
- Default `bech32pq` addresses commit to a SHA-512 script hash.
- Change always goes to a `bech32pq` address when that is the wallet's default
  type, whatever address type the recipient uses.
- SLH-DSA-192s and SLH-DSA-256s are available too, for `bech32pq` addresses.
  Their signatures are 16 KB and 30 KB.
- Peer-to-peer connections are encrypted with ML-KEM-1024 and X25519 together,
  so that both have to be broken to read them. On mainnet a node
  accepts and makes encrypted connections only; there is no fallback to the
  unencrypted v1 transport (`-v2only`, on by default).
- Falcon-512, Falcon-1024 and ML-DSA-44 are not accepted
  on mainnet. The wallet does not create or offer them, and the network
  rejects signatures for such keys from block 0.
- On mainnet the wallet issues only `bech32pq` addresses. It refuses to create
  the older address types, even when one is asked for by name.
- Vault addresses (`getnewvaultaddress`): a spend needs both an ML-DSA-87
  signature and an SLH-DSA signature. Meant for long-term savings.
- Every new ML-DSA address, for receiving and for change, has an SLH-DSA
  recovery key as a second way to spend. Normal spends use the ML-DSA key. The
  option `-spendwithrecoverykeys` makes the wallet use the recovery keys.
- The wallet warns when an address was used before.
- On a new chain, before there are enough payments to estimate fees from, the
  wallet pays 2 quidlets per virtual byte (`-fallbackfee`).
- The wallet pays with as few coins as possible, which keeps transactions small
  (`-fewestinputs`, on by default).
- Witness versions 2 to 16 are reserved for later upgrades, with 64-byte
  programs allowed, so new signature types can be added without a hard fork.
- [quantum-emergency-plan.md](quantum-emergency-plan.md) says what to do if a
  signature scheme is ever weakened.
- No ECDSA, Schnorr or secp256k1 code is present. X25519 is used in node
  encryption only.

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

### Desktop wallet

- `quidpay-qt`, the desktop wallet for Windows, macOS and Linux, uses the
  colours and logo of the website.
- A "Mining" tab starts and stops CPU mining with one button and pays the
  rewards to an address of the open wallet.
- A "Quidpay" tab shows the emission schedule, the signature schemes and the
  specifications of the coin.
- New commands for the built-in miner: `startmining`, `stopmining` and
  `getminerstatus`.

### More

Every change from the base code is listed in [quidpay.md](quidpay.md). The
launch steps are in [launch-checklist.md](launch-checklist.md).
