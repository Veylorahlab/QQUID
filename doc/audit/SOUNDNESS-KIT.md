# Soundness kit for the aggregate signature proof

For the security reviewer. This is a set of free tools and tests that hunt
for soundness holes in the proof that replaces a block's ML-DSA signatures
(the "STARK aggregation", see
[`doc/stark-aggregation-design.md`](../stark-aggregation-design.md) and
section 6 of [`REVIEW-PACK.md`](REVIEW-PACK.md)).

A soundness hole is a way to get a proof accepted for a signature that is
not valid. On a live chain that means coins spent without their owner's
signature, so it is the worst kind of bug this code can have.

**The proof is a consensus rule from block one on every network.** Mainnet,
testnet and regtest all accept proved blocks from their first block; there
is no activation switch and no network on which the rule is off. A hole in
the proof is therefore a hole in the chain from the day it starts.

**What must pass before launch.** The reference run below is a quick run.
It is not the gate. Before a launch from this branch the reviewer's own
complete runs must pass, on the commit that is to be released:

1. 24 hours of fuzzing in total (8 hours for each of the three targets)
   with no crash and nothing accepted (6.6);
2. cargo-mutants on everything, with no timeout and every survivor
   explained (6.5);
3. Miri on the C interface, with no undefined behaviour (6.8);
4. `run-all.sh full` with every row PASS and none skipped (section 7).

Together with the specialist's written opinion on the constraints (section
6 of the review pack), which no tool here replaces.

**Result of the reference run (section 11): no soundness hole found.**
Every check that could be run there passed. Three things were not completed
there and are for the reviewer: Miri (nightly Rust could not be installed on
that machine), mutation testing beyond samples (48 of about 720 mutants before the last
change to the constraints, 47 after it, the new lines among them),
and fuzzing beyond a few minutes per target. Section 9 lists what the kit
turned up that is not a hole but that the specialist review should look at,
first among them that the claimed 128 bits rest on a recent bound and are
below the level of the signatures the proof replaces. The first thing the
kit turned up, that the proof's witness was not unique, has been fixed in
the constraints (section 9, item 1).

## 1. What this kit can and cannot tell you

**It can find holes. It cannot prove there are none.**

- Every check here tries a large but finite number of wrong things and
  checks that each one is refused. A hole of a kind nobody thought to try
  is not found.
- The SMT checks (step 4) do prove something, but only for the small
  gadgets they model, and only under the stated assumptions about the rest.
- The proof system itself (Plonky3 0.8: FRI, the lookup argument, the
  Fiat-Shamir transcript) is used, not re-derived. The kit tests it from the
  outside and checks its settings; it does not audit its mathematics.
- A PASS of everything here raises confidence. It does not replace the
  manual review by a proof-system specialist asked for in section 6 of the
  review pack. That review is still recommended before this feature guards
  real coins.

If the kit reports a FAIL, treat it as a possible way to forge until someone
has explained it (section 8).

## 2. What is in the kit

All paths are from the repository root.

| # | Check | Where | Looks for |
|---|---|---|---|
| 0 | Existing soundness suite | `contrib/signature-aggregation/tests/soundness.rs` | The tests the library has of its own: the nine it had before the kit, and seven added after the first complete run of cargo-mutants (section 12). |
| 1 | Constraint mutation harness | `tests/soundness_kit.rs`: `mutation_harness`, `every_public_coefficient_matters`, `bus_addresses_are_fixed_and_used_once` | A table cell, or public number, that can be changed without any constraint or bus noticing: a missing constraint. |
| 2 | Invalid signatures | `tests/soundness_kit.rs`: `invalid_signatures_differential`, `honest_prover_cannot_prove_a_bad_signature`; `contrib/soundness/mldsa_ref.c` | A signature the node's ML-DSA code refuses but the constraints accept. |
| 3 | Binding | `tests/soundness_kit.rs`: `public_inputs_and_proof_parts_are_bound`; `contrib/soundness/transcript_check.py`; the node's `test_sigagg` and `sigagg_block_tests` | A proof that still verifies after a public input or a part of the proof was changed; a challenge drawn before what it depends on was hashed. |
| 4 | SMT checks | `contrib/soundness/z3_gadgets.py` | Two different witnesses for one input of a gadget, wrap-around in the field, a gadget that disagrees with FIPS 204. |
| 5 | Mutation testing of the code | `contrib/soundness/mutants.sh`, `contrib/signature-aggregation/.cargo/mutants.toml` | A line of the checker or the constraints that can be changed without a test failing. |
| 6 | Fuzzing | `contrib/soundness/fuzz.sh`, `contrib/signature-aggregation/fuzz/` | A crash of the checker, or a damaged proof that is accepted. |
| 7 | Security level | `contrib/soundness/security_params.py` | Settings that do not reach the level the documents claim. |
| 8 | Miri | `contrib/soundness/miri.sh`, `tests/ffi_miri.rs` | Undefined behaviour in the C interface's `unsafe` code. |
| all | Runner | `contrib/soundness/run-all.sh` | Runs everything and prints one table. |

(`tests/...` above is short for `contrib/signature-aggregation/tests/...`.)

## 3. Machine

- Ubuntu 26.04, natively or in WSL 2 on Windows. Ubuntu 24.04 works too.
- `quick` mode: 2 cores, 4 GB of memory, 6 GB of disk. About 10 minutes,
  plus about 10 minutes for the first build.
- `full` mode: 8 GB of memory or more. Budget two days on 4 cores: 24 hours
  of fuzzing (8 hours for each of three targets) and about 20 hours of
  mutation testing on 2 cores (about 720 mutants at one to two minutes
  each; use `--jobs` on a larger machine, with about 3 GB of memory per job).
- Proving a full block (about 700 signatures) needs about 7.6 GB of memory
  with the default setting and about 13 GB with the compact one (6.8 GB and
  11.8 GB measured before the remainders were compared with Q, plus the 12%
  measured for that on smaller batches; a full block has not been measured
  again). The quick
  run proves only batches of one to three signatures (under 1 GB). The full
  run proves one full block if 8 GB are free and skips that step otherwise.
- In WSL, memory is limited by `%UserProfile%\.wslconfig` (`memory=12GB`
  under `[wsl2]`); the default is half of the machine's memory.

## 4. Install

One command at a time. Every command is run in the **Ubuntu terminal**
unless its label says otherwise.

**4.1 Windows only, in Windows PowerShell (as administrator):** install
Ubuntu under WSL, then restart the computer and open "Ubuntu" from the Start
menu. Skip this on a machine that already runs Ubuntu.

    wsl --install -d Ubuntu

**4.2 Ubuntu terminal:** system packages.

    sudo apt-get update

