# Quidpay review pack: everything since 1.0.0

This goes to the security reviewer together with the repository and
[`doc/quidpay-audit-scope.md`](../quidpay-audit-scope.md). The scope document
lists the areas and what to check in each; this pack says which commit to
review, what changed since version 1.0.0, and gives the detail for the newest
and least reviewed part, the aggregate signature proof ("STARK aggregation").
Section 6 is written for the outside proof-system specialist and can be sent
on its own with the files it names.

Nothing added after the tag `v1.0.0` has had an outside review.

## 1. What to review

- Repository: `Veylorahlab/QQUID`.
- Branch: `research/signature-aggregation`. It is the release branch
  `launch/one-release` plus the aggregate signature proof.
- Review commit: the head of that branch on the day the review starts, with
  every GitHub build green on that same commit. Write its hash here and in
  the report, and do not move it during the review:

      git fetch origin
      git rev-parse origin/research/signature-aggregation

- Base for "what changed": the tag `v1.0.0`.

      git log --oneline v1.0.0..origin/research/signature-aggregation
      git diff --stat v1.0.0..origin/research/signature-aggregation

One thing is not decided by this pack and is not in the code under review:
the mainnet launch time and first block (`src/kernel/chainparams.cpp` still
holds the values of the release branch).

**Decided by the owner (December 2026): the aggregate signature proof is a
consensus rule from block one on every network**, mainnet, testnet and
regtest alike. There is no activation switch, no deployment to signal for,
and no network on which proved blocks are refused. This was chosen so that
one audit covers everything the chain will ever have run. It also means the
proof system is in the trust base of mainnet from its first block, so the
launch gate in section 9 is a condition, not advice.

## 2. What changed since 1.0.0

### 2.1 Release branch (`v1.0.0..launch/one-release`)

Each line names the row of the scope document that covers it.

| Change | Main files | Scope row |
| --- | --- | --- |
| New main chain for 1.1.0 (new genesis, message start, launch parameters) | `src/kernel/chainparams.cpp`, `src/consensus/params.h` | Supply and genesis; Fair launch rules |
| Falcon-512 and ML-DSA-44 refused on mainnet and testnet | `src/pq/pq_scheme.h`, `src/script/interpreter.cpp`, `src/kernel/chainparams.cpp` | Rule-era split |
| Larger SLH-DSA parameter sets (192s, 256s) in witness v1 | `src/pq/slhdsa.{h,c}`, `src/script/interpreter.{h,cpp}`, `src/policy/policy.cpp`, `src/script/descriptor.cpp` | SLH-DSA integration; Larger SLH-DSA signatures |
| Vault addresses (2-of-2: ML-DSA-87 and SLH-DSA) and recovery addresses (ML-DSA or SLH-DSA) | `src/wallet/walletutil.cpp`, `src/wallet/wallet.cpp`, `src/wallet/scriptpubkeyman.cpp`, `src/wallet/rpc/addresses.cpp`, `src/script/sign.cpp` | Recovery keys; Wallet signature scheme choice |
| Spending with the recovery keys (`-spendwithrecoverykeys`) | `src/wallet/spend.cpp`, `src/wallet/wallet.cpp`, `src/qt/` | Recovery keys |
| Coin selection that keeps the number of inputs low; address reuse warnings | `src/wallet/coinselection.{h,cpp}`, `src/wallet/spend.cpp` | Used addresses and coin selection |
| Default fee when there is no fee history | `src/wallet/wallet.h`, `src/wallet/spend.cpp` | Wallet defaults |
| Encrypted peers only; hybrid ML-KEM-1024 and X25519 key exchange | `src/pq/hybrid_kem.{h,cpp}`, `src/pq/x25519/`, `src/net.{h,cpp}`, `src/net_processing.cpp` | Hybrid ML-KEM-1024 and X25519 transport |
| Testnet launch time | `src/kernel/chainparams.cpp` | Testnet launch path |

### 2.2 Aggregate signature proof (`launch/one-release..research/signature-aggregation`)

Proof library (Rust, built with cargo, linked into the node):

