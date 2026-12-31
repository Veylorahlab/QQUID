// Copyright (c) 2026-present The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

/// Network constants. They mirror src/kernel/chainparams.cpp and
/// src/pq/pqhd_params.h in the node.
class QuidpayNetwork {
  const QuidpayNetwork({
    required this.id,
    required this.label,
    required this.pqHrp,
    required this.legacyHrp,
    required this.p2pkhVersion,
    required this.p2shVersions,
    required this.pqhdCoinType,
    required this.genesisHash,
    required this.defaultServer,
    required this.explorerTxUrl,
  });

  final String id;
  final String label;

  /// Prefix of quantum-resistant (witness v1, 64-byte program) addresses.
  final String pqHrp;

  /// Prefix of witness v0 addresses.
  final String legacyHrp;
  final int p2pkhVersion;
  final List<int> p2shVersions;
  final int pqhdCoinType;
  final String genesisHash;

  /// host:port of the wallet server (mobile/server), TLS unless prefixed
  /// with "tcp://". The private test chain is a closed practice network with
  /// worthless coins, run by the project until the public networks open.
  final String defaultServer;

  /// Web address of a transaction on the public explorer; the id is appended.
  final String explorerTxUrl;

  bool get isMain => id == 'main';

  /// Name shown in Settings.
  String get choiceLabel => switch (id) {
        'main' => 'Quidpay (real coins)',
        'test' => 'Public test network (coins with no value)',
        _ => 'Practice network (coins with no value)',
      };

  static const mainnet = QuidpayNetwork(
    id: 'main',
    label: 'Quidpay',
    pqHrp: 'qp',
    legacyHrp: 'qpay',
    p2pkhVersion: 58,
    p2shVersions: [50, 52],
    pqhdCoinType: 6868,
    genesisHash: 'bf43476f7a4a2073825efd7c120eb424ed10aab7b9f6c10899092b078c01967d',
    defaultServer: 'wallet.quidpay.org:50002',
    explorerTxUrl: 'https://quidpay.org/explorer.html?q=',
  );

  static const testnet = QuidpayNetwork(
    id: 'test',
    label: 'Quidpay test network',
    pqHrp: 'tqp',
    legacyHrp: 'tqpay',
    p2pkhVersion: 111,
    p2shVersions: [196, 198],
    pqhdCoinType: 1,
    genesisHash: '107b0cf53c708034fe207a97770f81e63c1066a716329b97c4ccae5fe9af3a14',
    defaultServer: 'wallet.quidpay.org:51002',
    explorerTxUrl: '',
  );

  static const regtest = QuidpayNetwork(
    id: 'regtest',
    label: 'Quidpay private test chain',
    pqHrp: 'rq',
    legacyHrp: 'rtbc',
    p2pkhVersion: 117,
    p2shVersions: [186, 122],
    pqhdCoinType: 1,
    genesisHash: 'c19a1b559b1ea55d7c5ee23031c6a06fb917c641ae896587f42a1847bf2a2e8b',
    defaultServer: 'wallet.quidpay.org:50012',
    explorerTxUrl: '',
  );

  static QuidpayNetwork byId(String id) => switch (id) {
        'test' => testnet,
        'regtest' => regtest,
        _ => mainnet,
      };
}

/// One QPAY is 100,000,000 quidlets.
const int quidletsPerQpay = 100000000;

/// Policy values of the node (src/policy/policy.h).
const int minFeeRate = 1; // quidlets per virtual byte

/// What the node's own wallet pays while the chain has too few payments to
/// estimate a fee from (DEFAULT_FALLBACK_FEE in src/wallet/wallet.h).
const int defaultFeeRate = 2;
const int maxStandardTxWeight = 800000;

/// Outputs below this are refused by nodes as dust. The node's exact figure
/// for a quantum-resistant output is a little lower; this rounds up.
const int dustLimit = 6000;

/// Formats an amount in quidlets as QPAY with up to 8 decimals.
String formatQpay(int quidlets, {bool trim = true}) {
  final neg = quidlets < 0;
  final v = quidlets.abs();
  final whole = v ~/ quidletsPerQpay;
  var frac = (v % quidletsPerQpay).toString().padLeft(8, '0');
  if (trim) {
    frac = frac.replaceFirst(RegExp(r'0+$'), '');
    if (frac.length < 2) frac = frac.padRight(2, '0');
  }
  final digits = whole.toString();
  final sb = StringBuffer();
  for (var i = 0; i < digits.length; i++) {
    if (i > 0 && (digits.length - i) % 3 == 0) sb.write(',');
    sb.write(digits[i]);
  }
  return '${neg ? '-' : ''}$sb.$frac';
}

/// Parses a QPAY amount typed by the user. Returns null when it is not a
/// plain positive number with at most 8 decimals.
int? parseQpay(String text) {
  final t = text.trim().replaceAll(',', '');
  final m = RegExp(r'^(\d{0,9})(?:\.(\d{0,8}))?$').firstMatch(t);
  if (m == null || t.isEmpty || t == '.') return null;
  final whole = int.parse((m.group(1) ?? '').isEmpty ? '0' : m.group(1)!);
  final frac = int.parse((m.group(2) ?? '').padRight(8, '0'));
  return whole * quidletsPerQpay + frac;
}
