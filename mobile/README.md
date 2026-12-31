# Quidpay mobile wallet

A wallet for Android, iPhone and iPad. One app, one code base.

| Folder | What it is |
| --- | --- |
| `app/` | The app (Flutter). Screens, wallet logic, tests. |
| `native/` | `libqpwallet`: the node's own key and signature code from `src/pq`, behind a small C interface. |
| `server/` | The wallet server the app talks to, with its install script. |

## How it works

- **Keys stay on the phone.** The wallet seed is 32 random bytes kept in the
  platform's protected store (Android Keystore, iOS Keychain). The 24-word
  recovery phrase is that seed written as words.
- **Same keys as the desktop wallet.** Keys are derived by the node's PQHD
  code (`src/pq/pqhd_kdf.cpp`, `pqhd_keygen.cpp`) on the node's own paths
  (table below), so the phone produces the same `qp1…` addresses as `quidpayd`
  1.1.0 for the same seed. The app never carries a second implementation of
  key generation, signing or verification.
- **Four kinds of address**, as on the desktop's Receive tab. All are watched
  and can be spent. Every one is a `bech32pq` address (SHA-512 script hash);
  the app makes no address behind a 160-bit hash.

  | Kind | Script | Key paths (`<coin>` is 6868, or 1 on test networks) |
  | --- | --- | --- |
  | Everyday (default) | 1-of-2: ML-DSA-65, or its SLH-DSA recovery key | `10007h/<coin>h/10h/10h/<change>h/<i>h` and `10007h/<coin>h/12h/10h/<change>h/<i>h` |
  | Large amounts | 1-of-2: ML-DSA-87, or its SLH-DSA recovery key | `10007h/<coin>h/11h/11h/<change>h/<i>h` and `10007h/<coin>h/12h/11h/<change>h/<i>h` |
  | Long-term savings | one SLH-DSA-SHAKE-128s key | `10087h/<coin>h/12h/0h/<change>h/<i>h` |
  | Vault: both must sign | 2-of-2: ML-DSA-87 and SLH-DSA | `10007h/<coin>h/11h/0h/0h/<i>h` and `10007h/<coin>h/12h/0h/0h/<i>h` |

- **Change** always goes to a fresh everyday address of the wallet.
- **Used addresses.** The Receive screen shows a new address after each
  payment, and the review sheet warns before paying an address the wallet has
  paid before, or one of its own that was used before, in the desktop wallet's
  words. It also says so when the recipient's address is one of the older
  kinds.
- **A light wallet.** The phone does not hold the chain. It asks a wallet
  server (stock ElectrumX following a `quidpayd` node) for the history of its
  own scripts and hands it signed transactions to broadcast.
- **Transactions are built and checked on the phone**: witness v1 (64-byte
  program) inputs, the `QuidpaySighashV1_512` signature hash, SIGHASH_ALL.
  Every signature is verified before the payment leaves the phone.
- **Fees.** The size of a payment is worked out from the fixed signature
  sizes before signing, so the fee shown on the review sheet is the fee paid.
  The rate is the node's estimate, or 2 quidlets per virtual byte while the
  chain has no estimate (the desktop wallet's default), never below 1.

## Mining pool figures

The phone does not mine: neither store's rules allow it, and the app contains
no mining code. Under the Quidpay tab, "Mining pool: your figures" opens a
read-only view of the pool at `pool.quidpay.org`. It shows this wallet's
balance and its first everyday address (the one to give a miner; it does not
change), what the pool has counted for that address or any other typed in
(hash rate, shares, what is owed, payments), the pool's own figures, and how
to point a computer's miner at `stratum+tcp://pool.quidpay.org:3333`.

It reads `https://pool.quidpay.org/api/stats` and
`https://pool.quidpay.org/api/miner/<address>` and nothing else, so the pool
sees which address is asked about and the phone's network address. The
address and pool code are in `app/lib/core/pool.dart`.

## Restoring on a computer

The 24 words are the BIP 39 encoding of the seed itself (no password
stretching). The same 32 bytes, as hex, are what `importpqhdseed` takes:

```
quidpay-cli -named createwallet wallet_name=restored blank=true
quidpay-cli -rpcwallet=restored importpqhdseed <64 hex characters>
quidpay-cli -rpcwallet=restored setpqhdseed <seed id printed by the line above>
quidpay-cli -rpcwallet=restored getnewvaultaddress
quidpay-cli -rpcwallet=restored rescanblockchain
```

`getnewvaultaddress` is only needed if the phone held vault coins (the node
makes vault keys when the first one is asked for). On a private test chain the
node must run with `-pqrecoverykeys=1`, as the real networks always do.

`app/test/core_test.dart` pins the phone's addresses of every kind to ones
produced by the desktop wallet for a known seed, on the private test chain and
on the main network's rules.

## What the server can and cannot do

The wallet server never receives a key and cannot move coins. The app checks
that the server is on the right chain (genesis hash), that every transaction
it is sent hashes to the id it asked for, and that a broadcast returns the id
it computed itself. The connection is TLS with normal certificate checks.

The app does **not** verify proof of work or block inclusion itself, so a
dishonest server could hide a payment or show one that is not confirmed.
Anyone can point the app at their own server (Settings > Wallet server).
The server also sees which addresses belong to one phone. Quidpay is a
public ledger, not a privacy coin.

## Known limits

- The PIN is an app lock (stretched hash, growing delays after wrong tries).
  The seed is protected by the phone's own secure store, not by the PIN.
- No mining on the phone: app stores do not allow it. The Quidpay tab says
  how to have mined coins paid to the phone's address.
- No fingerprint or face unlock yet, no fee slider, one account.
- SLH-DSA-192s and SLH-DSA-256s addresses are not offered or watched. Coins
  sent to such addresses of the same seed by a desktop wallet do not show.
- The emergency option to spend everyday coins with their recovery key
  (`-spendwithrecoverykeys` on the desktop) is not in the app yet. Restore the
  seed on a computer to use it. `native/test/regtest_roundtrip.py` shows that
  such a spend works with the app's key library.
- Making a wallet's first addresses takes longer than before (around 75
  SLH-DSA keys; seconds on a computer, up to a minute on an older phone). The
  everyday addresses come first and the app is usable while the rest are made.
