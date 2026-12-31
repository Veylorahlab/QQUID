// Copyright (c) 2026-present The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

import 'package:material_ui/material_ui.dart';

import '../app_controller.dart';
import 'pool.dart';
import 'theme.dart';
import 'widgets.dart';

/// The coin's details, in the words used on quidpay.org.
class CoinTab extends StatelessWidget {
  const CoinTab({super.key, required this.app});
  final AppController app;

  static const _specs = [
    ('Ticker', 'QPAY'),
    ('Smallest unit', 'quidlet (0.00000001 QPAY)'),
    ('Block time', '60 seconds'),
    ('Difficulty', 'Retargets every block'),
    ('Proof of work', 'yespower (CPU)'),
    ('Premine', 'None'),
    ('Emission', '40 → 10 → 2.5 → 0.625 forever'),
    ('Supply cap', 'None (tail emission)'),
    ('Default signature', 'ML-DSA-65'),
    ('P2P encryption', 'ML-KEM-1024 with X25519'),
    ('Block size', 'Adaptive: 4 MWU base, 16 MWU ceiling'),
    ('Minimum fee', '1 quidlet per vbyte (wallet default 2)'),
    ('P2P port', '41410'),
    ('Address prefix', 'qp1…'),
    ('Privacy', 'None: a public ledger'),
    ('Code base', 'Open source, MIT licence'),
  ];

  static const _emission = [
    ('40', 'Blocks 1 to 512,499 · year 0 to 1'),
    ('10', 'Blocks 512,500 to 1,537,499 · year 1 to 2.9'),
    ('2.5', 'Blocks 1,537,500 to 3,587,499 · year 2.9 to 6.8'),
    ('0.625', 'Block 3,587,500 onwards · forever'),
  ];

  static const _security = [
    ('Default', 'ML-DSA-65 signatures',
        'New addresses sign with ML-DSA-65 (FIPS 204, NIST category 3). ML-DSA-87 (category 5) can be chosen for large amounts.'),
    ('Backup', 'SLH-DSA recovery keys and vaults',
        'SLH-DSA (FIPS 205) rests only on a hash function. Every everyday address has an SLH-DSA recovery key, and a vault address needs an ML-DSA-87 and an SLH-DSA signature together.'),
    ('Network', 'ML-KEM-1024 and X25519 encrypted P2P',
        'Nodes encrypt their connections with ML-KEM-1024 (FIPS 203) and X25519 together, so both would have to be broken to read a recording.'),
    ('Addresses', '512-bit script hashes',
        'qp1… addresses use SHA-512 script hashes. This wallet makes no other kind, sends change to a fresh one and warns when an address was used before.'),
    ('Mining', 'yespower on CPUs',
        'Memory-hard yespower with its own Quidpay personalisation. Your laptop is a real miner. No ASICs, no merged mining.'),
    ('Honest status', 'Node audited at version 1.0.0',
        'Quidpay is designed to resist known quantum attacks. The independent security audit of the node by Ashar Iqbal, Independent Blockchain Security Auditor, covered version 1.0.0. Later changes and this app have not been through it. No audit can rule out every flaw.'),
  ];

