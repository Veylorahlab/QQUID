// Copyright (c) 2026-present The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';
import 'package:mobile_scanner/mobile_scanner.dart';

import '../app_controller.dart';
import '../core/address.dart';
import '../core/network.dart';
import '../core/wallet.dart';
import 'theme.dart';
import 'widgets.dart';

class SendScreen extends StatefulWidget {
  const SendScreen({super.key, required this.app});
  final AppController app;

  @override
  State<SendScreen> createState() => _SendScreenState();
}

class _SendScreenState extends State<SendScreen> {
  final _address = TextEditingController();
  final _amount = TextEditingController();
  bool _sendAll = false;
  bool _busy = false;
  String? _error;

  @override
  void dispose() {
    _address.dispose();
    _amount.dispose();
    super.dispose();
  }

  void _applyCode(String code) {
    final p = parsePaymentCode(code);
    setState(() {
      _address.text = p.address;
      if (p.amount != null) {
        _amount.text = formatQpay(p.amount!);
        _sendAll = false;
      }
      _error = null;
    });
  }

  Future<void> _paste() async {
    final data = await Clipboard.getData(Clipboard.kTextPlain);
    final text = data?.text?.trim();
    if (text != null && text.isNotEmpty) _applyCode(text);
  }

  Future<void> _scan() async {
    final code = await Navigator.push<String>(context, MaterialPageRoute(builder: (_) => const ScanScreen()));
    if (code != null) _applyCode(code);
  }

  Future<void> _review() async {
    final app = widget.app;
    final e = app.engine;
    if (e == null) return;
    FocusScope.of(context).unfocus();
    if (app.link != LinkState.online) {
      setState(() => _error = 'The wallet is offline. Check your connection and try again.');
      return;
    }
    final amount = _sendAll ? 0 : parseQpay(_amount.text);
    if (amount == null) {
      setState(() => _error = 'Enter the amount as a number, for example 12.5');
      return;
    }
    setState(() {
      _busy = true;
      _error = null;
    });
    try {
      final rate = await e.suggestedFeeRate();
      final plan = e.plan(address: _address.text, amount: amount, feeRate: rate, sendAll: _sendAll);
      if (!mounted) return;
      setState(() => _busy = false);
      final txid = await showModalBottomSheet<String>(
        context: context,
        isScrollControlled: true,
        isDismissible: false,
        builder: (_) => _ReviewSheet(app: app, plan: plan, address: _address.text.trim()),
      );
      if (txid != null && mounted) {
        await Navigator.pushReplacement(context, MaterialPageRoute<void>(builder: (_) => _SentScreen(txid: txid, plan: plan)));
      }
    } on WalletError catch (err) {
      setState(() {
        _busy = false;
        _error = err.message;
      });
    } catch (_) {
      setState(() {
        _busy = false;
        _error = 'Something went wrong preparing the payment. Nothing was sent.';
      });
    }
  }

