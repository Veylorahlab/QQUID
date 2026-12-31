// Copyright (c) 2026-present The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

import 'package:material_ui/material_ui.dart';

import '../app_controller.dart';
import '../core/keys.dart';
import '../core/network.dart';
import '../core/pool.dart';
import 'theme.dart';
import 'widgets.dart';

/// What the Quidpay pool has counted for an address, and how to mine to the
/// pool from a computer. Read-only: the phone asks the pool for figures and
/// never mines.
class PoolScreen extends StatefulWidget {
  const PoolScreen({super.key, required this.app, this.source = const PoolClient()});
  final AppController app;
  final PoolSource source;

  @override
  State<PoolScreen> createState() => _PoolScreenState();
}

class _PoolScreenState extends State<PoolScreen> {
  final TextEditingController _address = TextEditingController();
  String _own = '';
  PoolStats? _stats;
  PoolMiner? _miner;
  String? _error;
  bool _busy = false;

  @override
  void initState() {
    super.initState();
    // The wallet's first everyday address: the one to give a miner, and it
    // stays the same however many payments arrive.
    final e = widget.app.engine;
    if (e != null && widget.app.net.isMain && e.hasAddresses(AddressKind.everyday)) {
      _own = e.firstReceiveScript().address(widget.app.net);
      _address.text = _own;
    }
    _refresh();
  }

  @override
  void dispose() {
    _address.dispose();
    super.dispose();
  }

  Future<void> _refresh() async {
    final address = _address.text.trim();
    setState(() {
      _busy = true;
      _error = null;
    });
    PoolStats? stats;
    PoolMiner? miner;
    String? error;
    try {
      stats = await widget.source.stats();
      if (address.isNotEmpty) miner = await widget.source.miner(address);
    } on PoolError catch (e) {
      error = e.message;
    }
    if (!mounted) return;
    setState(() {
      _busy = false;
      _stats = stats ?? _stats;
      _miner = miner;
      _error = error;
    });
  }

  static String _when(DateTime? t) {
    if (t == null) return 'never';
    String two(int n) => n.toString().padLeft(2, '0');
    final l = t.toLocal();
    return '${l.year}-${two(l.month)}-${two(l.day)} ${two(l.hour)}:${two(l.minute)}';
  }

  Widget _row(String label, String value, {Color? color}) => Padding(
        padding: const EdgeInsets.symmetric(vertical: 7),
        child: Row(crossAxisAlignment: CrossAxisAlignment.start, children: [
          SizedBox(width: 132, child: Text(label, style: const TextStyle(color: QpColors.muted))),
          Expanded(
            child: Text(value, textAlign: TextAlign.right, style: TextStyle(fontWeight: FontWeight.w600, color: color)),
          ),
        ]),
      );

  Widget _title(String text) => Padding(
        padding: const EdgeInsets.only(top: 22, bottom: 8),
        child: Text(text, style: const TextStyle(fontWeight: FontWeight.w700, fontSize: 15)),
      );

