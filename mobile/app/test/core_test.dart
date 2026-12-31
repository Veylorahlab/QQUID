// Copyright (c) 2026-present The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

// Run with QPWALLET_LIB pointing at a desktop build of mobile/native.
// The expected addresses were produced by the desktop wallet after
// `importpqhdseed 000102...1f`: quidpayd on a private test chain started with
// -pqrecoverykeys=1, and quidpayd on the main network rules, offline.
// mobile/native/test/regtest_roundtrip.py --vectors prints the same list.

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
import 'package:quidpay_wallet/core/pool.dart';
import 'package:quidpay_wallet/core/tx.dart';

void main() {
  group('pool figures', () {
    test('the pool page answers are read as the pool writes them', () {
      final stats = PoolStats.fromJson({
        'miners': 2, 'connections': 3, 'hashrate': 12400.5, 'height': 1369, 'network_difficulty': 0.5,
        'blocks': [
          {'hash': 'f7' * 32, 'height': 1368, 'time': 1798681859.7, 'reward': 4000000000, 'status': 'immature'},
          {'hash': '32' * 32, 'height': 1300, 'time': 1798600000.0, 'reward': 4000000000, 'status': 'confirmed'},
        ],
        'fee_percent': 1.0, 'min_payout': '1.00000000', 'confirmations': 101, 'stratum_port': 3333,
      });
      expect(stats.miners, 2);
      expect(stats.connections, 3);
      expect(stats.height, 1369);
      expect(stats.blocks.length, 2);
      expect(stats.blocks.first.reward, 4000000000);
      expect(stats.blocks.first.statusLabel, 'maturing');
      expect(stats.blocks.last.statusLabel, 'shared out');
      expect(formatHashrate(stats.hashrate), '12.4 kH/s');

      final miner = PoolMiner.fromJson({
        'address': 'qp1pexample', 'workers': ['pc', ''], 'hashrate': 950.0, 'shares_10min': 7,
        'last_share': 1798681859.6, 'balance': '3.25000000', 'paid': '12.00000000',
        'payouts': [
          {'time': 1798600000.0, 'txid': 'ca' * 32, 'amount': '12.00000000'},
        ],
      });
      expect(miner.workers, ['pc', '']);
      expect(miner.shares, 7);
      expect(miner.balance, '3.25000000');
      expect(miner.payouts.single.txid, 'ca' * 32);
      expect(formatHashrate(miner.hashrate), '950 H/s');
    });

    test('a pool without work or history is read too', () {
      final stats = PoolStats.fromJson({'miners': 0, 'connections': 0, 'hashrate': 0, 'height': null, 'blocks': <Object>[]});
      expect(stats.height, isNull);
      expect(stats.blocks, isEmpty);
      expect(formatHashrate(stats.hashrate), '0 H/s');
      final miner = PoolMiner.fromJson({'address': 'qp1pexample', 'last_share': null});
      expect(miner.lastShare, isNull);
      expect(miner.payouts, isEmpty);
      expect(miner.balance, '0');
    });

    test('only what can be an address is sent to the pool', () async {
      expect(looksLikePoolAddress('qp1p845hxhfy9lczzj5nk9zfgwgk9r2wc0emgar52jz2ns8rhmxggfd65acn5rnq40q'), isTrue);
      expect(looksLikePoolAddress('qp1p/../stats'), isFalse);
      expect(looksLikePoolAddress("x' OR 1=1"), isFalse);
      expect(looksLikePoolAddress(''), isFalse);
      await expectLater(const PoolClient().miner('qp1p/../stats'), throwsA(isA<PoolError>()));
      expect(poolMinerCommand('qp1pexample'), contains('-o stratum+tcp://pool.quidpay.org:3333 -u qp1pexample.pc'));
    });
  });

  final seed = Uint8List.fromList(List.generate(32, (i) => i));
  const net = QuidpayNetwork.regtest;
  final haveLib = (Platform.environment['QPWALLET_LIB'] ?? '').isNotEmpty;

  group('native', skip: haveLib ? false : 'QPWALLET_LIB not set', () {
    test('seed id matches the PQHD specification vector', () {
      expect(hexEncode(QpNative.instance.seedId(seed)),
          'ffdf1a895c51bf6599c3455a5dd4e4142517584c0d837f4b9b5c2a5cb4288ed3');
    });

    test('addresses match the desktop wallet', () {
      String addr(AddressKind k, int change, int index) => deriveScript(net, seed, k, change, index).address(net);
      // getnewaddress, twice: ML-DSA-65 with an SLH-DSA recovery key.
      expect(addr(AddressKind.everyday, 0, 0),
          'rq1pkhv206whqxg7n9ptsxpe9zhtffxqwstpuqhw80ajmmkyf5p6jluwcwdjawpwf4304n3rafyxs0dpyvytkdsny2usfr4ea46zxvhfc0gsszxde');
      expect(addr(AddressKind.everyday, 0, 1),
          'rq1p7ghudu37hcc4g72yjj3042uxmesyxq992cdgmcqgpw57xhcxjnhmxs3xkzff9mm5lt7arvep9gfmdwrzhqex50hmy27gphdcpq7ta5qdg55rh');
      // getrawchangeaddress
      expect(addr(AddressKind.everyday, 1, 0),
          'rq1p3jrajanwrszjpl4th6ae8j9gj07y87d6shhtkpyz0kjscmechrwsw04l3xt6dcsfzhuzge3gzasnyalynplxc9az6tpdfxdrqjrw9tsj4gzda');
      // getnewaddress "" bech32pq ml-dsa-87
      expect(addr(AddressKind.large, 0, 0),
          'rq1p37ncm67gwm8vd2wzu7yxmdftg0z2a2345exaagwdy8z6gpauefu7uc9gxkvlz9jdwk757lj3603mupls673vxp9k90477980lqvq8eg6udvyy');
      // getnewaddress "" bech32pq slh-dsa-128s
      expect(addr(AddressKind.savings, 0, 0),
          'rq1pfrzkr66630fp4lzwdqsfcwvn7e255alupfwsy5mj768ectjuzn5zshzvds8plhcqr2ntm56p84hm8aghwudtptv7htpaz55hyt0cl9ctt3u27');
      // getnewvaultaddress, twice
      expect(addr(AddressKind.vault, 0, 0),
          'rq1plzq3uqk7na7plxs8lczlj5qg8m77pav30wd42r2fxuqvllpc7m9as9he4jxrl0u5qvz8gx28uvwgd8m8wfjf2qkplx2ch8jp78nu9kcc92rpl');
      expect(addr(AddressKind.vault, 0, 1),
          'rq1pkg7a455k65ekfyw90vsh75xc3fnz5at30nfa4x3w4gydrfhcu687lneh4aq47gle9yk6uumxn79vwrgrtj3vkq868r6we8ht0sv9ngc6nkfde');
    });

    test('main network addresses match the desktop wallet', () {
      const main = QuidpayNetwork.mainnet;
      String addr(AddressKind k, int change, int index) => deriveScript(main, seed, k, change, index).address(main);
      expect(addr(AddressKind.everyday, 0, 0),
          'qp1p8hllfk08wc7pcq680mcdqff72m5esm6sd5kqp7y5ydx5nlvs7eer0c6cv9wn3wzn7a2quml6fpqxaqn4kqcjxn88cxphdssme63u9rqthftca');
      expect(addr(AddressKind.everyday, 1, 0),
          'qp1ph5gakeq4plmtr662fgu6shc4afs2da42nnt47p97c0feh2hlt9v6h0g0ellg804cc0095pks2nrywdjlg4nx4ugu6qrukq8d5my6vzshruaa7');
      expect(addr(AddressKind.large, 0, 0),
          'qp1p5j8g55re7fp72uq4v8jtvmnztdyhrexqw44lpmh4lhqnf0ym0wdt85mskwwxm842r53nks9kjmm5wh5w3y4u8rup8q4r7kvt0v0zxyquaft2x');
      expect(addr(AddressKind.savings, 0, 0),
          'qp1pnectcqfhwq9msssa5vx2pj7r26wfv5q5z6vjgqk4qxtdhz6tgycq6fwdqm2hyymr5p9egn3tujn49mtdd78rddeu4h9083cfk2399psl32f4q');
      expect(addr(AddressKind.vault, 0, 0),
          'qp1pqlflvth4cjg69w2z3j2j50ea4c76valwcgdu53nfwves0kd6rmjzwkuht9f9y0kvmxxd6cauzeyztldvmqwk70t6g69t8g2lgkjc09gavszcq');
    });

    test('every address is a 64-byte witness v1 program', () {
      for (final k in AddressKind.values) {
        final s = deriveScript(net, seed, k, 0, 0);
        expect(s.scriptPubKey.length, 66, reason: k.title);
        expect(s.scriptPubKey[0], 0x51, reason: k.title);
        expect(s.address(net).startsWith('rq1p'), isTrue, reason: k.title);
      }
    });

    test('script shapes and witness sizes', () {
      final everyday = deriveScript(net, seed, AddressKind.everyday, 0, 0).witnessScript;
      // OP_1 <ML-DSA-65 key> <SLH-DSA key> OP_2 OP_CHECKMULTISIG
      expect(everyday.first, 0x51);
      expect(everyday.sublist(everyday.length - 2), [0x52, 0xae]);
      expect(everyday.length, 1 + 3 + 1953 + 1 + 33 + 2);
      final vault = deriveScript(net, seed, AddressKind.vault, 0, 0).witnessScript;
      expect(vault.first, 0x52);
      expect(vault.sublist(vault.length - 2), [0x52, 0xae]);
      final savings = deriveScript(net, seed, AddressKind.savings, 0, 0).witnessScript;
      expect(savings.last, 0xac);
      expect(witnessItemSizes(AddressKind.everyday, everyday.length), [0, 3310, everyday.length]);
      expect(witnessItemSizes(AddressKind.vault, vault.length), [0, 4628, 7857, vault.length]);
      expect(witnessItemSizes(AddressKind.savings, savings.length), [7857, savings.length]);
      // One everyday coin paying one address with change: what the node counts.
      expect(
          estimateVsize(
              inputWitnessItems: [witnessItemSizes(AddressKind.everyday, everyday.length)], outputScriptLens: [66, 66]),
          1530);
    });

    test('a key is recognised in its own script only', () {
      for (final k in AddressKind.values) {
        final paths = keyPaths(net, k, 0, 0);
        final script = deriveScript(net, seed, k, 0, 0).witnessScript;
        final other = deriveScript(net, seed, k, 0, 1).witnessScript;
        for (final path in paths) {
          final pair = QpNative.instance.deriveKeyPair(seed, path);
          expect(scriptHoldsKey(script, pair.pubkey), isTrue, reason: k.title);
          expect(scriptHoldsKey(other, pair.pubkey), isFalse, reason: k.title);
        }
      }
    });

    test('sign and verify with every key of every kind', () {
      final msg = Uint8List.fromList(List.generate(64, (i) => 255 - i));
      for (final k in AddressKind.values) {
        for (final path in keyPaths(net, k, 0, 0)) {
          final pair = QpNative.instance.deriveKeyPair(seed, path);
          final sig = QpNative.instance.sign64(schemeOfPath(path), pair.seckey, msg);
          expect(QpNative.instance.verify64(pair.pubkey, msg, sig), isTrue, reason: k.algorithm);
          msg[0] ^= 1;
          expect(QpNative.instance.verify64(pair.pubkey, msg, sig), isFalse, reason: k.algorithm);
          msg[0] ^= 1;
        }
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
    expect(estimateVsize(inputWitnessItems: [[3, 300]], outputScriptLens: [66]), tx.vsize);
    // A two-key spend: an empty item, two signatures and the script.
    final multi = Transaction(
      inputs: [
        TxIn(txid: '22' * 32, vout: 0, witness: [Uint8List(0), Uint8List(4628), Uint8List(7857), Uint8List(2630)])
      ],
      outputs: [TxOut(5000, Uint8List.fromList([0x51, 0x40, ...List.filled(64, 7)]))],
    );
    expect(estimateVsize(inputWitnessItems: [[0, 4628, 7857, 2630]], outputScriptLens: [66]), multi.vsize);
  });
}
