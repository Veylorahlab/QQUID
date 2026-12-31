# Signature aggregation prototype

Research code. It is not part of the node, nobody has reviewed it, and nothing
may rely on it.

It produces one STARK proof that a batch of real ML-DSA-65 and ML-DSA-87
signatures verifies
under given public keys and messages. It uses only hash functions and has no
trusted setup. The proof system is Plonky3 0.8, unmodified; the constraints in
`src/airs.rs` are ours.

## How a signature is replaced

A signature is `(c_tilde, z, h)`: 3,309 bytes for ML-DSA-65, 4,627 for
ML-DSA-87. It is replaced by the commitment `w1` (768 or 1,024 bytes) that verification computes anyway, plus one proof for the whole
batch. From `w1` the verifier recomputes `c_tilde = H(mu || w1)` and the
challenge `c` with ordinary hashing. The proof shows that the prover knows `z`
with every coefficient in range and a hint `h` of weight at most omega (55 or
75) with
`UseHint(h, A z - c t1 2^d) = w1`. Such a pair exists exactly when a valid
signature with that commitment exists, so nothing is lost, and no hash function
has to be proven. Keys and messages stay public and stay in the block.

An earlier version hid `w1` too and proved the hashing. Its proof was 2.6 MB
because of the hash table; for the block sizes allowed here this one is smaller.

## Run

    cargo run --release --bin qsagg -- 64          # ML-DSA-65 signatures
    cargo run --release --bin qsagg -- 64+16       # plus 16 ML-DSA-87 signatures
    cargo run --release --bin qsagg -- 64 3 75 16  # blowup 2^3, queries, grinding bits
    cargo run --release --bin security             # security estimate
    cargo test --release

`vectors.bin` and `vectors87.bin` hold 16 records each of key, message (32
bytes) and signature, made with the node's own ML-DSA code (`gen_vectors.c`,
which builds either set). Larger batches repeat them.

## C interface

The library also builds as `libqsagg.a` with functions the node can call
(`include/qsagg.h`), including:

    int qsagg_verify(const uint8_t *proof, size_t proof_len,
                     const uint8_t *claims, size_t claims_len);

It returns 1 only for a valid proof. Claims are, per signature in block order:
scheme byte (65 or 87), public key, 4-byte little-endian message length,
message, commitment. `examples/c_check.c` calls it from C:

    cargo build --release && cargo run --release --example write_fixture
    gcc examples/c_check.c target/release/libqsagg.a -lpthread -ldl -lm && ./a.out

From the node: the library is built by default (`-DWITH_SIGAGG=ON`, needs
cargo from Rust 1.88 or later; CI pins 1.97.0). It is built for a generic CPU
of the target, so release binaries stay portable; `-DSIGAGG_NATIVE_CPU=ON`
builds it for the local CPU, which proves about twice as fast. Cross builds
pick the Rust target from the compiler's triple (`QSAGG_RUST_TARGET`
overrides it); a Windows cross build links with MinGW. Sanitizer builds use
it without threads. With tests enabled, build `test_sigagg`. It
signs with the node's own ML-DSA code (3 ML-DSA-65 and 3 ML-DSA-87), proves and
checks through `src/sigagg/`, and checks that changed commitments, messages,
proofs and a forged signature are refused, and that a proof is refused for
one claim fewer, one more, the same claims in another order or another key.
`qsagg_prove` makes proofs for it; `qsagg_claims` returns the claims
(commitments included) without proving, which the node uses to work out the
short forms of its mempool transactions for compact block relay.
Block validation uses the library for proved blocks (below); a build with
`-DWITH_SIGAGG=OFF` rejects proved blocks. With `-proveblocks` (off by
default) the node proves the blocks it builds; see "Proving while building a
block" in doc/stark-aggregation-design.md.

The same option adds two hidden research RPCs to `quidpayd`:

* `proveblocksignatures <blockhash> [include_proof]` re-runs every input
  script of a stored block with a checker that records each signature that
  passes, makes one proof for the ML-DSA ones, checks it and reports sizes
  and times. SLH-DSA signatures are counted and stay plain, and so does the
  ML-DSA signature of an input that also needs an SLH-DSA one (a vault
  spend): an input is covered wholly or not at all.
  It also makes the block's stripped form (each ML-DSA signature replaced by
  its commitment, an 8-byte key tag and the hash type byte) and checks it.
* `checksignatureproof <proof> <claims>` checks a proof against claims.
* `checkstrippedblock <stripped_block> <proof>` runs every script of a
  stripped block, taking short forms as claims, and checks the proof.
* `makeprovedblock <block>` turns a block with full signatures into a proved
  block (proof in the coinbase witness, its hash in a coinbase output); block
  validation in this build accepts proved blocks (see the design document).
  `test/functional/feature_sigagg_proved_block.py` makes one, sends it to a
  second node over the network, and checks that a changed proof, a missing
  commitment, short forms without a proof, two commitments and a changed
  short form are refused. `makeprovedblock <block> true` uses the compact
  setting; the test mines one block of each kind. A third argument lists
  transactions to leave in full, outside the proof; the test uses it to
  check that such a block is accepted and that its variants are not.

