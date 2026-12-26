// Copyright (c) 2026-present The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

import 'package:material_ui/material_ui.dart';
import 'package:qr_flutter/qr_flutter.dart';

import '../app_controller.dart';
import '../core/keys.dart';
import 'theme.dart';
import 'widgets.dart';

class ReceiveScreen extends StatefulWidget {
  const ReceiveScreen({super.key, required this.app});
  final AppController app;

  @override
  State<ReceiveScreen> createState() => _ReceiveScreenState();
}

class _ReceiveScreenState extends State<ReceiveScreen> {
  AddressKind _kind = AddressKind.everyday;

  @override
  Widget build(BuildContext context) {
    final app = widget.app;
    return ListenableBuilder(
      listenable: app,
      builder: (context, _) {
        final e = app.engine;
        if (e == null) return const Scaffold();
        // The kinds with a hash-based key take a few seconds to make the first time.
        final ready = e.hasAddresses(_kind);
        final address = ready ? e.receiveScript(_kind).address(app.net) : '';
        return Scaffold(
          appBar: AppBar(title: const Text('Receive QPAY')),
          body: SafeArea(
            child: ListView(padding: const EdgeInsets.all(20), children: [
              if (ready)
                Center(
                  child: Container(
                    padding: const EdgeInsets.all(14),
                    decoration: BoxDecoration(color: Colors.white, borderRadius: BorderRadius.circular(20)),
                    child: QrImageView(
                      data: 'quidpay:$address',
                      size: 232,
                      errorCorrectionLevel: QrErrorCorrectLevel.M,
                      backgroundColor: Colors.white,
                    ),
                  ),
                ),
              const SizedBox(height: 18),
              Panel(
                child: Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: [
                  Row(children: [
                    const Text('Your address', style: TextStyle(color: QpColors.muted)),
                    const Spacer(),
                    Tag(_kind.algorithm, color: QpColors.cyan),
                  ]),
                  const SizedBox(height: 8),
                  if (ready)
                    SelectableText(address, style: const TextStyle(fontFamily: monoFont, fontSize: 13, height: 1.5))
                  else
                    const Text('Making the keys for this kind of address. This takes a moment the first time.',
                        style: TextStyle(color: QpColors.muted, fontSize: 13, height: 1.5)),
                ]),
              ),
              const SizedBox(height: 12),
              if (ready)
                GradientButton(label: 'Copy address', icon: Icons.copy, onPressed: () => copyText(context, address, 'Address')),
              const SizedBox(height: 10),
              const Text(
                'Quidpay addresses are long because they carry a 512-bit hash. Always copy or scan, never type. '
                'A fresh address is shown after each payment arrives. Give each payer a new one: '
                'an address that was used before has less protection if a signature scheme is ever weakened.',
                style: TextStyle(color: QpColors.muted, fontSize: 12.5),
              ),
              const SizedBox(height: 22),
              const Text('Kind of address', style: TextStyle(fontWeight: FontWeight.w700, fontSize: 15)),
              const SizedBox(height: 8),
              Panel(
                padding: const EdgeInsets.symmetric(vertical: 4),
                child: RadioGroup<AddressKind>(
                  groupValue: _kind,
                  onChanged: (s) => setState(() => _kind = s ?? _kind),
                  child: Column(children: [
                    for (final s in AddressKind.values)
                      RadioListTile<AddressKind>(
                        value: s,
                        activeColor: QpColors.cyan,
                        title: Text(s.title, style: const TextStyle(fontWeight: FontWeight.w600)),
                        subtitle: Text('${s.algorithm}. ${s.blurb}', style: const TextStyle(color: QpColors.muted, fontSize: 12.5)),
                      ),
                  ]),
                ),
              ),
              const SizedBox(height: 10),
              const Text(
                'Everyday and large-amount addresses carry a second, hash-based recovery key that can move the coins '
                'if lattice signatures are ever switched off. A vault address needs both kinds of signature for every spend.',
                style: TextStyle(color: QpColors.muted, fontSize: 12.5),
              ),
            ]),
          ),
        );
      },
    );
  }
}
