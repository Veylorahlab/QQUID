# Quidpay

Quidpay is a CPU-mined, post-quantum cryptocurrency derived from Bitcoin Core
(MIT licence). This file lists every place Quidpay
deliberately differs from the base code, and how it is designed to resist known
quantum attacks. An independent audit was carried out by
Ashar Iqbal, Independent Blockchain Security Auditor.

## Launch rules

| Rule | Quidpay | Base code |
| --- | --- | --- |
| Supply cap | None. Permanent tail emission (see below). `MAX_MONEY` is 200,000,000 QPAY, a per-amount sanity bound only | 21,000,000 cap |
| Block reward | 40 QPAY, quartering three times on a doubling interval starting at 512,500 blocks, then 0.625 QPAY forever. The full reward applies from block 1 | Quarters until zero, 262,800 blocks |
| Block time | 60 seconds | 60 seconds |
| Premine | None. The genesis output is `OP_RETURN` with value 0 | None |
| Proof of work | yespower 1.0 (N=2048, r=8), personalization `Quidpay-yespower-v1` | yespower 1.0, no personalization |
| Difficulty adjustment | Every block from block 1 (17-block average, 8-block average for the first 1,440 blocks, see below) | Every 7,200 blocks until AuxPoW |
| Launch | No block before the launch time; block 1 starts at about 1,200,000 hashes (see Fair launch) | Minimum difficulty from genesis |
| Merged mining (AuxPoW, scrypt) | Permanently disabled on mainnet and testnet | Planned |
| Post-quantum rule era | Active from genesis (`nPQRulesStartHeight = 0`) | Tied to AuxPoW activation |
| Signature schemes | ML-DSA-65/87, **SLH-DSA-SHAKE-128s/192s/256s** (Falcon-512, Falcon-1024 and ML-DSA-44 are not accepted) | Falcon-512 only until AuxPoW |
| Default wallet signature | ML-DSA-65 (FIPS 204, category 3); ML-DSA-87 (category 5) by choice | Falcon-512 |
| Default address type | `bech32pq` (witness v1, SHA-512 script hash) | `bech32` (HASH160) |
| P2P encryption (v2 transport) | ML-KEM-1024 (FIPS 203, category 5) and X25519 together | ML-KEM-512 |
| Stealth addresses | No (removed before launch, see below) | No |
| Max block weight | Adaptive: 4,000,000 penalty-free at launch, hard ceiling 16,000,000 (see below) | 6,000,000 fixed |
| Max witness item | 8,192 bytes; exactly 16,225 or 29,793 bytes for an SLH-DSA-192s or -256s signature in a `bech32pq` spend | 5,000 bytes |
| scriptSig rules | Push-only, minimal pushes, clean stack: consensus from genesis | Relay policy only |

## Emission schedule

The reward quarters three times, then stays at 0.625 QPAY per block forever, so
miners are always paid. There is no hard cap. This is the same reasoning that
led Monero to add a tail: on a 1-minute chain, a guaranteed miner reward does
more for security over time than a fixed supply.

| Stage | Heights | Years (approx.) | Reward per block | Per day |
| --- | --- | --- | --- | --- |
| 1 | 0 to 512,499 | 0 to 1 | 40 QPAY | 57,600 QPAY |
| 2 | 512,500 to 1,537,499 | 1 to 2.9 | 10 QPAY | 14,400 QPAY |
| 3 | 1,537,500 to 3,587,499 | 2.9 to 6.8 | 2.5 QPAY | 3,600 QPAY |
| Tail | 3,587,500 onwards | 6.8 onwards, forever | 0.625 QPAY | 900 QPAY |

| | Supply | Yearly inflation |
| --- | --- | --- |
| Tail start (year ~6.8) | 35,875,000 QPAY | ~0.92% |
| Year 10 | ~36.9M QPAY | ~0.89% |
| Year 30 | ~43.5M QPAY | ~0.75% |
| Year 60 | ~53.4M QPAY | ~0.62%, still falling |

The tail adds a fixed 328,500 QPAY a year, so inflation falls every year. The
supply passes 41M around year 22.

`GetBlockSubsidy` stops quartering after `TAIL_EMISSION_STEP` (3) steps and
returns `TAIL_EMISSION` (0.625 QPAY) at every later height, so the reward never
reaches zero. The block size penalty applies to the tail exactly as to earlier
stages. Regtest shortens the stages (20, 40 and 80 blocks), so the tail starts
at height 140; `feature_tail_emission.py` mines past it.

