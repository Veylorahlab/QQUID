// Copyright (c) 2026-present The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

import 'dart:convert';
import 'dart:io';
import 'dart:isolate';
import 'dart:math';
import 'dart:typed_data';

import 'package:crypto/crypto.dart';
import 'package:flutter_secure_storage/flutter_secure_storage.dart';
import 'package:path_provider/path_provider.dart';

import 'core/bytes.dart';
import 'core/wallet.dart';

/// Secrets live in the platform's protected store (Android Keystore, iOS
/// Keychain). The PIN is an app lock on top of that: it stops someone who
/// picks up an unlocked phone, it is not what encrypts the seed.
class SecretStore {
  static const _storage = FlutterSecureStorage();
  static const _seedKey = 'qp.seed';
  static const _pinKey = 'qp.pin';
  static const _failKey = 'qp.pin.fail';
  static const _pinRounds = 150000;

  Future<bool> hasWallet() async => await _storage.containsKey(key: _seedKey);

  Future<void> saveSeed(Uint8List seed) => _storage.write(key: _seedKey, value: hexEncode(seed));

  Future<Uint8List?> readSeed() async {
    final v = await _storage.read(key: _seedKey);
    return v == null ? null : hexDecode(v);
  }

  static String _stretch(String pin, String saltHex) {
    var h = sha256.convert([...hexDecode(saltHex), ...utf8.encode(pin)]).bytes;
    for (var i = 0; i < _pinRounds; i++) {
      h = sha256.convert(h).bytes;
    }
    return hexEncode(h);
  }

  Future<void> setPin(String pin) async {
    final rng = Random.secure();
    final salt = hexEncode(List.generate(16, (_) => rng.nextInt(256)));
    final hash = await Isolate.run(() => _stretch(pin, salt));
    await _storage.write(key: _pinKey, value: '$salt:$hash');
    await _storage.write(key: _failKey, value: '0');
  }

  Future<int> failedAttempts() async => int.tryParse(await _storage.read(key: _failKey) ?? '0') ?? 0;

  /// Seconds the user must wait before another try, growing with each miss.
  static int delayFor(int failures) => failures < 3 ? 0 : min(30 * (1 << (failures - 3)), 3600);

  Future<bool> checkPin(String pin) async {
    final stored = await _storage.read(key: _pinKey);
    if (stored == null) return false;
    final parts = stored.split(':');
    if (parts.length != 2) return false;
    final salt = parts[0];
    final hash = await Isolate.run(() => _stretch(pin, salt));
    final ok = bytesEqual(utf8.encode(hash), utf8.encode(parts[1]));
    await _storage.write(key: _failKey, value: ok ? '0' : '${await failedAttempts() + 1}');
    return ok;
  }

  Future<String?> readSetting(String name) => _storage.read(key: 'qp.set.$name');
  Future<void> writeSetting(String name, String value) => _storage.write(key: 'qp.set.$name', value: value);

  Future<void> eraseEverything() => _storage.deleteAll();
}

/// The wallet's cache of public data, one file per network.
class FileStore implements WalletStore {
  FileStore(this.networkId);
  final String networkId;

  Future<File> _file() async {
    final dir = await getApplicationSupportDirectory();
    return File('${dir.path}/wallet-$networkId.json');
  }

  @override
  Future<String?> read() async {
    final f = await _file();
    return await f.exists() ? f.readAsString() : null;
  }

  @override
  Future<void> write(String json) async {
    final f = await _file();
    final tmp = File('${f.path}.tmp');
    await tmp.writeAsString(json, flush: true);
    await tmp.rename(f.path);
  }

  static Future<void> eraseAll() async {
    final dir = await getApplicationSupportDirectory();
    await for (final e in dir.list()) {
      if (e is File && e.path.contains('wallet-')) await e.delete();
    }
  }
}
