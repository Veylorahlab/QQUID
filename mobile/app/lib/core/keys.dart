// Copyright (c) 2026-present The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

import 'dart:typed_data';

import 'package:crypto/crypto.dart';

import 'address.dart';
import 'bytes.dart';
import 'native.dart';
import 'network.dart';

/// The node's scheme prefix bytes (src/pq/pq_scheme.h).
const int schemeMlDsa65 = 0x0A;
const int schemeMlDsa87 = 0x0B;
const int schemeSlhDsa128s = 0x0C;

/// The address choices of the desktop wallet's Receive tab that this app
/// offers (doc/quidpay.md, "Choosing a signature scheme per address"). Every
/// kind is a bech32pq address: witness v1 with a SHA-512 script hash. The app
/// makes no address behind a 160-bit hash.
enum AddressKind {
  /// ML-DSA-65 with an SLH-DSA recovery key (1-of-2). The node's default.
  everyday(1, 'Everyday', 'ML-DSA-65', 'For everything, unless you choose otherwise. Smallest fees.', 20, 10),

  /// ML-DSA-87 with an SLH-DSA recovery key (1-of-2).
  large(2, 'Large amounts', 'ML-DSA-87', 'The largest security margin of the lattice signatures. Higher fees.', 20, 10),

  /// One SLH-DSA-SHAKE-128s key.
  savings(3, 'Long-term savings', 'SLH-DSA-SHAKE-128s', 'For coins that rarely move. Hash-based, slower to sign.', 5, 5),

  /// ML-DSA-87 and SLH-DSA, both must sign (2-of-2).
  vault(4, 'Vault: both must sign', 'ML-DSA-87 + SLH-DSA',
      'Spending needs two signatures of different kinds. For savings. About twice the fee, slower to sign.', 5, 0);

  const AddressKind(this.id, this.title, this.algorithm, this.blurb, this.gapLimit, this.changeGapLimit);

  /// Stable number used in the wallet's cache.
  final int id;
  final String title;
  final String algorithm;
  final String blurb;

  /// How many unused receiving addresses in a row are watched past the last
  /// used one. Each everyday, large and vault address needs an SLH-DSA key,
  /// which is slow to make, so the numbers are kept modest.
  final int gapLimit;

  /// The same for change addresses; 0 when the kind has none. Change always
  /// goes to an everyday address, so the other change chains are only watched
  /// for coins a desktop wallet with the same seed may have put there.
  final int changeGapLimit;

  bool get hasChange => changeGapLimit > 0;

  /// True when a spend carries a hash-based signature, which takes seconds.
  bool get slowToSign => this == savings || this == vault;

  /// Signatures a spend needs: 0 for a single-key script, otherwise the m of
  /// the m-of-2 multisig.
  int get sigsRequired => switch (this) {
        AddressKind.savings => 0,
        AddressKind.vault => 2,
        _ => 1,
      };

  static AddressKind fromId(int id) => values.firstWhere((k) => k.id == id);
}

const int _hardened = 0x80000000;

/// Purpose of wsh512(pk(...)) descriptors.
const int purposeWsh512 = 10087;

/// Purpose of the scripts with more than one key (recovery and vault).
const int purposeGeneric = 10007;

List<int> _path(int purpose, QuidpayNetwork net, int scheme, int account, int change, int index) => [
      purpose | _hardened,
      net.pqhdCoinType | _hardened,
      scheme | _hardened,
      account | _hardened,
      change | _hardened,
      index | _hardened,
    ];

/// The paths of the keys of one address, in the order they stand in its
/// script: purpose' / coin' / scheme' / account' / change' / index'. They are
/// the node's (src/wallet/walletutil.cpp, PQHDRecoveryDescriptor, and
/// getnewvaultaddress), so the same seed gives the same addresses there.
///
/// Everyday and large: the ML-DSA key, then its SLH-DSA recovery key, both
/// under an account equal to the ML-DSA scheme. Vault: an ML-DSA-87 key, then
/// an SLH-DSA key, under account 0. Savings: one key on the wsh512 purpose.
List<List<int>> keyPaths(QuidpayNetwork net, AddressKind kind, int change, int index) => switch (kind) {
      AddressKind.everyday => [
          _path(purposeGeneric, net, schemeMlDsa65, schemeMlDsa65, change, index),
          _path(purposeGeneric, net, schemeSlhDsa128s, schemeMlDsa65, change, index),
        ],
      AddressKind.large => [
          _path(purposeGeneric, net, schemeMlDsa87, schemeMlDsa87, change, index),
          _path(purposeGeneric, net, schemeSlhDsa128s, schemeMlDsa87, change, index),
        ],
      AddressKind.savings => [_path(purposeWsh512, net, schemeSlhDsa128s, 0, change, index)],
      AddressKind.vault => [
          _path(purposeGeneric, net, schemeMlDsa87, 0, 0, index),
          _path(purposeGeneric, net, schemeSlhDsa128s, 0, 0, index),
        ],
    };

/// The scheme prefix byte of the key at a path.
int schemeOfPath(List<int> path) => path[2] & 0x7fffffff;

/// Which keys of [keyPaths] sign an ordinary spend: the ML-DSA key of an
/// everyday or large address, both keys of a vault, the only key otherwise.
List<int> signingKeys(AddressKind kind) => kind == AddressKind.vault ? const [0, 1] : const [0];