**4.3 Ubuntu terminal:**

    sudo apt-get install -y build-essential git curl python3 python3-pip pkg-config

**4.4 Ubuntu terminal:** Rust (the stable toolchain; 1.88 or later is
needed, the reference run used 1.97.0).

    curl --proto '=https' --tlsv1.2 -sSf https://sh.rustup.rs | sh -s -- -y

**4.5 Ubuntu terminal:** make `cargo` available in this terminal.

    . "$HOME/.cargo/env"

**4.6 Ubuntu terminal:** the Z3 solver's Python package.

    python3 -m pip install --user --break-system-packages z3-solver

**4.7 Ubuntu terminal:** nightly Rust with Miri (for steps 6 and 8).

    rustup toolchain install nightly --component miri --component rust-src

**4.8 Ubuntu terminal:** cargo-fuzz (step 6). Takes a few minutes.

    cargo install cargo-fuzz

**4.9 Ubuntu terminal:** cargo-mutants (step 5). Takes a few minutes.

    cargo install cargo-mutants

**4.10 Ubuntu terminal:** the code. The repository is private; use an
account that has been given access.

    git clone --branch research/signature-aggregation https://github.com/Veylorahlab/QQUID.git

**4.11 Ubuntu terminal:** go into it. Every later command is run from this
directory.

    cd QQUID

**4.12 Ubuntu terminal:** note the commit you are testing; it goes in your
report.

    git rev-parse HEAD

Optional, for the "node-tests" row of the table (the node's own block-level
proof tests): build the node as in section 7 of the review pack. Without it
that row says SKIP and everything else runs.

## 5. The quick run

**5.1 Ubuntu terminal** (this is the first command to run once section 4 is
done):

    contrib/soundness/run-all.sh quick

It first checks that the tools are there. If one is missing it prints the
exact command to install it and stops. Then it builds, runs every check
except full mutation testing, and prints a table like this:

    Soundness kit, mode: quick
    commit:  afcfe8f41a21adf36be2569a06385291706a077c
    date:    2026-12-26 21:00 UTC
    rustc:   rustc 1.97.0 (2d8144b78 2026-07-07)
    machine: 2 cores, 7.8 GB memory, Linux x86_64

    step            result seconds  what
    --------------- ------ -------  ----
    build           PASS         2  build the proof library, its tests and the node-code verifier
                                          Finished `release` profile [optimized] target(s) in 0.03s
    existing-suite  PASS        31  the existing Rust soundness suite
                                      the 9 tests of tests/soundness.rs
    mutation        PASS        53  1. every cell of the tables changed: is it noticed?
                                      mutation tried=2839126 caught=2839126 coverage=100.0000% missed=0 second_witness_same_statement=0 columns_nothing_reads=0 unused_rows_tried=377962 unused_inert=134239 unused_caught=243723 unused_reaching_a_bus=0
    public-values   PASS         0  1. every public coefficient changed: is it noticed?
                                      public_coefficients tried=87552 caught=87552 missed=0
    bus-addresses   PASS         0  1. every bus address fixed, written once, read once
                                      bus_addresses trace=3x65+2x87 addresses=80640 each_written_once_and_read_once=yes fixed_expressions=390
    signatures      PASS        11  2. invalid signatures against the constraints
                                      signatures cases=328 valid_and_accepted=112 invalid_and_refused=197 accepted_because_a_valid_signature_with_that_commitment_exists=19 disagreements=0 exported_for_the_node_code=347
    node-code       PASS         0  2. the same cases against the node's own ML-DSA code
                                      cases=347 accepted_by_the_node_code=131 refused=216 disagreements=0
    forging         PASS        21  2. real proofs with one bad signature in the batch
                                      prover cases=31 forged_accepted=0 valid_refused=0
    binding         PASS         5  3. every public input and every part of a proof changed
                                      binding cases=660 refused=660 accepted=0
    transcript      PASS         0  3. Fiat-Shamir order in the code
                                      Transcript order: 30 of 30 checks: PASS
    z3              PASS         2  4. SMT checks of the gadgets
                                      Z3 gadget checks: 93 of 93 as expected: PASS
    security        PASS         2  7. security level of the settings against the claim
                                      Security settings against the claim: PASS
    ffi             PASS         0  8. C interface tests (the ones Miri runs)
                                      the C interface refuses null, empty and malformed input
    miri            SKIP         0  8. Miri on the C interface
                                      nightly Rust with Miri is not installed
    node-tests      PASS        19  3. the node's own proof tests (block-level binding)
                                      test_sigagg and sigagg_block_tests: proof bound to the block's claims, commitment and coinbase
    fuzz            PASS       587  6. fuzzing, 180s per target
                                      verify_arbitrary: 28727 runs; verify_mutated: 7296 runs; decode: 2734651 runs; no crash, nothing forged accepted
    mutants         SKIP         0  5. cargo-mutants on the checker and the constraints
                                      full mode only (or run contrib/soundness/mutants.sh)

    passed 15, failed 0, skipped 2, in 12 minutes
    RESULT: PASS (with 2 step(s) skipped)

    A PASS means these checks found no hole. It does not prove there is none.

Pass criteria for the quick run: the last line is `RESULT: PASS`, no row
says FAIL, and the only rows that say SKIP are ones you expect (`mutants`
always in quick mode; `node-tests` if you did not build the node; `miri` or
`fuzz` if you did not install them).

Everything is kept in `soundness-results/`: `summary.txt` (the table) and
one log per row (`mutation.log`, `z3.log`, ...).

## 6. Each check on its own

All commands: **Ubuntu terminal**, from the repository root. Run section 5
once first: it builds what these commands use.

### 6.0 The existing suite

    (cd contrib/signature-aggregation && cargo test --release --test soundness)

Expected: `test result: ok. 16 passed; 0 failed`. About one minute.

### 6.1 Constraint mutation harness

    (cd contrib/signature-aggregation && cargo test --release --test soundness_kit mutation_harness -- --exact --nocapture)

What it does. It builds honest tables for batches of several sizes (quick:
1 ML-DSA-65; 1 ML-DSA-87; 3 ML-DSA-65; 2 + 1 mixed. Full adds 5 + 3, 16 and
9). Then, for every column of every table, and for every row of small tables
(for large tables: the first, middle and last rows of every signature and
every transform, the rows on both sides of every boundary, the first unused
row, and random rows), it replaces the cell by: its value plus one, a random
field element, and field-edge values (0, 1, p - 1, the value plus or minus
2^16, 2^12, 2^32 or the ML-DSA modulus, and others; quick mode takes one
edge value per cell in rotation, full mode all 22). After each change it
evaluates the constraints of the rows that read the cell and the bus
messages of the row. A change is caught if a constraint fails, if the
transform bus no longer balances, or if a value is looked up that its range
table does not hold. A change of a range-checked cell from one in-range
value to another is deliberately not counted as caught by the range table:
the counts of that table are the prover's to choose, so a cheating prover
would simply adjust them. Something else has to object.

