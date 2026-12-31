// Copyright (c) 2026-present The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

import 'dart:async';

import 'package:flutter/foundation.dart';
import 'package:flutter/services.dart';

import 'core/electrum.dart';
import 'core/mnemonic.dart';
import 'core/network.dart';
import 'core/wallet.dart';
import 'storage.dart';

enum AppStage { loading, onboarding, locked, unlocked }

enum LinkState { offline, connecting, syncing, online }

/// Network the app starts on: main, test or regtest (the practice network).
/// A practice build is made with `--dart-define=QP_NET=regtest`.
const String _defaultNet = String.fromEnvironment('QP_NET', defaultValue: 'main');

class AppController extends ChangeNotifier {
  final SecretStore secrets = SecretStore();
  late final Mnemonic mnemonic;

  AppStage stage = AppStage.loading;
  LinkState link = LinkState.offline;
  String? linkError;

  QuidpayNetwork net = QuidpayNetwork.byId(_defaultNet);
  String? _serverOverride;
  WalletEngine? engine;

  Uint8List? _seed;
  ElectrumClient? _client;
  StreamSubscription<void>? _engineSub;
  Timer? _retry;
  int _retryCount = 0;
  int _session = 0;
  DateTime? _backgroundedAt;

  String get serverText => _serverOverride ?? net.defaultServer;
  bool get usingCustomServer => _serverOverride != null;

  Future<void> init() async {
    mnemonic = Mnemonic.fromAsset(await rootBundle.loadString('assets/bip39_english.txt'));
    final savedNet = await secrets.readSetting('net');
    if (savedNet != null) net = QuidpayNetwork.byId(savedNet);
    _serverOverride = await secrets.readSetting('server.${net.id}');
    stage = await secrets.hasWallet() ? AppStage.locked : AppStage.onboarding;
    notifyListeners();
  }

  // ---- wallet lifecycle ---------------------------------------------------

  /// Stores a new or restored wallet and opens it.
  Future<void> createWallet(Uint8List seed, String pin) async {
    await secrets.saveSeed(seed);
    await secrets.setPin(pin);
    await _open(seed);
  }

  /// Returns null on success, or a message to show.
  Future<String?> unlock(String pin) async {
    final wait = SecretStore.delayFor(await secrets.failedAttempts());
    if (wait > 0) {
      final last = int.tryParse(await secrets.readSetting('lastfail') ?? '0') ?? 0;
      final left = wait - (DateTime.now().millisecondsSinceEpoch ~/ 1000 - last);
      if (left > 0) return 'Too many wrong tries. Wait $left seconds.';
    }
    if (!await secrets.checkPin(pin)) {
      await secrets.writeSetting('lastfail', '${DateTime.now().millisecondsSinceEpoch ~/ 1000}');
      return 'Wrong PIN.';
    }
    final seed = await secrets.readSeed();
    if (seed == null) return 'The wallet data is missing from this phone.';
    await _open(seed);
    return null;
  }

  /// Checks the PIN without changing what is open (before showing the
  /// recovery phrase or sending).
  Future<bool> confirmPin(String pin) => secrets.checkPin(pin);

  Future<void> changePin(String pin) => secrets.setPin(pin);

  Future<void> _open(Uint8List seed) async {
    _seed = seed;
    final e = WalletEngine(net, FileStore(net.id));
    engine = e;
    await e.load();
    _engineSub = e.changes.listen((_) => notifyListeners());
    stage = AppStage.unlocked;
    notifyListeners();
    await e.prepare(seed);
    notifyListeners();
    _connect();
  }

  Future<void> lock() async {
    await _teardown();
    final s = _seed;
    if (s != null) s.fillRange(0, s.length, 0);
    _seed = null;
    if (stage == AppStage.unlocked) stage = AppStage.locked;
    notifyListeners();
  }

  Future<void> _teardown() async {
    _session++;
    _retry?.cancel();
    await _engineSub?.cancel();
    _engineSub = null;
    final c = _client;
    _client = null;
    await c?.close();
    await engine?.dispose();
    engine = null;
    link = LinkState.offline;
  }

