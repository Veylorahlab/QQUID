// Copyright (c) 2026-present The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

// End-to-end test against a real node and wallet server on a private test
// chain. Skipped unless QP_ITEST=1. It expects:
//   quidpayd -regtest -pqrecoverykeys=1 -pqstrongschemes=1 -pqaddressesonly=1
//     (the main network's wallet rules) with rpcuser=dev rpcpassword=devpass
//     on port 17595,
//   a funded node wallet named "w1",
//   the wallet server on tcp://127.0.0.1:50001 (or QP_SERVER),
//   QPWALLET_LIB pointing at a desktop build of mobile/native.

import 'dart:convert';
import 'dart:io';
import 'dart:math';
import 'dart:typed_data';

import 'package:flutter_test/flutter_test.dart';
import 'package:quidpay_wallet/core/electrum.dart';
import 'package:quidpay_wallet/core/keys.dart';
import 'package:quidpay_wallet/core/network.dart';
import 'package:quidpay_wallet/core/wallet.dart';

Future<dynamic> rpc(String method, [List<dynamic> params = const [], String? wallet]) async {
  final client = HttpClient();
  try {
    final uri = Uri.parse('http://127.0.0.1:17595/${wallet == null ? '' : 'wallet/$wallet'}');
    final req = await client.postUrl(uri);
    req.headers.set('Authorization', 'Basic ${base64Encode(utf8.encode('dev:devpass'))}');
    req.add(utf8.encode(jsonEncode({'id': 1, 'method': method, 'params': params})));
    final res = await req.close();
    final body = jsonDecode(await utf8.decodeStream(res)) as Map;
    if (body['error'] != null) throw StateError('$method: ${body['error']}');
    return body['result'];
  } finally {
    client.close();
  }
}

Future<void> until(bool Function() cond, String what) async {
  for (var i = 0; i < 300; i++) {
    if (cond()) return;
    await Future<void>.delayed(const Duration(milliseconds: 100));
  }
  fail('timed out waiting for $what');
}

int q(num qpay) => (qpay * quidletsPerQpay).round();