It then changes groups of related cells so that the rule of the row itself
still holds: both limbs of a range check together, the same number written
with other limbs, the other remainder of a modular product with the whole
row recomputed, a transformed value plus the modulus with every quotient
adjusted, a hint with its signed copy and running count, two whole rows
exchanged. For these, something other than the row's own rule has to
object.

Expected last line:

    KIT-RESULT mutation tried=2839126 caught=2839126 coverage=100.0000% missed=0 second_witness_same_statement=0 columns_nothing_reads=0 unused_rows_tried=377962 unused_inert=134239 unused_caught=243723 unused_reaching_a_bus=0

(quick mode; full mode tries more and prints larger numbers). Before it, one
line per table and per kind of change shows what was tried, for example:

    KIT mutation trace=1x65+0x87 table=ntt65 kind=input_changed_row_recomputed tried=180 caught=180 only_the_bus_objects=180 missed=0

`only_the_bus_objects` counts changes that satisfy every constraint of the
table and are caught only because the bus no longer balances. They show
where soundness rests on the bus argument alone.

Pass criterion: `coverage=100.0000%`, `missed=0`,
`second_witness_same_statement=0`, `columns_nothing_reads=0` and
`unused_reaching_a_bus=0`. Any change that is not noticed is printed as
a line starting `KIT-MISSED` with the batch, table, row, column, old and new
value, and the test fails.

`second_witness_same_statement` must be zero. It counts one family of
changes that used to go unnoticed, and is kept as a number of its own so
that a return of it is seen at once. Until commit `7831047` the remainder
`t` of each product `twiddle * x mod Q` in the transform table was only
range-checked to be below 2^24, so `t + Q` (with the quotient one lower)
was accepted as well. For the second butterfly of a group this remainder
feeds only the two products of the group's second layer, where the extra
`Q` disappeared into their quotients; the four values the group passes on
did not change. The result was a second table that satisfied every
constraint and every bus for the same claims: 94 such tables in the quick
run. The statement proved was unchanged, so no invalid signature became
provable that way, but the witness was not unique.

The constraints now require `t < Q`. `Q - 1` is `2046 * 2^12`, and the
remainder is held in two 12-bit limbs, so `t <= Q - 1` holds exactly when
the low limb is zero and the high limb is at most 2046, or the low limb is
at least 1 and the high limb at most 2045. Each product has one more
column, a flag `z` that must be 0 or 1, and two more lookups in the 12-bit
table: of `2^12 (1 - z) - t_lo`, which is in the table for `z = 1` only if
`t_lo = 0` and for `z = 0` only if `t_lo >= 1`, and of `2045 + z - t_hi`.
The flag is fixed by the low limb, so a row of the transform table is
fixed by its four inputs. The harness tries the other remainder in every
butterfly, with the flag set either way, and each one is now caught by a
lookup of a value outside the table (`only_the_bus_objects` in the lines
of kind `other_remainder_...`). The reviewer should check this reasoning in
`eval_ntt` in `airs.rs`, not take it from here; 6.4 puts the same gadget to
the solver.

