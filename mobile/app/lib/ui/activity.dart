// Copyright (c) 2026-present The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

import 'package:material_ui/material_ui.dart';

import '../app_controller.dart';
import '../core/network.dart';
import '../core/wallet.dart';
import 'theme.dart';
import 'widgets.dart';

String _when(HistoryItem item) {
  final t = item.time;
  if (t == null) return item.confirmed ? 'Confirmed' : 'Waiting for a block';
  final d = DateTime.fromMillisecondsSinceEpoch(t * 1000);
  String two(int v) => v.toString().padLeft(2, '0');
  const months = ['Jan', 'Feb', 'Mar', 'Apr', 'May', 'Jun', 'Jul', 'Aug', 'Sep', 'Oct', 'Nov', 'Dec'];
  return '${d.day} ${months[d.month - 1]} ${d.year}, ${two(d.hour)}:${two(d.minute)}';
}

String _title(HistoryItem item) {
  if (item.coinbase) return 'Mined';
  if (item.delta >= 0) return 'Received';
  return item.fee != null && -item.delta == item.fee ? 'Moved within wallet' : 'Sent';
}

class HistoryRow extends StatelessWidget {
  const HistoryRow({super.key, required this.item, required this.tip, required this.app});
  final HistoryItem item;
  final int tip;
  final AppController app;

  @override
  Widget build(BuildContext context) {
    final incoming = item.delta >= 0;
    final color = incoming ? QpColors.green : QpColors.ink;
    return ListTile(
      contentPadding: const EdgeInsets.symmetric(horizontal: 14, vertical: 2),
      leading: CircleAvatar(
        radius: 19,
        backgroundColor: (incoming ? QpColors.green : QpColors.violet).withValues(alpha: 0.14),
        child: Icon(item.coinbase ? Icons.hardware_outlined : (incoming ? Icons.south_west : Icons.north_east),
            size: 18, color: incoming ? QpColors.green : QpColors.violet),
      ),
      title: Text(_title(item), style: const TextStyle(fontWeight: FontWeight.w600)),
      subtitle: Text(_when(item), style: TextStyle(color: item.confirmed ? QpColors.muted : QpColors.gold, fontSize: 12.5)),
      trailing: Text('${incoming ? '+' : '−'}${formatQpay(item.delta.abs())}',
          style: TextStyle(color: color, fontWeight: FontWeight.w700, fontSize: 15)),
      onTap: () => showModalBottomSheet<void>(
        context: context,
        isScrollControlled: true,
        builder: (_) => _Details(item: item, tip: tip, app: app),
      ),
    );
  }
}

class _Details extends StatelessWidget {
  const _Details({required this.item, required this.tip, required this.app});
  final HistoryItem item;
  final int tip;
  final AppController app;

  Widget _row(String k, String v, {Color? color}) => Padding(
        padding: const EdgeInsets.symmetric(vertical: 7),
        child: Row(crossAxisAlignment: CrossAxisAlignment.start, children: [
          SizedBox(width: 120, child: Text(k, style: const TextStyle(color: QpColors.muted))),
          Expanded(child: Text(v, textAlign: TextAlign.right, style: TextStyle(color: color, fontWeight: FontWeight.w600))),
        ]),
      );

  @override
  Widget build(BuildContext context) {
    final conf = item.confirmationsAt(tip);
    return SafeArea(
      child: Padding(
        padding: const EdgeInsets.fromLTRB(22, 22, 22, 16),
        child: Column(mainAxisSize: MainAxisSize.min, crossAxisAlignment: CrossAxisAlignment.stretch, children: [
          Text(_title(item), style: const TextStyle(fontSize: 20, fontWeight: FontWeight.w800)),
          const SizedBox(height: 10),
          _row('Amount', '${item.delta >= 0 ? '+' : '−'}${formatQpay(item.delta.abs(), trim: false)} QPAY',
              color: item.delta >= 0 ? QpColors.green : null),
          if (item.fee != null) _row('Network fee', '${formatQpay(item.fee!, trim: false)} QPAY'),
          _row('Status', conf == 0 ? 'Waiting for a block' : '$conf confirmation${conf == 1 ? '' : 's'}',
              color: conf == 0 ? QpColors.gold : QpColors.green),
          if (item.confirmed) _row('Block', '${item.height}'),
          _row('Date', _when(item)),
          const Divider(height: 22),
          const Text('Transaction id', style: TextStyle(color: QpColors.muted)),
          const SizedBox(height: 6),
          SelectableText(item.txid, style: const TextStyle(fontFamily: monoFont, fontSize: 12.5)),
          const SizedBox(height: 14),
          OutlinedButton.icon(
            icon: const Icon(Icons.copy, size: 18),
            label: const Text('Copy transaction id'),
            onPressed: () => copyText(context, item.txid, 'Transaction id'),
          ),
          if (app.net.explorerTxUrl.isNotEmpty) ...[
            const SizedBox(height: 8),
            const Text('Paste it into the explorer at quidpay.org to see it on the public ledger.',
                textAlign: TextAlign.center, style: TextStyle(color: QpColors.muted, fontSize: 12.5)),
          ],
        ]),
      ),
    );
  }
}

class ActivityTab extends StatelessWidget {
  const ActivityTab({super.key, required this.app});
  final AppController app;

  @override
  Widget build(BuildContext context) {
    final e = app.engine;
    if (e == null) return const SizedBox();
    return RefreshIndicator(
      onRefresh: app.refresh,
      color: QpColors.cyan,
      backgroundColor: QpColors.panel,
      child: ListView(padding: const EdgeInsets.fromLTRB(20, 18, 20, 24), children: [
        const Text('Activity', style: TextStyle(fontSize: 24, fontWeight: FontWeight.w800)),
        const SizedBox(height: 14),
        if (e.history.isEmpty)
          const Panel(child: Text('No payments yet.', style: TextStyle(color: QpColors.muted)))
        else
          Panel(
            padding: EdgeInsets.zero,
            child: Column(children: [
              for (var i = 0; i < e.history.length; i++) ...[
                if (i > 0) const Divider(),
                HistoryRow(item: e.history[i], tip: e.tipHeight, app: app),
              ],
            ]),
          ),
      ]),
    );
  }
}