| File | What it is |
| --- | --- |
| `contrib/signature-aggregation/src/airs.rs` | The constraints: what the proof forces to hold. |
| `contrib/signature-aggregation/src/trace.rs` | Fills the tables the constraints are checked on (prover side). |
| `contrib/signature-aggregation/src/mldsa.rs` | ML-DSA arithmetic outside the proof: decoding, the commitment `w1`, the challenge. |
| `contrib/signature-aggregation/src/lib.rs` | Proof system settings (Plonky3 0.8, Goldilocks field, Keccak), the digest of the claims, prove and verify. |
| `contrib/signature-aggregation/src/ffi.rs` | The byte and C interface the node calls: `qsagg_verify`, `qsagg_prove`, `qsagg_claims`. Parses untrusted input. |
| `contrib/signature-aggregation/include/qsagg.h` | C header for the above. |
| `contrib/signature-aggregation/tests/soundness.rs` | Tests that changed witnesses, claims and proofs are refused. |
| `contrib/signature-aggregation/Cargo.toml`, `Cargo.lock` | Pinned dependencies. |

Node (C++):

| File | What changed |
| --- | --- |
| `src/sigagg/commitment.h` | Proof commitment format in the coinbase. Used by validation in every build. |
| `src/sigagg/sigagg.{h,cpp}` | C++ wrapper of the library. |
| `src/sigagg/block.{h,cpp}` | **Consensus.** Collecting signatures, making short forms, `CheckStrippedBlock` (the check of a proved block's scripts and proof), `MakeProvedBlock`. |
| `src/validation.{h,cpp}` | **Consensus.** `ConnectBlock` (deferral of transactions with short forms, proof check), `CheckWitnessMalleation` (proof commitment and proof hash), reorg handling (`m_full_witness_txs`), short form of a transaction at mempool acceptance. |
| `src/script/interpreter.{h,cpp}` | `VerifyScriptWithBudget`: the signature check cost limit computed for full-size signatures. |
| `src/txmempool.{h,cpp}` | `m_short_form_txs`: the short form of each entry, for compact block relay. |
| `src/blockencodings.cpp` | Compact block reconstruction matches a proved block against the short forms. |
| `src/node/miner.{h,cpp}`, `src/init.cpp` | `-proveblocks`, `-proveblocksminsigs`, `-proveblocksmaxmem`, `-proveblockscompact`: proving while building a block template. Off by default. |
| `src/rpc/mining.cpp` | `getblocktemplate` fields `sigagg_proof_commitment`, `sigagg_proof`. |
| `src/sigagg/rpc.cpp`, `src/rpc/client.cpp`, `src/rpc/register.h` | Hidden research RPCs: `proveblocksignatures`, `checksignatureproof`, `checkstrippedblock`, `makeprovedblock`. |
| `CMakeLists.txt`, `src/CMakeLists.txt`, `src/sigagg/CMakeLists.txt`, `src/test/CMakeLists.txt` | Build option `WITH_SIGAGG` (on by default; needs Rust), cross-build targets. |
| `.github/workflows/`, `ci/test/` | Rust in the CI and release builds. |

Tests: `src/sigagg/test_sigagg.cpp`, `src/test/sigagg_block_tests.cpp`,
`test/functional/feature_sigagg_block.py`,
`test/functional/feature_sigagg_proved_block.py`,
`test/functional/feature_sigagg_autoprove.py`,
`test/functional/p2p_sigagg_compactblocks.py`.

Design: [`doc/stark-aggregation-design.md`](../stark-aggregation-design.md)
and `contrib/signature-aggregation/README.md`.

## 3. The aggregate signature proof in short

An everyday ML-DSA-65 input carries a 3,309-byte signature. A *proved block*
replaces each such signature in the witness by a *short form* and carries one
proof for all of them:

- Short form: the signature's commitment `w1` (768 bytes for ML-DSA-65, 1,024
  for ML-DSA-87), the first 8 bytes of SHA256 of the public key, and the hash
  type byte. 777 or 1,033 bytes.
- Claim: public key, signature hash, `w1`. One per short form, in the order
  the scripts check them.
