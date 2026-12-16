---
title: "Quidpay: a post-quantum, CPU-mined peer-to-peer currency"
version: "Version 1.0, December 2026"
author: "Quidpay Developers"
---

## Abstract

Almost every cryptocurrency in use today protects its coins with elliptic-curve
signatures. A large enough quantum computer running Shor's algorithm would
recover private keys from public keys and let an attacker spend other people's
coins. Quidpay (ticker QPAY) is a proof-of-work currency built so that this
attack does not apply: every spend, from the genesis block onward, is
authorised by a signature scheme standardised by NIST for the post-quantum era,
and nodes encrypt their connections with a post-quantum key exchange. There is
no elliptic-curve code in the consensus rules or the wallet.

Quidpay is mined with yespower, a memory-hard function that suits ordinary
CPUs. There was no premine: the genesis block pays nobody. The block reward runs
40, 10 and 2.5 QPAY per block, then a permanent 0.625 QPAY tail, so miners are
always paid. Quidpay is a public ledger, not a privacy coin.

Quidpay is designed to resist known quantum attacks; independent audit pending.

## 1. The problem

### 1.1 Signatures are the weak point

A coin is a record on a shared ledger that says which public key may spend it.
To spend, the owner signs with the matching private key. Bitcoin and most
other coins use ECDSA or Schnorr signatures over the secp256k1 curve. Their
security rests on the elliptic-curve discrete logarithm problem, which Shor's
algorithm solves in polynomial time on a fault-tolerant quantum computer.

Once such a machine exists, every coin whose public key is visible on chain can
be stolen. Public keys become visible whenever an address is reused, for some
older output types at all times, and for every payment in the minutes between
its broadcast and its confirmation. Hashing a public key into an address only
delays exposure; it does not remove it.

### 1.2 "Harvest now, decrypt later"

Network traffic between nodes is also at risk. An observer can record
encrypted peer-to-peer traffic today and decrypt it once a quantum computer is
available, learning which node first broadcast which transaction. Key exchange
based on elliptic curves offers no long-term protection against this.

### 1.3 Retrofitting is hard

Moving an existing chain to post-quantum signatures needs a coordinated fork,
new address types, and every holder to move their coins before an attacker
can. Coins whose owners have lost their keys or stopped paying attention
cannot move at all. A chain that starts post-quantum from its first block has
no such legacy.

## 2. Design goals

1. **Post-quantum from block 0.** No elliptic-curve signature is ever valid.
2. **Use standards, not novelties.** Only NIST-standardised schemes (FIPS 203,
   204 and 205, and Falcon, selected for FIPS 206).
3. **A backup that does not share the same assumption.** Offer a hash-based
   scheme next to the lattice-based ones, in case lattice problems are weakened.
4. **Open to anyone with a CPU.** A memory-hard proof of work, no merged
   mining, no ASIC-friendly path.
5. **A fair launch.** No premine, no founders' reward, no development tax.
6. **A security budget that never ends.** A permanent tail emission so miners
   are always paid.
7. **Honesty about limits.** Say plainly what is designed, what is tested and
   what is still waiting for independent review.

## 3. Cryptography

### 3.1 Signature schemes

Quidpay accepts six signature schemes. Each public key carries a one-byte
prefix that names its scheme.

| Scheme | Standard | Basis | NIST category | Public key | Signature |
| --- | --- | --- | --- | --- | --- |
| **ML-DSA-87** (default) | FIPS 204 | Module lattices | 5 | 2,592 bytes | 4,627 bytes |
| ML-DSA-65 | FIPS 204 | Module lattices | 3 | 1,952 bytes | 3,309 bytes |
| ML-DSA-44 | FIPS 204 | Module lattices | 2 | 1,312 bytes | 2,420 bytes |
| Falcon-1024 | FIPS 206 (draft) | NTRU lattices | 5 | 1,793 bytes | about 1,280 bytes |
| Falcon-512 | FIPS 206 (draft) | NTRU lattices | 1 | 897 bytes | about 666 bytes |
| **SLH-DSA-SHAKE-128s** (backup) | FIPS 205 | Hash functions only | 1 | 32 bytes | 7,856 bytes |

New wallets sign with **ML-DSA-87**, the highest NIST security category.
Falcon-512 and ML-DSA-44 remain valid for compatibility, but wallets never pick
them by default and a later soft fork could retire them.

**SLH-DSA** depends only on the security of the SHAKE256 hash function. If a
future result weakens lattice problems, the basis of both ML-DSA and Falcon,
holders can move their savings to SLH-DSA addresses, which would be
unaffected. SLH-DSA signatures are large and slow to make (about one second
per input), so it is meant for long-term savings rather than everyday
payments.

Quidpay applies strict signature verification from genesis. A legacy Falcon-512
signing mode that the parent code base once allowed is never accepted.

### 3.2 Addresses and hashing

The default address type, `bech32pq` (shown as `qp1…`), is a version 1 witness
output committing to a **SHA-512** hash of the spending script. A 512-bit hash
keeps a wide margin against quantum collision search, where a 160-bit hash
would not. Older 160-bit address types still work for compatibility but are
not recommended.

