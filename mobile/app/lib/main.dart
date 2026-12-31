// Copyright (c) 2026-present The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';

import 'app_controller.dart';
import 'ui/home.dart';
import 'ui/onboarding.dart';
import 'ui/theme.dart';
import 'ui/widgets.dart';

void main() {
  WidgetsFlutterBinding.ensureInitialized();
  SystemChrome.setPreferredOrientations([DeviceOrientation.portraitUp, DeviceOrientation.portraitDown]);
  runApp(const QuidpayWalletApp());
}

class QuidpayWalletApp extends StatefulWidget {
  const QuidpayWalletApp({super.key});

  @override
  State<QuidpayWalletApp> createState() => _QuidpayWalletAppState();
}

class _QuidpayWalletAppState extends State<QuidpayWalletApp> with WidgetsBindingObserver {
  final AppController _app = AppController();
  final GlobalKey<NavigatorState> _nav = GlobalKey<NavigatorState>();
  AppStage? _lastStage;

  @override
  void initState() {
    super.initState();
    WidgetsBinding.instance.addObserver(this);
    _app.addListener(_onChange);
    _app.init();
  }

  void _onChange() {
    // Leaving the unlocked state closes any screen left open on top.
    if (_lastStage == AppStage.unlocked && _app.stage != AppStage.unlocked) {
      _nav.currentState?.popUntil((r) => r.isFirst);
    }
    _lastStage = _app.stage;
  }

  @override
  void dispose() {
    WidgetsBinding.instance.removeObserver(this);
    _app.removeListener(_onChange);
    super.dispose();
  }

  @override
  void didChangeAppLifecycleState(AppLifecycleState state) {
    if (state == AppLifecycleState.paused || state == AppLifecycleState.hidden) {
      _app.onBackground();
    } else if (state == AppLifecycleState.resumed) {
      _app.onForeground();
    }
  }

  @override
  Widget build(BuildContext context) {
    return MaterialApp(
      title: 'Quidpay Wallet',
      debugShowCheckedModeBanner: false,
      navigatorKey: _nav,
      theme: quidpayTheme(),
      home: ListenableBuilder(
        listenable: _app,
        builder: (context, _) => switch (_app.stage) {
          AppStage.loading => const Scaffold(
              body: Center(
                child: Column(mainAxisSize: MainAxisSize.min, children: [
                  CoinArt(size: 200),
                  SizedBox(height: 24),
                  SizedBox(width: 26, height: 26, child: CircularProgressIndicator(strokeWidth: 2.5)),
                ]),
              ),
            ),
          AppStage.onboarding => WelcomeScreen(app: _app),
          AppStage.locked => LockScreen(app: _app),
          AppStage.unlocked => HomeShell(app: _app),
        },
      ),
    );
  }
}
