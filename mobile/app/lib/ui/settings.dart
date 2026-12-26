// Copyright (c) 2026-present The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

import 'package:material_ui/material_ui.dart';

import '../app_controller.dart';
import '../core/network.dart';
import 'onboarding.dart';
import 'theme.dart';
import 'widgets.dart';

const String appVersion = '1.1.0';

class SettingsTab extends StatelessWidget {
  const SettingsTab({super.key, required this.app});
  final AppController app;

  Future<void> _showPhrase(BuildContext context) async {
    if (!await askPin(context, app.confirmPin, title: 'PIN to show the phrase')) return;
    if (!context.mounted) return;
    final words = app.recoveryWords();
    await Navigator.push(
      context,
      MaterialPageRoute<void>(
        builder: (_) => Scaffold(
          appBar: AppBar(title: const Text('Recovery phrase')),
          body: SafeArea(child: ListView(padding: const EdgeInsets.all(20), children: [PhraseView(words: words)])),
        ),
      ),
    );
  }

  Future<void> _changePin(BuildContext context) async {
    if (!await askPin(context, app.confirmPin, title: 'Current PIN')) return;
    if (!context.mounted) return;
    await Navigator.push(context, MaterialPageRoute<void>(builder: (_) => SetPinScreen(app: app)));
    if (context.mounted) showMessage(context, 'PIN changed');
  }

  Future<void> _server(BuildContext context) async {
    final ctl = TextEditingController(text: app.usingCustomServer ? app.serverText : '');
    String? error;
    await showDialog<void>(
      context: context,
      builder: (ctx) => StatefulBuilder(
        builder: (ctx, setState) => AlertDialog(
          title: const Text('Wallet server'),
          content: Column(mainAxisSize: MainAxisSize.min, crossAxisAlignment: CrossAxisAlignment.start, children: [
            Text(
                'The wallet asks this server for balances and hands it signed payments. It never receives your keys. '
                'Leave empty to use the standard one (${app.net.defaultServer}).',
                style: const TextStyle(color: QpColors.muted, fontSize: 13)),
            const SizedBox(height: 12),
            TextField(
              controller: ctl,
              autocorrect: false,
              enableSuggestions: false,
              decoration: InputDecoration(hintText: 'host:port', errorText: error, errorMaxLines: 3),
            ),
          ]),
          actions: [
            TextButton(onPressed: () => Navigator.pop(ctx), child: const Text('Cancel')),
            TextButton(
              onPressed: () async {
                final err = await app.setServer(ctl.text);
                if (err == null) {
                  if (ctx.mounted) Navigator.pop(ctx);
                } else {
                  setState(() => error = err);
                }
              },
              child: const Text('Save'),
            ),
          ],
        ),
      ),
    );
  }

  Future<void> _network(BuildContext context) async {
    final choice = await showDialog<QuidpayNetwork>(
      context: context,
      builder: (ctx) => SimpleDialog(
        title: const Text('Network'),
        children: [
          for (final n in const [QuidpayNetwork.mainnet, QuidpayNetwork.testnet, QuidpayNetwork.regtest])
            SimpleDialogOption(
              onPressed: () => Navigator.pop(ctx, n),
              child: Padding(
                padding: const EdgeInsets.symmetric(vertical: 6),
                child: Row(children: [
                  Icon(n.id == app.net.id ? Icons.radio_button_checked : Icons.radio_button_off,
                      color: QpColors.cyan, size: 20),
                  const SizedBox(width: 12),
                  Expanded(child: Text(n.choiceLabel)),
                ]),
              ),
            ),
        ],
      ),
    );
    if (choice != null) await app.setNetwork(choice);
  }

  Future<void> _erase(BuildContext context) async {
    final sure = await showDialog<bool>(
      context: context,
      builder: (ctx) => AlertDialog(
        title: const Text('Remove wallet from this phone?'),
        content: const Text(
            'Your coins stay on the network, but this phone will forget the wallet. You can only get it back with your 24-word recovery phrase.\n\nMake sure you have the phrase on paper first.'),
        actions: [
          TextButton(onPressed: () => Navigator.pop(ctx, false), child: const Text('Cancel')),
          TextButton(onPressed: () => Navigator.pop(ctx, true), child: const Text('Remove', style: TextStyle(color: QpColors.red))),
        ],
      ),
    );
    if (sure != true || !context.mounted) return;
    if (!await askPin(context, app.confirmPin, title: 'PIN to remove the wallet')) return;
    await app.eraseWallet();
  }

  Widget _tile(IconData icon, String title, String? subtitle, VoidCallback onTap, {Color? color}) => ListTile(
        leading: Icon(icon, color: color ?? QpColors.cyan),
        title: Text(title, style: TextStyle(fontWeight: FontWeight.w600, color: color)),
        subtitle: subtitle == null ? null : Text(subtitle, style: const TextStyle(color: QpColors.muted, fontSize: 12.5)),
        trailing: const Icon(Icons.chevron_right, color: QpColors.muted),
        onTap: onTap,
      );

  @override
  Widget build(BuildContext context) {
    return ListView(padding: const EdgeInsets.fromLTRB(20, 18, 20, 28), children: [
      const Text('Settings', style: TextStyle(fontSize: 24, fontWeight: FontWeight.w800)),
      const SizedBox(height: 14),
      Panel(
        padding: const EdgeInsets.symmetric(vertical: 4),
        child: Column(children: [
          _tile(Icons.key_outlined, 'Show recovery phrase', 'The 24 words that restore this wallet', () => _showPhrase(context)),
          const Divider(),
          _tile(Icons.pin_outlined, 'Change PIN', null, () => _changePin(context)),
          const Divider(),
          _tile(Icons.lock_outline, 'Lock now', null, app.lock),
        ]),
      ),
      const SizedBox(height: 14),
      Panel(
        padding: const EdgeInsets.symmetric(vertical: 4),
        child: Column(children: [
          _tile(Icons.public, 'Network', app.net.choiceLabel, () => _network(context)),
          const Divider(),
          _tile(Icons.dns_outlined, 'Wallet server', app.serverText, () => _server(context)),
        ]),
      ),
      const SizedBox(height: 14),
      Panel(
        padding: const EdgeInsets.symmetric(vertical: 4),
        child: _tile(Icons.delete_outline, 'Remove wallet from this phone', null, () => _erase(context), color: QpColors.red),
      ),
      const SizedBox(height: 22),
      const Panel(
        child: Text(
          'Protect your coins. This app keeps your keys on this phone only. Nobody from Quidpay will ever ask for your recovery words or PIN. '
          'Restore on a computer: the 24 words decode to the wallet seed used by the desktop wallet.',
          style: TextStyle(color: QpColors.muted, fontSize: 13, height: 1.5),
        ),
      ),
      const SizedBox(height: 16),
      const Center(
        child: Text('Quidpay Wallet $appVersion · open source, MIT licence', style: TextStyle(color: QpColors.muted, fontSize: 12.5)),
      ),
    ]);
  }
}