`MAX_MONEY` is not a supply cap in Bitcoin-derived code: it bounds any single
amount (an output, a transaction's inputs or outputs, a fee). It is set to
200,000,000 QPAY, which total supply only passes around year 500. Cluster fee
sums (64 transactions at up to 2 × `MAX_MONEY`) still fit in 64 bits, checked
by a `static_assert` in `src/txmempool.cpp`.

`nPQRulesStartHeight` (in `src/consensus/params.h`) splits the base code's single
"AuxPoW era" into two switches. The post-quantum script and signature rules
(strict PQ verification, witness v1 512-bit, `OP_SHA512`, all signature schemes)
apply from block 0. AuxPoW, which would switch proof of work to scrypt and let
scrypt ASICs mine Quidpay, stays at `AUXPOW_DISABLED`. Regtest keeps both tied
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
  P2P message is limited to 4 MB, as in Bitcoin. On the encrypted v2 transport,
  a packet over 4 MB is refused from its first 17 bytes (length, header and
  message type) unless it carries a block, so a peer cannot make the node hold
  16 MB first.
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
- The penalty is taken from the subsidy, which shrinks until the tail starts
  and then stays at 0.625 QPAY. That is a weaker brake than in the early stages,
  and fees must carry more of the cost, but it never disappears.
- Each node stores the weight of every block in its block index to compute the
  median. Nodes that skip validating history (for example from a UTXO snapshot)
  would not have these weights. Quidpay ships no snapshot parameters.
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
| Message start | `d1 9a 44 c9` | `d1 9a 42 7e` |
| Bech32 HRP / PQ HRP | `qpay` / `qp` | `tqpay` / `tqp` |
| Base58 P2PKH / P2SH / P2SH2 / WIF | 58 / 50 / 52 / 190 | 111 / 196 / 198 / 239 |
| Genesis hash | `bf43476f7a4a2073825efd7c120eb424ed10aab7b9f6c10899092b078c01967d` | `107b0cf53c708034fe207a97770f81e63c1066a716329b97c4ccae5fe9af3a14` |

Data directory `~/.quidpay`, config file `quidpay.conf`. Binaries are
`quidpayd`, `quidpay-cli`, `quidpay-tx`, `quidpay-util` and `quidpay-wallet`.

## SLH-DSA (hash-based backup signatures)

SLH-DSA-SHAKE-128s (NIST FIPS 205) is scheme prefix `0x0C`. Its security rests
only on the SHAKE256 hash function, so it is designed to hold up even if lattice problems
(behind ML-DSA) are weakened.

- Implementation: `src/pq/slh-dsa/` is pq-code-package/slhdsa-c, copied
  unchanged (see `VERSION.md` there). `src/pq/slhdsa.{h,c}` wraps it.
- Signing is hedged (fresh randomness per signature). Keys are derived
  deterministically from the PQHD seed like every other scheme.
- Sizes: public key 32 bytes, signature 7,856 bytes. A one-input payment is
  about 2,150 vbytes. Signing takes about 1 second per input; verifying about 1 ms.
- Key generation takes about 0.1 s, so SLH-DSA descriptors keep a 50-key
  lookahead instead of 1,000 (20 keys until the first address is used).
- Use it: `setpqhdpolicy slh-dsa-128s slh-dsa-128s`, then `getnewaddress`.
- Slow spends: a wallet spending 50 SLH-DSA coins needs close to a minute to
  sign. Every SLH-DSA spend is noted in the wallet log. `sendtoaddress` and
  `sendmany` with `verbose=true` return a `warnings` entry for these spends. Keep
  SLH-DSA as a backup for savings, not for receiving many small payouts.
- **Verification cost limit.** SLH-DSA verification takes about 1 ms, the
  slowest of all the schemes. The signature check cost limit (see "Signature
  check cost limit" below) covers it like every other scheme.
- Tested against the FIPS 205 Python reference (`src/test/slhdsa_tests.cpp`).

### SLH-DSA-192s and SLH-DSA-256s

Two larger parameter sets are accepted from block 0, for holders who want a
hash-based signature at NIST category 3 or 5.

| | 128s | 192s | 256s |
| --- | --- | --- | --- |
| Scheme prefix | `0x0C` | `0x0D` | `0x0E` |
| NIST category | 1 | 3 | 5 |
| Public key | 32 bytes | 48 bytes | 64 bytes |
| Signature | 7,856 bytes | 16,224 bytes | 29,792 bytes |
| Making a key (test machine) | about 0.14 s | about 0.4 s | about 0.15 s |
| Signing (test machine) | about 1 s | about 3 s | about 2 s |
| Verifying (test machine) | 1 to 2 ms | 2 to 3 ms | 2.3 to 4 ms |
| Weight of one check | 4,000 | 8,000 | 8,000 |

- **Element limit.** Script elements may be 8,192 bytes at most. Consensus makes
  one exception (`CheckWitnessElementSizes` in `src/script/interpreter.cpp`): in
  the witness of a `bech32pq` (witness v1) input, an item may be exactly 16,225
  or 29,793 bytes, a signature with its hash type byte. There can be no more
  such items than there are public keys of that scheme in the script and on the
  stack. Every other script keeps the 8,192-byte limit, and so does a
  `bech32pq` script without such a key.
- **Only in `bech32pq` addresses.** In an older address type the signature would
  be over the limit and the coins could never be spent. The wallet, the
  descriptor parser and `createmultisig` therefore refuse these keys there.
- **Multisig.** An SLH-DSA key is short but slow to check, and the signature
  check limit counts that. A multisig with too many SLH-DSA keys for its number
  of signatures (for example 1-of-4 or 2-of-6 with 128s or 192s keys) could not always be spent, so `createmultisig` and descriptors refuse it.
- **Ask for one:** `getnewaddress "" "bech32pq" "slh-dsa-192s"` or
  `"slh-dsa-256s"`, or pick it on the Receive tab.
- **Backups.** The wallet makes these keys when the first address of the type is
  asked for, not when it is created. After restoring a backup from before that,
  ask for one address of the type and run `rescanblockchain`.
- Tests: `slhdsa_tests` (known answers, checked with a second implementation of
  FIPS 205), `pq_large_signature_tests`, `wallet_slhdsa_large.py`,
  `feature_pq_mainnet_rules.py`.

## Choosing a signature scheme per address

New addresses use ML-DSA-65. A user can ask for another accepted scheme for a
single address; this is a wallet choice only.

| Choice | Scheme | One-input payment | Meant for |
| --- | --- | --- | --- |
| Everyday (default) | ML-DSA-65 | about 1,430 vB | everything, unless you choose otherwise |
| Large amounts | ML-DSA-87 | about 1,920 vB | larger sums; the largest lattice security margin, higher fees |
| Long-term savings | SLH-DSA-SHAKE-128s | about 2,090 vB | coins that rarely move; hash-based, slower to sign |
| Long-term savings, higher strength | SLH-DSA-SHAKE-192s, SLH-DSA-SHAKE-256s | about 4,200 vB, about 7,600 vB | the same, at NIST category 3 or 5 |

- Command line: `getnewaddress "" "bech32pq" "ml-dsa-87"` or
  `"slh-dsa-128s"`; `getrawchangeaddress "bech32pq" "ml-dsa-87"`. Leave the
  scheme out for the default. `setpqhdpolicy` changes the default of a wallet.
- Graphical wallet: the Receive tab has a list with the choices above
  and a one-line explanation of each.
- Fees: the wallet sizes each input from its own scheme before signing, so the
  fee follows the real size. One transaction can spend coins of different
  schemes together.
- Keys: every scheme is derived from the same wallet seed, on its own path.
- **Backups.** Every wallet holds receive and change keys for the first three
  choices from the moment it is created, so a backup made at any time restores
  the coins of all three, with no extra step. A wallet made by an earlier
  version gets the missing ones added the next time it is opened. Only an
  encrypted wallet from an earlier version needs one step: unlock it once and
  run `rescanblockchain`.
- Cost: opening a wallet takes a little longer (about 4 seconds instead of
  about 2.5 on a small test machine). An SLH-DSA choice that has never been
  used keeps 20 addresses ready instead of 50, because these keys are slow
  to make; it grows to 50 once the first address is handed out. The keys are
  made on all processor cores.

`test/functional/wallet_scheme_choice.py` covers all of the above.

### Vault addresses: both must sign

`getnewvaultaddress` returns a `bech32pq` address whose script is a 2-of-2:
one ML-DSA-87 key and one SLH-DSA key, both from the wallet's seed. A spend
needs a valid signature from each over the same transaction hash. The coins
stay protected if lattice schemes or hash-based schemes are broken, as long as
the other family holds.

- It uses the existing script rules (`OP_CHECKMULTISIG` inside the SHA-512
  script hash); there is no new consensus rule. The descriptor is
  `wsh512(multi(2,pqhd(SEED)/10007h/COINh/11h/0h/0h/*h,pqhd(SEED)/10007h/COINh/12h/0h/0h/*h))`.
- Cost: a vault input carries about 12,500 bytes of signatures (about 3,800
  virtual bytes) and takes about a second to sign.
- The wallet must be unlocked to create a vault address.
- Backups: a backup of the wallet file made after the first vault address
  restores vault coins. A wallet restored from an older backup or from the
  seed alone must call `getnewvaultaddress` once and then `rescanblockchain`.
- Graphical wallet: the Receive tab offers "Vault: both must sign".
- Limits: vault coins count in the wallet's balance, and an ordinary
  send may select them like any other coin. Use a separate wallet for savings
  if they must never be spent by an everyday payment.

`test/functional/wallet_vault.py` covers creating, receiving, spending, and
the refusal of a spend with either signature missing, damaged or duplicated.

### Recovery keys

On mainnet and testnet every new ML-DSA address of the wallet, for receiving and
for change, has two keys from the wallet's seed: the ML-DSA key and an SLH-DSA
key as a recovery path. The script is a 1-of-2. The wallet signs with the ML-DSA
key, so a spend costs about the same as with one key (the script is 36 bytes
longer, about 9 virtual bytes). If lattice signatures are switched off by an
emergency upgrade (see [quantum-emergency-plan.md](quantum-emergency-plan.md)),
the coins can still be moved with the SLH-DSA key.

- There is nothing to switch on. `getnewaddress` and the Receive tab give such
  addresses, and `getnewrecoveryaddress` asks for the ML-DSA-65 kind by name.
  SLH-DSA addresses need no recovery key, and vault addresses already have both
  kinds of key.
- It uses the existing script rules; there is no new consensus rule. The wallet
  behaviour is `fPQRecoveryKeys` in the chain parameters (regtest:
  `-pqrecoverykeys`, off by default). The descriptor is
  `wsh512(multi(1,pqhd(SEED)/10007h/COINh/Sh/Sh/Ch/*h,pqhd(SEED)/10007h/COINh/12h/Sh/Ch/*h))`
  with S = 10 for ML-DSA-65 or 11 for ML-DSA-87, and C = 1 for change. No key
  is in two kinds of script.
- **Trade-off.** Until such an upgrade, either key can spend. Once both public
  keys are on the chain (after the first spend from the address), a break of
  either scheme is enough to take coins sent to the same address again. Do not
  reuse addresses. The wallet warns when an address was used before.
- **Spending with the recovery key.** Start the node with
  `-spendwithrecoverykeys`, or tick "Emergency: spend with the recovery keys" in
  the options of the graphical wallet and restart. The wallet then signs for
  these addresses with the SLH-DSA key only, counts the larger signature in the
  fee, and gives SLH-DSA addresses for receiving and for change unless another
  type is asked for by name. It is off by default, because each coin takes about
  a second to sign and costs about twice the fee. `getwalletinfo` shows it as
  `spend_with_recovery_keys`. Addresses without a recovery key are signed for as
  before. `test/functional/wallet_recovery_spend.py` tests it.
- **Key pool.** SLH-DSA keys are slow to make, so a new wallet keeps 20 addresses
  of each kind ready, and 50 from the second address on (`-keypool` can only
  lower this). It is also how many unpaid addresses in a row a restore from an
  old backup steps over. A locked wallet cannot make more keys: it hands out the
  addresses that are ready, then needs its passphrase.
- `dumpprivkey` does not work for these addresses, because they have two keys.
  Back up the wallet file or the seed instead.
- Wallets made before version 1.1.0 keep the addresses they have. Make a new
  wallet to get recovery keys.

`test/functional/wallet_recovery_default.py` and `wallet_recovery_address.py`
cover it, including a spend made with the SLH-DSA key alone.

### Warning about used addresses

The wallet says so when an address was used before: when you pay an address you
have paid already, or when one of your own addresses has received a payment or
has been spent from. The warning is in the send window and the payment request
window of the graphical wallet, in `getaddressinfo`, `send` and `sendall`, and in
`sendtoaddress` and `sendmany` with `verbose=true`. The wallet knows only its own
transactions, so no warning does not prove that somebody else's address is new.
`test/functional/wallet_address_reuse.py` tests it.

### As few inputs as possible

Every input carries a signature of 3 kB or more, so the number of inputs decides
the size and the fee. The wallet pays with the fewest coins that cover the amount
(largest coins first, compared with the inherited methods). `-fewestinputs=0`
gives the inherited choice back, which may spend more coins now to save fees
later. The other side of it is that small coins stay in the wallet; use `sendall`
to join them when fees are low. `test/functional/wallet_fewest_inputs.py` and
`coinselector_tests` test it.

### Room for later address types

Witness versions 2 to 16 are reserved for later soft forks, with programs of
2 to 40 bytes or exactly 64 bytes. The 64-byte size is a Quidpay addition: it
lets a later output type (stronger SLH-DSA levels, aggregated spends) commit
with a SHA-512 hash, like today's addresses, without a hard fork. Consensus
accepts a spend of a reserved program whatever its witness holds, and relay
policy refuses it until a rule exists. `pq_upgrade_path_tests` checks this
against the mainnet rule set.

## Signature check cost limit

Post-quantum signatures are slow to check (on one core: Falcon-512 about
0.06 ms, Falcon-1024 0.11 ms, ML-DSA-44 0.13 ms, ML-DSA-65 0.21 ms, ML-DSA-87
0.33 ms, SLH-DSA about 1 ms), and a script can repeat `OP_CHECKSIG`. Without a
limit, one input could make every node check the same signature 101 times, and
a block of such inputs would take longer to check than the 60-second block
interval. Within each input, for every scheme:

- A check repeated with the same signature, key, script code and signature
  version reuses the first result and is not verified again.
- Every check that does run (a valid key of a known scheme and a non-empty
  signature) uses budget: the size of the scheme's public key in bytes, or
  4,000 for SLH-DSA (its 32-byte key is far cheaper than checking it).
- The budget is S + 8,000, where S is the input's scriptSig plus witness size
  in bytes. Running out makes the input invalid.

Honest spends never come close. In a P2WSH or P2SH spend every key that is
checked is part of the input, so a multisig can always try every key. In a bare
script the keys sit in the output instead, and the 8,000 covers a standard bare
multisig (up to 3 keys). One SLH-DSA signature leaves room for three checks.
Each extra check needs extra input bytes, so checking time stays bounded per
byte of block space.

Worst block, measured on one CPU core (the node checks scripts on all cores):

| Scheme | Before, 8M launch limit | After, 8M launch limit | After, 16M ceiling |
| --- | --- | --- | --- |
| Falcon-512 | 4.2 s | 2.4 s | 4.6 s |
| Falcon-1024 | 8.0 s | 1.5 s | 2.9 s |
| ML-DSA-44 | 9.0 s | 2.1 s | 4.2 s |
| ML-DSA-65 | 15.0 s | 1.6 s | 3.3 s |
| ML-DSA-87 | 24.8 s | 1.7 s | 3.4 s |
| SLH-DSA | 83 s (first audit) | 3.9 s | 7.7 s |

For comparison, a block full of ordinary one-signature spends takes about
0.3 s to check (1.0 s for SLH-DSA) at the 8M limit.

Code: `SigCheckWeight` and `CheckPQSignatureLimited` in
`src/script/interpreter.cpp`. Tests: `src/test/sig_check_limit_tests.cpp`.
Benchmark: `bench_quidpay -filter='SigCheck.*'` (each prints the input weight
and sigop count it uses).

## No stealth addresses

**Quidpay is not a privacy coin.** Amounts, addresses and payments are all public.
Always describe Quidpay as a quantum-resistant coin, never as a private one.

An earlier pre-launch build had stealth addresses (an ML-KEM-1024 key plus an
SLH-DSA spend key in one reusable address). They were removed before launch.
The spend key sat inside the public address and was revealed on chain whenever a
payment was spent, so anyone who knew the address could link every spent payment
to it. The standard post-quantum signature schemes have no way to derive a fresh,
unrelated public key for each payment, which a real fix needs. Use a fresh normal
address (`getnewaddress`) for each payment instead.

## Quantum resistance checklist

No row below means "safe" or "proven". Each row says what Quidpay is designed to
do against known quantum attacks. An independent audit by
Ashar Iqbal, Independent Blockchain Security Auditor, covered these areas
(see `doc/quidpay-audit-scope.md`). No audit can rule out every flaw.

| Area | Status | Notes |
| --- | --- | --- |
| Spending signatures | Designed to resist known quantum attacks; independently audited | No ECDSA, Schnorr or secp256k1 code exists, and no elliptic-curve signature is ever valid. (X25519 is used as the second half of node encryption, never for coins.) Every spend uses a NIST post-quantum scheme. |
| Default scheme | Designed to resist known quantum attacks | New wallets use ML-DSA-65 (category 3). ML-DSA-87 (category 5) is offered for large amounts and SLH-DSA for savings. |
| Backup if lattices fall | Designed to resist known quantum attacks; SLH-DSA-128s independently audited | SLH-DSA (hash-based) is available from block 0, and every everyday address of the wallet has an SLH-DSA recovery key (192s, 256s and the recovery keys were added after the audit). Move funds to SLH-DSA addresses if lattice schemes are ever weakened. |
| Falcon-512 legacy signing bug | Not accepted on Quidpay; independently audited | The pre-2019 "legacy" Falcon-512 mode is never accepted on Quidpay: strict verification applies from genesis. |
| Schemes not accepted | Not accepted on Quidpay | Falcon-512 and ML-DSA-44 (NIST categories 1 and 2), and Falcon-1024 (its signing uses floating-point arithmetic, which is hard to make constant-time), are refused by consensus on mainnet and testnet from block 0: a signature for such a key fails the script (`SCRIPT_VERIFY_PQ_STRONG_SCHEMES`, set by `fPQStrongSchemesOnly`). The wallet does not create or offer them. Coins sent to such a key by other software cannot be spent. Regtest keeps every scheme for tests. |
| Addresses (hashes) | Default type: designed to resist known quantum attacks; independently audited | Default `bech32pq` addresses use SHA-512 script hashes. Older `bech32`/legacy types (160-bit HASH160) are weaker against quantum collision search. On mainnet and testnet the wallet does not issue them, even when asked by name, and change always goes to `bech32pq` (`fPQAddressesOnly`). They remain valid at consensus, so other software can still create them. |
| Public-key exposure / address reuse | Designed to resist known quantum attacks; independently audited | Post-quantum signatures are designed to stay secure when the public key is visible, so reusing an address does not expose the key to any known attack. An address that has never been spent from keeps its key behind the hash, which is one more layer if a scheme is ever weakened, so the wallet uses a fresh address per payment and warns when an address was used before (the warning was added after the audit). See [quantum-emergency-plan.md](quantum-emergency-plan.md). |
| P2P encryption | Designed to resist known quantum attacks | v2 transport uses ML-KEM-1024 and X25519 together. On mainnet and testnet a node accepts and makes encrypted connections only (`-v2only`, on by default): a peer that speaks the plain v1 transport is dropped at its first message, and outbound connections never fall back to v1. Regtest has it off for the inherited tests (`p2p_v2_only.py` tests it). The two shared secrets are hashed together with everything both sides sent (`src/pq/hybrid_kem.h`), so an attacker has to break both to read a recording. Peers are not authenticated (same as Bitcoin), so an active attacker between two nodes is not stopped. Added after the audit of version 1.0.0. |
| Wallet encryption | Designed to resist known quantum attacks; independently audited | AES-256 with a SHA-512 based key derivation. Grover's algorithm reduces AES-256 to about 128-bit strength, which is the accepted post-quantum target. |
| Block and transaction hashes | Designed to resist known quantum attacks; independently audited | SHA-256d (256-bit). Quantum collision search is still about 2^85 operations or more. |
| Mining | Not a risk | Grover could in theory speed up mining quadratically, but quantum hardware is far slower than CPUs at this. It does not let anyone forge or steal coins. |
| Side channels | Audit item | Implementations are reference "clean" C code. Timing leaks were part of the independent audit scope. |

## Fees

The smallest unit, 0.00000001 QPAY, is called a **quidlet** (Bitcoin's "satoshi").
RPC help, fee-rate units (`quidlet/vB`, `QPAY/kvB`) and the GUI unit list use the
new names. Internal variable names are unchanged.

| Setting | Base code | Quidpay |
|---|---|---|
| Minimum relay fee (`DEFAULT_MIN_RELAY_TX_FEE`) | 0.1 quidlet/vB | 1 quidlet/vB |
| Incremental relay fee (RBF, mempool trim) | 0.1 quidlet/vB | 1 quidlet/vB |
| Wallet minimum fee (`DEFAULT_TRANSACTION_MINFEE`) | 1 quidlet/vB | 1 quidlet/vB |
| Wallet fee when there is no fee history yet (`DEFAULT_FALLBACK_FEE`) | off, so sending fails | 2 quidlet/vB |
| Block minimum fee (`DEFAULT_BLOCK_MIN_TX_FEE`) | 0.001 quidlet/vB | unchanged |

Why: post-quantum signatures make transactions large (a typical ML-DSA-87
payment is about 2,000 vbytes, an SLH-DSA spend about 2,200). At 0.1/vB an
attacker could fill blocks very cheaply. At 1/vB a typical payment costs
about 2,000 quidlets (0.00002 QPAY). These are node policy defaults, not
consensus: operators can change them with `-minrelaytxfee` and
`-incrementalrelayfee`. Unit tests that hard-coded the old minimum were scaled
by 10.

## Difficulty adjustment

Quidpay retargets difficulty every block from block 1 (`nPerBlockRetargetHeight
= 0` on mainnet and testnet; `UsePerBlockRetarget` in `src/pow.cpp`). It uses
the per-block rule the base code reserved for its AuxPoW era: the average target of
the last 17 blocks, scaled by their median-time-past timespan, damped by a
factor of 4. Each new target must stay between 84% and 132% of the average
target (at most about 19% more difficulty or about 24% less per block). The
first 1,440 blocks use an 8-block average and start from the launch target
instead of the minimum difficulty (see Fair launch).

The base code's pre-AuxPoW rule retargeted once every 7,200 blocks (5 days). On a
new chain it had three problems: its 256-bit multiplication overflows while
difficulty is low, so difficulty jumped thousands of times at the first
retarget and could not fall again; whoever mined first could take the first
7,200 blocks (288,000 QPAY) in minutes; and a miner who joined, raised
difficulty and left could stall the chain for weeks. The per-block rule
never multiplies a target large enough to overflow. Full block validation
checks every header's target exactly. Before that, initial header sync
(`HeadersSyncState`) only screens headers to limit denial of service: it
skips the first 1,440 blocks and the averaging window after them (full
validation checks those), compares later headers with the moving
average, and accepts a mismatch that stays within the per-block bound
(`PermittedDifficultyTransition`). That bound divides before it multiplies,
so it also works at the minimum difficulty.

Simulated on the same formula:

| Case | Old rule | Per-block rule |
| --- | --- | --- |
| Blocks mined before block times reach 30 s, from launch, with 100 times the hashrate the launch target assumes | 7,200 | about 110 (13 minutes) |
| Hashrate 10 times the normal level for 300 blocks, then leaves | about 20 days of 4-minute blocks | about 6 hours, longest block about 26 minutes |
| Hashrate 3 times the normal level, then leaves | about 15 days of 3-minute blocks | about 2 hours |

Testnet also allows a minimum-difficulty block when no block has been found for
6 block intervals. Regtest is unchanged.

## Fair launch

Three consensus rules shape the first day. They apply on mainnet and testnet;
regtest has them off unless a test switches them on (`-launchtime`,
`-slowstartblocks`). The scheme and address rules of mainnet are switched on
for regtest in the same way (`-pqstrongschemes`, `-pqaddressesonly`); the test
`feature_pq_mainnet_rules.py` uses them. The genesis block is unchanged.

**Launch time.** A block at height 1 or above is invalid if its timestamp is
before `nLaunchTime` (`QUIDPAY_MAIN_LAUNCH_TIME` in
`src/kernel/chainparams.cpp`). The check is on the block's own timestamp, so
the median-time-past rule cannot be used to get around it. Nodes also reject
timestamps more than 2 hours ahead of their clock, so no node accepts block 1
earlier than 2 hours before the launch time. The mainnet launch time is
1 January 2027, 00:00:00 UTC (1798761600). The testnet launch time is
25 December 2026, 12:00:00 UTC (1798200000), so testnet is open for mining.

What this rule does not do: it cannot stop someone who has the final software
from mining blocks in private before the launch, with timestamps at or after
the launch time, and publishing them when the launch time arrives. The window
for that is the time between publishing the launch time and the launch itself,
so keep it short, and publish the release and the launch time to everyone at
once. The starting difficulty below limits what such a head start is worth.

**Full reward from block 1.** Mainnet and testnet pay the full 40 QPAY from
block 1; there is no slow start. The slow start rule is still in the code as a
regtest option (`-slowstartblocks`) and is off everywhere else
(`nSubsidySlowStartBlocks` is 0).

**Starting difficulty.** Block 1 has the target `powStartLimit` (compact
`0x1e0dfb23`), about 1,200,000 hashes, instead of the easiest target `powLimit`
(about 128 hashes). That is one block a minute at 20,000 hashes per second:
roughly one high-end desktop processor, or a handful of ordinary computers. A
server thread measured about 900 hashes per second. `powLimit` is unchanged, so
difficulty can still fall all the way if few miners turn up: in simulation,
with a tenth of the assumed hashrate block 1 takes about 10 minutes and blocks
are back within twice the target spacing after 27 blocks (about 2 hours); with
a hundredth, block 1 takes about 100 minutes and recovery takes about a day.
Testnet starts at about 2,048 hashes.

**Short early window.** For heights 1 to 1,440 the retarget averages 8 blocks
instead of 17. The first blocks have less history than the window needs, so the
missing blocks count as blocks at the launch target that arrived exactly on
time, and the gap between genesis and block 1 is ignored. Difficulty therefore
moves from block 2 on. In simulation, with 100 times the assumed hashrate from
the first second, block times reach half the target spacing after 109 blocks,
13 minutes after launch (213 blocks and 26 minutes with the 17-block window).
The per-block limits (at most 16% harder, 32% easier) are the same in both
windows, and the calculation still divides before it multiplies
(`GetNextWorkRequiredLaunch` in `src/pow.cpp`).

## Limits on changing transaction ids

A transaction's id covers its scriptSig. Bitcoin only blocks scriptSig
changes in relay policy, so a miner can still change the id of a legacy
(non-witness) spend, for example by re-encoding a push or adding an extra item.
In Quidpay, from genesis, consensus requires every scriptSig to be push-only, every
push to use its shortest encoding, and the stack to hold exactly one item once
the whole script check has finished (`SCRIPT_VERIFY_SIGPUSHONLY | SCRIPT_VERIFY_MINIMALDATA |
SCRIPT_VERIFY_CLEANSTACK`, added in `GetBlockScriptFlags` from
`nScriptSigRulesHeight`, which is 0 on mainnet and testnet). Regtest leaves the
rule off by default so the inherited test suite can still build unusual
scriptSigs; `-scriptsigrulesheight=0` turns it on
(`test/functional/feature_quidpay_scriptsig_rules.py`). Witness spends were
already fixed this way. Post-quantum signatures cannot be changed without the
private key. The mempool applies the same rules, even with `-acceptnonstdtxn`, and drops
entries that break them when the rules switch on. Blocks already stored are not
checked again, so changing `-scriptsigrulesheight` on a regtest node that already
has blocks above the new height needs a fresh data directory or `-reindex`.

The stack rule applies to the final stack only. A normal P2PKH scriptSig
still pushes a signature and a public key, and the locking script uses both.

These rules stop the common rewrites for standard scripts: adding opcodes,
re-encoding a push, or adding stack items that the script does not use. They
do not stop every rewrite. If a legacy or P2SH script discards an input (for
example a locking script `OP_DROP <pubkey> OP_CHECKSIG` spent with the
scriptSig `<sig> <x>`, where anyone can change `<x>`) or accepts a different number of
inputs (for example by checking `OP_DEPTH`), anyone can swap or add that input
and change the txid. The standard wallet outputs are witness outputs, whose txids cannot be
changed this way; applications that need fixed txids should use them.
Exchanges should still track withdrawals by the outpoints they spend, not only
by txid.

## Network security at launch

These are known risks of any new proof-of-work chain. They are reduced by
watching the network, not by code alone.

- **51% attacks and deposit double-spends.** While total hashrate is small it
  can be rented or come from a botnet. Exchanges, bridges and swap services
  should wait for many confirmations (hours, not minutes) until hashrate is
  large, and scale the wait to the amount. Run nodes in several networks,
  compare their tips, and alert on any reorg deeper than 2 blocks.
- **Selfish mining and stale blocks.** 60-second blocks with large
  post-quantum signatures propagate more slowly. Track the stale-block rate and
  the share of blocks from any one miner.
- **Fake chains at launch (eclipse).** There are no DNS seeds and minimum chain
  work is 0 until the chain exists. Before launch, add DNS seeds and fixed
  seeds run by more than one operator in more than one network. In the first
  release after launch, set `nMinimumChainWork` and `defaultAssumeValid` in
  `src/kernel/chainparams.cpp` from the real chain.
- **Timestamps.** Per-block retargeting uses median-time-past, so a single
  miner's timestamps move difficulty very little. Nodes reject blocks more than
  2 hours in the future. Alert when block times drift far from the wall clock.

## Desktop wallet and built-in miner

`quidpay-qt` is the desktop wallet for Windows, macOS and Linux. It is the
node and the wallet in one window. The Release workflow builds it for all
three systems.

- **Look.** The wallet uses the colours and the logo of the website on every
  system: `src/qt/quidpaytheme.cpp` sets the Fusion style and a dark palette,
  and `src/qt/res/css/quidpay.qss` is the style sheet.
- **Quidpay page.** The "Quidpay" tab shows the facts about the coin as the
  website states them (emission, signature schemes, specifications, audit
  status) and the live block height and block reward
  (`src/qt/coininfopage.cpp`). When a fact changes on the website, change it
  here too.
- **Mining page.** The "Mining" tab has one button that starts and stops the
  built-in miner (`src/qt/miningpage.cpp`). The first start makes an address
  labelled "Mining" in the open wallet and remembers it. The page shows the
  hashrate of this computer, the blocks found, the network hashrate, the
  difficulty and the block reward.
- **Built-in miner.** `src/node/internal_miner.cpp` runs up to one thread per
  CPU core. The threads share one block, built on the tip with
  `createNewBlock`, the call `generatetoaddress` uses, and each thread searches
  its own share of the nonces. The block is dropped and rebuilt when the tip
  changes or after 30 seconds. Before
  the launch time the miner waits and starts by itself at that moment. A block
  it finds goes through `ProcessNewBlock` like any other block. The miner
  changes no consensus rule.
- **Commands.** The same miner is available without the desktop wallet:
  `startmining "address" threads`, `stopmining` and `getminerstatus`.
  `test/functional/mining_internal_miner.py` tests them.

- **Addresses.** The Receive tab, the address book and the Mining tab make
  `bech32pq` addresses only and ask for that type by name, whatever
  `-addresstype` says. The Receive tab's list of older address types is gone.
  Its "Signature type" list is the node's: everyday (ML-DSA-65), large amounts
  (ML-DSA-87), the SLH-DSA sets and "Vault: both must sign".
- **Mining address.** The Mining tab keeps paying the address it made at the
  first start, so that address is used many times and the wallet marks it as
  used. "New address" makes another, and a running miner is restarted to pay
  it.
- **Tests.** `test_quidpay-qt` (wallet tests) checks the Receive tab's
  address type and a vault address made from it.
  `contrib/devtools/desktop_wallet_roundtrip.py` runs `quidpay-qt` without a
  screen next to a separate `quidpayd` on a private chain with the real
  network's wallet rules: receiving on everyday, large-amount and vault
  addresses, paying, change to a new `bech32pq` address, the fee, the
  used-address warning, a vault spend and the built-in miner. The functional
  tests also run against the desktop wallet when `QUIDPAYD` points at
  `quidpay-qt` and `QT_QPA_PLATFORM=offscreen` is set.

The miner and the two pages were added after the independent audit, so they
were not part of it.

## Still to do before launch

- DNS seeds and fixed seeds (before launch); minimum chain work and assumed-valid block (first release after launch).
- Run the full functional test suite and fix fallout from the changed defaults.
- `contrib/devtools/check_pq_vendor.py` expects every PQ component in the frozen
  PQClean archive; SLH-DSA and X25519 were fetched separately and need
  manifest support. Their origin is in the `VERSION.md` files next to them.
