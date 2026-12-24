# Signature aggregation prototype

Research code. It is not part of the node, nobody has reviewed it, and nothing
may rely on it.

It produces one STARK proof that a batch of real ML-DSA-65 signatures verifies
under given public keys and messages. The proof replaces the signatures; the
keys and messages stay public. It uses only hash functions and has no trusted
setup. The proof system is Plonky3 0.8, unmodified; the constraints in
`src/airs.rs` are ours.

## What is proven

For each public `(key, message)`: the prover knows `(c_tilde, z, h)` that passes
every check of FIPS 204 verification: the range of `z`, at most 55 hints, the
challenge sampled from `c_tilde`, `w = Az - c t1 2^d mod q`, `UseHint`, and the
final hash. The verifier expands `A` and computes `mu` itself.

## Run

    cargo run --release --bin qsagg -- 64          # signatures
    cargo run --release --bin qsagg -- 64 3 75 16  # blowup 2^3, queries, grinding bits
    cargo run --release --bin security             # security estimate
    cargo test --release

`QSAGG_VECTORS` points to another vector file. `vectors.bin` holds 16 records of
key (1952), message (32), signature (3309), made with the node's own ML-DSA code
(`gen_vectors.c`).

## Measured (4 virtual cores, 2.6 GHz, 128-bit settings)

| Signatures | Proof | Plain signatures | Proving | Checking | Memory |
|---|---|---|---|---|---|
| 1 | 2.53 MB | 3.3 kB | 0.4 s | 0.04 s | 0.4 GB |
| 64 | 2.61 MB | 212 kB | 5.6 s | 0.05 s | 6.8 GB |
| 128 | 2.63 MB | 424 kB | 11 s | 0.06 s | 13.5 GB |

With blowup 2 and 240 queries, 256 signatures take 9.3 s, 8 GB and give 7.8 MB.
Checking one signature directly takes about 0.14 ms.

"128-bit settings" is the estimate of the library's own security calculator
(`src/bin/security.rs`), limited by the 256-bit hash. It covers the proof system
with the published bounds it implements, not mistakes in our constraints.

## What does not work yet

* Size. The proof stays near 2.6 MB, so it is smaller than the signatures only
  above roughly 800 of them. A 4,000,000-weight block holds about 700. The hash
  table is 2,633 columns wide and causes most of the size.
* Memory. About 100 MB per signature at the settings above.
* Only ML-DSA-65. No ML-DSA-87, no SLH-DSA, so no vaults or recovery spends.
* The number of signatures must be a power of two.
* No connection to blocks, transactions, relay or the C++ node.
* The sampling table covers one squeezed block (128 candidates). A signature
  needing more cannot be proven; the chance is negligible.

## Evidence so far

`tests/soundness.rs`: bad signatures of each kind, wrong key, message, order or
count, damaged proof bytes, single-cell changes over every column, and an
exhaustive check that the decomposition is unique. Tests can find holes; they
cannot show there are none. That needs independent review of the constraints.
