// Copyright (c) 2026-present The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

import 'dart:math';
import 'dart:typed_data';

import 'package:crypto/crypto.dart';

/// The wallet's recovery phrase is the 24-word BIP 39 encoding of the 32-byte
/// PQHD master seed itself. The words decode back to exactly those 32 bytes,
/// which is what the desktop wallet's `importpqhdseed` takes (as hex), so a
/// phone wallet can be restored on a computer and the other way round.
/// No password stretching is involved: the phrase IS the seed.
class Mnemonic {
  Mnemonic(this.words) {
    if (words.length != 2048) throw ArgumentError('word list must have 2048 words');
  }

  /// The BIP 39 English word list.
  final List<String> words;

  factory Mnemonic.fromAsset(String text) =>
      Mnemonic(text.split('\n').map((w) => w.trim()).where((w) => w.isNotEmpty).toList());

  static Uint8List randomSeed() {
    final rng = Random.secure();
    return Uint8List.fromList(List.generate(32, (_) => rng.nextInt(256)));
  }

  List<String> encode(Uint8List seed32) {
    if (seed32.length != 32) throw ArgumentError('seed must be 32 bytes');
    final checksum = sha256.convert(seed32).bytes[0];
    final bits = StringBuffer();
    for (final b in [...seed32, checksum]) {
      bits.write(b.toRadixString(2).padLeft(8, '0'));
    }
    final s = bits.toString();
    return [for (var i = 0; i < 24; i++) words[int.parse(s.substring(i * 11, i * 11 + 11), radix: 2)]];
  }

  /// Returns the 32-byte seed, or null when the phrase is not 24 valid words
  /// with a correct checksum.
  Uint8List? decode(String phrase) {
    final parts = phrase.toLowerCase().trim().split(RegExp(r'\s+'));
    if (parts.length != 24) return null;
    final bits = StringBuffer();
    for (final p in parts) {
      final idx = _indexOf(p);
      if (idx < 0) return null;
      bits.write(idx.toRadixString(2).padLeft(11, '0'));
    }
    final s = bits.toString();
    final bytes = Uint8List(33);
    for (var i = 0; i < 33; i++) {
      bytes[i] = int.parse(s.substring(i * 8, i * 8 + 8), radix: 2);
    }
    final seed = Uint8List.sublistView(bytes, 0, 32);
    if (sha256.convert(seed).bytes[0] != bytes[32]) return null;
    return Uint8List.fromList(seed);
  }

  bool isWord(String w) => _indexOf(w.toLowerCase().trim()) >= 0;

  int _indexOf(String w) {
    var lo = 0, hi = words.length - 1;
    while (lo <= hi) {
      final mid = (lo + hi) >> 1;
      final c = words[mid].compareTo(w);
      if (c == 0) return mid;
      if (c < 0) {
        lo = mid + 1;
      } else {
        hi = mid - 1;
      }
    }
    return -1;
  }
}
