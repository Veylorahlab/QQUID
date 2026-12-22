// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_QT_QUIDPAYTHEME_H
#define BITCOIN_QT_QUIDPAYTHEME_H

class QApplication;

namespace QuidpayTheme {
/** Apply the Quidpay look to the whole application: the Fusion style, a dark
 *  palette and the style sheet in res/css/quidpay.qss. The colours are the
 *  ones of the website. */
void Apply(QApplication& app);
} // namespace QuidpayTheme

#endif // BITCOIN_QT_QUIDPAYTHEME_H