  Widget _heading(String tag, String a, String b) => Padding(
        padding: const EdgeInsets.only(top: 28, bottom: 12),
        child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
          Tag(tag.toUpperCase()),
          const SizedBox(height: 10),
          Text(a, style: const TextStyle(fontSize: 24, fontWeight: FontWeight.w800, height: 1.15)),
          GradientText(b, style: const TextStyle(fontSize: 24, fontWeight: FontWeight.w800, height: 1.15)),
        ]),
      );

  @override
  Widget build(BuildContext context) {
    return ListView(padding: const EdgeInsets.fromLTRB(20, 18, 20, 28), children: [
      const Center(child: CoinArt(size: 176)),
      const SizedBox(height: 10),
      Row(children: [
        ClipRRect(borderRadius: BorderRadius.circular(14), child: Image.asset('assets/logo.png', width: 54, height: 54)),
        const SizedBox(width: 14),
        const Expanded(
          child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
            Text('Quidpay (QPAY)', style: TextStyle(fontSize: 22, fontWeight: FontWeight.w800)),
            Text('The quantum coin', style: TextStyle(color: QpColors.gold, letterSpacing: 1.2)),
          ]),
        ),
      ]),
      const SizedBox(height: 14),
      const Text(
        'Quidpay signs every payment with NIST post-quantum signatures from the very first block. Mined on ordinary CPUs. No premine. Miners paid forever.',
        style: TextStyle(color: QpColors.muted, fontSize: 15, height: 1.5),
      ),
      _heading('Emission', 'Miners are', 'always paid.'),
      const Text(
        '40, 10 and 2.5 QPAY per block, then a permanent 0.625 QPAY tail, so miners are always paid. There is no hard cap: the tail adds a fixed 328,500 QPAY a year, so yearly inflation keeps falling, from about 0.9% when the tail starts.',
        style: TextStyle(color: QpColors.muted, height: 1.5),
      ),
      const SizedBox(height: 12),
      for (final (reward, period) in _emission)
        Padding(
          padding: const EdgeInsets.only(bottom: 8),
          child: Panel(
            padding: const EdgeInsets.symmetric(horizontal: 16, vertical: 12),
            child: Row(children: [
              SizedBox(width: 86, child: GradientText(reward, style: const TextStyle(fontSize: 26, fontWeight: FontWeight.w800))),
              Expanded(
                child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
                  const Text('QPAY / block', style: TextStyle(fontWeight: FontWeight.w600)),
                  Text(period, style: const TextStyle(color: QpColors.muted, fontSize: 12.5)),
                ]),
              ),
            ]),
          ),
        ),
      const SizedBox(height: 4),
      const Text(
        "No premine, no founders' reward, no dev tax. The genesis block pays nobody. Every QPAY that exists was mined in public.",
        style: TextStyle(color: QpColors.muted, height: 1.5),
      ),
      _heading('Quantum security', 'No elliptic curves.', 'Anywhere.'),
      const Text(
        "A large quantum computer running Shor's algorithm would break the elliptic-curve signatures behind Bitcoin and most other coins. Quidpay has no ECDSA, Schnorr or secp256k1 code at all. Every spend uses a NIST-standard post-quantum scheme.",
        style: TextStyle(color: QpColors.muted, height: 1.5),
      ),
      const SizedBox(height: 12),
      for (final (tag, title, body) in _security)
        Padding(
          padding: const EdgeInsets.only(bottom: 10),
          child: Panel(
            child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
              Tag(tag, color: QpColors.cyan),
              const SizedBox(height: 8),
              Text(title, style: const TextStyle(fontSize: 16.5, fontWeight: FontWeight.w700)),
              const SizedBox(height: 4),
              Text(body, style: const TextStyle(color: QpColors.muted, height: 1.5)),
            ]),
          ),
        ),
      _heading('At a glance', 'Specifications', ''),
      Panel(
        padding: const EdgeInsets.symmetric(horizontal: 16, vertical: 6),
        child: Column(children: [
          for (var i = 0; i < _specs.length; i++) ...[
            if (i > 0) const Divider(),
            Padding(
              padding: const EdgeInsets.symmetric(vertical: 10),
              child: Row(crossAxisAlignment: CrossAxisAlignment.start, children: [
                SizedBox(width: 128, child: Text(_specs[i].$1, style: const TextStyle(color: QpColors.muted))),
                Expanded(child: Text(_specs[i].$2, textAlign: TextAlign.right, style: const TextStyle(fontWeight: FontWeight.w600))),
              ]),
            ),
          ],
        ]),
      ),
      _heading('Mining', 'Mine on your', 'own computer.'),
      const Panel(
        child: Text(
          'Mining is built into the Quidpay node and runs on an ordinary computer. Phones do not mine: app stores do not allow it and it would drain the battery. '
          'To have mined coins arrive in this wallet, give your Receive address as the mining address. Follow the step-by-step mining guide at quidpay.org.',
          style: TextStyle(color: QpColors.muted, height: 1.5),
        ),
      ),
      const SizedBox(height: 12),
      OutlinedButton.icon(
        icon: const Icon(Icons.groups_outlined, size: 20),
        label: const Text('Mining pool: your figures'),
        onPressed: () => Navigator.push(context, MaterialPageRoute<void>(builder: (_) => PoolScreen(app: app))),
      ),
      const SizedBox(height: 22),
      const Text(
        'Quidpay is designed to resist known quantum attacks. The node was independently audited by Ashar Iqbal at version 1.0.0; this app was not part of that audit. Quidpay is a public ledger, not a privacy coin. Nothing here is financial advice.',
        style: TextStyle(color: QpColors.muted, fontSize: 12.5, height: 1.5),
      ),
      const SizedBox(height: 6),
      const Text('quidpay.org · © 2026 Quidpay Developers', style: TextStyle(color: QpColors.muted, fontSize: 12.5)),
    ]);
  }
}
