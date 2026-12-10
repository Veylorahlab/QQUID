# QQuid

QQuid is a CPU-mined, post-quantum cryptocurrency forked from Tidecoin Core 1.0.0
(MIT licence, upstream commit `7cd86e4`). This file lists every place QQuid
deliberately differs from Tidecoin, and how it is designed to resist known
quantum attacks. No part of QQuid has had an independent audit yet.

## Launch rules

| Rule | QQuid | Tidecoin |
| --- | --- | --- |
| Supply cap | 41,000,000 QQD (`MAX_MONEY`) | 21,000,000 |
| Block reward | 40 QQD, quartering on a doubling interval starting at 512,500 blocks | Same shape, 262,800 blocks |
| Block time | 60 seconds | 60 seconds |
| Premine | None. The genesis output is `OP_RETURN` with value 0 | None |
| Proof of work | yespower 1.0 (N=2048, r=8), personalization `QQuid-yespower-v1` | yespower 1.0, no personalization |
| Merged mining (AuxPoW, scrypt) | Permanently disabled on mainnet and testnet | Planned |
| Post-quantum rule era | Active from genesis (`nPQRulesStartHeight = 0`) | Tied to AuxPoW activation |
| Signature schemes | Falcon-512/1024, ML-DSA-44/65/87, **SLH-DSA-SHAKE-128s** | Falcon-512 only until AuxPoW |
| Default wallet signature | ML-DSA-87 (FIPS 204, category 5) | Falcon-512 |
| Default address type | `bech32pq` (witness v1, SHA-512 script hash) | `bech32` (HASH160) |
| P2P encryption (v2 transport) | ML-KEM-1024 (FIPS 203, category 5) | ML-KEM-512 |
| Stealth addresses | No (removed before launch, see below) | No |
| Max block weight | Adaptive: 4,000,000 penalty-free at launch, hard ceiling 16,000,000 (see below) | 6,000,000 fixed |
| Max standard witness item | 8,192 bytes | 5,000 bytes |

Total issuance is 2 × 40 × 512,500 = 41,000,000 QQD. Satoshi rounding means the
real total stays a little under the cap (40,99x,xxx QQD over the first 12 eras).

`nPQRulesStartHeight` (in `src/consensus/params.h`) splits Tidecoin's single
"AuxPoW era" into two switches. The post-quantum script and signature rules
(strict PQ verification, witness v1 512-bit, `OP_SHA512`, all signature schemes)
apply from block 0. AuxPoW, which would switch proof of work to scrypt and let
scrypt ASICs mine QQuid, stays at `AUXPOW_DISABLED`. Regtest keeps both tied
to `-auxpowactivationheight` so the inherited test suite still covers both eras.

## Adaptive block size

The block size limit adjusts to real usage, so it never needs a hard fork to
grow. It works like Monero's, with stricter bounds. Code:
`src/consensus/blockweight.h` and `GetPenaltyFreeBlockWeight` in
`src/validation.cpp`. Tests: `src/test/blockweight_tests.cpp`.

- **Penalty-free weight N.** Blocks up to N weight earn the full reward. At
  launch N = 4,000,000, and it never falls below that.
- **Hard limit 2N.** Blocks above 2N are invalid. That is 8,000,000 at launch.
- **Recalculated daily.** N is fixed for each period of 1,440 blocks. At the
  end of a period it is set to the median weight of the last 10,080 blocks
  (about one week).
- **Growth cap.** N can rise by at most 10% per period. Going from 4M to the
  ceiling takes at least 8 days of sustained full blocks.
- **Hard ceiling.** N never exceeds 8,000,000, so no block can ever exceed
  16,000,000 weight. The ceiling is bounded by the 3-byte length field of the
  encrypted v2 P2P transport (16 MiB). Only messages that carry blocks
  (`block`, `cmpctblock`, `blocktxn`, `headers`) may be up to 16 MB; every other
  P2P message is limited to 4 MB, as in Bitcoin.
- **Checked early.** A block over 2N is rejected when it arrives, before it is
  stored or any of its transactions are checked, whenever the weights of the
  blocks before it are known. Otherwise it is rejected at the start of
  connecting it, still before any script runs.
- **Penalty.** A block of weight W above N may claim only
  `subsidy × (1 − ((W − N) / N)²)` of the block subsidy. Fees are not reduced.
  For example, a block 50% over N loses 25% of its subsidy. Puffing up blocks to
  raise the median therefore costs miners real money.
- **Mining.** `getblocktemplate` and the built-in miner never build above N, so
  normal miners never pay a penalty. `weightlimit` in `getblocktemplate` reports N.
