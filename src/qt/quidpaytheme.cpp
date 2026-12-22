// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <qt/quidpaytheme.h>

#include <QApplication>
#include <QColor>
#include <QFile>
#include <QPalette>
#include <QString>
#include <QStyleFactory>

namespace QuidpayTheme {
void Apply(QApplication& app)
{
    // Fusion is part of Qt Widgets on every platform and follows the palette,
    // so the wallet looks the same on Windows, macOS and Linux.
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));

    const QColor bg{0x05, 0x08, 0x16};
    const QColor panel{0x0a, 0x10, 0x30};
    const QColor raised{0x17, 0x1f, 0x50};
    const QColor ink{0xee, 0xf1, 0xff};
    const QColor disabled{0x5f, 0x67, 0x96};
    const QColor cyan{0x7c, 0xf4, 0xff};
    const QColor violet{0x8b, 0x7b, 0xff};

    QPalette palette;
    palette.setColor(QPalette::Window, bg);
    palette.setColor(QPalette::WindowText, ink);
    palette.setColor(QPalette::Base, panel);
    palette.setColor(QPalette::AlternateBase, QColor{0x0d, 0x14, 0x36});
    palette.setColor(QPalette::ToolTipBase, QColor{0x11, 0x1a, 0x42});
    palette.setColor(QPalette::ToolTipText, ink);
    palette.setColor(QPalette::Text, ink);
    palette.setColor(QPalette::PlaceholderText, disabled);
    palette.setColor(QPalette::Button, raised);
    palette.setColor(QPalette::ButtonText, ink);
    palette.setColor(QPalette::BrightText, QColor{0xff, 0x7a, 0x8a});
    palette.setColor(QPalette::Link, cyan);
    palette.setColor(QPalette::LinkVisited, violet);
    palette.setColor(QPalette::Highlight, violet);
    palette.setColor(QPalette::HighlightedText, bg);
    palette.setColor(QPalette::Light, raised);
    palette.setColor(QPalette::Midlight, QColor{0x23, 0x2c, 0x68});
    palette.setColor(QPalette::Mid, QColor{0x1c, 0x24, 0x52});
    palette.setColor(QPalette::Dark, QColor{0x03, 0x05, 0x10});
    palette.setColor(QPalette::Shadow, QColor{0, 0, 0});
    for (const auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText}) {
        palette.setColor(QPalette::Disabled, role, disabled);
    }
    palette.setColor(QPalette::Inactive, QPalette::Highlight, QColor{0x23, 0x2c, 0x68});
    palette.setColor(QPalette::Inactive, QPalette::HighlightedText, ink);
    app.setPalette(palette);

    QFile sheet{QStringLiteral(":/css/quidpay")};
    if (sheet.open(QIODevice::ReadOnly | QIODevice::Text)) {
        app.setStyleSheet(QString::fromUtf8(sheet.readAll()));
    }
}
} // namespace QuidpayTheme
