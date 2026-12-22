// Copyright (c) 2026-present The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

import 'dart:typed_data';

import 'package:crypto/crypto.dart';

import 'address.dart';
import 'bytes.dart';
import 'native.dart';
import 'network.dart';

/// The three address choices the desktop wallet offers (doc/quidpay.md,
/// "Choosing a signature scheme per address"). The numbers are the node's
/// scheme prefix bytes.
enum SigScheme {
  mldsa87(0x0B, 'Standard', 'ML-DSA-87', 'For everything, unless you choose otherwise.', 20),
  mldsa65(0x0A, 'Everyday, smaller fees', 'ML-DSA-65', 'For frequent, smaller payments.', 20),
  slhdsa128s(0x0C, 'Long-term savings', 'SLH-DSA-SHAKE-128s',
      'For coins that rarely move. Hash-based, slower to sign.', 5);

  const SigScheme(this.prefix, this.title, this.algorithm, this.blurb, this.gapLimit);
  final int prefix;
  final String title;
  final String algorithm;
  final String blurb;

  /// How many unused addresses in a row are watched past the last used one.
  final int gapLimit;

  static SigScheme fromPrefix(int prefix) => values.firstWhere((s) => s.prefix == prefix);
}

const int _hardened = 0x80000000;

/// Purpose of wsh512(pk(...)) descriptors, the family behind bech32pq addresses.
const int purposeWsh512 = 10087;

/// purpose' / coin' / scheme' / account 0' / change' / index', as the node derives default addresses.
List<int> leafPath(QuidpayNetwork net, SigScheme scheme, int change, int index) => [
      purposeWsh512 | _hardened,
      net.pqhdCoinType | _hardened,
      scheme.prefix | _hardened,
      0 | _hardened,
      change | _hardened,
      index | _hardened,
    ];

Uint8List _pushData(Uint8List data) {
  final n = data.length;
  if (n <= 75) return Uint8List.fromList([n, ...data]);
  if (n <= 0xff) return Uint8List.fromList([0x4c, n, ...data]);
  if (n <= 0xffff) return Uint8List.fromList([0x4d, n & 0xff, n >> 8, ...data]);
  throw ArgumentError('push too large');
}

/// `<pubkey> OP_CHECKSIG`: the script committed to by a quantum-resistant address.
Uint8List witnessScriptFor(Uint8List prefixedPubkey) => Uint8List.fromList([..._pushData(prefixedPubkey), 0xac]);

/// The public half of one wallet address. Holds no secret.
class WalletScript {
  WalletScript({required this.scheme, required this.change, required this.index, required this.witnessScript})
      : program = Uint8List.fromList(sha512.convert(witnessScript).bytes) {
    scriptPubKey = pqScriptPubKey(program);
    scriptHash = hexEncode(reversed(sha256.convert(scriptPubKey).bytes));
  }

  factory WalletScript.fromPubkey(SigScheme scheme, int change, int index, Uint8List prefixedPubkey) =>
      WalletScript(scheme: scheme, change: change, index: index, witnessScript: witnessScriptFor(prefixedPubkey));

  final SigScheme scheme;

  /// 0 = receiving, 1 = change.
  final int change;
  final int index;
  final Uint8List witnessScript;
  final Uint8List program;
  late final Uint8List scriptPubKey;

  /// How the wallet server names this script.
  late final String scriptHash;

  String address(QuidpayNetwork net) => pqAddress(net, program);

  Map<String, dynamic> toJson() =>
      {'s': scheme.prefix, 'c': change, 'i': index, 'w': hexEncode(witnessScript)};

  factory WalletScript.fromJson(Map<String, dynamic> j) => WalletScript(
        scheme: SigScheme.fromPrefix(j['s'] as int),
        change: j['c'] as int,
        index: j['i'] as int,
        witnessScript: hexDecode(j['w'] as String),
      );
}

/// Derives the public script for one address. Runs the node's key generation.
WalletScript deriveScript(QuidpayNetwork net, Uint8List seed, SigScheme scheme, int change, int index) {
  final pair = QpNative.instance.deriveKeyPair(seed, leafPath(net, scheme, change, index));
  pair.wipe();
  return WalletScript.fromPubkey(scheme, change, index, pair.pubkey);
}
