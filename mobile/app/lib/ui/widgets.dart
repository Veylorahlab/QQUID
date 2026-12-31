// Copyright (c) 2026-present The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';

import 'theme.dart';

/// The site's gradient call-to-action button.
class GradientButton extends StatelessWidget {
  const GradientButton({super.key, required this.label, required this.onPressed, this.icon, this.busy = false});
  final String label;
  final VoidCallback? onPressed;
  final IconData? icon;
  final bool busy;

  @override
  Widget build(BuildContext context) {
    final enabled = onPressed != null && !busy;
    return Opacity(
      opacity: enabled ? 1 : 0.45,
      child: Material(
        color: Colors.transparent,
        child: Ink(
          decoration: BoxDecoration(gradient: QpColors.gradient, borderRadius: BorderRadius.circular(14)),
          child: InkWell(
            borderRadius: BorderRadius.circular(14),
            onTap: enabled ? onPressed : null,
            child: SizedBox(
              height: 52,
              child: Center(
                child: busy
                    ? const SizedBox(
                        width: 22, height: 22, child: CircularProgressIndicator(strokeWidth: 2.5, color: QpColors.bg))
                    : Row(mainAxisSize: MainAxisSize.min, children: [
                        if (icon != null) ...[Icon(icon, color: QpColors.bg, size: 20), const SizedBox(width: 8)],
                        Text(label,
                            style: const TextStyle(color: QpColors.bg, fontWeight: FontWeight.w800, fontSize: 16)),
                      ]),
              ),
            ),
          ),
        ),
      ),
    );
  }
}

class GradientText extends StatelessWidget {
  const GradientText(this.text, {super.key, required this.style});
  final String text;
  final TextStyle style;

  @override
  Widget build(BuildContext context) => ShaderMask(
        blendMode: BlendMode.srcIn,
        shaderCallback: (r) => QpColors.gradient.createShader(r),
        child: Text(text, style: style),
      );
}

class Panel extends StatelessWidget {
  const Panel({super.key, required this.child, this.padding = const EdgeInsets.all(16)});
  final Widget child;
  final EdgeInsets padding;

  @override
  Widget build(BuildContext context) => Card(child: Padding(padding: padding, child: child));
}

/// Small pill label, as used for tags on the site.
class Tag extends StatelessWidget {
  const Tag(this.text, {super.key, this.color = QpColors.gold});
  final String text;
  final Color color;

  @override
  Widget build(BuildContext context) => Container(
        padding: const EdgeInsets.symmetric(horizontal: 9, vertical: 2),
        decoration: BoxDecoration(
          border: Border.all(color: color.withValues(alpha: 0.45)),
          borderRadius: BorderRadius.circular(99),
        ),
        child: Text(text, style: TextStyle(color: color, fontSize: 11, letterSpacing: 1.2, fontWeight: FontWeight.w600)),
      );
}

/// Page background with the site's soft glow.
/// The Quidpay coin artwork (assets/qpay-coin.png), square.
class CoinArt extends StatelessWidget {
  const CoinArt({super.key, required this.size});
  final double size;

  @override
  Widget build(BuildContext context) => Image.asset(
        'assets/qpay-coin.png',
        width: size,
        height: size,
        filterQuality: FilterQuality.medium,
        semanticLabel: 'The Quidpay coin',
      );
}

class QpBackground extends StatelessWidget {
  const QpBackground({super.key, required this.child});
  final Widget child;

  @override
  Widget build(BuildContext context) => DecoratedBox(
        decoration: const BoxDecoration(
          gradient: RadialGradient(
            center: Alignment(-0.8, -1.1),
            radius: 1.3,
            colors: [Color(0x338B7BFF), Color(0x00050816)],
          ),
        ),
        child: DecoratedBox(
          decoration: const BoxDecoration(
            gradient: RadialGradient(
              center: Alignment(1.1, -0.6),
              radius: 1.1,
              colors: [Color(0x227CF4FF), Color(0x00050816)],
            ),
          ),
          child: child,
        ),
      );
}

void copyText(BuildContext context, String text, String what) {
  Clipboard.setData(ClipboardData(text: text));
  ScaffoldMessenger.of(context)
    ..hideCurrentSnackBar()
    ..showSnackBar(SnackBar(content: Text('$what copied'), duration: const Duration(seconds: 2)));
}

void showMessage(BuildContext context, String text) {
  ScaffoldMessenger.of(context)
    ..hideCurrentSnackBar()
    ..showSnackBar(SnackBar(content: Text(text)));
}

String shortId(String s, [int keep = 10]) => s.length <= keep * 2 + 1 ? s : '${s.substring(0, keep)}…${s.substring(s.length - keep)}';