  @override
  Widget build(BuildContext context) {
    final e = widget.app.engine;
    final spendable = e?.spendable ?? 0;
    return Scaffold(
      appBar: AppBar(title: const Text('Send QPAY')),
      body: SafeArea(
        child: ListView(padding: const EdgeInsets.all(20), children: [
          TextField(
            controller: _address,
            minLines: 2,
            maxLines: 4,
            autocorrect: false,
            enableSuggestions: false,
            style: const TextStyle(fontFamily: monoFont, fontSize: 13),
            decoration: const InputDecoration(labelText: 'To address', hintText: 'qp1…', alignLabelWithHint: true),
            onChanged: (_) => setState(() => _error = null),
          ),
          const SizedBox(height: 10),
          Row(children: [
            Expanded(child: OutlinedButton.icon(icon: const Icon(Icons.qr_code_scanner, size: 20), label: const Text('Scan'), onPressed: _scan)),
            const SizedBox(width: 10),
            Expanded(child: OutlinedButton.icon(icon: const Icon(Icons.content_paste, size: 20), label: const Text('Paste'), onPressed: _paste)),
          ]),
          const SizedBox(height: 18),
          TextField(
            controller: _amount,
            enabled: !_sendAll,
            keyboardType: const TextInputType.numberWithOptions(decimal: true),
            inputFormatters: [FilteringTextInputFormatter.allow(RegExp(r'[0-9.]'))],
            style: const TextStyle(fontSize: 22, fontWeight: FontWeight.w700),
            decoration: InputDecoration(labelText: _sendAll ? 'Everything, less the network fee' : 'Amount', suffixText: 'QPAY'),
            onChanged: (_) => setState(() => _error = null),
          ),
          const SizedBox(height: 6),
          Row(children: [
            Expanded(child: Text('Available: ${formatQpay(spendable)} QPAY', style: const TextStyle(color: QpColors.muted, fontSize: 13))),
            const Text('Send all', style: TextStyle(color: QpColors.muted, fontSize: 13)),
            Switch(value: _sendAll, activeThumbColor: QpColors.cyan, onChanged: (v) => setState(() => _sendAll = v)),
          ]),
          if (_error != null) Padding(padding: const EdgeInsets.only(top: 6, bottom: 4), child: Text(_error!, style: const TextStyle(color: QpColors.red))),
          const SizedBox(height: 14),
          GradientButton(label: 'Review payment', busy: _busy, onPressed: _review),
          const SizedBox(height: 12),
          const Text('Payments cannot be reversed. Quidpay is a public ledger: amounts and addresses are visible to everyone.',
              style: TextStyle(color: QpColors.muted, fontSize: 12.5)),
        ]),
      ),
    );
  }
}

class _ReviewSheet extends StatefulWidget {
  const _ReviewSheet({required this.app, required this.plan, required this.address});
  final AppController app;
  final PaymentPlan plan;
  final String address;

  @override
  State<_ReviewSheet> createState() => _ReviewSheetState();
}

class _ReviewSheetState extends State<_ReviewSheet> {
  bool _sending = false;
  String? _error;

  Future<void> _confirm() async {
    final ok = await askPin(context, widget.app.confirmPin, title: 'PIN to send');
    if (!ok || !mounted) return;
    setState(() {
      _sending = true;
      _error = null;
    });
    try {
      final txid = await widget.app.pay(widget.plan);
      if (mounted) Navigator.pop(context, txid);
    } on WalletError catch (e) {
      if (mounted) {
        setState(() {
          _sending = false;
          _error = e.message;
        });
      }
    } catch (e) {
      // The server's own words explain a refusal best (for example a fee
      // that is too low), so they are shown as they came.
      if (mounted) {
        setState(() {
          _sending = false;
          _error = 'The network did not accept the payment: $e';
        });
      }
    }
  }

  Widget _row(String k, String v, {bool strong = false}) => Padding(
        padding: const EdgeInsets.symmetric(vertical: 6),
        child: Row(children: [
          Text(k, style: const TextStyle(color: QpColors.muted)),
          const Spacer(),
          Text(v, style: TextStyle(fontWeight: strong ? FontWeight.w800 : FontWeight.w600, fontSize: strong ? 17 : 14)),
        ]),
      );

