// Copyright (c) 2026-present The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

// Run with QPWALLET_LIB pointing at a desktop build of mobile/native.
// The expected addresses were produced by the desktop wallet (quidpayd on a
// private test chain) after `importpqhdseed 000102...1f`.

import 'dart:io';
import 'dart:typed_data';

import 'package:flutter_test/flutter_test.dart';
import 'package:quidpay_wallet/core/address.dart';
import 'package:quidpay_wallet/core/bech32.dart';
import 'package:quidpay_wallet/core/bytes.dart';
import 'package:quidpay_wallet/core/keys.dart';
import 'package:quidpay_wallet/core/mnemonic.dart';
import 'package:quidpay_wallet/core/native.dart';
import 'package:quidpay_wallet/core/network.dart';
import 'package:quidpay_wallet/core/tx.dart';

void main() {
  final seed = Uint8List.fromList(List.generate(32, (i) => i));
  const net = QuidpayNetwork.regtest;
  final haveLib = (Platform.environment['QPWALLET_LIB'] ?? '').isNotEmpty;

  group('native', skip: haveLib ? false : 'QPWALLET_LIB not set', () {
    test('seed id matches the PQHD specification vector', () {
      expect(hexEncode(QpNative.instance.seedId(seed)),
          'ffdf1a895c51bf6599c3455a5dd4e4142517584c0d837f4b9b5c2a5cb4288ed3');
    });

    test('addresses match the desktop wallet', () {
      String addr(SigScheme s, int change, int index) => deriveScript(net, seed, s, change, index).address(net);
      expect(addr(SigScheme.mldsa87, 0, 0),
          'rq1pq7vjxdkqeytjj8zna8p8nzuejzly8437g5gnx4v3t0ercg57e2xtur69dp3482pck7xhnavcetyhc74hc7zqknq5enndkr60pss3whs6c0suk');
      expect(addr(SigScheme.mldsa65, 0, 0),
          'rq1pdg6sn42p0qarsqen7ma4jl659gpl24gypq3pkdhm8al8dv9syj0ark3m69nm6spmvfsvw6gpyrxmeq26dsfkvkhdd2uz2flq5m5pyeqrrnfyr');
      expect(addr(SigScheme.slhdsa128s, 0, 0),
          'rq1pfrzkr66630fp4lzwdqsfcwvn7e255alupfwsy5mj768ectjuzn5zshzvds8plhcqr2ntm56p84hm8aghwudtptv7htpaz55hyt0cl9ctt3u27');
      expect(addr(SigScheme.mldsa87, 0, 1),
          'rq1pjmdf4zkdk8x9pnxyaky9ftut8kk48w6qz509rzpd2k30rwy4a0y0s47y5k5ppmhryk644j63e0660cfeqttwe4lu6ftdxhjd25twftgx4xzee');
      expect(addr(SigScheme.mldsa87, 1, 0),
          'rq1p2rsja9kqgujmekfh6wr46awkheueaulf4smg9dmaadh20qxlrfm2m3m2y86k48y70exfdfg2gcva0xtyetx3y3s9h74mx3he6g4v66sadak94');
      expect(addr(SigScheme.mldsa87, 0, 2),
          'rq1pts662rzy4dnl4d4lv0ft2p8a56a7mh7zf25j2ktghm7fthg0azsz0vyal63nszhtgmnms80kug604ghkntj36j5md8t4fxkl08swlcc9gh52c');
    });

    test('sign and verify for every scheme', () {
      final msg = Uint8List.fromList(List.generate(64, (i) => 255 - i));
      for (final s in SigScheme.values) {
        final pair = QpNative.instance.deriveKeyPair(seed, leafPath(net, s, 0, 0));
        final sig = QpNative.instance.sign64(s.prefix, pair.seckey, msg);
        expect(QpNative.instance.verify64(pair.pubkey, msg, sig), isTrue, reason: s.algorithm);
        msg[0] ^= 1;
        expect(QpNative.instance.verify64(pair.pubkey, msg, sig), isFalse, reason: s.algorithm);
        msg[0] ^= 1;
      }
    });
  });

  test('address round trip and rejection', () {
    final program = Uint8List.fromList(List.generate(64, (i) => i * 3 & 0xff));
    final a = pqAddress(QuidpayNetwork.mainnet, program);
    expect(a.startsWith('qp1p'), isTrue);
    expect(addressToScript(QuidpayNetwork.mainnet, a), pqScriptPubKey(program));
    expect(addressToScript(QuidpayNetwork.mainnet, a.toUpperCase()), pqScriptPubKey(program));
    // Wrong network.
    expect(addressToScript(QuidpayNetwork.testnet, a), isNull);
    // One character changed.
    final bad = a.substring(0, a.length - 1) + (a.endsWith('q') ? 'p' : 'q');
    expect(addressToScript(QuidpayNetwork.mainnet, bad), isNull);
    // Right checksum, wrong kind: bech32 instead of bech32m.
    final data = [1, ...convertBits(program, 8, 5, pad: true)!];
    expect(addressToScript(QuidpayNetwork.mainnet, bech32Encode('qp', data, Bech32Variant.bech32)), isNull);
    expect(addressToScript(QuidpayNetwork.mainnet, 'not an address'), isNull);
    expect(addressToScript(QuidpayNetwork.mainnet, ''), isNull);
  });

  test('payment code', () {
    final p = parsePaymentCode('quidpay:qp1pxyz?amount=1.5&label=x');
    expect(p.address, 'qp1pxyz');
    expect(p.amount, 150000000);
    expect(parsePaymentCode(' qp1pabc ').address, 'qp1pabc');
  });

  test('amounts', () {
    expect(formatQpay(123456789012), '1,234.56789012');
    expect(formatQpay(100000000), '1.00');
    expect(formatQpay(1), '0.00000001');
    expect(parseQpay('1.5'), 150000000);
    expect(parseQpay('0.00000001'), 1);
    expect(parseQpay('.5'), 50000000);
    expect(parseQpay('1.123456789'), isNull);
    expect(parseQpay('-1'), isNull);
    expect(parseQpay('abc'), isNull);
    expect(parseQpay(''), isNull);
  });

  test('recovery phrase', () {
    final m = Mnemonic.fromAsset(File('assets/bip39_english.txt').readAsStringSync());
    // BIP 39 reference vectors (256-bit entropy).
    final zero = Uint8List(32);
    final words = m.encode(zero);
    expect(words.take(23).every((w) => w == 'abandon'), isTrue);
    expect(words.last, 'art');
    expect(m.decode(words.join(' ')), zero);
    final ff = Uint8List.fromList(List.filled(32, 0xff));
    expect(m.encode(ff).join(' '),
        '${List.filled(23, 'zoo').join(' ')} vote');
    expect(m.decode(m.encode(seed).join('  ').toUpperCase()), seed);
    // Wrong last word fails the checksum.
    expect(m.decode('${List.filled(23, 'abandon').join(' ')} zoo'), isNull);
    expect(m.decode('abandon'), isNull);
  });

  test('transaction round trip', () {
    final tx = Transaction(
      inputs: [TxIn(txid: '11' * 32, vout: 1, witness: [Uint8List.fromList([1, 2, 3]), Uint8List(300)])],
      outputs: [TxOut(5000, Uint8List.fromList([0x51, 0x40, ...List.filled(64, 7)]))],
    );
    final raw = tx.serialize();
    final back = Transaction.parse(raw);
    expect(back.serialize(), raw);
    expect(back.txid, tx.txid);
    expect(back.inputs[0].witness[1].length, 300);
    expect(
        estimateVsize(inputWitnessSizes: [(sigLen: 2, witnessScriptLen: 300)], outputScriptLens: [66]), tx.vsize);
  });
}