  /// Removes the wallet from this phone. The coins remain on the network
  /// and can be reached again with the recovery phrase.
  Future<void> eraseWallet() async {
    await lock();
    await secrets.eraseEverything();
    await FileStore.eraseAll();
    stage = AppStage.onboarding;
    notifyListeners();
  }

  List<String> recoveryWords() {
    final s = _seed;
    if (s == null) throw StateError('locked');
    return mnemonic.encode(s);
  }

  // ---- connection ---------------------------------------------------------

  Future<void> _connect() async {
    final seed = _seed, e = engine;
    if (seed == null || e == null) return;
    final session = ++_session;
    _retry?.cancel();
    final address = ServerAddress.parse(serverText);
    if (address == null) {
      link = LinkState.offline;
      linkError = 'The wallet server address is not valid.';
      notifyListeners();
      return;
    }
    link = LinkState.connecting;
    linkError = null;
    notifyListeners();
    final client = ElectrumClient(address);
    try {
      await client.connect();
      if (session != _session) {
        await client.close();
        return;
      }
      _client = client;
      link = LinkState.syncing;
      notifyListeners();
      await e.attach(client, seed);
      if (session != _session) return;
      link = LinkState.online;
      _retryCount = 0;
      notifyListeners();
      unawaited(client.closed.then((_) {
        if (session == _session) _scheduleRetry('The connection to the wallet server was lost.');
      }));
    } catch (err) {
      await client.close();
      if (session == _session) _scheduleRetry(_friendly(err));
    }
  }

  String _friendly(Object err) {
    if (err is WalletError) return err.message;
    if (err is TimeoutException) return 'The wallet server did not answer.';
    return 'Could not reach the wallet server.';
  }

  void _scheduleRetry(String message) {
    link = LinkState.offline;
    linkError = message;
    notifyListeners();
    const delays = [3, 6, 15, 30, 60];
    final d = delays[_retryCount < delays.length ? _retryCount : delays.length - 1];
    _retryCount++;
    _retry = Timer(Duration(seconds: d), _connect);
  }

  Future<void> reconnect() async {
    _retryCount = 0;
    final c = _client;
    _client = null;
    _session++;
    await c?.close();
    await _connect();
  }

  Future<void> refresh() async {
    final seed = _seed, e = engine;
    if (seed == null || e == null) return;
    if (link != LinkState.online) return reconnect();
    try {
      await e.refresh(seed);
    } catch (_) {
      await reconnect();
    }
  }

  Future<String?> setServer(String? text) async {
    if (text != null && text.trim().isNotEmpty) {
      if (ServerAddress.parse(text) == null) return 'Use the form host:port, for example wallet.quidpay.org:50002.';
      _serverOverride = text.trim();
      await secrets.writeSetting('server.${net.id}', _serverOverride!);
    } else {
      _serverOverride = null;
      await secrets.writeSetting('server.${net.id}', '');
    }
    notifyListeners();
    await reconnect();
    return null;
  }

  Future<void> setNetwork(QuidpayNetwork n) async {
    if (n.id == net.id) return;
    final seed = _seed == null ? null : Uint8List.fromList(_seed!);
    await _teardown();
    net = n;
    await secrets.writeSetting('net', n.id);
    final saved = await secrets.readSetting('server.${n.id}');
    _serverOverride = (saved == null || saved.isEmpty) ? null : saved;
    if (seed != null) await _open(seed);
  }

  // ---- paying -------------------------------------------------------------

  Future<String> pay(PaymentPlan plan) async {
    final seed = _seed, e = engine;
    if (seed == null || e == null) throw WalletError('The wallet is locked.');
    final tx = await e.sign(plan, seed);
    return e.broadcast(tx);
  }

  // ---- app lifecycle ------------------------------------------------------

  void onBackground() => _backgroundedAt = DateTime.now();

  void onForeground() {
    final t = _backgroundedAt;
    _backgroundedAt = null;
    if (stage != AppStage.unlocked) return;
    if (t != null && DateTime.now().difference(t) > const Duration(minutes: 2)) {
      lock();
    } else if (link == LinkState.offline) {
      reconnect();
    }
  }
}
