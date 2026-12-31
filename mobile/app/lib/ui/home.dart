// Copyright (c) 2026-present The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

import 'package:material_ui/material_ui.dart';

import '../app_controller.dart';
import '../core/network.dart';
import '../core/wallet.dart';
import 'activity.dart';
import 'coin.dart';
import 'receive.dart';
import 'send.dart';
import 'settings.dart';
import 'theme.dart';
import 'widgets.dart';

class HomeShell extends StatefulWidget {
  const HomeShell({super.key, required this.app});
  final AppController app;

  @override
  State<HomeShell> createState() => _HomeShellState();
}

class _HomeShellState extends State<HomeShell> {
  int _tab = 0;

  @override
  Widget build(BuildContext context) {
    final app = widget.app;
    final pages = [
      WalletTab(app: app, onSeeAll: () => setState(() => _tab = 1)),
      ActivityTab(app: app),
      CoinTab(app: app),
      SettingsTab(app: app),
    ];
    return Scaffold(
      body: QpBackground(child: SafeArea(bottom: false, child: IndexedStack(index: _tab, children: pages))),
      bottomNavigationBar: NavigationBar(
        selectedIndex: _tab,
        onDestinationSelected: (i) => setState(() => _tab = i),
        destinations: const [
          NavigationDestination(icon: Icon(Icons.account_balance_wallet_outlined), label: 'Wallet'),
          NavigationDestination(icon: Icon(Icons.receipt_long_outlined), label: 'Activity'),
          NavigationDestination(icon: Icon(Icons.hub_outlined), label: 'Quidpay'),
          NavigationDestination(icon: Icon(Icons.settings_outlined), label: 'Settings'),
        ],
      ),
    );
  }
}

class LinkBadge extends StatelessWidget {
  const LinkBadge({super.key, required this.app});
  final AppController app;

  @override
  Widget build(BuildContext context) {
    final (color, text) = switch (app.link) {
      LinkState.online => (QpColors.green, 'Connected · block ${app.engine?.tipHeight ?? 0}'),
      LinkState.syncing => (QpColors.gold, 'Updating…'),
      LinkState.connecting => (QpColors.gold, 'Connecting…'),
      LinkState.offline => (QpColors.red, 'Offline'),
    };
    return InkWell(
      borderRadius: BorderRadius.circular(99),
      onTap: app.link == LinkState.offline
          ? () {
              showMessage(context, app.linkError ?? 'Trying to reconnect…');
              app.reconnect();
            }
          : null,
      child: Container(
        padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 5),
        decoration: BoxDecoration(border: Border.all(color: QpColors.line), borderRadius: BorderRadius.circular(99)),
        child: Row(mainAxisSize: MainAxisSize.min, children: [
          Container(width: 8, height: 8, decoration: BoxDecoration(color: color, shape: BoxShape.circle)),
          const SizedBox(width: 7),
          Text(text, style: const TextStyle(fontSize: 12, color: QpColors.muted)),
        ]),
      ),
    );
  }
}

class WalletTab extends StatelessWidget {
  const WalletTab({super.key, required this.app, required this.onSeeAll});
  final AppController app;
  final VoidCallback onSeeAll;

