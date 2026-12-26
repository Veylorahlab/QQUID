// Copyright (c) 2026-present The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

import 'dart:math';
import 'dart:typed_data';

import 'package:material_ui/material_ui.dart';

import '../app_controller.dart';
import '../core/mnemonic.dart';
import 'theme.dart';
import 'widgets.dart';

class WelcomeScreen extends StatelessWidget {
  const WelcomeScreen({super.key, required this.app});
  final AppController app;

  @override
  Widget build(BuildContext context) {
    return Scaffold(
      body: QpBackground(
        child: SafeArea(
          child: Padding(
            padding: const EdgeInsets.all(24),
            child: Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: [
              const Spacer(),
              Center(child: ClipRRect(borderRadius: BorderRadius.circular(28), child: Image.asset('assets/logo.png', width: 112, height: 112))),
              const SizedBox(height: 22),
              const Center(child: Tag('THE QUANTUM COIN')),
              const SizedBox(height: 14),
              const Text('Money built for the',
                  textAlign: TextAlign.center, style: TextStyle(fontSize: 30, fontWeight: FontWeight.w800, height: 1.15)),
              const Center(
                  child: GradientText('quantum age.', style: TextStyle(fontSize: 30, fontWeight: FontWeight.w800, height: 1.15))),
              const SizedBox(height: 14),
              const Text(
                'Quidpay (QPAY) signs every payment with NIST post-quantum signatures from the very first block. Your keys stay with you, on this phone.',
                textAlign: TextAlign.center,
                style: TextStyle(color: QpColors.muted, fontSize: 15, height: 1.5),
              ),
              const Spacer(),
              GradientButton(
                label: 'Create a new wallet',
                onPressed: () => Navigator.push(context, MaterialPageRoute<void>(builder: (_) => CreateScreen(app: app))),
              ),
              const SizedBox(height: 12),
              OutlinedButton(
                onPressed: () => Navigator.push(context, MaterialPageRoute<void>(builder: (_) => RestoreScreen(app: app))),
                child: const Text('I already have a recovery phrase'),
              ),
              const SizedBox(height: 14),
              const Text(
                'Designed to resist known quantum attacks. The node was independently audited at version 1.0.0; this app was not part of that audit.',
                textAlign: TextAlign.center,
                style: TextStyle(color: QpColors.muted, fontSize: 12),
              ),
            ]),
          ),
        ),
      ),
    );
  }
}

class _WordGrid extends StatelessWidget {
  const _WordGrid(this.words);
  final List<String> words;

  @override
  Widget build(BuildContext context) => GridView.count(
        crossAxisCount: 2,
        shrinkWrap: true,
        physics: const NeverScrollableScrollPhysics(),
        childAspectRatio: 4.2,
        mainAxisSpacing: 8,
        crossAxisSpacing: 8,
        children: [
          for (var i = 0; i < words.length; i++)
            Container(
              padding: const EdgeInsets.symmetric(horizontal: 12),
              decoration: BoxDecoration(
                color: QpColors.bg2,
                border: Border.all(color: QpColors.line),
                borderRadius: BorderRadius.circular(12),
              ),
              child: Row(children: [
                SizedBox(width: 26, child: Text('${i + 1}', style: const TextStyle(color: QpColors.muted, fontSize: 12))),
                Text(words[i], style: const TextStyle(fontFamily: monoFont, fontSize: 15, fontWeight: FontWeight.w600)),
              ]),
            ),
        ],
      );
}

/// Shows the 24 words. Also used from Settings to show them again.
class PhraseView extends StatelessWidget {
  const PhraseView({super.key, required this.words});
  final List<String> words;

  @override
  Widget build(BuildContext context) => Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: [
        const Panel(
          child: Row(crossAxisAlignment: CrossAxisAlignment.start, children: [
            Icon(Icons.shield_outlined, color: QpColors.gold),
            SizedBox(width: 12),
            Expanded(
              child: Text(
                'Write these 24 words on paper, in order, and keep the paper somewhere only you can reach. '
                'Anyone who has the words can take the coins. If you lose this phone and the words, the coins are gone for good. '
                'Nobody from Quidpay will ever ask for them.',
                style: TextStyle(fontSize: 13.5, height: 1.5),
              ),
            ),
          ]),
        ),
        const SizedBox(height: 16),
        _WordGrid(words),
      ]);
}

class CreateScreen extends StatefulWidget {
  const CreateScreen({super.key, required this.app});
  final AppController app;

  @override
  State<CreateScreen> createState() => _CreateScreenState();
}

class _CreateScreenState extends State<CreateScreen> {
  late final Uint8List _seed = Mnemonic.randomSeed();
  late final List<String> _words = widget.app.mnemonic.encode(_seed);

