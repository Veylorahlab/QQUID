# Review pack: wallet apps and pool on the 1.1.0 node

Four pieces of work bring the desktop wallet, the phone wallet and a mining
pool up to the newest node code (`research/signature-aggregation`, which is
`launch/one-release` plus the signature proof work). Each is on its own branch
and none is part of the main release.

| Piece | Branch | Compare with the node |
| --- | --- | --- |
| Desktop wallet | `desktop-wallet-update` | https://github.com/Veylorahlab/QQUID/compare/research/signature-aggregation...desktop-wallet-update |
| Phone wallet (Android, iPhone) | `android-update` | https://github.com/Veylorahlab/QQUID/compare/research/signature-aggregation...android-update |
| Mining pool | `pool-update` | https://github.com/Veylorahlab/QQUID/compare/research/signature-aggregation...pool-update |

Each branch is its old branch (`desktop-wallet`, `mobile-wallet`,
`mining-kit`) with the node merged in and the update on top. The old branches
are untouched.

What the node changed that the apps had to follow: a new main chain (genesis
`bf43476f…`), ML-DSA-65 as the default scheme, recovery keys on every everyday
address (1-of-2 with an SLH-DSA key), vault addresses (2-of-2), only `bech32pq`
addresses on the real networks, change always to `bech32pq`, a warning for
used addresses, 2 quidlets per virtual byte when there is no fee estimate,
SLH-DSA-192s/256s, and optional proved blocks.

**Update, 31 December 2026.** The three branches now carry the released
1.1.0 code (`main`) and differ from it only by their own work. Since the notes
below were written: the pool has a web page and a per-miner lookup and its
guide installs it at `pool.quidpay.org`; the phone wallet's whole-round test
runs in its workflow against the released node and passes; the iPhone compile
check passes and a signed-package job exists; the apps point at
`wallet.quidpay.org`; and the apps and the pool page use the Quidpay coin
artwork. The current state of the phone apps is in
[docs/apps-status.md](apps-status.md); the pool's in `contrib/pool/README.md`
on `pool-update`. Statements below that say otherwise are the earlier state.

No test below was run on the main or test network. "Private chain" means
`quidpayd -regtest`.

---

## 1. Desktop wallet (`desktop-wallet-update`)

### What changed

- The node code merged in. Two conflicts: the release workflow (kept this
  branch's macOS app step) and the release notes (desktop notes moved under
  1.1.0).
- `src/qt/receivecoinsdialog.cpp`, `editaddressdialog.cpp`, `miningpage.cpp`:
  the Receive tab, address book and Mining tab ask for a `bech32pq` address by
  name. The Receive tab's address-type list (legacy, P2SH-SegWit, bech32) is
  gone; the box is hidden.
- `src/qt/coininfopage.cpp`: the Quidpay tab said ML-DSA-87 was the default and
  listed Falcon. It now describes 1.1.0 and says the audit covered 1.0.0.
- `src/qt/forms/sendcoinsdialog.ui`: the custom-fee tooltip talks in quidlets.
- The scheme list, vault choice, used-address warning in the send window,
  fee display and the recovery-key option came with the node merge; they were
  not rewritten here.
- New: checks in `src/qt/test/wallettests.cpp` and
  `contrib/devtools/desktop_wallet_roundtrip.py`.

### Build and test

```
cmake -B build -DBUILD_GUI=ON -DBUILD_TESTS=ON -DBUILD_GUI_TESTS=ON
cmake --build build -j2 --target quidpayd quidpay-cli quidpay-qt test_quidpay-qt
QT_QPA_PLATFORM=offscreen build/bin/test_quidpay-qt
quidpayd -regtest -pqrecoverykeys=1 -pqstrongschemes=1 -pqaddressesonly=1 -rpcuser=dev -rpcpassword=devpass
QT_QPA_PLATFORM=offscreen contrib/devtools/desktop_wallet_roundtrip.py --qt build/bin/quidpay-qt
```

Results on Linux (Qt 6.4, without a screen):

- `quidpay-qt`, `quidpayd`, `quidpay-cli` and `test_quidpay-qt` build.
- `test_quidpay-qt`: all six suites pass, including the new Receive tab checks.
- The round trip passes against a `quidpayd` built from
  `research/signature-aggregation` itself: sync over the encrypted transport,
  everyday / large / vault addresses, refusal of the three old address types,
  receive, pay (1,530 vB, fee 3,060 quidlets), change to a new `bech32pq`
  address, the used-address warnings, a vault spend with both signatures
  (3,984 vB), and blocks from the built-in miner accepted by the other node.
- Functional tests `wallet_vault`, `wallet_address_reuse`,
  `wallet_scheme_choice`, `wallet_recovery_default`, `wallet_fewest_inputs`
  and `mining_internal_miner` pass with `quidpayd`; the first three, the miner
  test and `wallet_fewest_inputs` also pass with `quidpay-qt` as the node
  (`QUIDPAYD=build/bin/quidpay-qt QT_QPA_PLATFORM=offscreen`).

