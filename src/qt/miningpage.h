// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_QT_MININGPAGE_H
#define BITCOIN_QT_MININGPAGE_H

#include <QWidget>

class ClientModel;
class PlatformStyle;
class WalletModel;

QT_BEGIN_NAMESPACE
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QThread;
class QTimer;
QT_END_NAMESPACE

/** Mining page: start and stop the built-in CPU miner with one button. */
class MiningPage : public QWidget
{
    Q_OBJECT

public:
    explicit MiningPage(const PlatformStyle* platformStyle, QWidget* parent = nullptr);
    ~MiningPage();

    void setClientModel(ClientModel* clientModel);
    void setWalletModel(WalletModel* walletModel);

    /** Format a hash rate, for example "1.25 kH/s". */
    static QString formatHashRate(double hashes_per_second);

private Q_SLOTS:
    void toggleMining();
    void newAddress();
    void updateStatus();
    /** Show the figures that fetchNetworkStats() read in its thread. */
    void setNetworkStats(double network_hashps, double difficulty);

private:
    QString settingsKey() const;
    /** The payout address: the saved one if it is still valid, else a new one. */
    QString ensureAddress(bool force_new);
    /** Read the network hashrate and the difficulty in a thread of their own,
     *  so a busy node cannot hold up the window. */
    void fetchNetworkStats();

    ClientModel* m_client_model{nullptr};
    WalletModel* m_wallet_model{nullptr};

    QPushButton* m_button;
    QLabel* m_state;
    QLabel* m_detail;
    QLineEdit* m_address;
    QPushButton* m_new_address;
    QSpinBox* m_threads;
    QLabel* m_hashrate;
    QLabel* m_found;
    QLabel* m_network_hashrate;
    QLabel* m_difficulty;
    QLabel* m_height;
    QLabel* m_reward;
    QLabel* m_estimate;
    QTimer* m_timer;
    QThread* m_stats_thread{nullptr};
    int m_ticks{0};
    double m_network_hashps{0};
};

#endif // BITCOIN_QT_MININGPAGE_H
