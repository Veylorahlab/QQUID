// Copyright (c) 2026-present The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

import 'dart:typed_data';

import 'package:crypto/crypto.dart';

import 'bech32.dart';
import 'network.dart';

const _b58 = '123456789ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz';

Uint8List? _base58CheckDecode(String s) {
  var num = BigInt.zero;
  for (final ch in s.split('')) {
    final d = _b58.indexOf(ch);
    if (d < 0) return null;
    num = num * BigInt.from(58) + BigInt.from(d);
  }
  final body = <int>[];
  while (num > BigInt.zero) {
    body.insert(0, (num & BigInt.from(0xff)).toInt());
    num = num >> 8;
  }
  var zeros = 0;
  while (zeros < s.length && s[zeros] == '1') {
    zeros++;
  }
  final full = Uint8List.fromList([...List.filled(zeros, 0), ...body]);
  if (full.length < 5) return null;
  final payload = full.sublist(0, full.length - 4);
  final check = sha256.convert(sha256.convert(payload).bytes).bytes.sublist(0, 4);
  for (var i = 0; i < 4; i++) {
    if (check[i] != full[full.length - 4 + i]) return null;
  }
  return payload;
}

/// Output script paying a quantum-resistant address: OP_1 <64-byte program>.
Uint8List pqScriptPubKey(Uint8List program64) {
  if (program64.length != 64) throw ArgumentError('program must be 64 bytes');
  return Uint8List.fromList([0x51, 64, ...program64]);
}

String pqAddress(QuidpayNetwork net, Uint8List program64) => encodeSegwitAddress(net.pqHrp, 1, program64);

/// Turns any address valid on [net] into the output script that pays it.
/// Returns null when the address is not valid for this network.
Uint8List? addressToScript(QuidpayNetwork net, String address) {
  final a = address.trim();
  final dec = bech32Decode(a);
  if (dec != null && dec.data.isNotEmpty) {
    final version = dec.data[0];
    final program = convertBits(dec.data.sublist(1), 5, 8, pad: false);
    if (program == null) return null;
    if (dec.hrp == net.pqHrp) {
      if (version != 1 || dec.variant != Bech32Variant.bech32m || program.length != 64) return null;
      return pqScriptPubKey(Uint8List.fromList(program));
    }
    if (dec.hrp == net.legacyHrp) {
      if (version != 0 || dec.variant != Bech32Variant.bech32) return null;
      if (program.length != 20 && program.length != 32) return null;
      return Uint8List.fromList([0x00, program.length, ...program]);
    }
    return null;
  }
  final payload = _base58CheckDecode(a);
  if (payload == null || payload.length != 21) return null;
  final hash = payload.sublist(1);
  if (payload[0] == net.p2pkhVersion) {
    return Uint8List.fromList([0x76, 0xa9, 20, ...hash, 0x88, 0xac]);
  }
  if (net.p2shVersions.contains(payload[0])) {
    return Uint8List.fromList([0xa9, 20, ...hash, 0x87]);
  }
  return null;
}

/// Strips an optional "quidpay:" prefix and query from a scanned code and
/// returns the address and, when present, the amount in quidlets.
({String address, int? amount}) parsePaymentCode(String code) {
  var s = code.trim();
  int? amount;
  final lower = s.toLowerCase();
  if (lower.startsWith('quidpay:')) {
    s = s.substring(8);
    final q = s.indexOf('?');
    if (q >= 0) {
      final query = Uri.splitQueryString(s.substring(q + 1));
      s = s.substring(0, q);
      final amt = query['amount'];
      if (amt != null) amount = parseQpay(amt);
    }
  }
  return (address: s, amount: amount);
}
