// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_QT_COININFOPAGE_H
#define BITCOIN_QT_COININFOPAGE_H

#include <QWidget>

class ClientModel;
class PlatformStyle;

QT_BEGIN_NAMESPACE
class QLabel;
QT_END_NAMESPACE

/** "Quidpay" page: the facts about the coin, as stated on the website. */
class CoinInfoPage : public QWidget
{
    Q_OBJECT

public:
    explicit CoinInfoPage(const PlatformStyle* platformStyle, QWidget* parent = nullptr);

    void setClientModel(ClientModel* clientModel);

private Q_SLOTS:
    void updateLive();

private:
    ClientModel* m_client_model{nullptr};
    QLabel* m_height;
    QLabel* m_reward;
    QLabel* m_next_change;
};

#endif // BITCOIN_QT_COININFOPAGE_H