### Not done, known limits

- Nobody has looked at the windows. Everything ran without a screen.
- Windows and macOS packages were not built (the Release workflow does that).
- The whole unit and functional test suites were not run on this branch, only
  the tests named above.
- The Mining tab pays one remembered address, so that address is reused and
  the wallet marks it as used. "New address" makes another.
- The wallet may spend vault coins in an ordinary payment (node behaviour,
  described in `doc/quidpay.md`).

### What a reviewer should check

- On a real screen: the Receive tab without the address-type box, each entry of
  the signature list, the request window for a vault address, the warning text
  in the send confirmation, the Quidpay tab's wording.
- That hiding the address-type box rather than removing it from the form is
  acceptable.
- The wording about the audit on the Quidpay tab (see "Decisions").
- The merge itself: `git show da958ff` should show only the two conflict files
  differing from a plain merge.

---

## 2. Phone wallet: Android (`android-update`)

### What changed

- The node code merged in (no conflicts).
- `mobile/app/lib/core/keys.dart`: address kinds replace the three schemes.
  Everyday = ML-DSA-65 + SLH-DSA recovery key (1-of-2), large = ML-DSA-87 +
  recovery key, savings = SLH-DSA-128s, vault = ML-DSA-87 and SLH-DSA (2-of-2),
  on the node's key paths. The table is in `mobile/README.md`.
- `wallet.dart`: change to a fresh everyday address (counted as used as soon as
  the payment is sent), used-address and old-address-type warnings on the
  review sheet, default fee rate 2, signing for one-key, 1-of-2 and 2-of-2
  scripts, a versioned cache, addresses usable chain by chain while the slow
  keys are made.
- `tx.dart`: payment size from the size of every witness item.
- `network.dart`: new main-network genesis hash.
- Screens: Receive offers the four kinds; Quidpay tab and first screen updated.
- `mobile/native`: source list follows the renamed SLH-DSA wrapper; iPhone
  forwarders regenerated; podspec paths (see `docs/apps-status.md`).
- `mobile/server`: new genesis hash; a new practice chain gets the real
  network's wallet rules.
- New: `mobile/native/test/regtest_roundtrip.py`. App version 1.1.0.

### Build and test

```
cmake -G Ninja -S mobile/native/src -B /tmp/qpwallet && cmake --build /tmp/qpwallet
cd mobile/app && flutter pub get && flutter analyze
QPWALLET_LIB=/tmp/qpwallet/libqpwallet.so flutter test
flutter build apk --release --dart-define=QP_NET=regtest
quidpayd -regtest -pqrecoverykeys=1 -pqstrongschemes=1 -pqaddressesonly=1 -rpcuser=dev -rpcpassword=devpass -txindex=1
python3 mobile/native/test/regtest_roundtrip.py --lib /tmp/qpwallet/libqpwallet.so
```

Results:

- GitHub's `Mobile wallet` workflow, Android job, passed on this branch:
  `flutter analyze`, `flutter test` with the signing library (address vectors
  of every kind for the private chain and the main network, script shapes,
  sizes, signing with every key, screen previews), and both release packages.
- `regtest_roundtrip.py` passed against a node from
  `research/signature-aggregation`: every kind of address equals the address of
  a node wallet restored from the same seed; everyday, mixed ML-DSA-87 +
  SLH-DSA, vault and recovery-key spends accepted; size and fee exact
  (1,530 vB, 3,060 quidlets for an everyday payment); a vault spend with
  either signature missing refused.
- The pinned address vectors were also produced by `quidpayd` on the main
  network's rules (run offline) for the same seed, and match.
- `libqpwallet` builds on Linux.

### Not done, known limits

- The Flutter and Android tools could not be installed where the update was
  written, so the Dart code was only compiled and tested by the workflow.
- `test/regtest_integration_test.dart` (app engine against node and wallet
  server) was rewritten and compiles, but has not been run.
- Not installed on any phone. Packages are signed with a throwaway key.
- No SLH-DSA-192s/256s addresses; no "spend with recovery keys" switch; first
  start is slower (about 75 SLH-DSA keys); restore gap limits of 20/10/5.
  All listed in `mobile/README.md`.
- The app still pays old-style addresses when the user enters one (the node
  does too), with a warning.
- The wallet server was not run against the new node.

### What a reviewer should check

- `keyPaths`, `witnessScriptOf`, `witnessItemSizes` and the signing loop in
  `wallet.dart` against `PQHDRecoveryDescriptor` and `getnewvaultaddress` in
  the node.
- `scriptHoldsKey`: it decides whether a derived key belongs to a coin's
  script before signing.
- That change can never go anywhere but the wallet's own everyday change
  chain, and that `_handedOut` cannot make the wallet skip addresses a restore
  would miss (change gap limit 10).
- Run `regtest_integration_test.dart` once, with a wallet server.
- First start on a slow phone: is the wait acceptable, and is the Receive
  screen's "making the keys" state clear?