Uint8List _pushData(Uint8List data) {
  final n = data.length;
  if (n <= 75) return Uint8List.fromList([n, ...data]);
  if (n <= 0xff) return Uint8List.fromList([0x4c, n, ...data]);
  if (n <= 0xffff) return Uint8List.fromList([0x4d, n & 0xff, n >> 8, ...data]);
  throw ArgumentError('push too large');
}

/// `<pubkey> OP_CHECKSIG`: the script of a single-key address.
Uint8List witnessScriptFor(Uint8List prefixedPubkey) => Uint8List.fromList([..._pushData(prefixedPubkey), 0xac]);

/// `OP_m <key> <key> OP_2 OP_CHECKMULTISIG`: the script of an address with
/// two keys, of which [needed] must sign.
Uint8List multisigScriptFor(int needed, Uint8List firstKey, Uint8List secondKey) {
  if (needed != 1 && needed != 2) throw ArgumentError('one or two signatures');
  return Uint8List.fromList([0x50 + needed, ..._pushData(firstKey), ..._pushData(secondKey), 0x52, 0xae]);
}

/// The script an address of [kind] commits to, from its public keys in
/// [keyPaths] order.
Uint8List witnessScriptOf(AddressKind kind, List<Uint8List> prefixedPubkeys) {
  if (kind.sigsRequired == 0) {
    if (prefixedPubkeys.length != 1) throw ArgumentError('one key expected');
    return witnessScriptFor(prefixedPubkeys[0]);
  }
  if (prefixedPubkeys.length != 2) throw ArgumentError('two keys expected');
  return multisigScriptFor(kind.sigsRequired, prefixedPubkeys[0], prefixedPubkeys[1]);
}

/// Whether [witnessScript] pushes exactly this public key. Used before
/// signing, to be sure a derived key is one the coin is locked to.
bool scriptHoldsKey(Uint8List witnessScript, Uint8List prefixedPubkey) {
  final needle = _pushData(prefixedPubkey);
  // A key is the first push of a single-key script, and the first or second
  // push after OP_m of a two-key script.
  bool at(int offset) {
    if (offset + needle.length > witnessScript.length) return false;
    for (var i = 0; i < needle.length; i++) {
      if (witnessScript[offset + i] != needle[i]) return false;
    }
    return true;
  }

  if (at(0) || at(1)) return true;
  // The second key follows the first push; find where that ends.
  if (witnessScript.length < 2) return false;
  var p = 1;
  final op = witnessScript[p];
  int len;
  if (op <= 75) {
    len = op;
    p += 1;
  } else if (op == 0x4c && p + 1 < witnessScript.length) {
    len = witnessScript[p + 1];
    p += 2;
  } else if (op == 0x4d && p + 2 < witnessScript.length) {
    len = witnessScript[p + 1] | (witnessScript[p + 2] << 8);
    p += 3;
  } else {
    return false;
  }
  return at(p + len);
}

/// Sizes of the witness items of an ordinary spend from an address of
/// [kind], known before signing: an empty item first for the multisig kinds
/// (OP_CHECKMULTISIG takes one extra), each signature with its hash type
/// byte, then the script.
List<int> witnessItemSizes(AddressKind kind, int witnessScriptLen) {
  int sig(int scheme) => QpNative.instance.schemeSizes(scheme).sigMax + 1;
  return switch (kind) {
    AddressKind.everyday => [0, sig(schemeMlDsa65), witnessScriptLen],
    AddressKind.large => [0, sig(schemeMlDsa87), witnessScriptLen],
    AddressKind.savings => [sig(schemeSlhDsa128s), witnessScriptLen],
    AddressKind.vault => [0, sig(schemeMlDsa87), sig(schemeSlhDsa128s), witnessScriptLen],
  };
}

/// The public half of one wallet address. Holds no secret.
class WalletScript {
  WalletScript({required this.kind, required this.change, required this.index, required this.witnessScript})
      : program = Uint8List.fromList(sha512.convert(witnessScript).bytes) {
    scriptPubKey = pqScriptPubKey(program);
    scriptHash = hexEncode(reversed(sha256.convert(scriptPubKey).bytes));
  }

  final AddressKind kind;

  /// 0 = receiving, 1 = change.
  final int change;
  final int index;
  final Uint8List witnessScript;
  final Uint8List program;
  late final Uint8List scriptPubKey;

  /// How the wallet server names this script.
  late final String scriptHash;

  String address(QuidpayNetwork net) => pqAddress(net, program);

  Map<String, dynamic> toJson() => {'k': kind.id, 'c': change, 'i': index, 'w': hexEncode(witnessScript)};

  factory WalletScript.fromJson(Map<String, dynamic> j) => WalletScript(
        kind: AddressKind.fromId(j['k'] as int),
        change: j['c'] as int,
        index: j['i'] as int,
        witnessScript: hexDecode(j['w'] as String),
      );
}

/// Derives the public script for one address. Runs the node's key generation.
WalletScript deriveScript(QuidpayNetwork net, Uint8List seed, AddressKind kind, int change, int index) {
  final pubkeys = <Uint8List>[];
  for (final path in keyPaths(net, kind, change, index)) {
    final pair = QpNative.instance.deriveKeyPair(seed, path);
    pair.wipe();
    pubkeys.add(pair.pubkey);
  }
  return WalletScript(kind: kind, change: change, index: index, witnessScript: witnessScriptOf(kind, pubkeys));
}
