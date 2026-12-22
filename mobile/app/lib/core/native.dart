// Copyright (c) 2026-present The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

import 'dart:ffi';
import 'dart:io';
import 'dart:typed_data';

import 'package:ffi/ffi.dart';
import 'package:qpwallet_native/qpwallet_native.dart';

/// Bindings to libqpwallet (mobile/native), which wraps the node's own
/// key derivation and signature code. Nothing here reimplements it.

typedef _SizesC = Int32 Function(Uint8, Pointer<Size>, Pointer<Size>, Pointer<Size>);
typedef _SizesD = int Function(int, Pointer<Size>, Pointer<Size>, Pointer<Size>);
typedef _SeedIdC = Int32 Function(Pointer<Uint8>, Pointer<Uint8>);
typedef _SeedIdD = int Function(Pointer<Uint8>, Pointer<Uint8>);
typedef _DeriveC = Int32 Function(
    Pointer<Uint8>, Pointer<Uint32>, Pointer<Uint8>, Size, Pointer<Size>, Pointer<Uint8>, Size, Pointer<Size>);
typedef _DeriveD = int Function(
    Pointer<Uint8>, Pointer<Uint32>, Pointer<Uint8>, int, Pointer<Size>, Pointer<Uint8>, int, Pointer<Size>);
typedef _SignC = Int32 Function(Uint8, Pointer<Uint8>, Size, Pointer<Uint8>, Pointer<Uint8>, Size, Pointer<Size>);
typedef _SignD = int Function(int, Pointer<Uint8>, int, Pointer<Uint8>, Pointer<Uint8>, int, Pointer<Size>);
typedef _VerifyC = Int32 Function(Pointer<Uint8>, Size, Pointer<Uint8>, Pointer<Uint8>, Size);
typedef _VerifyD = int Function(Pointer<Uint8>, int, Pointer<Uint8>, Pointer<Uint8>, int);
typedef _WipeC = Void Function(Pointer<Void>, Size);
typedef _WipeD = void Function(Pointer<Void>, int);

class SchemeSizes {
  const SchemeSizes(this.pubkey, this.seckey, this.sigMax);

  /// Includes the leading scheme prefix byte.
  final int pubkey;
  final int seckey;

  /// Without the trailing signature-hash-type byte.
  final int sigMax;
}

class KeyPair {
  KeyPair(this.pubkey, this.seckey);

  /// prefix || public key, exactly as it appears in a script.
  final Uint8List pubkey;
  final Uint8List seckey;

  void wipe() => seckey.fillRange(0, seckey.length, 0);
}

class QpNative {
  QpNative._(DynamicLibrary lib)
      : _sizes = lib.lookupFunction<_SizesC, _SizesD>('qpw_scheme_sizes'),
        _seedId = lib.lookupFunction<_SeedIdC, _SeedIdD>('qpw_seed_id'),
        _derive = lib.lookupFunction<_DeriveC, _DeriveD>('qpw_derive_keypair'),
        _sign = lib.lookupFunction<_SignC, _SignD>('qpw_sign64'),
        _verify = lib.lookupFunction<_VerifyC, _VerifyD>('qpw_verify64'),
        _wipe = lib.lookupFunction<_WipeC, _WipeD>('qpw_wipe');

  static QpNative? _instance;

  /// Opens the library. Each isolate has its own instance.
  static QpNative get instance => _instance ??= QpNative._(_open());

  static DynamicLibrary _open() {
    final override = Platform.environment['QPWALLET_LIB'];
    if (override != null && override.isNotEmpty) return DynamicLibrary.open(override);
    if (Platform.isIOS || Platform.isMacOS) {
      return DynamicLibrary.open('$qpwalletFrameworkName.framework/$qpwalletFrameworkName');
    }
    return DynamicLibrary.open('lib$qpwalletLibraryName.so');
  }

  final _SizesD _sizes;
  final _SeedIdD _seedId;
  final _DeriveD _derive;
  final _SignD _sign;
  final _VerifyD _verify;
  final _WipeD _wipe;

  SchemeSizes schemeSizes(int prefix) {
    return using((arena) {
      final a = arena<Size>(), b = arena<Size>(), c = arena<Size>();
      if (_sizes(prefix, a, b, c) != 1) throw ArgumentError('unknown signature scheme $prefix');
      return SchemeSizes(a.value, b.value, c.value);
    });
  }

  Uint8List seedId(Uint8List seed32) {
    _check32(seed32);
    return using((arena) {
      final s = _copyIn(arena, seed32);
      final out = arena<Uint8>(32);
      final ok = _seedId(s, out);
      _wipe(s.cast(), 32);
      if (ok != 1) throw StateError('seed id failed');
      return Uint8List.fromList(out.asTypedList(32));
    });
  }

  /// Derives the key pair at a six-element hardened PQHD path.
  KeyPair deriveKeyPair(Uint8List seed32, List<int> path) {
    _check32(seed32);
    if (path.length != 6) throw ArgumentError('path must have 6 elements');
    final sizes = schemeSizes(path[2] & 0x7fffffff);
    return using((arena) {
      final s = _copyIn(arena, seed32);
      final p = arena<Uint32>(6);
      for (var i = 0; i < 6; i++) {
        p[i] = path[i];
      }
      final pk = arena<Uint8>(sizes.pubkey);
      final sk = arena<Uint8>(sizes.seckey);
      final pkLen = arena<Size>(), skLen = arena<Size>();
      final ok = _derive(s, p, pk, sizes.pubkey, pkLen, sk, sizes.seckey, skLen);
      _wipe(s.cast(), 32);
      if (ok != 1) {
        _wipe(sk.cast(), sizes.seckey);
        throw StateError('key derivation failed');
      }
      final pair = KeyPair(
        Uint8List.fromList(pk.asTypedList(pkLen.value)),
        Uint8List.fromList(sk.asTypedList(skLen.value)),
      );
      _wipe(sk.cast(), sizes.seckey);
      return pair;
    });
  }

  /// Signs a 64-byte signature hash; returns the bare signature.
  Uint8List sign64(int schemePrefix, Uint8List seckey, Uint8List msg64) {
    if (msg64.length != 64) throw ArgumentError('message must be 64 bytes');
    final sizes = schemeSizes(schemePrefix);
    return using((arena) {
      final sk = _copyIn(arena, seckey);
      final m = _copyIn(arena, msg64);
      final sig = arena<Uint8>(sizes.sigMax);
      final sigLen = arena<Size>();
      final ok = _sign(schemePrefix, sk, seckey.length, m, sig, sizes.sigMax, sigLen);
      _wipe(sk.cast(), seckey.length);
      if (ok != 1) throw StateError('signing failed');
      return Uint8List.fromList(sig.asTypedList(sigLen.value));
    });
  }

  bool verify64(Uint8List pubkey, Uint8List msg64, Uint8List sig) {
    if (msg64.length != 64) return false;
    return using((arena) {
      return _verify(_copyIn(arena, pubkey), pubkey.length, _copyIn(arena, msg64), _copyIn(arena, sig), sig.length) ==
          1;
    });
  }

  static void _check32(Uint8List seed) {
    if (seed.length != 32) throw ArgumentError('seed must be 32 bytes');
  }

  static Pointer<Uint8> _copyIn(Arena arena, Uint8List data) {
    final p = arena<Uint8>(data.isEmpty ? 1 : data.length);
    p.asTypedList(data.length).setAll(0, data);
    return p;
  }
}