- Proof: a STARK (hash-based, no trusted setup) that says: for every claim, a
  `z` and a hint exist that FIPS 204 verification accepts and that lead to
  this `w1`. The hashing of ML-DSA (the challenge from `w1` and the message)
  is done by the node outside the proof.
- Where it sits: the proof is the second item of the coinbase input's
  witness. One coinbase output is `OP_RETURN` and a 36-byte push: `QSAG` and
  SHA256 of the proof.

A block without a proof commitment is checked exactly as before.

These rules hold from block one on mainnet, testnet and regtest. Nothing in
the chain parameters turns them on or off: `ConnectBlock` and
`CheckWitnessMalleation` apply them at every height on every network.
Making a proof stays optional for a miner (`-proveblocks` is off by
default); checking one is not optional for a node.

## 4. Consensus rules for proved blocks

Each rule, where it is enforced, and the reject reason.

| # | Rule | Where | Reject reason |
| --- | --- | --- | --- |
| 1 | At most one proof commitment output in the coinbase. | `CheckWitnessMalleation` | `bad-sigagg-commitments` |
| 2 | A proof commitment needs a witness commitment. | `CheckWitnessMalleation` | `bad-sigagg-no-witness` |
| 3 | The coinbase witness has exactly two items with a proof commitment (32-byte reserved value, proof) and exactly one without. | `CheckWitnessMalleation` | `bad-witness-nonce-size` (treated as a mutated block) |
| 4 | SHA256 of the proof equals the commitment. | `CheckWitnessMalleation` | `bad-sigagg-proof-hash` (mutated block; the header is not marked invalid) |
| 5 | Transactions without a witness item of short-form size are checked as in any block, in parallel. | `ConnectBlock`, `MayHoldShortForms` | `block-script-verify-flag-failed` |
| 6 | The other transactions run every input script with a checker that takes a short form as a claim only if the key is ML-DSA-65 or ML-DSA-87, the size fits that key, and the key tag matches. Everything else is checked as a normal signature. | `StrippedChecker` in `src/sigagg/block.cpp` | `bad-sigagg-proof` (script failed) |
| 7 | One input cannot have both a short form and a full signature that passed. | `CheckStrippedBlock` | `bad-sigagg-proof` (mixes short forms and full signatures) |
| 8 | The proof must verify against exactly the list of claims, in order. | `CheckStrippedBlock`, `sigagg::Verify` | `bad-sigagg-proof` (proof does not match the block) |
| 9 | A proof commitment must stand for at least one claim. | `ConnectBlock` | `bad-sigagg-empty` |
| 10 | The signature check cost limit of an input is computed as if its short forms were full-size signatures. | `CheckStrippedBlock`, `VerifyScriptWithBudget` | `bad-sigagg-proof` (script failed) |
| 11 | Block weight counts short forms at their own size and the proof as coinbase witness data. Signatures in full count as always. | unchanged weight code | `bad-blk-weight` and the adaptive weight rules |
| 12 | A node built without the proof library refuses every proved block. | `ConnectBlock` | `bad-sigagg-unsupported` |

Rules 5 to 9 give the property the owner asked for: **every input is answered
for either by the proof or by signatures in full, never by both and never by
neither**, and SLH-DSA signatures (vault and recovery spends) stay outside
the proof. A vault input needs an ML-DSA-87 and an SLH-DSA signature; by rule
7 it stays in full altogether. The design document has the reasoning under
"Which signatures a proof covers".

Script checks are skipped for blocks under `-assumevalid`, as in Bitcoin
Core. For those blocks the proof is not checked either, exactly like the
signatures it stands for.

## 5. Threat model

What is protected: coins. A flaw that lets a proved block spend an output
without a valid signature is a theft of any ML-DSA coin by any miner.

Who attacks:

- **A miner** who builds a proved block. Controls the proof, the short forms,
  the coinbase, and which signatures are proved. Needs proof of work for each
  try.
- **A peer** who sends blocks, compact blocks and transactions. Controls all
  bytes the proof checker and the claim parser read. A full check is only
  made for a block whose header has valid work.