How to read the other numbers. `unused_rows_tried` counts changes in rows
after the last signature of a table. Those rows are unused by design ("rows
past the last signature are unused and unconstrained" in `airs.rs`), so a
change there need not be caught. What must hold instead is that such a row
cannot reach a bus, because then it could feed values to the rows that do
count: that is `unused_reaching_a_bus=0`. These changes are not counted in
the coverage figure.

The test cross-checks itself: the row-level evaluator it uses for speed is
compared with the proof library's own `check_all_constraints` on a sample of
changes and on every change that was not caught.

Two smaller tests belong to this step:

    (cd contrib/signature-aggregation && cargo test --release --test soundness_kit every_public_coefficient_matters -- --exact --nocapture)

Changes every coefficient of every public column (the key matrix, the
challenge times `t1`, the commitment) and checks that a constraint fails.
Expected: `KIT-RESULT public_coefficients tried=87552 caught=87552 missed=0`.

    (cd contrib/signature-aggregation && cargo test --release --test soundness_kit bus_addresses_are_fixed_and_used_once -- --exact --nocapture)

Checks that every address on the transform bus is written exactly once and
read exactly once, and that no address or count depends on a column the
prover fills. Expected: two lines with
`each_written_once_and_read_once=yes`.

### 6.2 Invalid signatures

    (cd contrib/signature-aggregation && QSAGG_KIT_OUT="$PWD/../../soundness-results/signatures" cargo test --release --test soundness_kit invalid_signatures_differential -- --exact --nocapture)

What it does. About 330 cases per run (quick): valid signatures; one-bit
changes of signature, key and message; `z` plus one, sign changed, random,
zero; hint bits; hint encodings that strict decoding must refuse; another
key's signature; key, message and signature exchanged; empty, zero, all-ones
and wrong-length messages, keys and signatures; ML-DSA-65 material offered
as ML-DSA-87 and the reverse; and signatures on the exact bounds (see "weak
keys" below). For each case it asks three judges:

1. the reference verifier in `src/mldsa.rs`;
2. the constraints: a table is filled from the signature as the prover
   would (`trace::generate`, which fills in a best attempt even for a bad
   signature) and checked against every constraint and bus, both for the
   commitment that signature leads to and for an honest commitment;
3. the node's own ML-DSA code, in the next command.

Expected last line (quick):

    KIT-RESULT signatures cases=328 valid_and_accepted=112 invalid_and_refused=197 accepted_because_a_valid_signature_with_that_commitment_exists=19 disagreements=0 exported_for_the_node_code=347

Pass criterion: `disagreements=0`.

About `accepted_because_a_valid_signature_with_that_commitment_exists`: the
proof does not contain the signature's challenge seed `c_tilde`. Its
statement is "a signature with this commitment exists that FIPS 204
accepts". So a case whose only fault is a wrong `c_tilde` is accepted by the
constraints, correctly: the test then completes the signature with the right
seed and checks that the reference verifier and the node's code both accept
the completed signature. If they did not, the line would say `SOUNDNESS` and
the test would fail.

Weak keys. A public key whose `t1` part is all zero makes the challenge drop
out of the verification equation, so anyone can make valid signatures for
it, with any `z` and hint. The kit uses such keys to build valid signatures
that sit exactly on the bounds (`z` at plus or minus the limit, exactly
omega hints) and invalid ones one step outside, without a secret key. The
same happens to a lesser degree with an all-ones key. Such keys protect
nothing, with or without the proof; this is a property of ML-DSA, not of
the proof.

The node's own code as judge:

    cc -O2 -I src/pq -I src contrib/soundness/mldsa_ref.c src/pq/ml-dsa-65/[a-z]*.c src/pq/ml-dsa-87/[a-z]*.c src/pq/fips202.c -o soundness-results/mldsa_ref

    soundness-results/mldsa_ref verify soundness-results/signatures/sig_cases.bin > soundness-results/signatures/node_verdicts.txt

    paste -d' ' soundness-results/signatures/sig_verdicts.txt soundness-results/signatures/node_verdicts.txt | awk '$2 != $NF' | wc -l

Expected: `0` (no case where the two disagree). `run-all.sh` does the same
comparison in its `node-code` row.

Real proofs:

    (cd contrib/signature-aggregation && cargo test --release --test soundness_kit honest_prover_cannot_prove_a_bad_signature -- --exact --nocapture)

Proves batches of two signatures in which one is bad (each kind above that
can be laid out as a table), with the commitment the bad signature leads to
and with the honest commitment, and checks the proof. It also proves the
matching valid batches (a signature exactly on a bound) to show that the
refusal is the bound and nothing else. Expected:
`KIT-RESULT prover cases=31 forged_accepted=0 valid_refused=0`.
Pass criterion: `forged_accepted=0`.

### 6.3 Binding of public inputs, and the transcript

    (cd contrib/signature-aggregation && cargo test --release --test soundness_kit public_inputs_and_proof_parts_are_bound -- --exact --nocapture)

Makes one valid proof for two claims (one of each parameter set) and then
checks that it is refused after each of these changes, one at a time:

- each public input of each claim: bytes of the commitment (the short form
  that stands in for the signature), every byte of the message (the
  signature hash), bytes across the key, another key, other message lengths;
- the list of claims: one fewer, one more, repeated, replaced, reordered;
- the claims digest and the public columns separately (see below);
- the settings byte: every other value; and the same proof checked with one
  query fewer or more, other proof of work, blowup or folding;
- every part of the proof: each commitment (tables, bus columns, quotient,
  each folding round), table sizes, bus totals (also two changed so their
  sum stays the same), opened values of every kind, each proof-of-work
  witness, the final polynomial, the query openings.

Expected (quick):

    KIT binding group="each public input of each claim" cases=298
    KIT binding group="the list of claims: count, order, repeats" cases=13
    KIT binding group="public columns and transcript digest, separately" cases=16
    KIT binding group="settings and version" cases=267
    KIT binding group="every part of the proof" cases=66
    KIT-RESULT binding cases=660 refused=660 accepted=0

Pass criterion: `accepted=0`.

What the proof's public inputs are, and what they are not. The proof
library sees a list of claims: parameter set, public key, message, and
commitment `w1`. Those are its only public inputs. The block hash, the
list of inputs a proof covers and the proof commitment in the coinbase are
not inputs of the proof; they are tied to it by the node:

| In the block | How it is tied to the proof | Tested by |
|---|---|---|
| Which inputs are covered | Each short form found while running the scripts becomes one claim; the proof is checked against exactly that list, in order. | this test (list of claims); `sigagg_block_tests`; `feature_sigagg_proved_block.py` |
| Transaction and input a signature belongs to | The message of a claim is the signature hash, which commits to the transaction and the input. | this test (message bytes) |
| Short form of each signature | It is the claim's commitment, plus a key tag and hash type that select key and message. | this test (commitment bytes, key bytes); `feature_sigagg_block.py` |
| The proof itself | SHA256 of the proof is in a coinbase output, so the proof is under the block's Merkle root and hash. | `sigagg_block_tests`, `feature_sigagg_proved_block.py` |
| Settings / version | First byte of the proof picks one of two fixed settings. | this test (settings byte) |

So "change the block hash" has no direct test at the proof level: a proof
does not name its block. What stops a proof being reused in another block is
that the claims of another block differ. A block with the very same claims
(the same transactions) may carry the same proof, which is harmless.
`run-all.sh` runs the node's block-level tests in its `node-tests` row when
the node is built.

"The digest and the public columns separately": the claims reach the check
in two ways. The verifier rebuilds the public columns (key matrix, challenge
times `t1`, commitment) from the claims, and a digest of the claims is hashed
into the transcript. The test changes each alone, and each alone must be
refused, so that neither is the only thing holding.

The transcript order, as a check of the code:

    python3 contrib/soundness/transcript_check.py

It finds the Plonky3 source that is actually built, and checks that the
verifier hashes the table sizes, the commitment to the tables, the public
values and the commitment to the fixed columns before drawing the bus
challenges; the bus columns' commitment and totals before the constraint
challenge; the quotient commitment before the evaluation point; and that
the proof library puts the digest of every claim in as public values.
Expected last line: `Transcript order: 30 of 30 checks: PASS`.

This is a text check of pinned versions (Plonky3 0.8.0, checksums from
`Cargo.lock`). It shows the code still has the order that was read; the
order itself is written out in `p3-batch-stark`'s `src/transcript.rs`,
which is the file to read for question 6 of the review pack.

### 6.4 SMT checks with Z3

    python3 contrib/soundness/z3_gadgets.py

Each gadget of `airs.rs` is written out as constraints over the field, and
Z3 is asked for a counterexample. Expected answer for every such question:
UNSAT ("there is none"). Next to these are existence checks, where the
expected answer is SAT: that each gadget can be satisfied at all and at its
edge values, so that an UNSAT elsewhere is not the empty answer of a model
that nothing satisfies. Every line of the output states what was expected.
Runs in a few seconds. Expected last line:
`Z3 gadget checks: 93 of 93 as expected: PASS`.

| Gadget | Questions put to the solver |
|---|---|
| `z` range (both parameter sets) | A witness with `z` beyond the bound? Two witnesses for one value? Is the value sent to the transform in range? |
| Decomposition of `w` | Do `r1`, `r0` and the sign bit always equal FIPS 204 `Decompose`? Two witnesses for one residue modulo 8,380,417? |
| UseHint | Is the public nibble always FIPS 204 `UseHint(h, r)`? |
| Hint count | Can more than omega hints pass? Does the running count equal a signature's own hints, and stop at its last row? |
| Transform product | Can `twiddle * x = q * Q + t` hold in the field without holding over the integers (wrap-around)? Is `t` fixed modulo Q? Is `t` below Q? Is `t` unique as an integer, and with it the limbs, the quotient and the zero flag? Does every remainder below Q have exactly one value of the flag that passes, and does none from Q upwards? |
| Transform group | Do values stay non-negative and below 2^28 through all four double layers? |
| Pointwise product | Wrap-around? Is the sum a multiple of Q? Is the quotient unique and does it fit? |
| Controls | Six gadgets weakened on purpose, two of them the comparison with Q with one lookup left out. Here the solver must answer SAT: this shows the checks are able to fail. |

The question "one product, one remainder as an integer" was the one
question expected to be SAT while the remainder `t` was only checked to be
below 2^24. With `t < Q` in the constraints it is expected to be UNSAT like
the others, and it is: the solver finds no second remainder, and no second
set of limbs, quotient and flag, for one product. The two-witness
questions state the product equation over the integers and not in the
field; the question before them ("no wrap-around") is what allows that for
these inputs.

The comparison with Q looks up expressions, not cells. The model takes the
value of such an expression as a field element (the expression minus a
multiple of p) to lie in the table, so a negative value, which is a huge
field element, is out of the table in the model as it is in the proof.

Assumptions of the model (also at the top of the script): a cell sent to a
range table is in range (this relies on the lookup argument); `x(x-1)=0`
means 0 or 1 because the field is a prime field (the script checks that the
modulus is prime); a product of a public and a witness value is replaced by
any integer in the range the product can take.

Not modelled, and why:

- The lookup and bus argument, FRI and the transcript. They are the proof
  system's, and their soundness is a probability statement that an SMT
  solver does not express. Tested from outside in 6.1, 6.3 and 6.6.
- That the transform table's wiring and twiddles compute the FIPS 204
  transform. That is 1,024 butterflies per transform; it is covered by the
  bus address test in 6.1 and by honest tables agreeing with the reference
  transform in 6.0 and 6.2.
- Hash rounds: there are none. The proof contains no hash function; all
  hashing (key expansion, message digest, challenge) is done by the node
  outside the proof.

The script records a hash of `airs.rs`. If the constraints change it fails
with "airs.rs is the version this model was written against: False": the
model must then be read against the new constraints before it means
anything.

### 6.5 Mutation testing of the code (hours)

A sample first, 15 to 30 minutes:

    contrib/soundness/mutants.sh --shard 0/45

Everything (about 720 mutants, about 20 hours on 2 cores):

    contrib/soundness/mutants.sh

On a larger machine, four at a time:

    contrib/soundness/mutants.sh --jobs 4

cargo-mutants changes the source of the constraints (`airs.rs`), the
checker and settings (`lib.rs`, `ffi.rs`) and the arithmetic the checker
uses (`mldsa.rs`) in one small way at a time, and runs the existing suite
and the kit's tests. Expected last lines:

    mutants: caught N, missed 0 (not explained: 0), timed out 0, did not build M
    Mutation testing: PASS

Pass criterion: no mutant timed out, and every missed mutant ("survivor") is
explained. To explain one, read it (`soundness-results/mutants.out/diff/`
has the exact change), decide whether the changed code still does the same
thing (an "equivalent mutant") or whether a test is missing, and either add
the test or add a line with the reason to
`contrib/soundness/mutants-accepted.txt`. A survivor in `airs.rs` that is
not equivalent is a constraint that no test defends: report it.

### 6.6 Fuzzing

Three minutes per target, to see that it works:

    contrib/soundness/fuzz.sh 180

The long run, 8 hours per target (24 hours in all):

    contrib/soundness/fuzz.sh 28800

With several processes per target on a larger machine:

    FUZZ_JOBS=4 contrib/soundness/fuzz.sh 28800

Targets (`contrib/signature-aggregation/fuzz/fuzz_targets/`):

- `verify_arbitrary`: the checker on arbitrary bytes, for one fixed honest
  statement. Starts from the honest proofs.
- `verify_mutated`: the fuzzer's input is a list of edits (bit flips, byte
  and word changes, blocks exchanged or copied, cuts, insertions) applied to
  an honest proof. Almost every result still decodes, so this gets behind
  the decoder.
- `decode`: the proof decoder, the claim parser and the prover's input
  parser.

Every input is checked as a proof for two statements: the true one the
honest proof was made for, and a false one of the same shape (the same key
with one bit of the message, or of the commitment, changed). A target fails
if:

- the checker panics, or the address sanitizer reports a memory error;
- anything is accepted for the false statement
  (`FORGERY: A PROOF WAS ACCEPTED FOR A FALSE STATEMENT`);
- anything other than the honest proof is accepted for the true statement
  (`ACCEPTED A PROOF THAT IS NOT THE HONEST ONE`). That is not a forgery,
  since the statement is true, but it means some part of a proof is not
  checked.

The targets call the checker without the catch-all that the node's entry
point has, so a panic is reported instead of being turned into a refusal.

The prover is not always deterministic: proving the same signatures twice
can give two different valid proofs. So the script makes the honest proofs once and keeps
them in `fuzz/fixture/`, next to the corpus that grew from them. If you
delete `fuzz/fixture/`, the script makes new proofs and moves the old corpus
aside, because the old corpus holds valid proofs that are no longer "the
honest one" and would be reported under the third rule above.

Seeds are in `contrib/signature-aggregation/fuzz/seeds/`; the script adds
the full honest proofs, which it makes first. Expected output ends with:

    target            executions  seconds  crashes  result
    verify_arbitrary  ...         28800    0        PASS
    verify_mutated    ...         28800    0        PASS
    decode            ...         28800    0        PASS

Pass criterion: `PASS` for every target after 24 hours in total, zero in
the `crashes` column. A finding is kept in
`contrib/signature-aggregation/fuzz/artifacts/<target>/` and can be replayed
with (replace the target and file name):

    (cd contrib/signature-aggregation && cargo +nightly fuzz run verify_mutated fuzz/artifacts/verify_mutated/crash-...)

### 6.7 Security level of the settings

    python3 contrib/soundness/security_params.py --library

Reads the two settings the network accepts from `src/ffi.rs` (blowup,
queries, proof of work, folding), the field and extension and the hash from
`src/lib.rs`, and computes the level in bits four ways (the formulas and
their sources are at the top of the script):

1. conjectured, ethSTARK (eprint 2021/582);
2. proven, unique-decoding radius;
3a. proven, list decoding up to the Johnson bound, with the 2020 proximity
   gap bound (eprint 2020/654);
3b. the same with the newer bound that Plonky3's own calculator uses.

It also runs that calculator (`cargo run --release --bin security`) and
reads its lines for the network's settings. The documents claim 128 bits
"by the library's proven estimate"; PASS means formulas 1 and 3b and the
calculator all reach 128 for both settings. Expected last line:
`Security settings against the claim: PASS`.

Read the notes it prints; they matter more than the PASS:

- With formula 2 (no list decoding) the proven level is about 78 bits for
  setting 0 and 97 bits for setting 1.
- With formula 3a (the 2020 bound) it is about 116 to 120 bits for setting 0
  and 118 to 123 bits for setting 1, depending on the block size. So the
  claim of 128 proven bits rests on the newer bound, which is recent. The
  specialist should say whether that bound may be relied on.
- Setting 0 (compact) has a margin of only 0.3 to 0.4 bits over 128 even
  with the newer bound: one query fewer would fall short.
- 128 bits is exactly the collision limit of the 256-bit hash, so there is
  no margin there either, and against a quantum computer a 256-bit hash
  gives about 85 bits against collisions.
- ML-DSA-65 and ML-DSA-87 aim at NIST categories 3 and 5. A signature
  replaced by this proof is only as strong as the proof.
- The conjectured figures (241 and 256 bits before the hash limit) are not
  security levels: the conjecture behind them does not hold in its strongest
  form.
- All of this is about the proof system given correct constraints. It says
  nothing about mistakes in the constraints.

### 6.8 Miri

    contrib/soundness/miri.sh

Runs `tests/ffi_miri.rs` under Miri: the C interface (`src/ffi.rs`) is the
only `unsafe` code in the library, and these tests call each exported
function with null, empty, malformed and valid arguments and release what
is handed out. The proving tests are not run under Miri: one proof would
take days. Expected: `test result: ok. 2 passed` and `Miri: PASS`, after
several minutes.

The same tests run natively with:

    (cd contrib/signature-aggregation && cargo test --release --test ffi_miri)

## 7. The full run

**Ubuntu terminal**, from the repository root. Leave it running; it takes
between one and two days.

    contrib/soundness/run-all.sh full

To keep it running after the terminal is closed, and keep its output:

    nohup contrib/soundness/run-all.sh full > soundness-full.log 2>&1 &

and look at it with:

    tail -n 40 soundness-full.log

Full mode differs from quick mode in this:

- mutation harness: three more batch sizes, all 22 edge values in every
  cell, every row of tables up to 4,096 rows;
- signatures: all 32 test vectors, 64 fresh signatures made by the node's
  code, seven times as many random cases;
- binding: every byte of every commitment, more of the key, twelve changes
  per part of the proof;
- fuzzing: 8 hours per target (`FUZZ_SECONDS` changes that);
- one full block's proof, if 8 GB of memory are free;
- cargo-mutants on everything (`MUTANTS_ARGS="--jobs 4"` to go faster).

## 8. Pass criteria, and what a failure means

| Check | Pass | A failure means |
|---|---|---|
| Mutation harness | 100% of changes in used rows caught; no column that nothing reads; no unused row reaching a bus | A cell the prover can set freely. Possibly a way to forge. Report the `KIT-MISSED` lines. |
| Public coefficients | all caught | A public value the constraints ignore: the statement proved is weaker than the claim. |
| Bus addresses | each written once, read once, fixed | Values could be routed between rows or signatures. |
| Invalid signatures | 0 disagreements, with the reference and with the node's code | A line with `SOUNDNESS`: the constraints accept something no valid signature matches. Any other disagreement: the three judges differ on what is valid, which must be understood before anything else. |
| Real proofs | 0 forged accepted | A bad signature was proved. A forgery. |
| Binding | 0 accepted | A proof can be moved to other claims, or part of it is not checked. |
| Transcript order | all checks | The code no longer has the order that was reviewed (or Plonky3 was upgraded): read it again. |
| Z3 | every answer as expected (UNSAT for the questions, SAT for the existence checks and the controls) | The solver prints a counterexample: concrete cell values that satisfy the gadget and break the property. |
| cargo-mutants | no timeouts; every survivor explained | A place where the code can be wrong without a test failing. |
| Fuzzing | 24 hours in total with no crash and no acceptance | A crash: the checker can be made to panic or misuse memory by a block. `FORGERY`: a proof was accepted for a false statement. `ACCEPTED A PROOF THAT IS NOT THE HONEST ONE`: part of a proof is not checked (first make sure the corpus does not hold a proof from an earlier `fuzz/fixture/`). |
| Security level | formulas 1 and 3b and the calculator reach the claim | The settings do not give the level the documents state. |
| Miri | no undefined behaviour | A memory-safety bug in the C interface. |

When something fails:

1. Do not change the code to make it pass.
2. Keep `soundness-results/` as it is. For the Rust tests, the log of the
   row (for example `soundness-results/mutation.log`) has the `KIT-MISSED`
   lines; for fuzzing, keep the file in `fuzz/artifacts/`.
3. Run that one check again on its own (section 6) to see that it repeats.
   The tests use fixed random seeds, so they do.
4. Decide which it is: a hole in the constraints or the checker, or a
   mistake in the kit. The kit checks itself in a few places (the row
   evaluator against the library's checker; changes that are built to keep
   a row's rule are asserted to keep it; the Z3 controls). If the kit is
   wrong, say so in the report; do not silently fix it either.
5. Report it (section 10) before discussing it in public. A way to forge a
   proof is a consensus vulnerability.

## 9. Things the kit found out that are not failures

These came out of building and running the kit. None is a soundness hole as
far as these checks can tell; each is something the specialist review should
look at.

1. **The table was not unique. Fixed in commit `7831047`.** The remainder
   of each modular product in the transform table was fixed only modulo Q,
   and the mutation harness showed a concrete second table for the same
   claims that satisfied everything. The constraints now require the
   remainder to be below Q (6.1), the harness expects no such table and
   finds none, and the solver proves the remainder, the quotient and the
   new flag unique for one product (6.4). What it cost: 16 more columns in
   the transform table (80 to 96), proofs 3 to 6% larger, about 12% more
   prover memory, 5 to 30% more proving time on the 2-core reference
   machine (the larger figure on small batches, where timings there vary
   most), checking time unchanged. Still for the specialist: that this
   gadget is right, and that nothing else leaves the witness free (item 2
   is one such place, by design).
2. **Unused rows are free.** Rows after the last signature of a table can
   hold almost anything. The harness shows they cannot reach a bus (their
   counts are fixed to zero by fixed columns). The specialist should confirm
   that reasoning in `airs.rs` rather than rely on the sampled test.
3. **The challenge seed is not in the proof.** By design the proof shows
   that a valid signature with the given commitment exists, not that a
   particular byte string is one. See 6.2.
4. **128 proven bits rest on a recent bound.** See the notes in 6.7: with
   the 2020 bound alone the proven level is about 116 to 123 bits depending
   on the setting and block size, and the compact setting has less than
   half a bit of margin over 128 even with the newer bound.
5. **The proof is weaker than the signatures it replaces.** ML-DSA-65 and
   ML-DSA-87 aim at NIST categories 3 and 5. A signature replaced by the
   proof is as strong as the proof: 128 bits, limited by collisions of a
   256-bit hash, and less against a quantum computer (about 85 bits for
   collisions). For a coin whose purpose is to be quantum-resistant, this
   is a design decision the owner should take knowingly.
6. **Weak public keys exist in ML-DSA** (6.2). Not a matter for the proof.
7. **A panic in the checker is a refusal, not a crash**, because the entry
   point catches it. The fuzz targets bypass that on purpose. No panic was
   found in the reference run.
8. **The prover is not always deterministic.** With the compact setting the
   same signature gave two different valid proofs in three runs here (the
   low-memory setting gave the same proof each time); the likely cause is
   the search for a proof-of-work value on several threads. That is no
   soundness matter, but two honest provers need not produce the same
   block bytes, and tests must not compare proofs byte for byte.

## 10. Reporting results

Send, to the address in [`SECURITY.md`](../../SECURITY.md) (not a public
issue if anything failed):

1. The commit hash (step 4.12) and whether the tree had local changes.
2. `soundness-results/summary.txt` from the quick run and from the full
   run.
3. The whole `soundness-results/` directory as an archive, made in the
   **Ubuntu terminal** with:

       tar czf soundness-results.tar.gz soundness-results

4. For each FAIL: which row, whether it repeats, and your reading of it
   (hole, or mistake in the kit).
5. For each cargo-mutants survivor: equivalent (with the reason) or a
   missing test.
6. How long the fuzzers ran and their `summary.txt`.
7. Anything you saw in the code while doing this that the kit does not
   cover. The kit is no substitute for that.

## 11. Reference run

Run of `contrib/soundness/run-all.sh quick` with `FUZZ_SECONDS=180`, at
commit `afcfe8f41a21adf36be2569a06385291706a077c` (branch
`research/signature-aggregation`), on 26 December 2026: 2 cores, 7.8 GB of
memory, Linux x86_64, Rust 1.97.0, z3 5.5.0, cargo-fuzz and cargo-mutants
installed, no nightly toolchain. The table in section 5 is this run's
output, unchanged. Result: 15 passed, 0 failed, 2 skipped, in 12 minutes.
This is the run after the remainders of the transform products were forced
below Q (commit `7831047`); the run before it, at commit `c5b0512`, is the
one that reported 94 second witnesses.

What the numbers were:

| Check | Result |
|---|---|
| Existing suite | 9 of 9 tests pass. |
| Mutation harness | 2,839,126 changes in used rows, all noticed (100%). No second table for the same claims (94 before the fix, 6.1). No column that nothing reads. 377,962 changes in unused rows: none reaches a bus. |
| Public coefficients | 87,552 changes, all noticed. |
| Bus addresses | 33,280 and 80,640 addresses, each written once and read once; 390 address and count expressions, none reads a witness column. |
| Invalid signatures | 328 cases: 112 valid and accepted, 197 invalid and refused, 19 accepted because a valid signature with that commitment exists (each completed and confirmed valid). 0 disagreements. |
| Node's own ML-DSA code | 347 signatures judged; 0 disagreements with the proof library's reference. |
| Real proofs | 31 batches: 0 forged accepted, 0 valid refused. |
| Binding | 660 changed claims, claim lists, settings and proof parts: all refused. |
| Transcript order | 30 of 30 checks. |
| Z3 | 93 of 93 answers as expected: 48 questions answered UNSAT as required, among them that a product has one remainder as an integer; 29 existence checks answered SAT (that a gadget can be satisfied at all and at its edge values); 10 arithmetic facts; 6 controls found broken as they must be. |
| Security level | PASS against the claimed 128 bits, with the notes in 6.7. |
| C interface tests | 2 of 2 pass natively. |
| Node tests | `test_sigagg` and `sigagg_block_tests` pass (node binaries built from this commit's sources). |
| Fuzzing, 180 s per target | `verify_arbitrary` 28,727 runs, `verify_mutated` 7,296, `decode` 2,734,651. No crash, nothing accepted for the false statement, nothing but the honest proof accepted for the true one. |

Not run, or only in part:

- **Miri: not run.** The nightly toolchain could not be downloaded on the
  reference machine. `contrib/soundness/miri.sh` is untested for that
  reason; the tests it runs pass natively.
- **cargo-mutants: a sample only.** `mutants.sh --shard 0/45` (17 mutants:
  8 caught, 9 did not build, 0 missed, 0 timed out) and the first 31
  mutants of a shard of `src/airs.rs` (31 caught, 0 missed, 0 timed out)
  before it was stopped for time. 39 mutants caught in all, none missed.
  About 670 mutants are untested; `mutants-accepted.txt` is empty. This
  sample was taken at commit `c5b0512`, before the remainder comparison
  was added to `airs.rs` and `trace.rs`. At commit `afcfe8f` the first
  shard was run again (the same 17 mutants: 8 caught, 9 did not build, 0
  missed) and so were the 30 mutants of the new lines alone
  (`mutants.sh --file src/airs.rs --file src/trace.rs --re
  'airs.rs:48[01]:|trace.rs:(169|17[0-2]):'`): 26 caught, 4 did not build,
  0 missed, 0 timed out. The rest of the two files has not been through
  cargo-mutants since the change.
- **Fuzzing: minutes, not the 24 hours of the pass criterion.** Fuzzing ran
  with the stable compiler and `RUSTC_BOOTSTRAP=1` in place of nightly.
- **Full mode: not run** (larger batches, every edge value, every byte of
  the commitments, a full block's proof, which needs more memory than the
  reference machine had free).

Two things happened while the kit was being built that a reviewer should
know, because they show where the kit itself was wrong and was corrected:

1. The first version of the mutation harness counted a change of a
   range-checked cell as noticed whenever the range table's counts no
   longer matched. Those counts are chosen by the prover, so that was not a
   check. With the rule corrected (6.1), one family of changes went
   unnoticed: the second witness described in 6.1. It was examined and is
   not a way to prove a false statement. It has since been removed by a
   change to the constraints (section 9, item 1).
2. The first version of the fuzz targets accepted only "the honest proof".
   The prover can give a different valid proof on another run, and a corpus
   kept from an earlier run then made a target fail on a valid proof. The
   targets now also check every input against a false statement (6.6).

One control was done by hand and is not part of the scripts: with the second
equation of the `z` range check removed from `airs.rs`, the mutation harness
reported 137 unnoticed changes, the signature test reported signatures with
`z` above the bound as accepted (`SOUNDNESS` lines), and a forged proof
verified. The kit can fail. `airs.rs` was restored and is unchanged by any
commit of the kit.

A second control by hand, for the remainder comparison: with the lookup of
`2045 + z - t_hi` taken out of `airs.rs` and its count out of `trace.rs`,
the mutation harness reports `second_witness_same_statement=94` again and
fails. Both files were restored.

To compare your own quick run with this one: the counts in the rows
`mutation` to `z3` are fixed by seeds and should be identical on the same
commit. The fuzzing counts depend on the machine.

## 12. Complete runs on GitHub's runners

The long runs of the "What must pass before launch" list can be run on
GitHub's own machines (4 cores, 16 GB) with the workflow
`.github/workflows/soundness-long.yml`: Actions, "Soundness kit, long runs",
"Run workflow", on the branch to test. It runs `run-all.sh full` with the
proof of a full block, `fuzz.sh` for 8 hours per target (as two runs of 4
hours on two machines that start from the same honest proofs), and
`mutants.sh` on everything in 8 shards, and writes one summary
(`contrib/soundness/ci-summary.py`). The kit's scripts are run as they are.
Every job keeps its logs and results as artifacts for 90 days. These runs
were started by the developers; they do not stand in for the reviewer's
own.

**First complete run**, 29 December 2026, run
[52413710078](https://github.com/Veylorahlab/QQUID/actions/runs/52413710078)
at commit `4f9cf46`:

| Part | Result |
|---|---|
| `run-all.sh full` (fuzz and mutants rows left to the other jobs) | PASS: 16 rows passed, none failed, none skipped but those two. Mutation harness `tried=88695837 caught=88695837 missed=0 second_witness_same_statement=0`; signatures `cases=1004 disagreements=0`; forging `cases=55 forged_accepted=0`; binding `cases=3086 accepted=0`; Z3 93 of 93; Miri PASS; node tests PASS. |
| Full block, 700 ML-DSA-65 signatures, default setting | `verify: Ok`. Peak memory (VmHWM) 7,570,812 kB, which is 7.22 GiB. Setup 2.0 s, proving 40.4 s, checking 83 ms. |
| Fuzzing, 8 hours per target | PASS, no crash, nothing accepted that must not be. `verify_arbitrary` 4,393,668 executions, `verify_mutated` 1,147,685, `decode` 220,964,341. |
| cargo-mutants, all 742 mutants | **FAIL**: caught 643, missed 25, timed out 4, did not build 70. |

**What the 25 missed mutants and the 4 timeouts were.** None of them is a
missing constraint, and no line of `airs.rs`, `lib.rs`, `ffi.rs`,
`mldsa.rs` or `trace.rs` was changed because of them.

Fourteen showed a gap in the tests. Tests were added to
`tests/soundness.rs` (commit `0c84305`), and each of the fourteen is now
caught:

| Mutant | What the tests did not notice | Test added |
|---|---|---|
| `mldsa.rs:46` `z_bound`: `- 1` to `+ 1` and to `/ 1` | The bound on the size of `z` could be one or two too large. The constraints, the reference verifier and the tests all take the bound from this one function, so they moved together. The comparison with the node's own ML-DSA code (the `node-code` row) does notice it, but that row is not part of what cargo-mutants runs. | `z_bound_is_the_one_of_fips_204`: the numbers written out (524091 and 524167). |
| `mldsa.rs:90`, `:91` `ntt`: `% Q` to `+ Q` | The transform could return values that are not reduced. Every caller reduces again, so nothing downstream changed. | `transform_outputs_are_reduced` |
| `mldsa.rs:251` `Witness::decode`: `\|\|` to `&&` | A hint whose running count goes down, or passes omega, was not refused by the decoder in the smallest size of the kit's tests. | `hint_counts_are_decoded_strictly` |
| `mldsa.rs:284` `use_hint`: `r0 > 0` to `r0 >= 0` | UseHint with a low part of exactly zero. | `use_hint_with_a_zero_low_part` |
| `mldsa.rs:339` `verify`: either `\|\|` to `&&` | The reference verifier with one part of the witness of the wrong length. | `reference_verifier_refuses_wrong_lengths` |
| `airs.rs:146`, `:147`: `+` to `*` in the positions of the fixed columns of the transform table | The table got unused fixed columns. Prover and checker changed together, so proofs still verified; the proof format was a different one. | `table_shape_is_fixed` |
| `airs.rs:248`, `:252`: `preprocessed_next_row_columns` and `main_next_row_columns` replaced by `vec![0]`, `vec![1]` | Plonky3 only asks whether these lists are empty. Not empty means more values are opened, for tables that need none: again another proof format, not a weaker check. | `table_shape_is_fixed` |

The last two rows matter for consensus more than for soundness: two
releases that differ in the shape of a table do not accept each other's
proofs. The shape is now written out in a test.

Eleven change nothing the code computes (a constant whose value stays the
same, a reduction followed at once by another, an OR of numbers with no
bit in common, a shift count that differs by a multiple of the width).
They are listed, each with its reason and by line and column, in
`contrib/soundness/mutants-accepted.txt`. Two of them (`mldsa.rs:176:65`
and `:309:44`) are equivalent only in a release build, where a shift count
is taken modulo the width; a debug build of them panics. The reviewer
should read these eleven reasons, not take them from here.
`mutants.sh` was changed in one place for this: a key in that file may now
carry the line and column, and then stands for one mutant only.

The four timeouts were loops of the reference arithmetic that never end
(`pow_mod`, `ntt`, `sample_in_ball` with a comparison changed). They are
now reported as a failure within a minute
(`aa_reference_arithmetic_terminates`, in `tests/soundness.rs` and in
`tests/ffi_miri.rs`, which cargo runs first).

**Run after these changes**, run
[52458737774](https://github.com/Veylorahlab/QQUID/actions/runs/52458737774)
at commit `765209d`, without the fuzzing (the fuzz targets, the library
and the node are unchanged since `4f9cf46`; only tests, the kit's list
and the workflow differ):

| Part | Result |
|---|---|
| `run-all.sh full` | PASS: 16 rows passed, none failed; the existing suite is now 16 tests; the counts of the mutation harness, signatures, forging, binding and Z3 are the same as in the first run. |
| Full block, 700 signatures | `verify: Ok`, peak memory 7.21 GiB, proving 35.9 s. |
| cargo-mutants, all 742 mutants | PASS: caught 661, missed 11 (not explained: 0), timed out 0, did not build 70. |

What is still open after these runs is what no run can close: the
specialist's opinion on the constraints, and the reviewer's own runs on the
commit that is released.
