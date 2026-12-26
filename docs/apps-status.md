# Phone apps: status for release

The phone wallet is one Flutter code base in `mobile/` for Android, iPhone and
iPad. This note says where each stands after the update to the 1.1.0 node, and
what is still missing before either can be released. How the app works is in
[mobile/README.md](../mobile/README.md).

## iPhone and iPad

**Not ready. It has never been built to the end.** Nothing was built for
iPhone in this update; the list below comes from the project files and from
the `Mobile wallet` workflow on GitHub.

What is there:

- The Xcode project (`mobile/app/ios`), bundle identifier
  `org.quidpay.wallet`, iOS 15.0 or later, app icons, launch screen, and the
  camera permission text for scanning an address.
- The signing library for iOS: `mobile/native/ios` compiles the same node
  sources as Android through one small forwarding file per source
  (`make_forwarders.py`). The list was regenerated for 1.1.0 (the SLH-DSA
  wrapper was renamed).
- The same Dart code as Android, so the 1.1.0 addresses, change, fees and
  warnings are the same on both.

What is missing or unproven, in the order to deal with it:

1. **The compile check has not passed yet.** The workflow's iPhone job had
   never got a macOS machine before this update. On its first real run it
   failed: `'support/cleanse.h' file not found`, because the library's header
   search paths went up from the plugin folder with `../` and Xcode shortens
   such paths. `mobile/native/ios/qpwallet_native.podspec` now works the paths
   out from its own location. That fix has not been confirmed: the next run was
   again not given a macOS machine. Someone with a Mac should run
   `flutter build ios --release --no-codesign --dart-define=QP_NET=regtest` in
   `mobile/app` and fix whatever comes next.
2. **Never run on a device or simulator.** Keychain storage of the seed, the
   camera scanner, background and resume behaviour and the time to make the
   first addresses (about 75 SLH-DSA keys) are all untested on iOS.
3. **No signing set up.** The project has no development team, certificates or
   provisioning profile. Apple requires wallet apps to come from a developer
   account enrolled as an organisation.
4. **App Store paperwork not started:** the export compliance answer for the
   app's cryptography (`ITSAppUsesNonExemptEncryption` is not in `Info.plist`),
   a privacy manifest (`PrivacyInfo.xcprivacy`) for the app and its plugins,
   the privacy policy and support addresses, screenshots and the review notes
   Apple asks of wallet apps.
5. **The library is not a Swift package.** Flutter prints that plugins without
   Swift Package Manager support will stop building in a later version;
   `qpwallet_native` is a CocoaPods plugin only.
6. **Its own review.** The app holds keys. It has not been reviewed by anyone,
   and the node's audit did not cover it.
7. **A wallet server on the 1.1.0 chain** (`mobile/server`), which the app
   needs on any network.

## Android

**Builds and passes its tests on GitHub; not tried on a phone.**

- The `Mobile wallet` workflow passed on this branch: static checks
  (`flutter analyze`), the wallet core tests against the signing library, and
  two release packages (practice network and real network), kept as the run's
  `quidpay-wallet-android` artifact.
- Those packages are signed with a throwaway key. A release needs the
  project's own key (`QP_KEYSTORE_*`, see `mobile/README.md`); the key must
  never be put in the repository.
- It could not be built on the machine where this update was written: the
  Flutter and Android SDK download hosts were not reachable from it.
- Not run: `test/regtest_integration_test.dart`, which needs a node and a
  wallet server. It was rewritten for the new address kinds and compiles, but
  nobody has run it yet. `native/test/regtest_roundtrip.py` covers the same
  rules with the signing library and did pass against a node.
- Not done: install on real phones (old and new), the first-start time with
  the slower key generation, the Play listing, and the app's own review.
