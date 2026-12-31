// Copyright (c) 2026-present The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

// Renders the main screens to PNG files with made-up wallet data, so the
// look can be checked without a phone. Skipped unless QP_PREVIEW=1. Run:
//   QP_PREVIEW=1 flutter test --update-goldens test/screens_preview_test.dart
// The pictures land in test/preview/.

import 'dart:convert';
import 'dart:io';

import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:material_ui/material_ui.dart';
import 'package:quidpay_wallet/app_controller.dart';
import 'package:quidpay_wallet/core/bytes.dart';
import 'package:quidpay_wallet/core/keys.dart';
import 'package:quidpay_wallet/core/mnemonic.dart';
import 'package:quidpay_wallet/core/network.dart';
import 'package:quidpay_wallet/core/pool.dart';
import 'package:quidpay_wallet/core/tx.dart';
import 'package:quidpay_wallet/core/wallet.dart';
import 'package:quidpay_wallet/ui/home.dart';
import 'package:quidpay_wallet/ui/onboarding.dart';
import 'package:quidpay_wallet/ui/pool.dart';
import 'package:quidpay_wallet/ui/receive.dart';
import 'package:quidpay_wallet/ui/send.dart';
import 'package:quidpay_wallet/ui/theme.dart';

Future<void> _font(String family, List<String> paths) async {
  final loader = FontLoader(family);
  for (final p in paths) {
    final bytes = File(p).readAsBytesSync();
    loader.addFont(Future.value(ByteData.sublistView(bytes)));
  }
  await loader.load();
}

Uint8List _fake(int seed, int len) => Uint8List.fromList(List.generate(len, (i) => (i * 31 + seed * 17) & 0xff));

Future<WalletEngine> _engine() async {
  const net = QuidpayNetwork.mainnet;
  final chains = <String, List<WalletScript>>{};
  var n = 0;
  for (final s in AddressKind.values) {
    for (final c in [0, if (s.hasChange) 1]) {
      chains['${s.id}/$c'] = [
        for (var i = 0; i < 3; i++) WalletScript(kind: s, change: c, index: i, witnessScript: _fake(n++, 40))
      ];
    }
  }
  final recv = chains['1/0']!, change = chains['1/1']!;
  final external = Uint8List.fromList([0x51, 64, ..._fake(99, 64)]);
  final tx1 = Transaction(inputs: [TxIn(txid: 'ab' * 32, vout: 0)], outputs: [TxOut(250 * quidletsPerQpay, recv[0].scriptPubKey)]);
  final tx2 = Transaction(inputs: [TxIn(txid: '00' * 32, vout: 0xffffffff)], outputs: [TxOut(40 * quidletsPerQpay, recv[1].scriptPubKey)]);
  final tx3 = Transaction(inputs: [
    TxIn(txid: tx1.txid, vout: 0)
  ], outputs: [
    TxOut(1250000000, external),
    TxOut(250 * quidletsPerQpay - 1250000000 - 1932, change[0].scriptPubKey),
  ]);
  final tx4 = Transaction(inputs: [TxIn(txid: 'cd' * 32, vout: 1)], outputs: [TxOut(320000000, recv[2].scriptPubKey)]);
  final hist = <String, List<List<Object>>>{};
  void add(WalletScript s, Transaction t, int h) => hist.putIfAbsent(s.scriptHash, () => []).add([t.txid, h]);
  add(recv[0], tx1, 1200);
  add(recv[0], tx3, 1295);
  add(recv[1], tx2, 1290);
  add(change[0], tx3, 1295);
  add(recv[2], tx4, 0);
  final store = MemoryStore();
  await store.write(jsonEncode({
    'net': net.id,
    'v': 2,
    'tip': 1300,
    'chains': chains.map((k, v) => MapEntry(k, [for (final s in v) s.toJson()])),
    'status': {for (final k in hist.keys) k: 'x'},
    'hist': hist,
    'tx': {for (final t in [tx1, tx2, tx3, tx4]) t.txid: hexEncode(t.serialize())},
    'times': {'1200': 1798000000, '1290': 1798005400, '1295': 1798005700},
  }));
  final e = WalletEngine(net, store);
  await e.load();
  return e;
}