`test/functional/feature_sigagg_block.py` mines a block with ML-DSA-65
spends and vault spends (ML-DSA-87 plus SLH-DSA) and checks that the proof is
accepted for its block and refused when changed, truncated or given another
block's claims. On a 4-input block, before vault inputs were left out of
the proof, it reported 5 ML-DSA signatures (19,181
bytes) and 2 SLH-DSA signatures; proof 856,875 bytes, 0.56 s to prove, 0.09 s
to check. The block was 47,107 bytes, its stripped form 32,318 bytes. A
changed commitment, a changed key tag, a full block in place of the
stripped one and a damaged proof are refused. It skips on a node built
without the option. The proof does not cover the block's witness
commitment; see "Found limitation" in doc/stark-aggregation-design.md, and
proved blocks below for the fix.

## Measured (4 virtual cores, 2.6 GHz, 128-bit settings)

The tables below were measured before the remainders of the transform
products were forced below Q (`mul` in `src/airs.rs`). That change adds 16
columns to the transform table. Measured for it on 2 cores, before and
after: proofs 3 to 6% larger (64 signatures, low-memory setting: 816,437 to
855,325 bytes), prover memory 9 to 13% higher (200 signatures: 2.7 to
3.1 GB), proving a few percent slower, checking unchanged.

| Signatures | Proof | Proof + commitments | Plain signatures | Proving | Checking | Memory |
|---|---|---|---|---|---|---|
| 1 | 534 kB | 535 kB | 3.3 kB | 0.3 s | 0.02 s | 0.3 GB |
| 64 | 530 kB | 579 kB | 212 kB | 2.3 s | 0.04 s | 1.2 GB |
| 256 | 602 kB | 799 kB | 847 kB | 9.2 s | 0.13 s | 4.8 GB |
| 700 | 655 kB | 1.19 MB | 2.32 MB | 22 s | 0.45 s | 11.8 GB |

That is the compact setting (number 0). The low-memory setting (number 1,
blowup 4, 120 queries, also 128 bits by the same calculator) is now the
default for provers; the checker accepts both, and the first byte of a proof
says which one it uses:

| Signatures | Proof | Proof + commitments | Plain signatures | Proving | Checking | Memory |
|---|---|---|---|---|---|---|
| 64 | 816 kB | 866 kB | 212 kB | 1.6 s | 0.03 s | 0.7 GB |
| 256 | 912 kB | 1.11 MB | 847 kB | 5.7 s | 0.06 s | 2.7 GB |
| 700 | 982 kB | 1.52 MB | 2.32 MB | 14 s | 0.30 s | 6.8 GB |
| 1024 | 1.01 MB | 1.80 MB | 3.39 MB | 20 s | 0.30 s | 11.0 GB |

So a full 4,000,000-weight block needs 6.8 GB instead of 11.8 GB, proves
faster, and its proof is about 30% larger. Compact proofs still pay off above
about 240 signatures, low-memory ones above about 400.

Both parameter sets in one batch, blowup 8:

| Signatures (65 + 87) | Proof + commitments | Plain signatures | Proving | Memory |
|---|---|---|---|---|
| 256 + 32 | 1.13 MB | 1.00 MB | 9.6 s | 5.3 GB |
| 600 + 60 | 1.46 MB | 2.26 MB | 24 s | 12.8 GB |

A second parameter set costs about 0.3 MB of extra proof, because it has its
own tables.

About 700 is the most a 4,000,000-weight block holds. Checking does not include
expanding the keys from their bytes, about 0.25 ms per key. Checking plain signatures takes about 0.14 ms each, so 0.1 s
for 700: the proof saves space, not time.

"128-bit settings" is the estimate of the library's own security calculator
(`src/bin/security.rs`), limited by the 256-bit hash. It covers the proof system
with the published bounds it implements, not mistakes in our constraints.

## What does not work yet

* It only saves space above roughly 240 (compact) or 400 (low-memory)
  signatures in a block.
* Proving a full block needs 6.8 GB (low-memory) or 11.8 GB (compact) and
  14 to 22 s here. Blocks above 4,000,000 weight need more: 11 GB for 1,024
  signatures with the low-memory setting.
* No SLH-DSA, so not the recovery keys or the second key of a vault.
* Proved blocks relay as ordinary blocks; there is no pruning of old
  signatures and no automatic proving in the block template yet.
* Proved blocks are a network rule only in builds with the library (the
  default); builds without it reject them. Their scripts are checked on one
  thread. On GitHub, release packages with the library built for Linux
  x86_64 and aarch64, Windows x64 and macOS x86_64 (macOS arm64 not yet run).

## Evidence so far

`tests/soundness.rs`: bad signatures of each kind, bounds tested one step inside
and outside, wrong key, message, commitment, order or count, damaged proof
bytes, single-cell changes over every column, and an exhaustive check that the
decomposition is unique. Tests can find holes; they cannot show there are none.
That needs independent review of the constraints.

`tests/soundness_kit.rs`, `fuzz/` and `contrib/soundness/` are a kit for the
reviewer that goes further in the same direction: every cell of the tables
changed, invalid signatures judged against the node's own ML-DSA code, every
public input and part of a proof changed, SMT checks of the gadgets, fuzzing
and mutation testing. `contrib/soundness/run-all.sh quick` runs it; the guide
is doc/audit/SOUNDNESS-KIT.md. The same limit applies.
