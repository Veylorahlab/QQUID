// Copyright (c) 2026-present The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

import 'dart:typed_data';

/// Bech32 and Bech32m (BIP 173 / BIP 350) without the 90 character limit:
/// Quidpay's quantum-resistant addresses carry a 64-byte program and are longer.

const _charset = 'qpzry9x8gf2tvdw0s3jn54khce6mua7l';
const _bech32Const = 1;
const _bech32mConst = 0x2bc830a3;

enum Bech32Variant { bech32, bech32m }

class Bech32Decoded {
  Bech32Decoded(this.hrp, this.data, this.variant);
  final String hrp;

  /// 5-bit values, checksum removed.
  final List<int> data;
  final Bech32Variant variant;
}

int _polymod(List<int> values) {
  const gen = [0x3b6a57b2, 0x26508e6d, 0x1ea119fa, 0x3d4233dd, 0x2a1462b3];
  var chk = 1;
  for (final v in values) {
    final top = chk >> 25;
    chk = ((chk & 0x1ffffff) << 5) ^ v;
    for (var i = 0; i < 5; i++) {
      if ((top >> i) & 1 == 1) chk ^= gen[i];
    }
  }
  return chk;
}

List<int> _hrpExpand(String hrp) {
  final out = <int>[];
  for (final c in hrp.codeUnits) {
    out.add(c >> 5);
  }
  out.add(0);
  for (final c in hrp.codeUnits) {
    out.add(c & 31);
  }
  return out;
}

String bech32Encode(String hrp, List<int> data5, Bech32Variant variant) {
  final c = variant == Bech32Variant.bech32m ? _bech32mConst : _bech32Const;
  final values = [..._hrpExpand(hrp), ...data5, 0, 0, 0, 0, 0, 0];
  final mod = _polymod(values) ^ c;
  final sb = StringBuffer('${hrp}1');
  for (final d in data5) {
    sb.write(_charset[d]);
  }
  for (var i = 0; i < 6; i++) {
    sb.write(_charset[(mod >> (5 * (5 - i))) & 31]);
  }
  return sb.toString();
}

/// Returns null when the string is not valid Bech32 or Bech32m.
Bech32Decoded? bech32Decode(String input) {
  if (input.length < 8 || input.length > 1023) return null;
  final lower = input.toLowerCase();
  final upper = input.toUpperCase();
  if (input != lower && input != upper) return null;
  final s = lower;
  final pos = s.lastIndexOf('1');
  if (pos < 1 || pos + 7 > s.length) return null;
  final hrp = s.substring(0, pos);
  for (final c in hrp.codeUnits) {
    if (c < 33 || c > 126) return null;
  }
  final data = <int>[];
  for (var i = pos + 1; i < s.length; i++) {
    final d = _charset.indexOf(s[i]);
    if (d < 0) return null;
    data.add(d);
  }
  final mod = _polymod([..._hrpExpand(hrp), ...data]);
  Bech32Variant variant;
  if (mod == _bech32Const) {
    variant = Bech32Variant.bech32;
  } else if (mod == _bech32mConst) {
    variant = Bech32Variant.bech32m;
  } else {
    return null;
  }
  return Bech32Decoded(hrp, data.sublist(0, data.length - 6), variant);
}

/// Regroups bits. Returns null on invalid padding when [pad] is false.
List<int>? convertBits(List<int> data, int from, int to, {required bool pad}) {
  var acc = 0;
  var bits = 0;
  final out = <int>[];
  final maxv = (1 << to) - 1;
  for (final v in data) {
    if (v < 0 || (v >> from) != 0) return null;
    acc = (acc << from) | v;
    bits += from;
    while (bits >= to) {
      bits -= to;
      out.add((acc >> bits) & maxv);
    }
    acc &= (1 << bits) - 1;
  }
  if (pad) {
    if (bits > 0) out.add((acc << (to - bits)) & maxv);
  } else if (bits >= from || ((acc << (to - bits)) & maxv) != 0) {
    return null;
  }
  return out;
}

String encodeSegwitAddress(String hrp, int version, Uint8List program) {
  final data = [version, ...convertBits(program, 8, 5, pad: true)!];
  return bech32Encode(hrp, data, version == 0 ? Bech32Variant.bech32 : Bech32Variant.bech32m);
}