  @override
  Widget build(BuildContext context) {
    final app = widget.app;
    final e = app.engine;
    final stats = _stats;
    final miner = _miner;
    final typed = _address.text.trim();
    final command = poolMinerCommand(_own.isEmpty ? 'YOUR_QP1_ADDRESS' : _own);
    return Scaffold(
      appBar: AppBar(title: const Text('Mining pool')),
      body: SafeArea(
        child: ListView(padding: const EdgeInsets.all(20), children: [
          if (!app.net.isMain)
            const Padding(
              padding: EdgeInsets.only(bottom: 12),
              child: Text(
                'The pool mines real Quidpay. This wallet is on a test network, so its own addresses are not shown here.',
                style: TextStyle(color: QpColors.gold, fontSize: 13),
              ),
            ),
          if (e != null && _own.isNotEmpty)
            Panel(
              child: Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: [
                Row(children: [
                  const Text('This wallet', style: TextStyle(color: QpColors.muted)),
                  const Spacer(),
                  GradientText('${formatQpay(e.balance)} QPAY', style: const TextStyle(fontSize: 17, fontWeight: FontWeight.w800)),
                ]),
                const SizedBox(height: 8),
                const Text('Mining address', style: TextStyle(color: QpColors.muted, fontSize: 12.5)),
                const SizedBox(height: 4),
                SelectableText(_own, style: const TextStyle(fontFamily: monoFont, fontSize: 12.5, height: 1.5)),
                const SizedBox(height: 10),
                OutlinedButton.icon(
                  icon: const Icon(Icons.copy, size: 18),
                  label: const Text('Copy address'),
                  onPressed: () => copyText(context, _own, 'Address'),
                ),
              ]),
            ),
          _title('Look up an address'),
          TextField(
            controller: _address,
            autocorrect: false,
            enableSuggestions: false,
            maxLength: 130,
            style: const TextStyle(fontFamily: monoFont, fontSize: 13),
            decoration: const InputDecoration(hintText: 'qp1…', counterText: ''),
            onSubmitted: (_) => _refresh(),
          ),
          const SizedBox(height: 10),
          GradientButton(label: 'Refresh', icon: Icons.refresh, busy: _busy, onPressed: _refresh),
          if (_error != null)
            Padding(
              padding: const EdgeInsets.only(top: 12),
              child: Text(_error!, style: const TextStyle(color: QpColors.red)),
            ),
          if (miner != null) ...[
            _title(typed == _own && _own.isNotEmpty ? 'Your mining at the pool' : 'This address at the pool'),
            Panel(
              child: Column(children: [
                _row('Hash rate', '${formatHashrate(miner.hashrate)} (10 minutes)'),
                _row('Shares', '${miner.shares} in 10 minutes'),
                _row('Computers', miner.workers.isEmpty
                    ? 'none connected'
                    : miner.workers.map((w) => w.isEmpty ? '(no name)' : w).join(', ')),
                _row('Last share', _when(miner.lastShare)),
                _row('Owed by the pool', '${miner.balance} QPAY', color: QpColors.gold),
                _row('Paid so far', '${miner.paid} QPAY'),
              ]),
            ),
            if (miner.payouts.isNotEmpty) ...[
              _title('Latest payments'),
              Panel(
                child: Column(children: [
                  for (final p in miner.payouts) _row(_when(p.time), '${p.amount} QPAY\n${shortId(p.txid, 8)}'),
                ]),
              ),
            ],
          ],
          if (stats != null) ...[
            _title('The pool now'),
            Panel(
              child: Column(children: [
                _row('Pool hash rate', formatHashrate(stats.hashrate)),
                _row('Miners', '${stats.miners} (${stats.connections} computers)'),
                _row('Block height', stats.height == null ? 'waiting for work' : '${stats.height}'),
                _row('Pool fee', '${stats.feePercent}%'),
                _row('Paid from', '${stats.minPayout} QPAY, after ${stats.confirmations} blocks'),
              ]),
            ),
            if (stats.blocks.isNotEmpty) ...[
              _title('Blocks found by the pool'),
              Panel(
                child: Column(children: [
                  for (final b in stats.blocks.take(8))
                    _row('${b.height}', '${formatQpay(b.reward)} QPAY · ${b.statusLabel}\n${_when(b.time)}'),
                ]),
              ),
            ],
          ],
          _title('Mine from a computer'),
          Panel(
            child: Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: [
              const Text(
                'This app shows figures only. Mining is done on a computer: point a CPU miner at the pool and use the address above as the user name. '
                'Mined coins are paid to that address and arrive in this wallet.',
                style: TextStyle(color: QpColors.muted, height: 1.5),
              ),
              const SizedBox(height: 12),
              _row('Server', poolStratumUrl),
              _row('Algorithm', 'yespower, N=2048, r=8, key "Quidpay-yespower-v1"'),
              _row('User name', 'your address, then .name of the computer'),
              _row('Password', 'x'),
              const SizedBox(height: 10),
              SelectableText(command, style: const TextStyle(fontFamily: monoFont, fontSize: 12, height: 1.5)),
              const SizedBox(height: 10),
              OutlinedButton.icon(
                icon: const Icon(Icons.copy, size: 18),
                label: const Text('Copy miner command'),
                onPressed: () => copyText(context, command, 'Command'),
              ),
            ]),
          ),
          const SizedBox(height: 14),
          const Text(
            'The pool can see which address is looked up. Anyone can look up any address there: what a pool owes is not private. '
            'The pool is run separately from this app; see $poolBaseUrl.',
            style: TextStyle(color: QpColors.muted, fontSize: 12.5, height: 1.5),
          ),
        ]),
      ),
    );
  }
}
