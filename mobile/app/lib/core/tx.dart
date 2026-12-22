// Copyright (c) 2026-present The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

import 'dart:typed_data';

import 'package:crypto/crypto.dart';

import 'bytes.dart';

const int sighashAll = 1;

class TxIn {
  TxIn({required this.txid, required this.vout, this.sequence = 0xfffffffd, List<Uint8List>? witness, Uint8List? scriptSig})
      : witness = witness ?? [],
        scriptSig = scriptSig ?? Uint8List(0);

  /// Transaction id as shown to users (reversed from hashing order).
  final String txid;
  final int vout;
  final int sequence;
  Uint8List scriptSig;
  List<Uint8List> witness;

  void writeOutpoint(ByteWriter w) {
    w.bytes(reversed(hexDecode(txid)));
    w.u32(vout);
  }
}

class TxOut {
  TxOut(this.value, this.script);
  final int value;
  final Uint8List script;

  void write(ByteWriter w) {
    w.i64(value);
    w.varBytes(script);
  }
}

class Transaction {
  Transaction({this.version = 2, List<TxIn>? inputs, List<TxOut>? outputs, this.lockTime = 0})
      : inputs = inputs ?? [],
        outputs = outputs ?? [];

  int version;
  final List<TxIn> inputs;
  final List<TxOut> outputs;
  int lockTime;

  bool get hasWitness => inputs.any((i) => i.witness.isNotEmpty);

  Uint8List serialize({bool withWitness = true}) {
    final w = ByteWriter();
    final wit = withWitness && hasWitness;
    w.u32(version);
    if (wit) {
      w.u8(0);
      w.u8(1);
    }
    w.compactSize(inputs.length);
    for (final i in inputs) {
      i.writeOutpoint(w);
      w.varBytes(i.scriptSig);
      w.u32(i.sequence);
    }
    w.compactSize(outputs.length);
    for (final o in outputs) {
      o.write(w);
    }
    if (wit) {
      for (final i in inputs) {
        w.compactSize(i.witness.length);
        for (final item in i.witness) {
          w.varBytes(item);
        }
      }
    }
    w.u32(lockTime);
    return w.take();
  }

  String get txid {
    final h = sha256.convert(sha256.convert(serialize(withWitness: false)).bytes).bytes;
    return hexEncode(reversed(h));
  }

  int get weight => serialize(withWitness: false).length * 3 + serialize().length;
  int get vsize => (weight + 3) ~/ 4;

  static Transaction parse(Uint8List raw) {
    final r = ByteReader(raw);
    final tx = Transaction(version: r.u32());
    var nIn = r.compactSize();
    var segwit = false;
    if (nIn == 0) {
      if (r.u8() != 1) throw const FormatException('bad witness flag');
      segwit = true;
      nIn = r.compactSize();
    }
    if (nIn > 100000) throw const FormatException('too many inputs');
    for (var i = 0; i < nIn; i++) {
      final txid = hexEncode(reversed(r.bytes(32)));
      final vout = r.u32();
      final scriptSig = r.varBytes();
      tx.inputs.add(TxIn(txid: txid, vout: vout, sequence: r.u32(), scriptSig: Uint8List.fromList(scriptSig)));
    }
    final nOut = r.compactSize();
    if (nOut > 100000) throw const FormatException('too many outputs');
    for (var i = 0; i < nOut; i++) {
      final value = r.i64();
      tx.outputs.add(TxOut(value, Uint8List.fromList(r.varBytes())));
    }
    if (segwit) {
      for (final input in tx.inputs) {
        final n = r.compactSize();
        if (n > 10000) throw const FormatException('too many witness items');
        input.witness = [for (var k = 0; k < n; k++) Uint8List.fromList(r.varBytes())];
      }
    }
    tx.lockTime = r.u32();
    if (r.remaining != 0) throw const FormatException('trailing data');
    return tx;
  }
}

/// The output an input spends. Every input's is needed for the signature hash.
class SpentOutput {
  SpentOutput(this.value, this.scriptPubKey);
  final int value;
  final Uint8List scriptPubKey;
}

Uint8List _sha512(List<int> data) => Uint8List.fromList(sha512.convert(data).bytes);

final Uint8List _sighashTag = _sha512('QuidpaySighashV1_512'.codeUnits);

/// Signature hash for witness v1 (64-byte program) inputs with SIGHASH_ALL.
/// Mirrors SignatureHash512() in src/script/interpreter.cpp.
Uint8List signatureHash512({
  required Transaction tx,
  required int inputIndex,
  required Uint8List scriptCode,
  required List<SpentOutput> spent,
  int hashType = sighashAll,
}) {
  if (hashType != sighashAll) throw ArgumentError('only SIGHASH_ALL is supported');
  if (spent.length != tx.inputs.length) throw ArgumentError('one spent output per input is required');

  final prevouts = ByteWriter(), sequences = ByteWriter(), outputs = ByteWriter();
  final amounts = ByteWriter(), scripts = ByteWriter();
  for (var i = 0; i < tx.inputs.length; i++) {
    tx.inputs[i].writeOutpoint(prevouts);
    sequences.u32(tx.inputs[i].sequence);
    amounts.i64(spent[i].value);
    scripts.varBytes(spent[i].scriptPubKey);
  }
  for (final o in tx.outputs) {
    o.write(outputs);
  }

  final input = tx.inputs[inputIndex];
  final w = ByteWriter();
  w.bytes(_sighashTag);
  w.bytes(_sighashTag);
  w.u32(tx.version);
  w.bytes(_sha512(prevouts.take()));
  w.bytes(_sha512(amounts.take()));
  w.bytes(_sha512(scripts.take()));
  w.bytes(_sha512(sequences.take()));
  input.writeOutpoint(w);
  w.varBytes(scriptCode);
  w.i64(spent[inputIndex].value);
  w.u32(input.sequence);
  w.bytes(_sha512(outputs.take()));
  w.u32(tx.lockTime);
  w.i32(hashType);
  return _sha512(w.take());
}

int _compactSizeLen(int n) => n < 253 ? 1 : (n <= 0xffff ? 3 : 5);

/// Virtual size of a payment before it is signed, from the sizes of what
/// will be in it. [inputWitnessSizes] holds, per input, the signature size
/// (without hash type byte) and witness script size.
int estimateVsize({
  required List<({int sigLen, int witnessScriptLen})> inputWitnessSizes,
  required List<int> outputScriptLens,
}) {
  final nIn = inputWitnessSizes.length;
  var base = 4 + _compactSizeLen(nIn) + nIn * (36 + 1 + 4) + _compactSizeLen(outputScriptLens.length) + 4;
  for (final len in outputScriptLens) {
    base += 8 + _compactSizeLen(len) + len;
  }
  var witness = 2;
  for (final s in inputWitnessSizes) {
    final sig = s.sigLen + 1;
    witness += 1 + _compactSizeLen(sig) + sig + _compactSizeLen(s.witnessScriptLen) + s.witnessScriptLen;
  }
  return (base * 4 + witness + 3) ~/ 4;
}
