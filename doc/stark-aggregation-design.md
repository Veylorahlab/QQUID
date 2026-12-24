# Block-level signature aggregation with STARK proofs: design

**Status: prototype outside the node.** A research prover and checker for
ML-DSA-65 and ML-DSA-87 is in `contrib/signature-aggregation` (see "Prototype
results"). It is not connected to the node, has not been reviewed, and must not
be described as a working feature.

## The aim

Post-quantum signatures are large. An everyday ML-DSA-65 input carries about
5,300 bytes of key and signature, and an SLH-DSA input about 7,900 bytes.
Aggregation replaces all the signatures of a block with one proof that says
"every one of these signatures was checked and was valid". A node that trusts
the proof system does not need the signatures themselves, so blocks can carry
more payments in the same space and new nodes download less.

The proof is a STARK: a proof system built only from hash functions, so it
does not bring back the elliptic-curve assumptions Quidpay avoids.

## What is known today

These are published results, not Quidpay measurements.

- The idea of replacing a block's post-quantum signatures with one STARK was
  proposed for Bitcoin by Ethan Heilman in April 2025
  (https://delvingbitcoin.org/t/post-quantum-signatures-and-scaling-bitcoin-with-starks/1584).
  It names the central risk: if making the proof is costly compared with
  mining, block production stops being a fair lottery and the largest miner
  wins more than its share.
- A public benchmark from April 2026 aggregated SLH-DSA-SHA2-128s signatures
  in the RISC Zero virtual machine
  (https://groups.google.com/g/bitcoindev/c/0IdqdnlC4Og). On a high-end
  graphics card it took about 3.1 seconds per signature; 512 signatures took
  26 minutes and gave a 454 KiB proof against 3.8 MiB of signatures. On a
  laptop processor one signature took 14 minutes. Checking the proof took
  12 to 15 milliseconds. The author's own conclusion is that this is too slow
  as it stands.
- We know of no published, reviewed STARK circuit for ML-DSA verification.
  ML-DSA is Quidpay's default scheme, so this is the larger gap.

What this means for Quidpay: blocks come every 60 seconds and are mined on
ordinary processors. With today's published tools a full block cannot be
proved inside one block interval on any single machine, and not at all on the
processors Quidpay miners use.

## Prototype results (December 2026)

Measured on 4 virtual cores at 2.6 GHz, with the proof system's own estimate of
128-bit security (Plonky3 0.8, Goldilocks field, Keccak commitments):

| Signatures | Proof + commitments | Plain signatures | Proving | Checking | Memory |
|---|---|---|---|---|---|
| 64 ML-DSA-65 | 579 kB | 212 kB | 2.3 s | 0.04 s | 1.2 GB |
| 700 ML-DSA-65 | 1.19 MB | 2.32 MB | 22 s | 0.45 s | 11.8 GB |
| 600 ML-DSA-65 + 60 ML-DSA-87 | 1.46 MB | 2.26 MB | 24 s | 0.3 s | 12.8 GB |

How it works: each ML-DSA signature is replaced by its commitment `w1` (768 or
1,024 bytes), which verification computes anyway. Nodes recompute the
challenge from `w1` with ordinary hashing; the proof shows that a short `z` and
a light hint exist that lead to that `w1`. No hash function is proven, which is
why the proof is small. Proving the hashing as well gave 2.6 MB proofs.

What this changes in the plan below: proving a full block on one ordinary
machine takes tens of seconds, not hours, so Stage A is practical. The saving
only appears above roughly 240 signatures per proof, and memory use is high.

**Working assumption, open to change: SLH-DSA signatures stay as normal
signatures.** Only ML-DSA signatures go into the proof. SLH-DSA is used by
vault spends and recovery spends, which are rare, and proving it would take
about 2,000 hash steps per signature, making the proof bigger than the
signatures it replaces. A block may carry plain signatures of any scheme next
to the proof, so SLH-DSA can be added later without changing the format.

## Design rules

These follow from the facts above and are not negotiable in any version of
the feature.

1. **Aggregation is never required to make a block.** A miner can always
   publish a block with the signatures in it, exactly as today. Mining stays
   possible on an ordinary processor with no prover.
2. **The proof is made by anyone, not only the miner.** Proving is a separate
   job that can be done after a block is found, by any node with the hardware.
   The miner's lottery is untouched.
3. **A node never trusts a proof it has not checked.** A node either checks
   every signature or checks the proof. There is no third mode.
4. **The proof system is hash-based only**, with no trusted setup.
5. **It arrives as a tightening of the rules (a soft fork)**, so nodes that do
   not upgrade keep following the same chain.

## How it fits the existing rules

Quidpay keeps signatures in the witness part of a transaction, outside the
data that the transaction ID commits to. That separation is what makes
aggregation possible without changing transaction IDs.

**Stage A: proofs beside full blocks (no rule change).**
Blocks are produced and relayed with signatures, as today. Afterwards a
prover makes a proof for a block that says: "for the block with this header,
every input's signature check that the rules require has passed". The public
inputs of the proof are the block hash and the witness commitment already in
the coinbase. Proofs are relayed as separate messages. A node doing its first
download may fetch a block without witnesses plus its proof and check the
proof instead of the signatures. Old blocks can have their signatures pruned
once a proof is held.

**Stripped blocks, as built in the research branch.** Each ML-DSA
signature in the witness is replaced by a short form: its 768-byte (ML-DSA-65)
or 1024-byte (ML-DSA-87) commitment, the first 8 bytes of SHA256 of the key it
was checked against, and the hash type byte. A checker runs every input
script as usual, takes each short form as a claim for the key it names, and
checks one proof against all the claims. The signature check cost limit is
computed for the full-size signatures, which have fixed sizes. SLH-DSA and
other signatures stay in full. A 4-input test block went from 47,107 to
32,318 bytes plus an 855 kB proof, so the saving only appears in blocks with
a few hundred ML-DSA signatures (see "Prototype results").

**Found limitation (December 2026), and the fix built.** The proof covers
the keys, messages and commitments, not the block's witness commitment,
because proving the witness hashes is what made the first prototype's proofs
2.6 MB. So a node that only checks stripped blocks cannot tell them from a
block whose miner put short forms in the witness itself, which full nodes
reject. The fix built in the research branch removes the difference by
making proved blocks a network rule from block one (there is no live chain
to fork, so this costs nothing in compatibility):

- A block may replace ML-DSA signatures with short forms if it carries one
  aggregate proof for them. The proof is the second item of the coinbase
  input's witness, after the 32-byte witness reserved value. Exactly one
  coinbase output is OP_RETURN followed by a 36-byte push: "QSAG" and SHA256
  of the proof, so the proof is committed through the coinbase txid.
- Every node checks the same thing: all scripts run, short forms are taken
  as claims for the key they name, full signatures are checked as usual, and
  the proof must match the claims. The block's witness commitment covers the
  block as mined, short forms included, so nothing is left untied.
- A changed proof is treated as a mutated block (the header is not marked
  invalid); two proof commitments, a proof with no witness commitment, short
  forms without a proof and a proof that does not match are invalid.
- Blocks without a proof commitment are checked exactly as before, so a
  miner who does not prove loses nothing.
- Weight: the proof counts as witness data. On a 4-input test block the
  weight went from 34,939 to 850,468, so a proof only pays for itself in
  blocks with a few hundred ML-DSA signatures.

Prover memory: the network accepts proofs made with either of two
128-bit settings, named by the proof's first byte. The low-memory setting
(the default) needs 6.8 GB for a full 4,000,000-weight block instead of
11.8 GB, proves in 14 s instead of 22 s, and its proof is about 30% larger.

What this needs before it could go on mainnet: the proof library is now
built by default (Rust becomes a build requirement; a build configured
without it rejects proved blocks, which would split the network, so release
builds must keep it), but the GitHub builds for every platform have not run
with it yet; parallel script checks for
proved blocks (they run on one thread now), relay of proved blocks without
falling back to full transaction downloads in compact block relay, and the
specialist review below. Built since: ordinary transactions of a proved
block are checked in parallel as usual; after a reorg, a proved block's
transactions return to the waiting pool in their full-signature versions,
which the node keeps for 10 blocks when it had them in its pool (a
transaction it never saw in full stays out until its sender rebroadcasts).

Stage A saves disk space and download size. It does not raise the number of
payments per block, because the miner's block still carries the signatures.
It changes no consensus rule: a node that ignores proofs loses nothing.

**Stage B: aggregated spends inside the block (soft fork).**
A new address version is defined (a witness version above the two in use).
Spends of such outputs may leave their signatures out of the block if the
block carries one aggregate proof covering them. To a node that has not
upgraded, a higher witness version is spendable without a signature, so it
still accepts the block; upgraded nodes require the proof. The block's weight
rules count the proof instead of the signatures.

Stage B is the one that raises capacity. It needs proofs to be ready by the
time a block is built, which means proving each transaction when it enters
the waiting pool and merging those proofs quickly (recursive proofs). That is
the unsolved engineering part.

## The statement to be proved

For each input covered: given the transaction's signature hash, the public
key and the commitment `w1`, a signature exists that the scheme's verification
accepts with that commitment, for ML-DSA-65 and ML-DSA-87 as in FIPS 204.
Under the working assumption above, SLH-DSA signatures are not covered and stay
in the witness. The
signature hash itself is computed outside the proof from the transaction and
is a public input, so the proof covers signature checking only, not script
rules, amounts or double-spend checks. Nodes still do those themselves.

The proof covers the arithmetic modulo 8,380,417, the transforms, and the
hint and norm checks. The hashing stays outside the proof.

## Work plan

Each step ends with something that can be measured or reviewed, and the next
step starts only when it passes.

1. **Measure.** Done for ML-DSA-65 and ML-DSA-87 with a purpose-built
   circuit (see "Prototype results"). SLH-DSA not measured.
2. **Specify.** Write the exact proof statement, public inputs, proof system
   and parameters (hash function, field, security level in bits) as a
   standalone document for outside review.
3. **Stage A in the node.** Started: signature collection from a block's
   script checks, proving and checking, checking a stripped block with its
   proof, and proved blocks as a network rule with a miner tool
   (research build, see below). Still to do: a proof checker in block download, the relay messages,
   pruning of signatures for proved blocks, and tests that a wrong proof, a
   proof for another block and a truncated proof are all refused.
4. **Specialist review** of the circuit and the checker by cryptographers who
   work on proof systems. A general code audit does not cover this.
5. **Public testnet** with proofs produced by several independent provers.
6. **Stage B** only after Stage A has run on mainnet: the new address
   version, per-transaction proofs, proof merging, weight rules, soft-fork
   activation.

## Risks

- **A flaw in the circuit or the checker lets someone spend coins without a
  valid signature.** In Stage A this affects only nodes that chose to check
  proofs instead of signatures. In Stage B it affects everyone. This is why
  Stage B comes last and why the review in step 4 is its own item.
- **Proving cost concentrates power.** Rules 1 and 2 keep this away from
  mining. In Stage B, if only a few parties can prove quickly, they decide
  which aggregated payments get into blocks; plain payments with signatures
  must always remain valid as the fallback.
- **Proof systems are young.** Security estimates for STARK parameters have
  been revised more than once. Parameters must be chosen conservatively and
  be replaceable by a later soft fork.
- **Checking cost.** A proof takes milliseconds to check, but the checker is
  new consensus code with its own attack surface (malformed proofs, memory
  use). It needs fuzzing before any network use.

## What is in the code today

- Signatures are already in the witness, outside transaction IDs.
- Witness versions above those in use are reserved: consensus accepts a spend
  of such an output without a signature, and the node's relay policy refuses
  to relay or mine such a spend until a rule for it exists. Reserved programs
  can be 64 bytes long, so a later output type can commit with a SHA-512
  hash like today's addresses. That is the hook Stage B uses, and it means
  Stage B needs no change to the launch rules. The test
  `pq_upgrade_path_tests` checks it against the mainnet rule set.
- A research prover and checker in `contrib/signature-aggregation`. With the
  build option `-DWITH_SIGAGG=ON` (off by default) the node gets two hidden
  research RPCs that collect a stored block's ML-DSA signatures during a
  re-run of its scripts, prove them, check the proof, and check the block's
  stripped form with the proof. In that build the network rule for proved
  blocks is in block validation (other builds reject proved blocks), and a
  hidden RPC `makeprovedblock` turns a normal block into a proved one. Block validation
  does not use them, and there is no proof relay, block format or pruning.