- **A transaction sender**, who controls witnesses in the mempool, and so the
  input to the short-form code at mempool acceptance.

What the node trusts: SHA256, Keccak (inside the proof system), the ML-DSA
assumption, and the soundness of the proof system with the chosen settings.
It does not trust the prover: a proof is only ever checked.

Questions for the general review (the proof system itself is section 6):

1. **Coverage rules** (section 4, rules 5 to 9). Look for an input whose
   signature check is satisfied without either a full signature or a covered
   claim: scripts with several signature checks, checks that are allowed to
   fail, signatures in `scriptSig`, the same signature checked twice, and
   `MayHoldShortForms` deciding by item size alone.
2. **The short form.** The key tag is 8 bytes of SHA256 of the key. Check
   that a collision of tags cannot make a claim be made for another key than
   the one the script checks (the claim carries the full key that the script
   passed to the checker; the tag only decides whether an item is treated as
   a short form).
3. **Parsing of untrusted bytes.** `verify_bytes` and `parse_claims` in
   `ffi.rs`, the `postcard` decoding of the proof, and Plonky3's verifier
   read data from peers. Look for panics (they are caught and turned into
   "invalid"), unbounded memory or time, and differences between platforms
   that could split the network. The checker has no fuzz target yet.
4. **Cost of checking.** A proof is at most the block weight limit. Measure
   the worst-case time and memory of `sigagg::Verify` for the largest proof
   and the largest number of claims a block can hold.
5. **Compact block relay.** `m_short_form_txs` and `InitData`. The stored
   forms are a hint only: a rebuilt block is checked in full. Check memory
   accounting, removal with the entry, and that a peer cannot use short-id
   collisions between the two forms to do more than cause one extra round
   trip.
6. **Reorgs.** `m_full_witness_txs` returns full-signature versions to the
   mempool. A transaction the node never saw in full is dropped from the
   mempool after a reorg; check that this cannot be used to censor or to make
   nodes disagree about more than mempool contents.
7. **Building with `-proveblocks`.** The option is off by default. Check
   that a node with the option off builds the same templates as the release
   branch, and that a failed, wrong or oversized proof always falls back to
   the plain template (`MaybeProveBlock` and the validity check after it in
   `src/node/miner.cpp`).
8. **Fees and weight.** Check that no path lets a signature in full,
   SLH-DSA in particular, count for less than its size in a proved block.
9. **Supply chain.** `Cargo.lock` pins every crate. Review the dependency
   list (`cargo tree`), and the build flags in `src/sigagg/CMakeLists.txt`.

## 6. For the proof-system specialist

This part needs someone who works on STARKs. A general code audit does not
cover it, and the project's own tests cannot: tests show that the changes we
thought of are refused, not that no accepting proof exists for a false
claim.

What to read, in this order:

1. `doc/stark-aggregation-design.md`, "The statement to be proved".
2. `contrib/signature-aggregation/src/airs.rs` (504 lines): the constraints.
3. `contrib/signature-aggregation/src/mldsa.rs`: what is computed outside
   the proof, and `src/lib.rs`: settings and the claims digest.
4. `contrib/signature-aggregation/src/trace.rs`: how an honest prover fills
   the tables, as a guide to what each column means.
5. `contrib/signature-aggregation/tests/soundness.rs`: what is tested now.
6. [`SOUNDNESS-KIT.md`](SOUNDNESS-KIT.md): a kit of free tools that hunts
   for holes in the constraints and the checker (cell-by-cell mutation of
   the tables, invalid signatures against the node's own ML-DSA code,
   binding of every public input, SMT checks of the gadgets, fuzzing,
   mutation testing, the security level of the settings), with the
   commands to run it and what it found. It supports this review; it does
   not replace it.

The statement: for each claim (public key, message digest `mu`, commitment
`w1`), there exist `z` and a hint `h` such that FIPS 204 verification of
ML-DSA-65 or ML-DSA-87 would compute this `w1` and accept the bounds. The
node recomputes the challenge from `mu` and `w1` by ordinary hashing and
passes it in through the claim, so no hash function is proved.

Questions:

1. **Completeness of the constraints.** Is every step of FIPS 204
   verification that is not done by the node forced by a constraint: the
   infinity-norm bound on `z`, the number and order of hint bits, `UseHint`
   and the decomposition, the arithmetic modulo 8,380,417 including the
   transforms, and the use of the right public key parts (`t1`, the matrix
   from `rho`)? Is anything range-checked in the witness generator but not
   in the constraints?
2. **Field mismatch.** The proof works in the Goldilocks field, ML-DSA
   modulo 8,380,417. Check every place where a value is reduced or assumed
   small: can a prover use wrap-around in the larger field to satisfy a
   constraint with values that are not valid modulo the ML-DSA prime?
   One such place was tightened after the soundness kit pointed at it: the
   remainder of each product in the transform table was only checked to be
   below 2^24, so the table was not unique for a list of claims (no false
   statement became provable, as far as the kit could tell). The
   constraints now force the remainder below 8,380,417 with one flag
   column and two lookups per product (`mul` in `eval_ntt`; commit
   `7831047`; `SOUNDNESS-KIT.md` 6.1 and 6.4). Check that gadget, and
   whether any other value is fixed only modulo the prime.
3. **Lookups and buses** between tables. Are multiplicities and the
   packing of several messages into one sum (`setup` in `lib.rs`) sound at
   the chosen degree and blowup?
4. **Binding of public values.** `claims_digest` is the only public value.
   Is every table row tied to the claim it belongs to, so that a valid part
   of one signature cannot serve another claim? Does the number of claims
   fix the shape of the tables?
5. **Settings.** Two settings are accepted, named by the first byte of the
   proof: blowup 8 with 75 queries, and blowup 4 with 120 queries, each with
   16 bits of query proof of work, a cubic extension of Goldilocks and Keccak
   commitments. Is 128 bits justified for both, and under which soundness
   assumption (proven or conjectured)? `cargo run --release --bin security`
   prints the library's own estimate.
6. **Fiat-Shamir.** Is everything the verifier relies on in the transcript
   before the challenges that depend on it, the settings and table sizes
   included?
7. **The library version.** Plonky3 0.8 batch STARK: known issues, and
   whether the way it is used here (`p3_batch_stark`, lookup budgets) is as
   its authors intend.
8. **Zero knowledge is not needed.** Signatures are public. Say if any
   blinding is nevertheless missing in a way that affects soundness.

Wanted from this review: a written opinion on soundness with the settings
as they are, a list of missing or weak constraints with a fix for each, and
advice on settings. Until that exists the proof is to be treated as unproven
(sections 8 and 9).

## 7. Build and run all tests

On Ubuntu 24.04, from the repository root. Rust 1.88 or later is needed for
the proof library (the CI uses 1.97.0).

    sudo apt install build-essential cmake pkgconf python3 libevent-dev libboost-dev libsqlite3-dev libzmq3-dev
    curl --proto '=https' --tlsv1.2 -sSf https://sh.rustup.rs | sh -s -- -y --profile minimal --default-toolchain 1.97.0
    . "$HOME/.cargo/env"

    cmake -B build -DENABLE_IPC=OFF -DBUILD_BENCH=ON
    cmake --build build -j "$(nproc)"

Unit tests (the proof tests are `test_sigagg` and the suite
`sigagg_block_tests`):

    QUIDPAY_RUN_WALLET_TESTS=1 ctest --test-dir build -j "$(nproc)"
    build/bin/test_sigagg
    build/bin/test_quidpay --run_test=sigagg_block_tests

Functional tests (the last line runs only the four proof tests):

    build/test/functional/test_runner.py -j "$(nproc)" --extended
    build/test/functional/test_runner.py feature_sigagg_block.py feature_sigagg_proved_block.py feature_sigagg_autoprove.py p2p_sigagg_compactblocks.py

Proof library on its own, including the soundness tests:

    cd contrib/signature-aggregation
    cargo test --release
    cargo run --release --bin security

A build without the proof library, to check rule 12 and that nothing else
depends on it:

    cmake -B build_nosigagg -DENABLE_IPC=OFF -DWITH_SIGAGG=OFF
    cmake --build build_nosigagg -j "$(nproc)"
    ctest --test-dir build_nosigagg -j "$(nproc)"