void main() {
  final enabled = Platform.environment['QP_ITEST'] == '1';
  const net = QuidpayNetwork.regtest;
  final server = Platform.environment['QP_SERVER'] ?? 'tcp://127.0.0.1:50001';

  test('receive, pay, empty and restore on a private chain', skip: enabled ? false : 'QP_ITEST not set', () async {
    final rng = Random.secure();
    final seed = Uint8List.fromList(List.generate(32, (_) => rng.nextInt(256)));
    final store = MemoryStore();
    final engine = WalletEngine(net, store);
    await engine.prepare(seed);
    final client = ElectrumClient(ServerAddress.parse(server)!);
    await client.connect();
    await engine.attach(client, seed);
    expect(engine.balance, 0);
    expect(engine.history, isEmpty);

    final miner = await rpc('getnewaddress', ['', 'bech32pq'], 'w1') as String;

    // One incoming payment per kind of address.
    final aDay = engine.receiveScript().address(net);
    final aLarge = engine.receiveScript(AddressKind.large).address(net);
    final aSlh = engine.receiveScript(AddressKind.savings).address(net);
    final aVault = engine.receiveScript(AddressKind.vault).address(net);
    expect({aDay, aLarge, aSlh, aVault}.every((a) => a.startsWith('rq1p')), isTrue);
    expect(engine.addressWarnings(aDay), isEmpty);
    await rpc('sendtoaddress', [aDay, 4], 'w1');
    await rpc('sendtoaddress', [aLarge, 3], 'w1');
    await rpc('sendtoaddress', [aSlh, 2], 'w1');
    await rpc('sendtoaddress', [aVault, 1], 'w1');
    await until(() => engine.balance == q(10), 'unconfirmed funds');
    expect(engine.pending, q(10));
    expect(engine.history.length, 4);
    expect(engine.history.every((h) => !h.confirmed && h.delta > 0), isTrue);
    // A paid address is not offered again, and is reported as used.
    expect(engine.receiveScript().address(net), isNot(aDay));
    expect(engine.addressWarnings(aDay).single, contains('has already received a payment'));

    await rpc('generatetoaddress', [1, miner]);
    await until(() => engine.pending == 0 && engine.balance == q(10), 'confirmation');
    expect(engine.history.every((h) => h.confirmed && h.time != null), isTrue);

    // Pay 9.5 QPAY: needs all four coins, so every kind signs, the vault
    // with both of its keys.
    final dest = await rpc('getnewaddress', ['', 'bech32pq'], 'w1') as String;
    final rate = await engine.suggestedFeeRate();
    // A chain this young has no fee estimate: the default applies.
    expect(rate, greaterThanOrEqualTo(minFeeRate));
    final plan = engine.plan(address: dest, amount: q(9.5), feeRate: rate);
    expect(plan.inputs.length, 4);
    expect(plan.slowToSign, isTrue);
    expect(plan.change, greaterThan(0));
    expect(plan.warnings, isEmpty);
    // Change goes to a fresh everyday address of this wallet.
    expect(plan.changeScript!.kind, AddressKind.everyday);
    expect(plan.changeScript!.change, 1);
    final tx = await engine.sign(plan, seed);
    // The size worked out for the fee is the real size.
    expect(tx.vsize, lessThanOrEqualTo(plan.vsize));
    expect(plan.vsize - tx.vsize, lessThan(8));
    expect(plan.fee, plan.vsize * rate);
    // The node accepts it under its standard relay rules.
    final accept = await rpc('testmempoolaccept', [
      [tx.serialize().map((b) => b.toRadixString(16).padLeft(2, '0')).join()]
    ]) as List;
    expect(accept[0]['allowed'], isTrue, reason: '${accept[0]}');
    expect(accept[0]['vsize'], tx.vsize);
    final txid = await engine.broadcast(tx);
    await until(() => engine.history.any((h) => h.txid == txid), 'own payment in history');
    final sent = engine.history.firstWhere((h) => h.txid == txid);
    expect(sent.delta, -(q(9.5) + plan.fee));
    expect(sent.fee, plan.fee);
    expect(engine.balance, q(10) - q(9.5) - plan.fee);
    // Paying the same address again is warned about, and the next payment
    // gets another change address.
    expect(engine.addressWarnings(dest).single, contains('You have paid address'));
    final again = engine.plan(address: dest, amount: q(0.1), feeRate: rate);
    expect(again.warnings.single, contains('You have paid address'));
    expect(again.changeScript!.index, isNot(plan.changeScript!.index));

    await rpc('generatetoaddress', [1, miner]);
    await until(() => engine.pending == 0, 'payment confirmation');
    final got = await rpc('getreceivedbyaddress', [dest, 1], 'w1') as num;
    expect(q(got), q(9.5));

    // A fresh wallet restored from the same seed sees the same thing.
    final restored = WalletEngine(net, MemoryStore());
    await restored.prepare(seed);
    final client2 = ElectrumClient(ServerAddress.parse(server)!);
    await client2.connect();
    await restored.attach(client2, seed);
    expect(restored.balance, engine.balance);
    expect(restored.history.map((h) => h.txid).toSet(), engine.history.map((h) => h.txid).toSet());

    // So does the desktop wallet: a node wallet with the same seed holds the
    // change, at the address the phone chose.
    final twin = 'twin${rng.nextInt(1 << 30)}';
    await rpc('createwallet', [twin, false, true]);
    final seedHex = seed.map((b) => b.toRadixString(16).padLeft(2, '0')).join();
    final imported = await rpc('importpqhdseed', [seedHex], twin) as Map;
    await rpc('setpqhdseed', [imported['seed_id']], twin);
    await rpc('getnewvaultaddress', <dynamic>[], twin);
    await rpc('rescanblockchain', <dynamic>[], twin);
    expect(q(await rpc('getbalance', <dynamic>[], twin) as num), engine.balance);

    // A wallet reloaded from its cache shows balances before it reconnects.
    final cached = WalletEngine(net, store);
    await cached.load();
    expect(cached.balance, engine.balance);

    // Empty the wallet.
    final all = engine.plan(address: dest, amount: 0, feeRate: rate, sendAll: true);
    expect(all.change, 0);
    final txAll = await engine.sign(all, seed);
    await engine.broadcast(txAll);
    await until(() => engine.balance == 0, 'empty wallet');
    await rpc('generatetoaddress', [1, miner]);
    await until(() => restored.balance == 0 && restored.pending == 0, 'restored wallet to follow');

    // Refusals.
    expect(() => engine.plan(address: dest, amount: q(1), feeRate: rate), throwsA(isA<WalletError>()));
    expect(() => engine.plan(address: 'qp1pnotvalid', amount: q(1), feeRate: rate), throwsA(isA<WalletError>()));

    await client.close();
    await client2.close();
    await engine.dispose();
    await restored.dispose();
  }, timeout: const Timeout(Duration(minutes: 5)));
}
