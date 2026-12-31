// Copyright (c) 2026-present The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

import 'dart:convert';
import 'dart:io';

/// The Quidpay pool's public figures (contrib/pool in the node repository).
/// The app only reads them over HTTPS: it does no mining and no hashing, and
/// it sends the pool nothing but the address being looked up.
const String poolHost = 'pool.quidpay.org';
const String poolBaseUrl = 'https://$poolHost';
const String poolStratumUrl = 'stratum+tcp://$poolHost:3333';

/// What a miner types on a computer to mine to [address] at the pool.
String poolMinerCommand(String address) =>
    'cpuminer -a yespower -N 2048 -R 8 -K "Quidpay-yespower-v1" -o $poolStratumUrl -u $address.pc -p x';

/// True for text that can be a Quidpay address; the pool refuses the rest.
bool looksLikePoolAddress(String text) => RegExp(r'^[0-9a-zA-Z]{8,130}$').hasMatch(text);

class PoolError implements Exception {
  const PoolError(this.message);
  final String message;
  @override
  String toString() => message;
}

double _num(Object? v) => v is num ? v.toDouble() : (v is String ? double.tryParse(v) ?? 0 : 0);
int _int(Object? v) => v is num ? v.toInt() : 0;

/// A hash rate in words: 950 H/s, 12.4 kH/s.
String formatHashrate(double h) {
  if (!(h > 0)) return '0 H/s';
  const units = ['H/s', 'kH/s', 'MH/s', 'GH/s'];
  var i = 0;
  while (h >= 1000 && i < units.length - 1) {
    h /= 1000;
    i++;
  }
  return '${h.toStringAsFixed(h < 10 ? 2 : h < 100 ? 1 : 0)} ${units[i]}';
}

class PoolBlock {
  const PoolBlock({required this.height, required this.time, required this.reward, required this.status});
  final int height;
  final DateTime time;

  /// In quidlets.
  final int reward;
  final String status;

  /// The state in the words of the pool's web page.
  String get statusLabel => switch (status) {
        'immature' => 'maturing',
        'confirmed' => 'shared out',
        'orphaned' => 'left the chain',
        _ => status,
      };
}

/// GET /api/stats.
class PoolStats {
  const PoolStats({
    required this.miners,
    required this.connections,
    required this.hashrate,
    required this.height,
    required this.feePercent,
    required this.minPayout,
    required this.confirmations,
    required this.blocks,
  });

  factory PoolStats.fromJson(Map<String, dynamic> j) => PoolStats(
        miners: _int(j['miners']),
        connections: _int(j['connections']),
        hashrate: _num(j['hashrate']),
        height: j['height'] is num ? _int(j['height']) : null,
        feePercent: _num(j['fee_percent']),
        minPayout: '${j['min_payout'] ?? ''}',
        confirmations: _int(j['confirmations']),
        blocks: [
          for (final b in j['blocks'] is List ? j['blocks'] as List : const <Object?>[])
            if (b is Map)
              PoolBlock(
                height: _int(b['height']),
                time: DateTime.fromMillisecondsSinceEpoch((_num(b['time']) * 1000).round()),
                reward: _int(b['reward']),
                status: '${b['status'] ?? ''}',
              ),
        ],
      );

  final int miners;
  final int connections;
  final double hashrate;

  /// Null while the pool has no work from its node.
  final int? height;
  final double feePercent;

  /// In QPAY, as the pool writes it.
  final String minPayout;
  final int confirmations;
  final List<PoolBlock> blocks;
}

class PoolPayout {
  const PoolPayout({required this.time, required this.txid, required this.amount});
  final DateTime time;
  final String txid;

  /// In QPAY, as the pool writes it.
  final String amount;
}

/// GET /api/miner/<address>.
class PoolMiner {
  const PoolMiner({
    required this.address,
    required this.workers,
    required this.hashrate,
    required this.shares,
    required this.lastShare,
    required this.balance,
    required this.paid,
    required this.payouts,
  });

  factory PoolMiner.fromJson(Map<String, dynamic> j) => PoolMiner(
        address: '${j['address'] ?? ''}',
        workers: [for (final w in j['workers'] is List ? j['workers'] as List : const <Object?>[]) '$w'],
        hashrate: _num(j['hashrate']),
        shares: _int(j['shares_10min']),
        lastShare: j['last_share'] is num
            ? DateTime.fromMillisecondsSinceEpoch((_num(j['last_share']) * 1000).round())
            : null,
        balance: '${j['balance'] ?? '0'}',
        paid: '${j['paid'] ?? '0'}',
        payouts: [
          for (final p in j['payouts'] is List ? j['payouts'] as List : const <Object?>[])
            if (p is Map)
              PoolPayout(
                time: DateTime.fromMillisecondsSinceEpoch((_num(p['time']) * 1000).round()),
                txid: '${p['txid'] ?? ''}',
                amount: '${p['amount'] ?? ''}',
              ),
        ],
      );

  final String address;
  final List<String> workers;
  final double hashrate;

  /// Shares counted in the last ten minutes.
  final int shares;
  final DateTime? lastShare;

  /// Owed and not yet paid, in QPAY.
  final String balance;

  /// Paid so far, in QPAY.
  final String paid;
  final List<PoolPayout> payouts;
}

/// Reads the pool's figures. Screens take one of these so a test can supply
/// its own.
abstract class PoolSource {
  Future<PoolStats> stats();
  Future<PoolMiner> miner(String address);
}

class PoolClient implements PoolSource {
  const PoolClient([this.base = poolBaseUrl]);
  final String base;

  Future<Map<String, dynamic>> _get(String path) async {
    final http = HttpClient()..connectionTimeout = const Duration(seconds: 10);
    try {
      final request = await http.getUrl(Uri.parse('$base$path'));
      final response = await request.close().timeout(const Duration(seconds: 15));
      if (response.statusCode != 200) {
        await response.drain<void>();
        throw PoolError('The pool answered with an error (${response.statusCode}).');
      }
      final body = await utf8.decodeStream(response).timeout(const Duration(seconds: 15));
      final value = jsonDecode(body);
      if (value is! Map<String, dynamic>) throw const PoolError('The pool sent an answer this app does not understand.');
      return value;
    } on PoolError {
      rethrow;
    } on FormatException {
      throw const PoolError('The pool sent an answer this app does not understand.');
    } on Exception {
      throw const PoolError('The pool is not answering. Check your connection and try again.');
    } finally {
      http.close(force: true);
    }
  }

  @override
  Future<PoolStats> stats() async => PoolStats.fromJson(await _get('/api/stats'));

  @override
  Future<PoolMiner> miner(String address) async {
    if (!looksLikePoolAddress(address)) throw const PoolError('That does not look like a Quidpay address.');
    return PoolMiner.fromJson(await _get('/api/miner/$address'));
  }
}