Block and transaction identifiers use double SHA-256. The best known quantum
collision search against a 256-bit hash still needs on the order of 2^85
operations, so these identifiers are not the weak point.

Post-quantum signatures stay secure when the public key is visible, so reusing
an address does not put the key at risk. The wallet still uses a new address
for each payment, because reuse links payments together on a public ledger.

### 3.3 Encrypted peer-to-peer transport

Nodes connect with an encrypted, authenticated-encryption transport whose key
exchange uses **ML-KEM-1024** (FIPS 203, category 5). Recorded traffic cannot be
decrypted later with a quantum computer. As in other peer-to-peer currencies,
peers are not authenticated by identity, and plain unencrypted connections are
still allowed for compatibility.

### 3.4 Wallet encryption

Wallet files are encrypted with AES-256 under a key derived with SHA-512.
Grover's algorithm at most halves the effective key length, leaving about 128
bits, the accepted post-quantum target for symmetric encryption.

## 4. Consensus

### 4.1 Proof of work

Quidpay uses **yespower 1.0** (N = 2048, r = 8) with its own personalisation
string, `Quidpay-yespower-v1`. Yespower is memory-hard and favours general
purpose CPUs. The personalisation means hardware and software built for other
yespower coins cannot mine Quidpay without change. Merged mining (AuxPoW), which
would let miners of another chain secure Quidpay as a side effect, is
permanently disabled on mainnet and testnet.

Grover's algorithm could in theory give a quadratic speed-up to mining, but
known quantum hardware is far slower than classical CPUs at this kind of work,
and faster mining would not let anyone forge signatures or steal coins.

### 4.2 Block time and difficulty

The target block interval is **60 seconds**. Difficulty is adjusted at
**every block from block 1**: the new target is the average target of the last
17 blocks, scaled by their timespan measured with median-time-past and damped by
a factor of 4. Each new target must stay between 84% and 132% of that average.
For the first 1,440 blocks the average covers 8 blocks instead of 17, so
difficulty follows the miners who arrive at launch more quickly.

Per-block adjustment matters on a young chain. A slow, periodic retarget would
let whoever mines first take thousands of blocks in minutes, and a miner who
arrived, pushed difficulty up and left could stall the chain for weeks. In
simulation, a tenfold burst of hashrate that leaves after 300 blocks is
absorbed in about six hours with the per-block rule.

### 4.3 Adaptive block size

Post-quantum signatures are large, so a fixed block size would either be too
small for future demand or too large to start with. Quidpay's limit adapts to
real use, in the manner of Monero but with tighter bounds:

* A **penalty-free weight N** starts at 4,000,000 weight units and never falls
  below that.
* Blocks above **2N** are invalid.
* N is recalculated once per day (every 1,440 blocks) as the median weight of
  the last 10,080 blocks (about one week), and may rise by at most 10% per day.
* N never exceeds 8,000,000, so no block can ever exceed **16,000,000** weight
  units.
* A block of weight W above N may claim only
  `subsidy × (1 − ((W − N) / N)²)` of the block subsidy. Padding blocks to push
  the median up therefore costs the miner real coins.

The built-in miner and block templates never exceed N, so ordinary miners never
pay the penalty.

### 4.4 Bounded signature checking

Post-quantum signatures are slower to verify than elliptic-curve ones, and a
script can repeat a signature check. Quidpay limits the verification work any
single input can demand: repeated identical checks reuse their first result,
and every distinct check spends a budget tied to the input's own size. The
worst block an attacker can build is checked in a few seconds on one CPU core,
well inside the 60-second interval, while honest payments never come close to
the limit.

### 4.5 Fixed transaction identifiers

From genesis, consensus requires every signature script to contain only data
pushes, each in its shortest encoding, and to leave a clean stack. Together with
witness outputs, which are the wallet default, this prevents third parties from
changing a transaction's identifier in transit.

## 5. Monetary policy

### 5.1 Emission schedule

The reward starts at 40 QPAY per block and quarters three times on a doubling
interval. It then stays at 0.625 QPAY per block forever.

| Stage | Block heights | Years (approx.) | Reward per block | Per day |
| --- | --- | --- | --- | --- |
| 1 | 1 to 512,499 | 0 to 1 | 40 QPAY | 57,600 QPAY |
| 2 | 512,500 to 1,537,499 | 1 to 2.9 | 10 QPAY | 14,400 QPAY |
| 3 | 1,537,500 to 3,587,499 | 2.9 to 6.8 | 2.5 QPAY | 3,600 QPAY |
| Tail | 3,587,500 onwards | 6.8 onwards | 0.625 QPAY | 900 QPAY |

In short: **40, 10 and 2.5 QPAY per block, then a permanent 0.625 QPAY tail,
so miners are always paid.** Miners also receive every transaction fee.

The first day is a slow start. The reward of blocks 1 to 1,440 rises in equal
steps, from 0.02777777 QPAY for block 1 to the full 40 QPAY at block 1,440.
Those blocks pay about 28,820 QPAY in total instead of 57,600. The stages in
the table are not moved.

### 5.2 Supply