- **Regtest** uses a 144-block period and a 1,008-block window for testing.
- **AuxPoW proofs** (regtest only; AuxPoW is disabled on mainnet and testnet)
  do not count toward the adaptive weight, because a proof is outside the block
  hash and could be padded by whoever relays the block.

Limits to know:
- The penalty is taken from the subsidy, which shrinks each era. Over decades it
  becomes a weaker brake, and fees must carry more of the cost. This needs
  review before the subsidy becomes small.
- Each node stores the weight of every block in its block index to compute the
  median. Nodes that skip validating history (for example from a UTXO snapshot)
  would not have these weights. QQuid ships no snapshot parameters.
- N values are cached per period in memory. The cache only keeps results whose
  block weights were all known, holds at most 10,000 entries, and is emptied
  when the chainstate is unloaded.
- `-maxuploadtarget` keeps back enough of the daily target to relay every new
  block once, counted at the real 60-second block interval (1,440 blocks of
  4 MB, about 5.8 GB at the start of a 24-hour cycle).
- At the 8M launch limit, sustained full blocks grow the chain by about 11.5 GB
  a day. Most of that budget would cost the block subsidy, so it only happens if
  fees pay for it.

## Network identity

| | Mainnet | Testnet |
| --- | --- | --- |
| P2P port | 41410 | 41420 |
| Message start | `d1 9a 41 c7` | `d1 9a 42 7e` |
| Bech32 HRP / PQ HRP | `qqd` / `qq` | `tqqd` / `tqq` |
| Base58 P2PKH / P2SH / P2SH2 / WIF | 58 / 50 / 52 / 190 | 111 / 196 / 198 / 239 |
| Genesis hash | `ab80afac886166ef49c663217ccb748487d2660982771f75e8d36d17844d6b86` | `0ad354fdfc327f1e56ea2b1fa0c9031119d68084a76ccc002eeff4c0fa427e22` |

Data directory `~/.qquid`, config file `qquid.conf`. Binary names are still
`qquidd`, `qquid-cli` and so on; renaming them is a later step.

## SLH-DSA (hash-based backup signatures)

SLH-DSA-SHAKE-128s (NIST FIPS 205) is scheme prefix `0x0C`. Its security rests
only on the SHAKE256 hash function, so it is designed to hold up even if lattice problems
(behind Falcon and ML-DSA) are weakened.

- Implementation: `src/pq/slh-dsa/` is pq-code-package/slhdsa-c, copied
  unchanged (see `VERSION.md` there). `src/pq/slhdsa128s.{h,c}` wraps it.
- Signing is hedged (fresh randomness per signature). Keys are derived
  deterministically from the PQHD seed like every other scheme.
- Sizes: public key 32 bytes, signature 7,856 bytes. A one-input payment is
  about 2,150 vbytes. Signing takes about 1 second per input; verifying about 1 ms.
- Key generation takes about 0.1 s, so SLH-DSA descriptors keep a 50-key
  lookahead instead of 1,000.
- Use it: `setpqhdpolicy slh-dsa-128s slh-dsa-128s`, then `getnewaddress`.
- Slow spends: a wallet spending 50 SLH-DSA coins needs close to a minute to
  sign. Every SLH-DSA spend is noted in the wallet log. `sendtoaddress` and
  `sendmany` with `verbose=true` return a `warnings` entry for these spends. Keep
  SLH-DSA as a backup for savings, not for receiving many small payouts.
- **Verification cost limit.** SLH-DSA verification takes about 0.9 ms, much
  longer than the other schemes. Within one input, a check repeated with the
  same signature, key and script reuses the first result, and every SLH-DSA
  check that does run uses 4,000 units from a budget of 8,000 plus the input's
  witness and scriptSig size in bytes. Running out makes the input invalid. An
  honest spend never comes close: one signature leaves room for three checks,
  and an m-of-n SLH-DSA multisig for at least 2m+1. Before this limit one input
  could check the same signature 101 times; the worst block now takes a few
  seconds on one CPU core instead of more than a minute. Code:
  `CheckPQSignatureLimited` in `src/script/interpreter.cpp`. Tests:
  `src/test/slhdsa_check_limit_tests.cpp`. Benchmark: `bench_tidecoin
  -filter='SLHDSA.*'`.
- Tested against the FIPS 205 Python reference (`src/test/slhdsa_tests.cpp`).

## No stealth addresses

**QQuid is not a privacy coin.** Amounts, addresses and payments are all public.
Always describe QQuid as a quantum-resistant coin, never as a private one.

