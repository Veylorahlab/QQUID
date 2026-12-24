# Block-level signature aggregation with STARK proofs: design

**Status: design only.** No aggregation code exists in this repository. The
one thing that is built and tested is the upgrade path this design relies on
(see "What is in the code today"). Nothing here should be described as a
working feature.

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
key and the signature, the scheme's verification returns "valid", for
ML-DSA-65, ML-DSA-87 and SLH-DSA-SHAKE-128s as in FIPS 204 and FIPS 205. The
signature hash itself is computed outside the proof from the transaction and
is a public input, so the proof covers signature checking only, not script
rules, amounts or double-spend checks. Nodes still do those themselves.

Both schemes spend most of their work in SHAKE256. ML-DSA also needs
arithmetic modulo 8,380,417 and its hint and norm checks. The circuit must be
written and reviewed for exactly these functions; a general virtual machine
is acceptable for a first measurement only.

## Work plan

Each step ends with something that can be measured or reviewed, and the next
step starts only when it passes.

1. **Measure.** Build a prototype prover outside the node for one ML-DSA-65
   and one SLH-DSA-SHAKE-128s verification in an existing STARK virtual
   machine. Record proving time on a processor and on a graphics card, proof
   size and checking time. Decision point: if a block's worth of signatures
   cannot be proved in a time that makes Stage A useful, stop and publish the
   numbers.
2. **Specify.** Write the exact proof statement, public inputs, proof system
   and parameters (hash function, field, security level in bits) as a
   standalone document for outside review.
3. **Stage A in the node.** A proof checker in the node, the relay messages,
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
- Nothing else. There is no prover, no proof checker, no proof relay.
