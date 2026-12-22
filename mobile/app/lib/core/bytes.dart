// Copyright (c) 2026-present The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

import 'dart:typed_data';

const _hexChars = '0123456789abcdef';

String hexEncode(List<int> bytes) {
  final sb = StringBuffer();
  for (final b in bytes) {
    sb.write(_hexChars[(b >> 4) & 0xf]);
    sb.write(_hexChars[b & 0xf]);
  }
  return sb.toString();
}

Uint8List hexDecode(String hex) {
  if (hex.length.isOdd) throw const FormatException('odd-length hex');
  final out = Uint8List(hex.length ~/ 2);
  for (var i = 0; i < out.length; i++) {
    final v = int.tryParse(hex.substring(i * 2, i * 2 + 2), radix: 16);
    if (v == null) throw const FormatException('invalid hex');
    out[i] = v;
  }
  return out;
}

/// Reverses byte order: transaction ids are shown reversed from how they are hashed.
Uint8List reversed(List<int> bytes) => Uint8List.fromList(bytes.reversed.toList());

bool bytesEqual(List<int> a, List<int> b) {
  if (a.length != b.length) return false;
  var diff = 0;
  for (var i = 0; i < a.length; i++) {
    diff |= a[i] ^ b[i];
  }
  return diff == 0;
}

/// Little-endian byte writer for the transaction wire format.
class ByteWriter {
  final BytesBuilder _b = BytesBuilder(copy: false);

  void bytes(List<int> v) => _b.add(v is Uint8List ? v : Uint8List.fromList(v));
  void u8(int v) => _b.addByte(v & 0xff);

  void u32(int v) {
    final d = ByteData(4)..setUint32(0, v & 0xffffffff, Endian.little);
    _b.add(d.buffer.asUint8List());
  }

  void i32(int v) {
    final d = ByteData(4)..setInt32(0, v, Endian.little);
    _b.add(d.buffer.asUint8List());
  }

  void i64(int v) {
    final d = ByteData(8)..setInt64(0, v, Endian.little);
    _b.add(d.buffer.asUint8List());
  }

  void compactSize(int n) {
    if (n < 0) throw ArgumentError('negative size');
    if (n < 253) {
      u8(n);
    } else if (n <= 0xffff) {
      u8(253);
      _b.add((ByteData(2)..setUint16(0, n, Endian.little)).buffer.asUint8List());
    } else if (n <= 0xffffffff) {
      u8(254);
      u32(n);
    } else {
      u8(255);
      i64(n);
    }
  }

  /// A byte string with its length in front (how scripts and witness items are serialised).
  void varBytes(List<int> v) {
    compactSize(v.length);
    bytes(v);
  }

  int get length => _b.length;
  Uint8List take() => _b.toBytes();
}

/// Little-endian byte reader for the transaction wire format.
class ByteReader {
  ByteReader(this._data);
  final Uint8List _data;
  int _pos = 0;

  int get remaining => _data.length - _pos;
  int get position => _pos;

  Uint8List bytes(int n) {
    if (n < 0 || remaining < n) throw const FormatException('truncated data');
    final out = Uint8List.sublistView(_data, _pos, _pos + n);
    _pos += n;
    return out;
  }

  int u8() => bytes(1)[0];
  int u32() => ByteData.sublistView(bytes(4)).getUint32(0, Endian.little);
  int i32() => ByteData.sublistView(bytes(4)).getInt32(0, Endian.little);
  int i64() => ByteData.sublistView(bytes(8)).getInt64(0, Endian.little);

  int compactSize() {
    final first = u8();
    if (first < 253) return first;
    if (first == 253) return ByteData.sublistView(bytes(2)).getUint16(0, Endian.little);
    if (first == 254) return u32();
    final v = i64();
    if (v < 0) throw const FormatException('size out of range');
    return v;
  }

  Uint8List varBytes() => bytes(compactSize());
}
