# Quidpay 1.0.0: security review findings and fixes

| | |
| --- | --- |
| Project | Quidpay (QPAY), node software |
| Repository | https://github.com/Veylorahlab/QQUID |
| Release covered | tag [`v1.0.0`](https://github.com/Veylorahlab/QQUID/tree/v1.0.0), commit [`d5b751c4054788d7457bae8beecb07f7f3bdde87`](https://github.com/Veylorahlab/QQUID/commit/d5b751c4054788d7457bae8beecb07f7f3bdde87) |
| Independent auditor | Ashar Iqbal, Independent Blockchain Security Auditor |
| Record prepared by | Quidpay Developers |
| Record date | 23 December 2026 |
| Status | **DRAFT for the auditor's review. Not signed.** |

## About this document

Sections 1 to 7 are a record of facts, compiled by the developers from the
repository history: each finding that was reported during the pre-launch
review rounds, what was changed for it, and the commit that holds the change.
They contain no opinion and no verdict.

Section 8 is reserved for the auditor. The auditor's own statement, conclusion
and signature go there and nowhere else. Until section 8 is completed and
signed, this document is a developer record and is not an audit report.

Quidpay is designed to resist known quantum attacks. Nothing in this document
is a guarantee, and no finding status below means that a risk is removed
completely.

## 1. Summary

| Round | Date reported | Code reviewed | Findings | Outcome in v1.0.0 |
| --- | --- | --- | --- | --- |
| 1. First review | 9 Dec 2026 | `main` before PR 9 | 1 high, 1 medium, 4 low, 1 informational | 6 changed in [PR 9](https://github.com/Veylorahlab/QQUID/pull/9); informational item needed no change |
| 2. Re-review | 10 Dec 2026 | `main` at [`6519a28`](https://github.com/Veylorahlab/QQUID/commit/6519a2872a9111ff757e4e6fc427c0064a5489db) | 1 new medium, 1 low partly fixed | Both changed in [PR 10](https://github.com/Veylorahlab/QQUID/pull/10) |
| 3. Threat review | 10 Dec 2026 | `main` at [`99261f3`](https://github.com/Veylorahlab/QQUID/commit/99261f32076b4c82cdd4722aac4d86d765ca94be) | 3 high, 2 medium, 2 low (T1 to T7) | T1, T2, T7 changed in code; T3 to T6 are operational risks with written guidance ([PR 12](https://github.com/Veylorahlab/QQUID/pull/12)) |
| 4. Launch branch note | 22 Dec 2026 | `release/v1-launch` at `f13aa01` | 1 medium (operational), 1 low (process), 1 known and accepted | Launch time moved ([PR 20](https://github.com/Veylorahlab/QQUID/pull/20)); accepted risk documented |
| 5. Miner helper note | 22 Dec 2026 | branch `mining-kit` | 3 low | All 3 changed ([PR 21](https://github.com/Veylorahlab/QQUID/pull/21)) |
| 6. Automated scan | 23 Dec 2026 | tag `v1.0.0` | 42 raw scanner findings | Each flagged line read: 0 confirmed vulnerabilities, 3 low-risk hardening items open |

Severity labels are the ones given in each round's report.

## 2. Round 1: first review (reported 9 December 2026)

Fixed in [PR 9](https://github.com/Veylorahlab/QQUID/pull/9), merged 10 December 2026.

| # | Severity | Finding | Change | Commit |
| --- | --- | --- | --- | --- |
| 1 | High | CPU denial of service through SLH-DSA verification. One input could make every node check the same signature up to 101 times. A block of such inputs was reported to take about 47 to 76 seconds to verify, longer than the 60-second block interval. | A repeated check within one input (same signature, key, script code and signature version) reuses the first result. Each check that runs uses budget, and the budget is tied to the size of the input. Developer measurement on one core: about 83 s before, about 4 s after. | [`5dfebe7`](https://github.com/Veylorahlab/QQUID/commit/5dfebe7ad5df8e3e351fea1ce559f03f61a62b06) |
| 2 | Medium | Stealth addresses could be linked to payments. The address contained its spend key, and that key appeared on chain when a payment was spent. | Stealth addresses were removed completely. Quidpay has no privacy features and is not described as a private coin. | [`530c7c7`](https://github.com/Veylorahlab/QQUID/commit/530c7c752ca5da0f8bebdd2e458a6641da0b88bc) |
| 3 | Low | A block weight cache never reset. | The cache keeps only complete results, is cleared at 10,000 entries, and is emptied when the chainstate manager is destroyed. | [`82b2f0c`](https://github.com/Veylorahlab/QQUID/commit/82b2f0c8bf21772d1dd972cddbfd26a2de375e61) |
| 4 | Low | The adaptive block size limit was checked late in validation. | A block over its hard limit is rejected on arrival when its ancestors' weights are known, and before any input or script work when it is connected. | [`82b2f0c`](https://github.com/Veylorahlab/QQUID/commit/82b2f0c8bf21772d1dd972cddbfd26a2de375e61) |
| 5 | Low | Peers could send messages of up to 16 MB of any type. | Only block-carrying messages (`block`, `cmpctblock`, `blocktxn`, `headers`) may use the 16 MB limit. Every other message is limited to 4 MB. See round 2 for the encrypted transport. | [`9259865`](https://github.com/Veylorahlab/QQUID/commit/9259865a0d547590f16093e8529fc77761118b40) |
| 6 | Low | Upload limits assumed 10-minute blocks. | The upload reserve uses the chain's own 60-second spacing (1,440 blocks a day). | [`e3838f7`](https://github.com/Veylorahlab/QQUID/commit/e3838f71daec32892ec8400c3788214265227c95) |
| 7 | Info | Secret scan: 4 hits, all public test data from the base code. | No change needed. | none |

## 3. Round 2: re-review (reported 10 December 2026)

The re-review reported findings 1, 2, 3, 4 and 6 of round 1 as fixed, and
reported checking one attack input at 0.9 ms, down from 96 ms. It raised two
items. Both were changed in
[PR 10](https://github.com/Veylorahlab/QQUID/pull/10), merged 10 December 2026.

| # | Severity | Finding | Change | Commit |
| --- | --- | --- | --- | --- |
| 5 (rest) | Low | Over the encrypted (v2) transport a peer could still make a node hold up to 16 MB before a non-block message was refused. | For a packet above 4 MB the node reads only its length, header and message type (17 bytes) and disconnects unless it is a block-carrying type within that type's limit. An accepted packet is still fully authenticated. | [`d44f8bd`](https://github.com/Veylorahlab/QQUID/commit/d44f8bdd7e6e52cc2846ad9f20bedca4ca51800d) |
| 7 (also called N1) | Medium | The slow-block attack of finding 1 still worked with the other signature schemes. Reported cost of a bad block on one core: about 14 s with ML-DSA-87 and about 7 s with Falcon-1024. | The signature check cost limit now applies to every scheme. The budget per input is S + 8,000, where S is the scriptSig plus witness size in bytes; each check that runs costs the scheme's public key size (4,000 for SLH-DSA). | [`7c18133`](https://github.com/Veylorahlab/QQUID/commit/7c18133516298bb38da06dbc0be5537a58a0c7b9) |

Developer measurements of the worst block on one CPU core, from
`doc/quidpay.md` and `doc/design/sig-check-cost.md`:

| Scheme | Before, 8M launch limit | After, 8M launch limit | After, 16M ceiling |
| --- | --- | --- | --- |
| Falcon-512 | 4.2 s | 2.4 s | 4.6 s |
| Falcon-1024 | 8.0 s | 1.5 s | 2.9 s |
| ML-DSA-44 | 9.0 s | 2.1 s | 4.2 s |
| ML-DSA-65 | 15.0 s | 1.6 s | 3.3 s |
| ML-DSA-87 | 24.8 s | 1.7 s | 3.4 s |
| SLH-DSA | 83 s | 3.9 s | 7.7 s |

Code: `SigCheckWeight` and `CheckPQSignatureLimited` in
`src/script/interpreter.cpp`. Tests: `src/test/sig_check_limit_tests.cpp`.

## 4. Round 3: threat review (reported 10 December 2026)

Method stated in the review: known attacks on small proof-of-work chains,
checked against the code and chain parameters at `99261f3`. Changes are in
[PR 12](https://github.com/Veylorahlab/QQUID/pull/12), merged 11 December 2026
(`main` at [`047edc1`](https://github.com/Veylorahlab/QQUID/commit/047edc1199c25c6d6160fa4e5aa013a6c5fcbd7d)).

| # | Severity | Finding | Change | Status in v1.0.0 |
| --- | --- | --- | --- | --- |
| T1 | High | The inherited retarget rule overflowed its 256-bit arithmetic while difficulty was low. In simulation difficulty jumped about 2,000 to 3,500 times at the first retarget and did not fall when hashrate left. | Mainnet and testnet retarget every block from block 1, using a 17-block average with a per-block bound. The bound divides before it multiplies. Commits [`7e8b15e`](https://github.com/Veylorahlab/QQUID/commit/7e8b15e53fd8729a102d666f15aea5110226526c), [`985278d`](https://github.com/Veylorahlab/QQUID/commit/985278d0b5966e49ea68fb95f19118eeae217786), [`71cd31a`](https://github.com/Veylorahlab/QQUID/commit/71cd31a0b8c5ae6590c67223e1da16cf011cccff). | Changed in code |
| T2 | High | A 7,200-block (5-day) retarget period on a 60-second chain allowed the first miner to take the first 7,200 blocks in minutes, and allowed long stalls after a miner joined and left. | Same per-block retarget as T1. The fair launch rules added afterwards also apply: no block above genesis is valid before the launch time, the reward rises in equal steps over the first 1,440 blocks, and block 1 starts at a raised difficulty. | Changed in code. See the accepted residual risk in section 5 |
| T3 | High (inherent) | 51% attacks and deposit double-spends while total hashrate is small. | No code change can remove this. Guidance for exchanges and operators is in `doc/quidpay.md`, "Network security at launch": confirmations sized to the amount, reorg alerts, tip comparison across networks. | Operational risk, open by nature |
| T4 | Medium | Selfish mining and a higher stale-block rate, from 60-second blocks with large post-quantum signatures. | Guidance in the same section: track the stale-block rate and the share of blocks from any one miner. | Operational risk, open by nature |
| T5 | Medium | Fake chain at launch (eclipse): no seeds and minimum chain work of zero. | Fixed seed nodes are listed in the release. Minimum chain work and the assumed-valid block cannot be set before the chain exists; `doc/quidpay.md` schedules them for the first release after launch. | Partly addressed. `nMinimumChainWork` and `defaultAssumeValid` are zero in v1.0.0, and there are no DNS seeds |
| T6 | Low | Timestamp manipulation. | Per-block retargeting uses median time past, so one miner's timestamps move difficulty very little. Nodes reject blocks dated more than 2 hours ahead. Monitoring guidance added. | Mitigated by design |
| T7 | Low | Transaction ids of legacy (non-witness) spends could be changed by a miner, because scriptSig rules were relay policy only. | Push-only scriptSigs, minimal pushes and a clean stack are consensus rules from genesis on mainnet and testnet, in blocks and in the mempool. Commits [`7e8b15e`](https://github.com/Veylorahlab/QQUID/commit/7e8b15e53fd8729a102d666f15aea5110226526c), [`985278d`](https://github.com/Veylorahlab/QQUID/commit/985278d0b5966e49ea68fb95f19118eeae217786), [`71cd31a`](https://github.com/Veylorahlab/QQUID/commit/71cd31a0b8c5ae6590c67223e1da16cf011cccff). | Changed in code, with a stated limit: scripts that discard an input or accept a variable number of inputs can still be rewritten (`doc/quidpay.md`, "Limits on changing transaction ids") |

The same pull request replaced a 128-bit integer type in the block reward
penalty arithmetic that one supported compiler lacks
([`048bf86`](https://github.com/Veylorahlab/QQUID/commit/048bf861d1c099f319c737d3e0aedf9dda224e47)).

## 5. Rounds 4 and 5: launch notes (reported 22 December 2026)

### Launch branch (`release/v1-launch` at `f13aa01`)

The note states that it was a quick pass of the diff and the cited functions,
with no build and no tests run.

| # | Severity | Finding | Change | Status in v1.0.0 |
| --- | --- | --- | --- | --- |
| L1 | Medium (operational) | The launch time on the branch (22 December 2026, 17:00 UTC) had already passed, so a published binary could mine from block 1 at once. | Launch time moved to 23 December 2026, 13:00:00 UTC (`QUIDPAY_MAIN_LAUNCH_TIME = 1798030800`). Squashed into [`4244ec2`](https://github.com/Veylorahlab/QQUID/commit/4244ec258430fc8951a341667df9ed71076080b0) ([PR 20](https://github.com/Veylorahlab/QQUID/pull/20)). | Changed |
| L2 | Low (process) | A named CI run could not be read by the reviewer. | The run belonged to a different, unmerged branch. CI on `main` at the release commit completed successfully before the tag. | Closed, no code change |
| L3 | Known, accepted | Anyone holding the final binaries can prepare blocks in private before the launch time, with timestamps at or after it, and publish them at launch. | Not removed. Limited by the reward ramp over the first 1,440 blocks, the raised starting difficulty, and the 2-hour future timestamp limit. Recorded in `doc/quidpay-audit-scope.md` as an accepted residual risk. | Accepted residual risk |

The same note re-read T1 and finding 7 (N1) on the code path and described
both as fixed on the code path, without running the tests. Its secret scans
(Gitleaks, TruffleHog 3.88.0) reported no leaks in the release commits and 4
false positives in the working tree.

### Miner helper scripts (branch `mining-kit`)

All three were changed in commit `682880f`, squashed into
[`d5b751c`](https://github.com/Veylorahlab/QQUID/commit/d5b751c4054788d7457bae8beecb07f7f3bdde87)
([PR 21](https://github.com/Veylorahlab/QQUID/pull/21)).

| # | Severity | Finding | Change |
| --- | --- | --- | --- |
| M1 | Low | Stopping the Linux and macOS miner helper with Ctrl+C left its child commands running. | The helper now also stops the command each thread is running. |
| M2 | Low | The release job did not require the Intel macOS package. | The release build requires it. |
| M3 | Low | The release package check did not check for the miner helper files. | The release build fails if the miner helper is missing from a package. |

The miner helper scripts are shell and batch wrappers around the node's
existing mining commands. They add no consensus code.

## 6. Round 6: automated scan of v1.0.0 (23 December 2026)

A static analysis, secrets and infrastructure-as-code scan (CybeDefend) of the
tracked files reported 42 raw findings: 1 critical, 32 high, 9 medium. The
dependency (SCA) part of the scan did not run. The developers read every
flagged line at tag `v1.0.0`.

| Scanner finding | Count | Location | Result of reading the code |
| --- | --- | --- | --- |
| HTTP server instead of HTTPS (critical) | 1 | `website/server/explorer.js` | Not a vulnerability. The explorer listens on 127.0.0.1 only; the web server in front of it terminates TLS. |
| Double free | 11 | `src/util/fs.h`, `src/serialize.h` | False positive. Every flagged line is a C++ `= delete` declaration. |
| Use after free, double free | 12 | two key-value store test files under `src/leveldb/` | False positive. The pointer is assigned a new object before each reuse. Test files only; not part of the shipped programs. |
| Hardcoded API key | 7 | test data, a tutorial, a test vector generator | False positive. Public script hex strings and test data. |
| Workflow findings in `src/ipc/libmultiprocess/.github/` | 7 | vendored subproject | No effect. Workflows in that folder are never run by this repository. |
| Missing TLS protocol version | 2 | `website/deploy/nginx-quidpay.conf` | Hardening item, open. The file relies on the web server's default protocol versions. Not checked against the live site. |
| Workflow permissions not stated | 1 | `.github/workflows/ci.yml` | Hardening item, open. The release workflow already sets read-only permissions. |
| Action version not pinned to a commit | 1 | `.github/actions/configure-docker/action.yml` | Hardening item, open. |

## 7. Scope, limits and open items

### What v1.0.0 contains

All commits named in sections 2 to 5 are ancestors of tag `v1.0.0`.

The audit scope is `doc/quidpay-audit-scope.md` in the repository. It names
`main` at [`8a75f41`](https://github.com/Veylorahlab/QQUID/commit/8a75f41f11d8a3a141e4458fbaab1cbcaeb46bac)
as the audit commit. Between that commit and `v1.0.0`, 23 files changed. Two
are under `src/`: the mainnet launch time constant in
`src/kernel/chainparams.cpp` and its unit test. The rest are documentation,
the licence file, the website, the release workflow, one functional test
helper and the miner helper scripts.

### Not covered

- The desktop wallet with a built-in miner (branch `desktop-wallet`), the
  phone wallet (branch `mobile-wallet`) and the mining pool software and its
  patch. They were written after the review rounds, are not merged, and are
  not part of v1.0.0. Review notes on the desktop wallet and the pool software
  were received on 22 December 2026 and are handled on those branches, outside
  this record.
- The website and block explorer, except the scan results in section 6.
- Unchanged Bitcoin Core code and the GUI, as listed under "Out of scope" in
  `doc/quidpay-audit-scope.md`.
- The dependency (SCA) scan in round 6 did not run.

### Tool results on earlier code

Before the review rounds the developers ran the following on an earlier
commit (`8c10828`, before PR 12). The record does not show that they were
repeated on v1.0.0.

- NIST ACVP known-answer vectors: ML-KEM-1024 key generation 25 of 25,
  encapsulation 25 of 25, decapsulation 10 of 10; ML-DSA-87 key generation 25
  of 25, signature verification 15 of 15.
- Timing test in the style of dudect (Welch t-test): no timing difference
  found for ML-KEM-1024 decapsulation or ML-DSA-87 signing, all |t| below 2.5
  against a threshold of 4.5, on a shared cloud machine.
- Valgrind taint check (ctgrind method): no findings for ML-KEM-1024.
  ML-DSA-87 signing reported only the rejection-loop checks, which are public
  by design under FIPS 204.
- libFuzzer with address and undefined-behaviour sanitizers, 10 minutes per
  target: no crashes in 6 targets (one of them for the stealth code that was
  later removed).
- Cppcheck and Semgrep: no findings in Quidpay-specific code that needed a
  change.

### Open items at v1.0.0

1. `nMinimumChainWork` and `defaultAssumeValid` are zero and there are no DNS
   seeds (T5). Planned for the first release after launch.
2. The three hardening items in section 6.
3. In v1.0.0, `SECURITY.md` names ML-KEM-512 as the transport scheme (the
   code uses ML-KEM-1024) and gives an outdated contact email address. Both
   were corrected on `main` after the tag, in
   [`38d905b`](https://github.com/Veylorahlab/QQUID/commit/38d905b)
   ([PR 22](https://github.com/Veylorahlab/QQUID/pull/22)). No code changed.
4. `doc/quidpay.md`, "Still to do before launch", lists that
   `contrib/devtools/check_pq_vendor.py` does not yet cover the ML-KEM-1024
   and SLH-DSA sources.
5. The 51% attack, selfish mining and private pre-launch mining risks (T3, T4,
   L3) remain by nature.

## 8. Auditor's statement

*This section is for the auditor only. It is blank until completed.*

**Work I performed** (which rounds above I carried out or verified myself,
on which commits, and with which methods and tools):

> 

**Corrections to sections 1 to 7** (anything above that is inaccurate or
incomplete):

> 

**Conclusion:**

> 

**Limits of my work:**

> 

Name: Ashar Iqbal, Independent Blockchain Security Auditor

Date:

Signature or signing key:
