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
  code (`src/pq/pqhd_kdf.cpp`, `pqhd_keygen.cpp`) on the default paths
  `10087h/<coin>h/<scheme>h/0h/<change>h/<index>h`, so the phone produces the
  same `qp1…` addresses as `quidpayd` for the same seed. The app never carries
  a second implementation of key generation, signing or verification.
- **Three address choices**, as on the desktop: ML-DSA-87 (default),
  ML-DSA-65 and SLH-DSA-SHAKE-128s. All are watched and can be spent.
- **A light wallet.** The phone does not hold the chain. It asks a wallet
  server (stock ElectrumX following a `quidpayd` node) for the history of its
  own scripts and hands it signed transactions to broadcast.
- **Transactions are built and checked on the phone**: witness v1 (64-byte
  program) inputs, the `QuidpaySighashV1_512` signature hash, SIGHASH_ALL.
  Every signature is verified before the payment leaves the phone.

## Restoring on a computer

The 24 words are the BIP 39 encoding of the seed itself (no password
stretching). The same 32 bytes, as hex, are what `importpqhdseed` takes:

```
quidpay-cli -named createwallet wallet_name=restored blank=true
quidpay-cli -rpcwallet=restored importpqhdseed <64 hex characters>
quidpay-cli -rpcwallet=restored setpqhdseed <seed id printed by the line above>
quidpay-cli -rpcwallet=restored rescanblockchain
```

`app/test/core_test.dart` pins the phone's addresses to ones produced by the
desktop wallet for a known seed.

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
- No fingerprint or face unlock yet, no fee slider (the fee follows the
  node's estimate, never below 1 quidlet per vbyte), one account.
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

The `Mobile wallet` workflow builds the Android packages and checks the
iPhone build on every change under `mobile/`.

## Tests

```
cmake -G Ninja -S mobile/native/src -B /tmp/qpwallet && cmake --build /tmp/qpwallet
cd mobile/app
QPWALLET_LIB=/tmp/qpwallet/libqpwallet.so flutter test
```

`test/regtest_integration_test.dart` runs a full receive, pay, empty and
restore cycle against a real node and wallet server on a private chain; its
header says how to start them. `test/screens_preview_test.dart` renders the
screens to pictures.

After changing the source list in `native/src/CMakeLists.txt`, run
`python3 mobile/native/ios/make_forwarders.py` to update the iPhone side.