/// Six-digit PIN entry with its own keypad (the system keyboard is not
/// used, so nothing is suggested or stored by it).
class PinEntry extends StatefulWidget {
  const PinEntry({super.key, required this.title, this.subtitle, required this.onComplete, this.error, this.busy = false});
  final String title;
  final String? subtitle;
  final String? error;
  final bool busy;
  final ValueChanged<String> onComplete;

  @override
  State<PinEntry> createState() => PinEntryState();
}

class PinEntryState extends State<PinEntry> {
  String _pin = '';

  void clear() => setState(() => _pin = '');

  void _tap(String d) {
    if (widget.busy || _pin.length >= 6) return;
    HapticFeedback.selectionClick();
    setState(() => _pin += d);
    if (_pin.length == 6) {
      final p = _pin;
      Future<void>.delayed(const Duration(milliseconds: 120), () {
        if (mounted) setState(() => _pin = '');
        widget.onComplete(p);
      });
    }
  }

  void _back() {
    if (_pin.isNotEmpty) setState(() => _pin = _pin.substring(0, _pin.length - 1));
  }

  Widget _key(String label, {VoidCallback? onTap, IconData? icon}) => Expanded(
        child: Padding(
          padding: const EdgeInsets.all(6),
          child: AspectRatio(
            aspectRatio: 1.7,
            child: Material(
              color: label.isEmpty && icon == null ? Colors.transparent : QpColors.panel.withValues(alpha: 0.7),
              borderRadius: BorderRadius.circular(16),
              child: InkWell(
                borderRadius: BorderRadius.circular(16),
                onTap: onTap,
                child: Center(
                  child: icon != null
                      ? Icon(icon, color: QpColors.muted)
                      : Text(label, style: const TextStyle(fontSize: 24, fontWeight: FontWeight.w600)),
                ),
              ),
            ),
          ),
        ),
      );

  @override
  Widget build(BuildContext context) {
    return Column(mainAxisSize: MainAxisSize.min, children: [
      Text(widget.title, style: const TextStyle(fontSize: 20, fontWeight: FontWeight.w800)),
      if (widget.subtitle != null) ...[
        const SizedBox(height: 6),
        Text(widget.subtitle!, textAlign: TextAlign.center, style: const TextStyle(color: QpColors.muted)),
      ],
      const SizedBox(height: 22),
      Row(mainAxisAlignment: MainAxisAlignment.center, children: [
        for (var i = 0; i < 6; i++)
          Container(
            width: 14,
            height: 14,
            margin: const EdgeInsets.symmetric(horizontal: 7),
            decoration: BoxDecoration(
              shape: BoxShape.circle,
              gradient: i < _pin.length ? QpColors.gradient : null,
              border: i < _pin.length ? null : Border.all(color: QpColors.muted),
            ),
          ),
      ]),
      SizedBox(
        height: 34,
        child: Center(
          child: widget.busy
              ? const SizedBox(width: 18, height: 18, child: CircularProgressIndicator(strokeWidth: 2))
              : Text(widget.error ?? '', style: const TextStyle(color: QpColors.red)),
        ),
      ),
      for (final row in const [
        ['1', '2', '3'],
        ['4', '5', '6'],
        ['7', '8', '9'],
      ])
        Row(children: [for (final d in row) _key(d, onTap: () => _tap(d))]),
      Row(children: [
        _key(''),
        _key('0', onTap: () => _tap('0')),
        _key('', icon: Icons.backspace_outlined, onTap: _back),
      ]),
    ]);
  }
}

/// Asks for the PIN in a sheet and checks it with [check]. Returns true
/// when the right PIN was entered.
Future<bool> askPin(BuildContext context, Future<bool> Function(String) check, {String title = 'Enter your PIN'}) async {
  final ok = await showModalBottomSheet<bool>(
    context: context,
    isScrollControlled: true,
    builder: (ctx) => _PinSheet(title: title, check: check),
  );
  return ok ?? false;
}

class _PinSheet extends StatefulWidget {
  const _PinSheet({required this.title, required this.check});
  final String title;
  final Future<bool> Function(String) check;

  @override
  State<_PinSheet> createState() => _PinSheetState();
}

class _PinSheetState extends State<_PinSheet> {
  String? _error;
  bool _busy = false;

  @override
  Widget build(BuildContext context) => SafeArea(
        child: Padding(
          padding: const EdgeInsets.fromLTRB(24, 24, 24, 12),
          child: PinEntry(
            title: widget.title,
            error: _error,
            busy: _busy,
            onComplete: (pin) async {
              setState(() => _busy = true);
              final ok = await widget.check(pin);
              if (!context.mounted) return;
              if (ok) {
                Navigator.pop(context, true);
              } else {
                setState(() {
                  _busy = false;
                  _error = 'Wrong PIN.';
                });
              }
            },
          ),
        ),
      );
}