/// Figures like the pool's, so the picture needs no network.
class _PreviewPool implements PoolSource {
  @override
  Future<PoolStats> stats() async => PoolStats.fromJson({
        'miners': 41, 'connections': 58, 'hashrate': 36200.0, 'height': 1301, 'fee_percent': 1.0,
        'min_payout': '1.00000000', 'confirmations': 101,
        'blocks': [
          {'height': 1298, 'time': 1798005650.0, 'reward': 4000000000, 'status': 'immature'},
          {'height': 1190, 'time': 1798000100.0, 'reward': 4000000000, 'status': 'confirmed'},
        ],
      });

  @override
  Future<PoolMiner> miner(String address) async => PoolMiner.fromJson({
        'address': address, 'workers': ['pc'], 'hashrate': 1840.0, 'shares_10min': 38, 'last_share': 1798005690.0,
        'balance': '0.84210000', 'paid': '6.50000000',
        'payouts': [
          {'time': 1798000400.0, 'txid': 'ab' * 32, 'amount': '6.50000000'},
        ],
      });
}

void main() {
  final enabled = Platform.environment['QP_PREVIEW'] == '1';

  testWidgets('screen previews', skip: !enabled, (tester) async {
    final root = Platform.environment['FLUTTER_ROOT'] ?? '';
    final fonts = '$root/bin/cache/artifacts/material_fonts';
    await _font('Roboto', ['$fonts/Roboto-Regular.ttf', '$fonts/Roboto-Medium.ttf', '$fonts/Roboto-Bold.ttf', '$fonts/Roboto-Black.ttf']);
    await _font('MaterialIcons', ['$fonts/MaterialIcons-Regular.otf']);
    await _font('monospace', ['/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf']);

    tester.view.physicalSize = const Size(412 * 2, 915 * 2);
    tester.view.devicePixelRatio = 2;
    addTearDown(tester.view.reset);

    final app = AppController()
      ..mnemonic = Mnemonic.fromAsset(File('assets/bip39_english.txt').readAsStringSync())
      ..net = QuidpayNetwork.mainnet
      ..engine = await tester.runAsync(_engine)
      ..stage = AppStage.unlocked
      ..link = LinkState.online;

    Future<void> shot(String name, Widget home) async {
      await tester.pumpWidget(MaterialApp(
        key: ValueKey(name),
        debugShowCheckedModeBanner: false,
        theme: quidpayTheme(),
        home: home,
      ));
      await tester.runAsync(() async {
        for (final el in find.byType(Image).evaluate()) {
          await precacheImage((el.widget as Image).image, el);
        }
      });
      await tester.pumpAndSettle();
      await expectLater(find.byType(MaterialApp), matchesGoldenFile('preview/$name.png'));
    }

    await shot('1-welcome', WelcomeScreen(app: app));
    await shot('2-phrase', CreateScreen(app: app));
    await shot('3-lock', LockScreen(app: app));
    await shot('4-wallet', HomeShell(app: app));
    await shot('5-receive', ReceiveScreen(app: app));
    await shot('6-send', SendScreen(app: app));
    await shot('10-pool', PoolScreen(app: app, source: _PreviewPool()));

    await tester.pumpWidget(MaterialApp(debugShowCheckedModeBanner: false, theme: quidpayTheme(), home: HomeShell(app: app)));
    await tester.pumpAndSettle();
    for (final (label, name) in const [('Activity', '7-activity'), ('Quidpay', '8-coin'), ('Settings', '9-settings')]) {
      await tester.tap(find.text(label).last);
      await tester.pumpAndSettle();
      await expectLater(find.byType(MaterialApp), matchesGoldenFile('preview/$name.png'));
    }
  });
}