Sanitizer, fuzz and static analysis commands are in the scope document and
apply unchanged. Sanitizer builds compile the proof library without threads.

What the tests cover for the proof, and what they do not:

| Property | Test |
| --- | --- |
| A proof is refused for a changed commitment, message, proof, one claim fewer, one more, another order, another key, a forged signature | `test_sigagg`, `tests/soundness.rs` |
| A changed proof, a missing commitment, short forms without a proof, two commitments, a changed short form | `feature_sigagg_proved_block.py` |
| A block with both kinds of signature is accepted: proved ML-DSA spends next to a vault spend in full, and next to an ML-DSA spend left in full | `feature_sigagg_proved_block.py`, `feature_sigagg_autoprove.py`, `sigagg_block_tests` |
| An input missed by the proof (a short form the proof does not cover) | `sigagg_block_tests`, `feature_sigagg_proved_block.py` |
| An input answered for twice (covered by the proof and given in full; a vault input with one signature under the proof and one in full, with a proof that is valid for it) | `sigagg_block_tests`, `feature_sigagg_proved_block.py` |
| A bad SLH-DSA signature, and a bad ML-DSA signature outside the proof | `sigagg_block_tests`, `feature_sigagg_proved_block.py` |
| A commitment that covers nothing | `feature_sigagg_proved_block.py` |
| A vault spend stays in full and weighs the same in a proved block and in the template (`getblocktemplate` weight, block weight) | `sigagg_block_tests`, `feature_sigagg_autoprove.py` |
| Compact relay of a proved block with no transaction requested; exactly one requested when one is unknown; a damaged proof refused by both nodes | `p2p_sigagg_compactblocks.py`, `sigagg_block_tests` |
| `-proveblocks` off by default; templates with and without it; below the minimum; proof reuse; `getblocktemplate` fields; acceptance by a node with the defaults; reindex | `feature_sigagg_autoprove.py`, `sigagg_block_tests` |
| Mining carries on when the prover fails, runs out of memory, returns a wrong proof, or the memory limit is too low | `sigagg_block_tests` (`mining_carries_on_when_proving_fails`), `feature_sigagg_autoprove.py` |
| Reorg of a proved block returns full transactions to the mempool | `feature_sigagg_proved_block.py` |
| **Not covered:** soundness of the constraints beyond what the soundness kit tries; fuzzing of the checker for more than minutes; worst-case checking cost; a full 4,000,000-weight proved block in the node (measured in the library only); the operating system stopping the node for lack of memory in the middle of a proof | none |

## 8. Known limits

- **No specialist review of the proof system** (section 6). Until it is
  done, the proof must be treated as unproven: a flaw there is a theft of
  coins.
- **Young dependencies.** Plonky3 0.8 is recent, and security estimates for
  STARK settings have been revised before. The settings claim 128 bits by
  the library's own estimate.
- **Proving memory.** A full block needs about 7.6 GB with the default
  settings (about 13 GB with the compact ones) and tens of seconds on four
  cores. These are the figures measured before the remainder comparison
  (6.8 GB and 11.8 GB) plus the 12% it was measured to cost on batches of
  64 to 200 signatures; a full block has not been measured again and should
  be, on a machine with 16 GB. That is why `-proveblocks` is off by default and why a block
  without a proof must stay valid for good.
- **Running out of memory.** The node estimates the memory before it starts
  a proof and builds the block without one if there is too little. That is
  an estimate. The prover runs inside the node, so if the operating system
  runs out of memory in the middle of a proof it stops the node. Running the
  prover as a process of its own would remove this; it is not built.
- **Proving holds the node's main lock.** A node with `-proveblocks` checks
  no blocks while it proves. A proving node should do nothing else.
- **No capacity gain yet.** Templates are filled by full transaction size, so
  a proved block is smaller but does not carry more payments.
- **SLH-DSA is outside the proof**, and so is every input that needs an
  SLH-DSA signature (vault and recovery spends). Those keep their full size.