  @override
  Widget build(BuildContext context) {
    final e = app.engine;
    if (e == null) return const Center(child: CircularProgressIndicator());
    final recent = e.history.take(5).toList();
    return RefreshIndicator(
      onRefresh: app.refresh,
      color: QpColors.cyan,
      backgroundColor: QpColors.panel,
      child: ListView(padding: const EdgeInsets.fromLTRB(20, 14, 20, 24), children: [
        Row(children: [
          ClipRRect(borderRadius: BorderRadius.circular(9), child: Image.asset('assets/logo.png', width: 34, height: 34)),
          const SizedBox(width: 10),
          const Text('QUIDPAY', style: TextStyle(fontWeight: FontWeight.w800, letterSpacing: 1.5, fontSize: 18)),
          const SizedBox(width: 8),
          Tag(app.net.isMain ? 'QPAY' : 'TEST'),
          const Spacer(),
        ]),
        const SizedBox(height: 10),
        Align(alignment: Alignment.centerLeft, child: LinkBadge(app: app)),
        const SizedBox(height: 14),
        _BalanceCard(engine: e, testNetwork: !app.net.isMain),
        const SizedBox(height: 14),
        Row(children: [
          Expanded(
            child: GradientButton(
              label: 'Receive',
              icon: Icons.south_west,
              onPressed: () => Navigator.push(context, MaterialPageRoute<void>(builder: (_) => ReceiveScreen(app: app))),
            ),
          ),
          const SizedBox(width: 12),
          Expanded(
            child: OutlinedButton.icon(
              icon: const Icon(Icons.north_east, size: 20),
              label: const Text('Send'),
              onPressed: () => Navigator.push(context, MaterialPageRoute<void>(builder: (_) => SendScreen(app: app))),
            ),
          ),
        ]),
        const SizedBox(height: 26),
        Row(children: [
          const Text('Recent activity', style: TextStyle(fontSize: 16, fontWeight: FontWeight.w700)),
          const Spacer(),
          if (e.history.length > recent.length) TextButton(onPressed: onSeeAll, child: const Text('See all')),
        ]),
        const SizedBox(height: 8),
        if (recent.isEmpty)
          const Panel(
            child: Text(
              'Nothing here yet. Tap Receive to get your address, then share it with whoever is paying you.',
              style: TextStyle(color: QpColors.muted),
            ),
          )
        else
          Panel(
            padding: EdgeInsets.zero,
            child: Column(children: [
              for (var i = 0; i < recent.length; i++) ...[
                if (i > 0) const Divider(),
                HistoryRow(item: recent[i], tip: e.tipHeight, app: app),
              ],
            ]),
          ),
      ]),
    );
  }
}

class _BalanceCard extends StatelessWidget {
  const _BalanceCard({required this.engine, required this.testNetwork});
  final WalletEngine engine;
  final bool testNetwork;

  @override
  Widget build(BuildContext context) {
    return Container(
      padding: const EdgeInsets.all(1.4),
      decoration: BoxDecoration(gradient: QpColors.gradient, borderRadius: BorderRadius.circular(22)),
      child: Container(
        padding: const EdgeInsets.fromLTRB(20, 20, 20, 18),
        decoration: BoxDecoration(color: QpColors.bg2, borderRadius: BorderRadius.circular(21)),
        child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
          Row(children: [
            Expanded(
              child: Text(testNetwork ? 'Balance (test coins, no value)' : 'Balance',
                  style: const TextStyle(color: QpColors.muted, fontSize: 13)),
            ),
            const CoinArt(size: 52),
          ]),
          const SizedBox(height: 6),
          FittedBox(
            fit: BoxFit.scaleDown,
            alignment: Alignment.centerLeft,
            child: Row(crossAxisAlignment: CrossAxisAlignment.baseline, textBaseline: TextBaseline.alphabetic, children: [
              GradientText(formatQpay(engine.balance), style: const TextStyle(fontSize: 38, fontWeight: FontWeight.w800)),
              const SizedBox(width: 8),
              const Text('QPAY', style: TextStyle(color: QpColors.muted, fontSize: 16, fontWeight: FontWeight.w600)),
            ]),
          ),
          if (engine.pending > 0) ...[
            const SizedBox(height: 8),
            Text('${formatQpay(engine.pending)} QPAY still confirming',
                style: const TextStyle(color: QpColors.gold, fontSize: 13)),
          ],
          if (engine.immature > 0) ...[
            const SizedBox(height: 4),
            Text('${formatQpay(engine.immature)} QPAY newly mined, spendable after 100 blocks',
                style: const TextStyle(color: QpColors.muted, fontSize: 13)),
          ],
        ]),
      ),
    );
  }
}
