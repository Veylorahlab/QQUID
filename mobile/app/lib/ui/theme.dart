// Copyright (c) 2026-present The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

import 'package:material_ui/material_ui.dart';

/// Colours of quidpay.org (website/public/style.css).
class QpColors {
  static const bg = Color(0xFF050816);
  static const bg2 = Color(0xFF0A1030);
  static const panel = Color(0xFF111A42);
  static const ink = Color(0xFFEEF1FF);
  static const muted = Color(0xFFA6AED6);
  static const line = Color(0x2E8C9BFF);
  static const cyan = Color(0xFF7CF4FF);
  static const violet = Color(0xFF8B7BFF);
  static const pink = Color(0xFFFF7AD9);
  static const gold = Color(0xFFFFD36B);
  static const green = Color(0xFF6DFFB0);
  static const red = Color(0xFFFF7A8A);

  static const gradient = LinearGradient(
    begin: Alignment.centerLeft,
    end: Alignment.centerRight,
    colors: [cyan, violet, pink],
    stops: [0, 0.55, 1],
  );
}

const String monoFont = 'monospace';

ThemeData quidpayTheme() {
  const scheme = ColorScheme.dark(
    primary: QpColors.violet,
    onPrimary: QpColors.bg,
    secondary: QpColors.cyan,
    onSecondary: QpColors.bg,
    tertiary: QpColors.pink,
    surface: QpColors.bg,
    onSurface: QpColors.ink,
    surfaceContainer: QpColors.panel,
    surfaceContainerHigh: QpColors.panel,
    surfaceContainerHighest: QpColors.panel,
    outline: QpColors.line,
    outlineVariant: QpColors.line,
    error: QpColors.red,
    onError: QpColors.bg,
  );
  final base = ThemeData(useMaterial3: true, brightness: Brightness.dark, colorScheme: scheme);
  // Start from the platform's own text styles so every label keeps the
  // system font.
  final title = base.textTheme.titleLarge!;
  final label = base.textTheme.labelLarge!;
  return ThemeData(
    useMaterial3: true,
    brightness: Brightness.dark,
    colorScheme: scheme,
    scaffoldBackgroundColor: QpColors.bg,
    appBarTheme: AppBarTheme(
      backgroundColor: QpColors.bg,
      surfaceTintColor: Colors.transparent,
      foregroundColor: QpColors.ink,
      elevation: 0,
      centerTitle: false,
      titleTextStyle: title.copyWith(color: QpColors.ink, fontSize: 19, fontWeight: FontWeight.w800, letterSpacing: 0.4),
    ),
    navigationBarTheme: NavigationBarThemeData(
      backgroundColor: QpColors.bg2,
      surfaceTintColor: Colors.transparent,
      indicatorColor: QpColors.violet.withValues(alpha: 0.22),
      labelTextStyle: WidgetStateProperty.all(const TextStyle(fontSize: 12, color: QpColors.muted)),
      iconTheme: WidgetStateProperty.resolveWith(
          (s) => IconThemeData(color: s.contains(WidgetState.selected) ? QpColors.cyan : QpColors.muted)),
    ),
    cardTheme: CardThemeData(
      color: QpColors.panel.withValues(alpha: 0.72),
      elevation: 0,
      margin: EdgeInsets.zero,
      shape: RoundedRectangleBorder(
        borderRadius: BorderRadius.circular(18),
        side: const BorderSide(color: QpColors.line),
      ),
    ),
    inputDecorationTheme: InputDecorationTheme(
      filled: true,
      fillColor: QpColors.bg2,
      labelStyle: const TextStyle(color: QpColors.muted),
      hintStyle: const TextStyle(color: QpColors.muted),
      border: OutlineInputBorder(borderRadius: BorderRadius.circular(14), borderSide: const BorderSide(color: QpColors.line)),
      enabledBorder:
          OutlineInputBorder(borderRadius: BorderRadius.circular(14), borderSide: const BorderSide(color: QpColors.line)),
      focusedBorder: OutlineInputBorder(
          borderRadius: BorderRadius.circular(14), borderSide: const BorderSide(color: QpColors.violet, width: 1.5)),
    ),
    outlinedButtonTheme: OutlinedButtonThemeData(
      style: OutlinedButton.styleFrom(
        foregroundColor: QpColors.ink,
        side: const BorderSide(color: QpColors.line),
        minimumSize: const Size.fromHeight(52),
        shape: RoundedRectangleBorder(borderRadius: BorderRadius.circular(14)),
        textStyle: label.copyWith(fontSize: 16, fontWeight: FontWeight.w600),
      ),
    ),
    textButtonTheme: TextButtonThemeData(style: TextButton.styleFrom(foregroundColor: QpColors.cyan)),
    dividerTheme: const DividerThemeData(color: QpColors.line, thickness: 1, space: 1),
    snackBarTheme: const SnackBarThemeData(
      backgroundColor: QpColors.panel,
      contentTextStyle: TextStyle(color: QpColors.ink),
      behavior: SnackBarBehavior.floating,
    ),
    dialogTheme: DialogThemeData(
      backgroundColor: QpColors.panel,
      surfaceTintColor: Colors.transparent,
      shape: RoundedRectangleBorder(borderRadius: BorderRadius.circular(18)),
    ),
    bottomSheetTheme: const BottomSheetThemeData(
      backgroundColor: QpColors.bg2,
      surfaceTintColor: Colors.transparent,
      shape: RoundedRectangleBorder(borderRadius: BorderRadius.vertical(top: Radius.circular(22))),
    ),
    textTheme: const TextTheme(
      bodyMedium: TextStyle(color: QpColors.ink, height: 1.45),
      bodySmall: TextStyle(color: QpColors.muted, height: 1.4),
    ),
  );
}