  @override
  Widget build(BuildContext context) {
    return Scaffold(
      appBar: AppBar(title: const Text('Your recovery phrase')),
      body: SafeArea(
        child: ListView(padding: const EdgeInsets.all(20), children: [
          PhraseView(words: _words),
          const SizedBox(height: 20),
          GradientButton(
            label: 'I have written them down',
            onPressed: () => Navigator.push(
                context,
                MaterialPageRoute<void>(
                    builder: (_) => _ConfirmScreen(app: widget.app, seed: _seed, words: _words))),
          ),
        ]),
      ),
    );
  }
}

class _ConfirmScreen extends StatefulWidget {
  const _ConfirmScreen({required this.app, required this.seed, required this.words});
  final AppController app;
  final Uint8List seed;
  final List<String> words;

  @override
  State<_ConfirmScreen> createState() => _ConfirmScreenState();
}

class _ConfirmScreenState extends State<_ConfirmScreen> {
  late final List<int> _ask;
  late final List<TextEditingController> _ctl;
  String? _error;

  @override
  void initState() {
    super.initState();
    final rng = Random.secure();
    final picks = <int>{};
    while (picks.length < 3) {
      picks.add(rng.nextInt(24));
    }
    _ask = picks.toList()..sort();
    _ctl = [for (final _ in _ask) TextEditingController()];
  }

  @override
  void dispose() {
    for (final c in _ctl) {
      c.dispose();
    }
    super.dispose();
  }

  void _check() {
    for (var i = 0; i < _ask.length; i++) {
      if (_ctl[i].text.trim().toLowerCase() != widget.words[_ask[i]]) {
        setState(() => _error = 'Word ${_ask[i] + 1} does not match. Check your paper and try again.');
        return;
      }
    }
    Navigator.push(context, MaterialPageRoute<void>(builder: (_) => SetPinScreen(app: widget.app, seed: widget.seed)));
  }

  @override
  Widget build(BuildContext context) {
    return Scaffold(
      appBar: AppBar(title: const Text('Check your paper')),
      body: SafeArea(
        child: ListView(padding: const EdgeInsets.all(20), children: [
          const Text('Type these three words from your paper to make sure the copy is right.',
              style: TextStyle(color: QpColors.muted)),
          const SizedBox(height: 16),
          for (var i = 0; i < _ask.length; i++) ...[
            TextField(
              controller: _ctl[i],
              autocorrect: false,
              enableSuggestions: false,
              textInputAction: i == _ask.length - 1 ? TextInputAction.done : TextInputAction.next,
              style: const TextStyle(fontFamily: monoFont),
              decoration: InputDecoration(labelText: 'Word ${_ask[i] + 1}'),
            ),
            const SizedBox(height: 12),
          ],
          if (_error != null) Padding(padding: const EdgeInsets.only(bottom: 12), child: Text(_error!, style: const TextStyle(color: QpColors.red))),
          GradientButton(label: 'Continue', onPressed: _check),
        ]),
      ),
    );
  }
}

class RestoreScreen extends StatefulWidget {
  const RestoreScreen({super.key, required this.app});
  final AppController app;

  @override
  State<RestoreScreen> createState() => _RestoreScreenState();
}

class _RestoreScreenState extends State<RestoreScreen> {
  final _ctl = TextEditingController();
  String? _error;

  @override
  void dispose() {
    _ctl.dispose();
    super.dispose();
  }

  int get _count => _ctl.text.trim().isEmpty ? 0 : _ctl.text.trim().split(RegExp(r'\s+')).length;

  void _restore() {
    final words = _ctl.text.toLowerCase().trim().split(RegExp(r'\s+'));
    if (words.length != 24) {
      setState(() => _error = 'A recovery phrase has 24 words. You have entered ${words.length}.');
      return;
    }
    for (var i = 0; i < words.length; i++) {
      if (!widget.app.mnemonic.isWord(words[i])) {
        setState(() => _error = 'Word ${i + 1} ("${words[i]}") is not in the word list. Check the spelling.');
        return;
      }
    }
    final seed = widget.app.mnemonic.decode(words.join(' '));
    if (seed == null) {
      setState(() => _error = 'These words do not form a valid phrase. Check the order and each word.');
      return;
    }
    Navigator.push(context, MaterialPageRoute<void>(builder: (_) => SetPinScreen(app: widget.app, seed: seed)));
  }