- A restore finds coins up to 20 unused everyday or large-amount addresses in
  a row, 10 for their change, and 5 for savings and vault addresses.
- The node's audit did not cover this app. It needs its own review before
  it holds real value.

## Building

Needs Flutter 3.50 or newer. Android also needs the Android SDK and NDK;
iPhone needs a Mac with Xcode.

```
cd mobile/app
flutter pub get
flutter build apk --release --dart-define=QP_NET=regtest   # practice network
flutter build apk --release                                # real network
flutter build ios --release                                # on a Mac
```

`QP_NET` picks the network the app starts on: `main`, `test` or `regtest`
(the practice network). It can be changed later in Settings.

A public release must be signed with the project's own key: set
`QP_KEYSTORE_FILE`, `QP_KEYSTORE_PASSWORD`, `QP_KEY_ALIAS` and
`QP_KEY_PASSWORD`. Without them the build is signed with a throwaway key.

In the `Mobile wallet` workflow the Android key comes from four repository
secrets: `QP_KEYSTORE_BASE64` (the keystore file, base64), `QP_KEYSTORE_PASSWORD`,
`QP_KEY_ALIAS` and `QP_KEY_PASSWORD`. The key is never put in the repository.

The `Mobile wallet` workflow builds the Android packages and checks the
iPhone build on every change under `mobile/`.

### Signed iPhone and iPad package

The workflow's last job makes a signed package for App Store Connect and
TestFlight. It runs only when asked: start the workflow by hand with
"ios_release" ticked (possible once the workflow is on the main branch), or
push a branch whose name starts with `ios-release/`. It needs:

| Secret | What it is |
| --- | --- |
| `IOS_TEAM_ID` | The Apple developer team's ID |
| `IOS_DISTRIBUTION_CERT_BASE64` | The team's "Apple Distribution" certificate with its key, exported as `.p12`, base64 |
| `IOS_DISTRIBUTION_CERT_PASSWORD` | The password of that `.p12` |
| `IOS_PROVISIONING_PROFILE_BASE64` | An "App Store Connect" provisioning profile for `org.quidpay.wallet`, base64 |

The package's version is the one in `app/pubspec.yaml`. Its build number is
the one given when the workflow is started by hand, and otherwise the
workflow's run number, so every package gets a higher number than the last
without anyone keeping count. The first App Store package, version 1.1.0, is
built from the branch `ios-release/1.1.0`.

With three more secrets the job also sends the package to App Store Connect,
where it appears under TestFlight after Apple has processed it:
`APPSTORE_API_KEY_ID`, `APPSTORE_API_ISSUER_ID` and
`APPSTORE_API_KEY_P8_BASE64` (an App Store Connect API key with the App
Manager role; the `.p8` file, base64). Without them the package is only kept
as the run's artifact.

Before that, in the Apple developer account: register the App ID
`org.quidpay.wallet` (no extra capabilities are needed), make the App Store
provisioning profile for it with the distribution certificate, and create the
app in App Store Connect. A profile made for another app does not work; the
job checks this and stops.

The job sets the team and profile on the build machine only
(`app/ios/set_release_signing.sh`); the project in the repository carries no
signing identity.

`app/ios/Runner/Info.plist` declares `ITSAppUsesNonExemptEncryption` as
`false`: the app signs payments and checks hashes with its own code and
leaves encryption to the system (TLS to the wallet server, the Keychain).
Whoever submits the app answers Apple's export question and should confirm
this. `app/ios/Runner/PrivacyInfo.xcprivacy` states that the app collects
nothing and tracks nobody.

## Look

The colours and type are those of quidpay.org (`website/public/style.css`):
see `app/lib/ui/theme.dart`. The site is dark only, and so is the app. The
app icon is the site's logo; the coin artwork on the first screen, the lock
screen, the balance card, the Quidpay tab and the launch screens is described
in [brand/README.md](brand/README.md).

## Tests

```
cmake -G Ninja -S mobile/native/src -B /tmp/qpwallet && cmake --build /tmp/qpwallet
cd mobile/app
QPWALLET_LIB=/tmp/qpwallet/libqpwallet.so flutter test
```

`test/regtest_integration_test.dart` runs a full receive, pay, empty and
restore cycle against a real node and wallet server on a private chain; its
header says how to start them. The `Mobile wallet` workflow runs it on every
change against the released 1.1.0 node and the wallet server of
`mobile/server`. `test/screens_preview_test.dart` renders the
screens to pictures.

`native/test/regtest_roundtrip.py` needs only Python, the library above and a
node. It derives every kind of address from a seed, compares them with a node
wallet restored from the same seed, and has the node accept an everyday spend,
a mixed ML-DSA-87 and SLH-DSA spend, a vault spend and a recovery-key spend
that it built and signed with the app's rules. It also checks that a vault
spend with either signature missing is refused.

```
quidpayd -regtest -pqrecoverykeys=1 -pqstrongschemes=1 -pqaddressesonly=1 -rpcuser=dev -rpcpassword=devpass -txindex=1
python3 mobile/native/test/regtest_roundtrip.py --lib /tmp/qpwallet/libqpwallet.so
```

After changing the source list in `native/src/CMakeLists.txt`, run
`python3 mobile/native/ios/make_forwarders.py` to update the iPhone side.