  @override
  Widget build(BuildContext context) {
    final p = widget.plan;
    return SafeArea(
      child: Padding(
        padding: const EdgeInsets.fromLTRB(22, 22, 22, 16),
        child: Column(mainAxisSize: MainAxisSize.min, crossAxisAlignment: CrossAxisAlignment.stretch, children: [
          const Text('Check the payment', style: TextStyle(fontSize: 20, fontWeight: FontWeight.w800)),
          const SizedBox(height: 12),
          const Text('To', style: TextStyle(color: QpColors.muted)),
          const SizedBox(height: 4),
          Text(widget.address, style: const TextStyle(fontFamily: monoFont, fontSize: 12.5, height: 1.45)),
          const Divider(height: 24),
          _row('They receive', '${formatQpay(p.amount, trim: false)} QPAY'),
          _row('Network fee', '${formatQpay(p.fee, trim: false)} QPAY'),
          _row('Total', '${formatQpay(p.total, trim: false)} QPAY', strong: true),
          const SizedBox(height: 4),
          Text('${p.vsize} virtual bytes at ${p.feeRate} quidlet${p.feeRate == 1 ? '' : 's'} each',
              textAlign: TextAlign.right, style: const TextStyle(color: QpColors.muted, fontSize: 12)),
          for (final w in p.warnings) ...[
            const SizedBox(height: 10),
            Text(w, style: const TextStyle(color: QpColors.gold, fontSize: 12.5)),
          ],
          if (p.slowToSign) ...[
            const SizedBox(height: 10),
            const Text('This payment uses savings or vault coins. Signing can take up to a minute on a phone.',
                style: TextStyle(color: QpColors.gold, fontSize: 12.5)),
          ],
          if (_error != null) ...[
            const SizedBox(height: 10),
            Text(_error!, style: const TextStyle(color: QpColors.red)),
          ],
          const SizedBox(height: 16),
          GradientButton(label: _sending ? 'Signing…' : 'Send now', busy: _sending, onPressed: _confirm),
          const SizedBox(height: 8),
          TextButton(onPressed: _sending ? null : () => Navigator.pop(context), child: const Text('Cancel')),
        ]),
      ),
    );
  }
}

class _SentScreen extends StatelessWidget {
  const _SentScreen({required this.txid, required this.plan});
  final String txid;
  final PaymentPlan plan;

  @override
  Widget build(BuildContext context) {
    return Scaffold(
      body: QpBackground(
        child: SafeArea(
          child: Padding(
            padding: const EdgeInsets.all(24),
            child: Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: [
              const Spacer(),
              const Icon(Icons.check_circle_outline, color: QpColors.green, size: 84),
              const SizedBox(height: 16),
              const Text('Payment sent', textAlign: TextAlign.center, style: TextStyle(fontSize: 26, fontWeight: FontWeight.w800)),
              const SizedBox(height: 8),
              Text('${formatQpay(plan.amount)} QPAY is on its way. It is final once it is in a block, usually within a few minutes.',
                  textAlign: TextAlign.center, style: const TextStyle(color: QpColors.muted)),
              const SizedBox(height: 22),
              Panel(
                child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
                  const Text('Transaction id', style: TextStyle(color: QpColors.muted)),
                  const SizedBox(height: 6),
                  Text(txid, style: const TextStyle(fontFamily: monoFont, fontSize: 12.5)),
                ]),
              ),
              const SizedBox(height: 10),
              OutlinedButton.icon(
                  icon: const Icon(Icons.copy, size: 18),
                  label: const Text('Copy transaction id'),
                  onPressed: () => copyText(context, txid, 'Transaction id')),
              const Spacer(),
              GradientButton(label: 'Done', onPressed: () => Navigator.pop(context)),
            ]),
          ),
        ),
      ),
    );
  }
}

class ScanScreen extends StatefulWidget {
  const ScanScreen({super.key});

  @override
  State<ScanScreen> createState() => _ScanScreenState();
}

class _ScanScreenState extends State<ScanScreen> {
  bool _done = false;

  @override
  Widget build(BuildContext context) {
    return Scaffold(
      appBar: AppBar(title: const Text('Scan an address')),
      body: Stack(fit: StackFit.expand, children: [
        MobileScanner(
          onDetect: (capture) {
            if (_done) return;
            for (final b in capture.barcodes) {
              final v = b.rawValue;
              if (v != null && v.isNotEmpty) {
                _done = true;
                Navigator.pop(context, v);
                return;
              }
            }
          },
          errorBuilder: (context, error) => const Center(
            child: Padding(
              padding: EdgeInsets.all(28),
              child: Text(
                'The camera could not be opened. Allow camera access for Quidpay Wallet in your phone settings, or paste the address instead.',
                textAlign: TextAlign.center,
              ),
            ),
          ),
        ),
        Center(
          child: Container(
            width: 250,
            height: 250,
            decoration: BoxDecoration(border: Border.all(color: QpColors.cyan, width: 2.5), borderRadius: BorderRadius.circular(22)),
          ),
        ),
      ]),
    );
  }
}