  @override
  Widget build(BuildContext context) {
    return Scaffold(
      appBar: AppBar(title: const Text('Restore a wallet')),
      body: SafeArea(
        child: ListView(padding: const EdgeInsets.all(20), children: [
          const Text('Type the 24 words of your recovery phrase, in order, with a space between each.',
              style: TextStyle(color: QpColors.muted)),
          const SizedBox(height: 14),
          TextField(
            controller: _ctl,
            minLines: 5,
            maxLines: 8,
            autocorrect: false,
            enableSuggestions: false,
            keyboardType: TextInputType.visiblePassword,
            style: const TextStyle(fontFamily: monoFont, height: 1.6),
            decoration: const InputDecoration(hintText: 'word1 word2 word3 …'),
            onChanged: (_) => setState(() => _error = null),
          ),
          const SizedBox(height: 8),
          Text('$_count of 24 words', style: const TextStyle(color: QpColors.muted, fontSize: 12.5)),
          if (_error != null) Padding(padding: const EdgeInsets.only(top: 10), child: Text(_error!, style: const TextStyle(color: QpColors.red))),
          const SizedBox(height: 18),
          GradientButton(label: 'Restore', onPressed: _restore),
        ]),
      ),
    );
  }
}

class SetPinScreen extends StatefulWidget {
  const SetPinScreen({super.key, required this.app, this.seed});
  final AppController app;

  /// Null when only the PIN is being changed.
  final Uint8List? seed;

  @override
  State<SetPinScreen> createState() => _SetPinScreenState();
}

class _SetPinScreenState extends State<SetPinScreen> {
  String? _first;
  String? _error;
  bool _busy = false;

  Future<void> _onPin(String pin) async {
    if (_first == null) {
      setState(() {
        _first = pin;
        _error = null;
      });
      return;
    }
    if (pin != _first) {
      setState(() {
        _first = null;
        _error = 'The two PINs were different. Start again.';
      });
      return;
    }
    setState(() => _busy = true);
    final seed = widget.seed;
    if (seed != null) {
      await widget.app.createWallet(seed, pin);
    } else {
      await widget.app.changePin(pin);
    }
    if (mounted) Navigator.of(context).popUntil((r) => r.isFirst);
  }

  @override
  Widget build(BuildContext context) {
    return Scaffold(
      appBar: AppBar(title: const Text('Choose a PIN')),
      body: SafeArea(
        child: Center(
          child: SingleChildScrollView(
            padding: const EdgeInsets.all(24),
            child: PinEntry(
              title: _first == null ? 'Choose a 6-digit PIN' : 'Enter it once more',
              subtitle: 'The PIN opens the app and confirms payments.',
              error: _error,
              busy: _busy,
              onComplete: _onPin,
            ),
          ),
        ),
      ),
    );
  }
}

class LockScreen extends StatefulWidget {
  const LockScreen({super.key, required this.app});
  final AppController app;

  @override
  State<LockScreen> createState() => _LockScreenState();
}

class _LockScreenState extends State<LockScreen> {
  String? _error;
  bool _busy = false;

  @override
  Widget build(BuildContext context) {
    return Scaffold(
      body: QpBackground(
        child: SafeArea(
          child: Center(
            child: SingleChildScrollView(
              padding: const EdgeInsets.all(24),
              child: Column(children: [
                ClipRRect(borderRadius: BorderRadius.circular(20), child: Image.asset('assets/logo.png', width: 72, height: 72)),
                const SizedBox(height: 20),
                PinEntry(
                  title: 'Quidpay Wallet',
                  subtitle: 'Enter your PIN',
                  error: _error,
                  busy: _busy,
                  onComplete: (pin) async {
                    setState(() => _busy = true);
                    final err = await widget.app.unlock(pin);
                    if (mounted) {
                      setState(() {
                        _busy = false;
                        _error = err;
                      });
                    }
                  },
                ),
                TextButton(
                  onPressed: () => showDialog<void>(
                    context: context,
                    builder: (ctx) => AlertDialog(
                      title: const Text('Forgot your PIN?'),
                      content: const Text(
                          'The PIN cannot be recovered. You can remove the wallet from this phone and restore it with your 24-word recovery phrase, then choose a new PIN.\n\nWithout the recovery phrase the coins cannot be reached again.'),
                      actions: [
                        TextButton(onPressed: () => Navigator.pop(ctx), child: const Text('Cancel')),
                        TextButton(
                          onPressed: () {
                            Navigator.pop(ctx);
                            widget.app.eraseWallet();
                          },
                          child: const Text('Remove wallet', style: TextStyle(color: QpColors.red)),
                        ),
                      ],
                    ),
                  ),
                  child: const Text('Forgot PIN?'),
                ),
              ]),
            ),
          ),
        ),
      ),
    );
  }
}
