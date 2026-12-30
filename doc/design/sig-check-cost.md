# Signature check cost: measured figures

This note records what the signature check cost limit allows in one block and
how long that takes to verify. It is written for the security audit (see
`doc/quidpay-audit-scope.md`, "Signature check cost limit"). The rule itself is
described in `doc/quidpay.md` and in `src/script/interpreter.h`.

## The rule in one paragraph

Each input may spend a budget of `S + 8000`, where `S` is the size in bytes of
its scriptSig and witness. Every signature check that is actually run costs the
size of the public key (2,592 for ML-DSA-87), or a fixed larger weight for
SLH-DSA: 4,000 for the 128s set and 8,000 for the 192s and 256s sets. A check that repeats an earlier one in the same input (same signature,
key, script code and version) reuses the earlier result and costs nothing. The
budget was left unchanged after review so that ordinary multisig spends keep
working.

## How the figures were taken

- Optimised build (`-O2`), one thread, on a shared two-core virtual machine.
  The ranges below are the fastest and slowest of repeated runs on that
  machine. They are indicative, not a benchmark of real node hardware.
- Script verification in a real node runs on several threads and uses the
  signature cache for transactions already seen in the mempool. The figures
  below are single-threaded and without the cache, so they are an upper
  estimate for the same processor.
- The 8M rows were measured. The 16M rows are the 8M rows doubled and the 4M
  time is the 8M time halved: the cost is linear in block weight, and 16M is the hard ceiling that the
  adaptive block size can only reach after sustained full blocks.

## Time for one check

| Scheme | One verification |
| --- | --- |
| ML-DSA-87 | 0.26 to 0.47 ms |
| SLH-DSA-SHAKE-128s | 0.70 to 1.29 ms |

SLH-DSA-192s and -256s checks were measured on another shared machine, with
ranges as wide as this over repeated runs: 1.05 to 2.1 ms for 128s, 1.9 to 2.9 ms
for 192s and 2.3 to 4.0 ms for 256s. A steadier comparison is the number of hash
calls in one check, on average about 2,080, 3,000 and 4,400: 1.4 times as many
for 192s as for 128s, and 2.1 times as many for 256s. The weight of 8,000 is twice
that of 128s, so a hostile block of either set takes about as long as one of 128s
checks. The block figures below were not measured again for them.

## Ordinary spends: every signature different

A block filled with ordinary one-signature ML-DSA-87 inputs, each with its own
key and signature. This is what a full honest block looks like.

| Block weight | Signature checks | Verification time |
| --- | --- | --- |
| 4M (penalty-free floor) | 550 | 0.15 to 0.25 s |
| 8M (launch maximum) | 1,100 | 0.3 to 0.5 s |
| 16M (ceiling) | 2,200 | 0.6 to 1.0 s |

## Worst case allowed by the budget

Inputs built to run as many distinct checks as the budget allows for the
least block weight (scripts with many keys, where only the checks are
maximised).

| Scheme | Block weight | Signature checks | Verification time |
| --- | --- | --- | --- |
| ML-DSA-87 | 8M | 5,265 | 1.2 to 2.3 s |
| ML-DSA-87 | 16M | 10,530 | 2.4 to 4.6 s |
| SLH-DSA-SHAKE-128s | 8M | 3,872 | 2.7 to 5.0 s |
| SLH-DSA-SHAKE-128s | 16M | 7,744 | 5.4 to 10 s |

So the budget bounds a hostile block at roughly five times the checks of an
honest full block for ML-DSA-87, and at about ten times its verification time
for SLH-DSA. With a 60 second block interval the single-threaded worst case at
the 16M ceiling is at most about one sixth of the interval on the test machine.

## Where this is tested

- `src/test/sig_check_limit_tests.cpp`, case
  `distinct_signature_checks_per_block`, builds the distinct-signature inputs,
  checks the count per block weight and prints the measured time.
- The other cases in that file check that repeated checks are reused, that the
  limit fails with `SCRIPT_ERR_SIG_CHECK_LIMIT`, and that ordinary single
  signature and multisig spends fit.

Run them with:

    build/bin/test_quidpay --run_test=sig_check_limit_tests --log_level=message

## Points for the auditor

- Whether the worst-case time above is acceptable on the slowest hardware
  expected to run a node, at the 16M ceiling.
- Whether any script shape runs more distinct checks per unit of weight than
  the worst case built here.
- That result reuse cannot be made to differ between nodes.