- The warning texts and the audit wording (see "Decisions").

---

## 3. Phone wallet: iPhone and iPad

Not built. Status and the list of what is missing:
[docs/apps-status.md](apps-status.md). In short: the first real compile check
failed on a header path, a fix is in the branch but unconfirmed, and signing,
device testing, App Store paperwork and a review are all still to do.

---

## 4. Mining pool (`pool-update`)

### What changed

The old `mining-kit` branch held the solo-mining helper scripts and the mining
guide; all of that is already in the node branch, so after the merge it adds
nothing. There was no pool software in the repository. This branch adds one:

- `contrib/pool/quidpay_pool.py`: stratum server, share checking, PPLNS
  accounting in SQLite, payments with the node wallet. Standard library only.
- `contrib/pool/pow`: `libqpaypow`, the node's yespower code behind one C
  function.
- `contrib/pool/pool.conf.example`, `quidpay.conf.example`, `systemd/`.
- `contrib/pool/test_pool.py`.
- `docs/pool/INSTALL.md`: installation on Ubuntu 26.04, one command per step.

Against the newest node: `getblocktemplate` with the `segwit` rule,
`submitblock`, `validateaddress`, `getnewaddress "" bech32pq`, `sendmany`; RPC
port 7585 (17585 test network), peer port 41410 (41420). Miners and the pool
wallet use `bech32pq` addresses only; each pool block pays a new address.
**Signature proofs are off**: blocks are submitted with their signatures,
`makeprovedblock` is never called, and `proved_blocks = true` is refused.

### Build and test

```
cmake -S contrib/pool/pow -B /tmp/qpaypow && cmake --build /tmp/qpaypow
python3 contrib/pool/test_pool.py
```

and the two whole rounds in `contrib/pool/README.md`, "Tests".

Results:

- A yespower block header taken from the node hashes below its target with
  `libqpaypow`, and the blocks the pool found with it were accepted by the
  node.
- Checks without a node pass (scripts, merkle branches, reward split, reward
  window, refused and interrupted payouts).
- Round on a private chain with real yespower: two miners over stratum, blocks
  accepted by the node, duplicate / low / stale shares refused, a new reward
  address per block, nothing credited before 101 confirmations, credits + pool
  fee = rewards exactly, one `sendmany` payment, paid amounts + network fee =
  credits, second run pays nothing.
- The same round on a private chain with the real network's address rules:
  rewards to `bech32pq` addresses with recovery keys, blocks without a
  signature proof, an old-style address refused as a user name, payment to
  miners' `bech32pq` addresses.

### Not done, known limits

- **Nothing was installed on any server.** `docs/pool/INSTALL.md` has not been
  followed end to end on a machine; its wallet commands were tried on a
  private chain, the `systemd` and firewall steps were not.
- **Not tried with a real mining program.** The test miner is part of the
  test. The job format was compared with cpuminer-opt's source by reading it.
- The private chain cannot have yespower and the post-quantum address rules at
  the same time, hence two rounds instead of one.
- New code that handles other people's coins, unreviewed. One process, no
  TLS, no web page, simple flood protection. Listed in the README.
- The helper scripts `quidpay-mine.sh` / `.ps1` keep one address per thread
  between runs, so mined coins reuse addresses; they were left as they are in
  the node branch.

### What a reviewer should check

- Coinbase construction in `Job` (height push, extranonce place, witness
  commitment and reserved value) and `merkle_branch`.
- `record_block`, `split_reward`, `settle_blocks`: can rounding or a
  reorganisation ever credit more than was mined?
- `pay_miners` / `resolve_payout`: can any failure pay twice or lose a balance?
- The share-difficulty convention (`DIFF1_TARGET`) with a real miner.
- A full run on the test network before any use with coins of value.
- The install guide, by following it on a fresh Ubuntu 26.04 machine.

---

## Decisions for the owner

1. **Audit wording in the apps.** The desktop Quidpay tab and the phone app
   said "Independently audited". They now say the audit covered the node at
   version 1.0.0 and that later changes (and the phone app) were not part of
   it, matching the node's release notes. Confirm or change the wording.
2. **Paths.** These documents are in `docs/` as asked; the rest of the
   repository uses `doc/`. Move them if one folder is preferred.
3. **Pool software.** Keep this small pool, or use an established pool
   package instead. An established one would still need Quidpay's yespower
   personalization and 64-byte `bech32pq` reward scripts added to it.
4. **Pool payments by hand or by timer.** The guide pays by hand with the
   wallet unlocked for minutes. The timer needs a wallet that is never locked.
5. **Reward address reuse** in the desktop Mining tab and the miner scripts:
   leave, or make them take a new address per block as the pool does.
6. **Phone app scope for the first release:** whether SLH-DSA-192s/256s
   addresses and the recovery-key spend switch are needed in it.
7. **Practice chain rules.** A new practice chain for the phone app now uses
   the real network's wallet rules; an existing one must be rebuilt
   (`mobile/server/README.md`).
