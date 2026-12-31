# Phone apps: status for release

The phone wallet is one Flutter code base in `mobile/` for Android, iPhone and
iPad. This note says where each stands on the released 1.1.0 node (the branch
carries the 1.1.0 release), and what is still missing before either can be
released. How the app works is in
[mobile/README.md](../mobile/README.md).

## iPhone and iPad

**Compiles on GitHub; never run on a device, never signed.**

What is there:

- The Xcode project (`mobile/app/ios`), bundle identifier
  `org.quidpay.wallet`, iOS 15.0 or later, iPhone and iPad, app icons, a
  launch screen with the Quidpay coin, and the camera permission text for
  scanning an address.
- The signing library for iOS: `mobile/native/ios` compiles the same node
  sources as Android through one small forwarding file per source
  (`make_forwarders.py`).
- The same Dart code as Android, so addresses, change, fees and warnings are
  the same on both.
- **The compile check passes.** The `Mobile wallet` workflow's iPhone job runs
  `flutter build ios --release --no-codesign` on a macOS 15 machine and
  builds `Runner.app`. The earlier `'support/cleanse.h' file not found` error
  is gone: the podspec path fix was right.
- `Info.plist` declares `ITSAppUsesNonExemptEncryption` as `false` and runs
  the app full screen (it is portrait only); `PrivacyInfo.xcprivacy` says the
  app collects nothing. The job checks that both are in the built app.
- A signed-package job (`iPhone and iPad signed package`) that imports the
  distribution certificate and provisioning profile from the `IOS_*` secrets
  and builds an `.ipa` for App Store Connect. `mobile/README.md` lists the
  secrets and how to start it.

What is missing or unproven, in the order to deal with it:

1. **The signed job has never run.** It needs the App ID `org.quidpay.wallet`
   registered in the Apple developer account, an App Store provisioning
   profile for it, and the four `IOS_*` secrets. Only the way the signing
   settings reach the app was checked (without a certificate).
2. **Never run on a device or simulator.** Keychain storage of the seed, the
   camera scanner, background and resume behaviour, the iPad layout and the
   time to make the first addresses (about 75 SLH-DSA keys) are all untested
   on iOS.
3. **App Store paperwork:** whoever submits the app must confirm the export
   answer, and supply the privacy policy and support addresses, screenshots
   and the review notes Apple asks of wallet apps. Apple requires wallet apps
   to come from a developer account enrolled as an organisation.
4. **The library is not a Swift package.** Flutter prints that plugins without
   Swift Package Manager support will stop building in a later version;
   `qpwallet_native` is a CocoaPods plugin only.
5. **Its own review.** The app holds keys. It has not been reviewed by anyone,
   and the node's audit did not cover it.
6. **A wallet server on the main network** at `wallet.quidpay.org`
   (`mobile/server/README.md`), which the app needs.

## Android

**Builds and passes its tests on GitHub, including a full round against a
1.1.0 node; not tried on a phone.**

- The `Mobile wallet` workflow passes on this branch: static checks
  (`flutter analyze`), the wallet core tests against the signing library,
  and two release packages (practice network and real network), kept as the
  run's `quidpay-wallet-android` artifact.
- **`test/regtest_integration_test.dart` now runs in the workflow and
  passes.** The job downloads the released 1.1.0 node, checks its checksum,
  starts a private chain with the real network's wallet rules and the wallet
  server of `mobile/server`, and the app's wallet engine receives on every
  kind of address, pays with all four kinds of key, is restored from its
  seed, matches a node wallet with the same seed, and empties itself.
- `native/test/regtest_roundtrip.py` also passes against the released 1.1.0
  node.
- The app's standard wallet server is `wallet.quidpay.org` (ports 50002 for
  the real network, 51002 test network, 50012 practice network).
- Pictures of the screens are kept as the run's `quidpay-wallet-screens`
  artifact.
- Those packages are signed with a throwaway key until the `QP_KEYSTORE_*`
  secrets are set (see `mobile/README.md`); the key must never be put in the
  repository.
- Not done: install on real phones (old and new), the first-start time with
  the slower key generation, the Play listing, the app's own review, and a
  wallet server on the main network. The wallet server was run on Python
  3.12 and 3.13; Ubuntu 26.04's own Python was not tried.