- **Small blocks get bigger.** A proof is 0.5 to 1.5 MB. Below a few hundred
  ML-DSA signatures a proved block is larger than the plain one.
- **Rust is a build requirement** of the default build. A node built without
  the library refuses proved blocks and would leave the network at the first
  one.
- **Short-form script checks run on one thread.** Transactions of a proved
  block that hold short forms are not checked in parallel.
- **The long runs of the soundness kit have been done once by the
  developers, not yet by the reviewer.** On 29 December 2026 they were run
  on GitHub's runners (`.github/workflows/soundness-long.yml`;
  `SOUNDNESS-KIT.md` section 12 has the numbers and the links): 24 hours of
  fuzzing over the three targets with no crash and nothing accepted;
  `run-all.sh full` with every row passed, a full block of 700 signatures
  proved and checked with 7.2 GiB of memory at the peak; cargo-mutants on
  all 742 mutants. The first cargo-mutants run missed 25 mutants and had 4
  that never ended. **No constraint was found missing and no line of the
  constraints, the checker or the node was changed.** Fourteen of the 25
  were gaps in the tests and are closed by seven new tests in
  `tests/soundness.rs` (the bound on `z` written out as the numbers of
  FIPS 204, the hint decoder's count rules, UseHint at a zero low part, the
  reference verifier on wrong lengths, the transform's reduced output, and
  the shape of the tables, which is part of the proof format). Eleven do
  not change what the code computes and are listed with their reasons in
  `contrib/soundness/mutants-accepted.txt`, for the reviewer to check. The
  second run has no mutant unexplained and none timed out. These runs do
  not stand in for the reviewer's own on the commit that is released
  (section 9).
- **No way to switch the rule off.** Proved blocks are valid from block one
  on every network. If a flaw is found in the proof system after launch,
  the remedy is a new release that every node must take (refusing proved
  blocks from some height is a tightening of the rules, so nodes that do
  not upgrade would keep accepting them until the majority of miners
  enforce it). There is no built-in emergency stop.
- **A reorged transaction can be lost from the mempool** if the node never
  saw it with full signatures (kept for 10 blocks otherwise). Its sender has
  to broadcast it again.
- **Mining software that builds its own coinbase** must copy the two new
  `getblocktemplate` fields, or its proved block is invalid.

## 9. Open decisions (owner)

1. **Is the aggregate signature proof in the first mainnet release?**
   Decided: yes, as a consensus rule from block one on mainnet, testnet and
   regtest, with no activation mechanism. The release branch does not have
   it, and proved blocks as a network rule from block one cannot be added
   later without a fork, nor removed later without one. **Launch gate that
   follows from this decision.** All of these, on the commit that is to be
   released:
   - the specialist's written opinion on the soundness of the constraints
     and the settings (section 6), with every finding fixed or accepted in
     writing;
   - the reviewer's complete runs of the soundness kit passing
     (`SOUNDNESS-KIT.md`, "What must pass before launch"): 24 hours of
     fuzzing in total, cargo-mutants on everything with every survivor
     explained, Miri on the C interface, and `run-all.sh full` with no row
     failed or skipped;
   - every GitHub build green.
   The reference run in the kit's guide is a quick run on a small machine
   and meets none of the first two. If the gate is not met by the launch
   date, the choices are to move the date or to launch from the release
   branch without the proof; launching with the proof unreviewed is the one
   choice this pack advises against.
2. **SLH-DSA outside the proof**: decided (yes). Recorded here because it
   fixes the block format: an input with any SLH-DSA signature is never
   covered.
3. **The per-input rule** (section 4, rule 7) is stricter than the first
   research version, which let one input mix a short form with a full
   signature. Confirm the stricter rule.
4. **Default of `-proveblocksminsigs`** (300). It decides when a proving
   miner makes blocks larger instead of smaller.
5. **Who reviews the proof system.** Launch waits for it (item 1).
6. **Launch time and first block**: not set in this branch; set only after
   the audit and the public testnet.
7. **Wording on the website.** "Independently audited" was true of 1.0.0
   only. It does not cover anything in this pack.