| Point in time | Coins issued | Yearly inflation |
| --- | --- | --- |
| Tail start (about year 6.8) | about 35.87 million QPAY | about 0.92% |
| Year 10 | about 36.9 million QPAY | about 0.89% |
| Year 30 | about 43.5 million QPAY | about 0.75% |
| Year 60 | about 53.4 million QPAY | about 0.62% |

There is no hard cap. The tail adds a fixed 328,500 QPAY a year, so the rate of
inflation falls every year and tends towards zero, while the reward paid to
miners never does.

### 5.3 Why a tail emission

A chain with 60-second blocks depends on miners for its security every minute.
If the block reward ran out, security would rely entirely on fees, which can be
volatile and can make it profitable to re-mine recent blocks to capture them.
A small permanent reward gives miners a guaranteed income that does not depend
on fee markets, and it also replaces coins lost over time through forgotten
keys. Monero adopted a tail emission for the same reasons.

### 5.4 Units and fees

The smallest unit is the **quidlet**: 1 QPAY = 100,000,000 quidlets. The
default minimum relay fee is 1 quidlet per virtual byte. A typical ML-DSA-87
payment is about 2,000 virtual bytes, so it costs about 0.00002 QPAY at the
minimum rate. The higher floor, compared with older coins, makes it expensive to
fill blocks with large post-quantum transactions for free. Fee settings are
node policy, not consensus.

## 6. Fair launch

* **No premine.** The genesis block's only output is a zero-value data output
  that nobody can spend.
* **No founders' reward or development tax.** Every block reward goes to the
  miner who found the block.
* **CPU mining from block 1.** Anyone can mine with the built-in miner of the
  reference node.
* **A set launch time.** No block after the genesis block is valid with a
  timestamp before the published launch time, so mining opens for everyone at
  the same moment.
* **Slow start.** The reward rises in equal steps over the first 1,440 blocks
  (about one day), so being first by a few minutes is worth very little.
* **A real starting difficulty.** Block 1 needs about 1.2 million hashes,
  roughly a minute of work for one high-end desktop processor, instead of
  starting almost free. Difficulty can still fall if fewer miners turn up.
* **Smooth start.** Difficulty is adjusted at every block from block 1, over a
  shorter 8-block average during the first day, which stops the first miners
  from taking a large share of early coins.

## 7. Network parameters

| Parameter | Mainnet | Testnet |
| --- | --- | --- |
| Ticker | QPAY | |
| Block time | 60 seconds | 60 seconds |
| P2P port | 41410 | 41420 |
| Default address prefix | `qp1…` | `tqp1…` |
| Coinbase maturity | 100 blocks | 100 blocks |
| Reference software | `quidpayd`, `quidpay-cli`, `quidpay-wallet` | |

The reference implementation is derived from Bitcoin Core and is released under the MIT licence.

## 8. Security considerations and limits

Quidpay is designed to resist known quantum attacks; independent audit pending.
The audit is being carried out by Ashar Iqbal, Independent Cyber Blockchain Security Auditor.
The points below are what users, exchanges and reviewers should know.

* **Assumptions.** ML-DSA and Falcon rest on the hardness of lattice problems.
  These are the most studied post-quantum assumptions, but they are younger than
  the classical ones. SLH-DSA exists as a backup that rests only on hash
  functions.
* **Size and speed.** Post-quantum transactions are several times larger than
  elliptic-curve ones and slower to verify. The adaptive block size, the
  signature-check budget and the fee floor are there to keep that under control.
* **Implementation risk.** The cryptographic code uses reference
  implementations. It is being reviewed for timing side channels and other
  implementation flaws by Ashar Iqbal, Independent Cyber Blockchain Security Auditor. The report will be published.
* **Young-chain risks.** While total hashrate is small, it can be rented or come
  from a botnet. Exchanges and services should wait for many confirmations and
  scale the wait to the amount. Seed nodes run by more than one operator, and a
  minimum-chain-work setting after launch, protect new nodes from fake chains.
* **Not private.** Quidpay is a public ledger. Amounts and addresses are visible
  to everyone. Users who need privacy should look elsewhere; Quidpay will not
  describe itself as private.

## 9. Roadmap

1. Independent security audit by Ashar Iqbal, Independent Cyber Blockchain Security Auditor, and publication of
   its findings.
2. Public testnet.
3. Mainnet launch with signed Linux releases and published checksums.
4. Graphical desktop wallets, mobile wallets and a public mining pool.
5. Ongoing: track NIST post-quantum standards and retire weaker schemes by soft
   fork if research calls for it.

## 10. Conclusion

Quidpay starts where other coins will eventually have to go: no elliptic curves,
NIST post-quantum signatures from the first block, a hash-based fallback, and
post-quantum encrypted networking. It keeps what made early proof-of-work coins
fair, CPU mining and no premine, and adds a permanent tail so that miners are
always paid. It is designed to resist known quantum attacks, and it says
plainly that an independent audit is still pending.

---

*This document describes software and its intended behaviour. It is not an
offer of securities or financial advice. Cryptocurrencies carry risk, including
the total loss of funds. Figures for future years are estimates based on the
target block interval.*