An earlier pre-launch build had stealth addresses (an ML-KEM-1024 key plus an
SLH-DSA spend key in one reusable address). They were removed before launch.
The spend key sat inside the public address and was revealed on chain whenever a
payment was spent, so anyone who knew the address could link every spent payment
to it. The standard post-quantum signature schemes have no way to derive a fresh,
unrelated public key for each payment, which a real fix needs. Use a fresh normal
address (`getnewaddress`) for each payment instead.

## Quantum resistance checklist

No row below means "safe" or "proven". Each row says what QQuid is designed to
do against known quantum attacks. None of it has been independently audited yet
(see `doc/qquid-audit-scope.md`).

| Area | Status | Notes |
| --- | --- | --- |
| Spending signatures | Designed to resist known quantum attacks; independent audit pending | No ECDSA, Schnorr or secp256k1 code exists. Every spend uses a NIST post-quantum scheme. |
| Strongest default | Designed to resist known quantum attacks; independent audit pending | New wallets use ML-DSA-87 (category 5). |
| Backup if lattices fall | Designed to resist known quantum attacks; independent audit pending | SLH-DSA (hash-based) is available from block 0. Move funds to SLH-DSA addresses if lattice schemes are ever weakened. |
| Falcon-512 legacy signing bug | Not accepted on QQuid; independent audit pending | Tidecoin's pre-2019 "legacy" Falcon-512 mode is never accepted on QQuid: strict verification applies from genesis. |
| Weaker schemes still allowed | Watch | Falcon-512 and ML-DSA-44 (category 1/2) are still valid for compatibility. They are designed to resist known quantum attacks at a lower security level. Wallets never pick them by default. A soft fork could retire them later. |
| Addresses (hashes) | Default type: designed to resist known quantum attacks; independent audit pending | Default `bech32pq` addresses use SHA-512 script hashes. Older `bech32`/legacy types (160-bit HASH160) still work but are weaker against quantum collision search. Avoid them. |
| Public-key exposure / address reuse | Designed to resist known quantum attacks; independent audit pending | Post-quantum signatures stay secure even when the public key is visible, so reuse does not leak keys. The wallet still uses a fresh address per payment for privacy. |
| P2P encryption | Designed to resist known quantum attacks; independent audit pending | v2 transport (on by default) uses ML-KEM-1024. Plain v1 connections are still allowed for compatibility; peers are not authenticated (same as Bitcoin). |
| Wallet encryption | Designed to resist known quantum attacks; independent audit pending | AES-256 with a SHA-512 based key derivation. Grover's algorithm reduces AES-256 to about 128-bit strength, which is the accepted post-quantum target. |
| Block and transaction hashes | Designed to resist known quantum attacks; independent audit pending | SHA-256d (256-bit). Quantum collision search is still about 2^85 operations or more. |
| Mining | Not a risk | Grover could in theory speed up mining quadratically, but quantum hardware is far slower than CPUs at this. It does not let anyone forge or steal coins. |
| Side channels | Audit item | Implementations are reference "clean" C code. They need an outside review for timing leaks before launch. |

## Fees

The smallest unit, 0.00000001 QQD, is called a **quidlet** (Bitcoin's "satoshi").
RPC help, fee-rate units (`quidlet/vB`, `QQD/kvB`) and the GUI unit list use the
new names. Internal variable names are unchanged.

| Setting | Tidecoin | QQuid |
|---|---|---|
| Minimum relay fee (`DEFAULT_MIN_RELAY_TX_FEE`) | 0.1 quidlet/vB | 1 quidlet/vB |
| Incremental relay fee (RBF, mempool trim) | 0.1 quidlet/vB | 1 quidlet/vB |
| Wallet minimum fee (`DEFAULT_TRANSACTION_MINFEE`) | 1 quidlet/vB | 1 quidlet/vB |
| Block minimum fee (`DEFAULT_BLOCK_MIN_TX_FEE`) | 0.001 quidlet/vB | unchanged |

Why: post-quantum signatures make transactions large (a typical ML-DSA-87
payment is about 2,000 vbytes, an SLH-DSA spend about 2,200). At 0.1/vB an
attacker could fill blocks very cheaply. At 1/vB a typical payment costs
about 2,000 quidlets (0.00002 QQD). These are node policy defaults, not
consensus: operators can change them with `-minrelaytxfee` and
`-incrementalrelayfee`. Unit tests that hard-coded the old minimum were scaled
by 10.

## Still to do before launch

- Rename binaries and remaining "Tidecoin" strings.
- DNS seeds and fixed seeds.
- Run the full functional test suite and fix fallout from the changed defaults.
- Independent security audit: see `doc/qquid-audit-scope.md`.
- `contrib/devtools/check_pq_vendor.py` expects every PQ component in the frozen
  PQClean archive; ML-KEM-1024 and SLH-DSA were fetched separately and need
  manifest support.
