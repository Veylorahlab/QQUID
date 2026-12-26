// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <qt/miningpage.h>

#include <addresstype.h>
#include <consensus/consensus.h>
#include <interfaces/node.h>
#include <key_io.h>
#include <outputtype.h>
#include <qt/addresstablemodel.h>
#include <qt/clientmodel.h>
#include <qt/guiutil.h>
#include <qt/optionsmodel.h>
#include <qt/platformstyle.h>
#include <qt/quidpayunits.h>
#include <qt/walletmodel.h>
#include <univalue.h>

#include <QDateTime>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QStyle>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <exception>

namespace {
QLabel* MakeLabel(const QString& text, const char* name, QWidget* parent)
{
    auto* label = new QLabel(text, parent);
    label->setObjectName(QString::fromLatin1(name));
    return label;
}

/** A small card with a title and a value. Returns the value label. */
QLabel* AddStat(QGridLayout* grid, int row, int column, const QString& title, QWidget* parent)
{
    auto* card = new QFrame(parent);
    card->setObjectName(QStringLiteral("miningCard"));
    auto* box = new QVBoxLayout(card);
    box->setContentsMargins(16, 12, 16, 12);
    box->addWidget(MakeLabel(title, "cardTitle", card));
    auto* value = MakeLabel(QStringLiteral("—"), "cardValue", card);
    box->addWidget(value);
    grid->addWidget(card, row, column);
    return value;
}
} // namespace

MiningPage::MiningPage(const PlatformStyle* platformStyle, QWidget* parent)
    : QWidget(parent)
{
    auto* page = new QVBoxLayout(this);
    page->setContentsMargins(24, 20, 24, 20);
    page->setSpacing(16);

    auto* hero = new QFrame(this);
    hero->setObjectName(QStringLiteral("heroCard"));
    auto* hero_box = new QVBoxLayout(hero);
    hero_box->setContentsMargins(24, 20, 24, 20);
    hero_box->setSpacing(10);
    hero_box->addWidget(MakeLabel(tr("CPU MINING"), "eyebrow", hero));
    hero_box->addWidget(MakeLabel(tr("Mine QPAY with this computer"), "heroTitle", hero));
    auto* intro = MakeLabel(tr("Quidpay is mined on ordinary CPUs with yespower. Press the button and this wallet mines to your own address. "
                               "A block you find pays the block reward plus the transaction fees, and can be spent after %1 more blocks.").arg(COINBASE_MATURITY), "muted", hero);
    intro->setWordWrap(true);
    hero_box->addWidget(intro);

    auto* form = new QGridLayout();
    form->setHorizontalSpacing(10);
    form->addWidget(new QLabel(tr("Pay rewards to"), hero), 0, 0);
    m_address = new QLineEdit(hero);
    m_address->setReadOnly(true);
    m_address->setPlaceholderText(tr("A new address of this wallet is made when you start"));
    form->addWidget(m_address, 0, 1);
    m_new_address = new QPushButton(tr("New address"), hero);
    m_new_address->setToolTip(tr("Make a new address in this wallet for the mining rewards"));
    form->addWidget(m_new_address, 0, 2);
    form->addWidget(new QLabel(tr("CPU threads"), hero), 1, 0);
    m_threads = new QSpinBox(hero);
    m_threads->setMinimum(1);
    m_threads->setMaximum(1);
    m_threads->setMinimumWidth(90);
    m_threads->setToolTip(tr("More threads mine faster and use more of the processor"));
    auto* thread_row = new QHBoxLayout();
    thread_row->addWidget(m_threads);
    thread_row->addStretch();
    form->addLayout(thread_row, 1, 1);
    form->setColumnStretch(1, 1);
    hero_box->addLayout(form);

    auto* action_row = new QHBoxLayout();
    m_button = new QPushButton(tr("Start mining"), hero);
    m_button->setObjectName(QStringLiteral("miningButton"));
    m_button->setCursor(Qt::PointingHandCursor);
    action_row->addWidget(m_button);
    auto* state_box = new QVBoxLayout();
    m_state = MakeLabel(tr("Not mining"), "miningState", hero);
    m_detail = MakeLabel(QString(), "muted", hero);
    m_detail->setWordWrap(true);
    state_box->addWidget(m_state);
    state_box->addWidget(m_detail);
    action_row->addSpacing(16);
    action_row->addLayout(state_box, 1);
    hero_box->addSpacing(6);
    hero_box->addLayout(action_row);
    page->addWidget(hero);

    auto* grid = new QGridLayout();
    grid->setSpacing(12);
    m_hashrate = AddStat(grid, 0, 0, tr("Your hashrate"), this);
    m_found = AddStat(grid, 0, 1, tr("Blocks found since the wallet started"), this);
    m_estimate = AddStat(grid, 0, 2, tr("Expected time per block for you"), this);
    m_network_hashrate = AddStat(grid, 1, 0, tr("Network hashrate"), this);
    m_difficulty = AddStat(grid, 1, 1, tr("Difficulty"), this);
    m_height = AddStat(grid, 1, 2, tr("Block height"), this);
    m_reward = AddStat(grid, 2, 0, tr("Current block reward"), this);
    page->addLayout(grid);
    page->addStretch();

    m_timer = new QTimer(this);
    m_timer->setInterval(1000);
    connect(m_timer, &QTimer::timeout, this, &MiningPage::updateStatus);
    connect(m_button, &QPushButton::clicked, this, &MiningPage::toggleMining);
    connect(m_new_address, &QPushButton::clicked, this, &MiningPage::newAddress);
}

MiningPage::~MiningPage()
{
    // The thread only reads two figures, so this wait is short.
    if (m_stats_thread) {
        m_stats_thread->wait();
        delete m_stats_thread;
    }
}

void MiningPage::fetchNetworkStats()
{
    // One request at a time: skip this round if the last one is still running.
    if (!m_client_model || m_stats_thread) return;
    interfaces::Node* node{&m_client_model->node()};
    m_stats_thread = QThread::create([this, node] {
        try {
            const double hashps{node->executeRpc("getnetworkhashps", UniValue{UniValue::VARR}, "").get_real()};
            const double difficulty{node->executeRpc("getdifficulty", UniValue{UniValue::VARR}, "").get_real()};
            QMetaObject::invokeMethod(this, [this, hashps, difficulty] { setNetworkStats(hashps, difficulty); }, Qt::QueuedConnection);
        } catch (const std::exception&) {
        } catch (const UniValue&) {
        }
    });
    connect(m_stats_thread, &QThread::finished, this, [this] {
        m_stats_thread->deleteLater();
        m_stats_thread = nullptr;
    });
    m_stats_thread->start();
}

void MiningPage::setNetworkStats(double network_hashps, double difficulty)
{
    m_network_hashps = network_hashps;
    m_network_hashrate->setText(formatHashRate(network_hashps));
    m_difficulty->setText(QLocale().toString(difficulty, 'g', 6));
}

QString MiningPage::formatHashRate(double hashes_per_second)
{
    const QLocale locale;
    if (hashes_per_second >= 1e9) return tr("%1 GH/s").arg(locale.toString(hashes_per_second / 1e9, 'f', 2));
    if (hashes_per_second >= 1e6) return tr("%1 MH/s").arg(locale.toString(hashes_per_second / 1e6, 'f', 2));
    if (hashes_per_second >= 1e3) return tr("%1 kH/s").arg(locale.toString(hashes_per_second / 1e3, 'f', 2));
    return tr("%1 H/s").arg(locale.toString(hashes_per_second, 'f', hashes_per_second < 100 ? 1 : 0));
}

void MiningPage::setClientModel(ClientModel* clientModel)
{
    m_client_model = clientModel;
    if (!clientModel) {
        m_timer->stop();
        return;
    }
    const int max_threads{clientModel->node().getMiningMaxThreads()};
    m_threads->setMaximum(max_threads);
    QSettings settings;
    // Leave half of the processor for the rest of the computer by default.
    m_threads->setValue(std::clamp(settings.value(QStringLiteral("nMiningThreads"), std::max(1, max_threads / 2)).toInt(), 1, max_threads));
    m_timer->start();
    updateStatus();
}

void MiningPage::setWalletModel(WalletModel* walletModel)
{
    m_wallet_model = walletModel;
    if (!walletModel) return;
    const QString saved{QSettings().value(settingsKey()).toString()};
    if (!saved.isEmpty() && walletModel->wallet().isSpendable(DecodeDestination(saved.toStdString()))) {
        m_address->setText(saved);
    }
}

QString MiningPage::settingsKey() const
{
    return QStringLiteral("strMiningAddress/") + (m_wallet_model ? m_wallet_model->getWalletName() : QString());
}

QString MiningPage::ensureAddress(bool force_new)
{
    if (!m_wallet_model) return {};
    if (!force_new && !m_address->text().isEmpty()) return m_address->text();
    AddressTableModel* table{m_wallet_model->getAddressTableModel()};
    const QString address{table->addRow(AddressTableModel::Receive, tr("Mining"), QString(), OutputType::BECH32PQ)};
    if (address.isEmpty()) {
        QMessageBox::critical(this, tr("Mining"), tr("Could not make a new address in this wallet. If the wallet is locked, unlock it and try again."));
        return {};
    }
    m_address->setText(address);
    QSettings().setValue(settingsKey(), address);
    return address;
}

void MiningPage::newAddress()
{
    if (ensureAddress(/*force_new=*/true).isEmpty() || !m_client_model) return;
    // A running miner keeps paying the old address until it is restarted.
    if (m_client_model->node().getMiningStatus().state != node::InternalMinerStatus::State::STOPPED) {
        m_client_model->node().stopMining();
        toggleMining();
    }
}

void MiningPage::toggleMining()
{
    if (!m_client_model) return;
    interfaces::Node& node{m_client_model->node()};
    if (node.getMiningStatus().state != node::InternalMinerStatus::State::STOPPED) {
        node.stopMining();
        updateStatus();
        return;
    }
    const QString address{ensureAddress(/*force_new=*/false)};
    if (address.isEmpty()) return;
    const CTxDestination destination{DecodeDestination(address.toStdString())};
    if (!IsValidDestination(destination)) {
        QMessageBox::critical(this, tr("Mining"), tr("The mining address is not valid. Press \"New address\" and try again."));
        return;
    }
    QSettings().setValue(QStringLiteral("nMiningThreads"), m_threads->value());
    if (!node.startMining(GetScriptForDestination(destination), m_threads->value())) {
        QMessageBox::critical(this, tr("Mining"), tr("The miner could not be started. Wait until the wallet has finished loading and try again."));
    }
    updateStatus();
}

void MiningPage::updateStatus()
{
    if (!m_client_model) return;
    interfaces::Node& node{m_client_model->node()};
    const node::InternalMinerStatus status{node.getMiningStatus()};
    using State = node::InternalMinerStatus::State;
    const bool running{status.state != State::STOPPED};

    if (m_button->property("mining").toBool() != running) {
        m_button->setProperty("mining", running);
        m_button->setText(running ? tr("Stop mining") : tr("Start mining"));
        // Re-read the style sheet rule that depends on the property.
        m_button->style()->unpolish(m_button);
        m_button->style()->polish(m_button);
    }
    m_threads->setEnabled(!running);

    switch (status.state) {
    case State::STOPPED:
        m_state->setText(tr("Not mining"));
        m_detail->setText(tr("Press \"Start mining\" to begin. You can keep using the wallet while it mines."));
        break;
    case State::MINING:
        m_state->setText(status.threads == 1 ? tr("Mining with 1 thread") : tr("Mining with %1 threads").arg(status.threads));
        if (node.getNodeCount(ConnectionDirection::Both) == 0) {
            m_detail->setText(tr("No connection to other nodes yet. Blocks found now may not be accepted by the network."));
        } else if (node.isInitialBlockDownload()) {
            m_detail->setText(tr("The wallet is still catching up with the network. Mining is most useful once it is in sync."));
        } else {
            m_detail->setText(tr("Mining runs until you press \"Stop mining\" or close the wallet."));
        }
        break;
    case State::WAITING_FOR_LAUNCH:
        m_state->setText(tr("Waiting for the network launch"));
        m_detail->setText(tr("No block can be mined before %1. Mining starts by itself at that moment if the wallet stays open.")
                              .arg(GUIUtil::dateTimeStr(QDateTime::fromSecsSinceEpoch(status.launch_time))));
        break;
    case State::BLOCK_ERROR:
        m_state->setText(tr("Mining is paused"));
        m_detail->setText(tr("The last block could not be built (%1). The miner tries again by itself.").arg(QString::fromStdString(status.message)));
        break;
    }

    if (status.state != State::MINING) {
        m_hashrate->setText(QStringLiteral("—"));
    } else if (status.hashes_per_second <= 0) {
        m_hashrate->setText(tr("Measuring…"));
    } else {
        m_hashrate->setText(formatHashRate(status.hashes_per_second));
    }
    m_found->setText(QString::number(status.blocks_found));

    const int height{m_client_model->getNumBlocks()};
    m_height->setText(QLocale().toString(height));
    const BitcoinUnit unit{m_client_model->getOptionsModel() ? m_client_model->getOptionsModel()->getDisplayUnit() : BitcoinUnit::BTC};
    m_reward->setText(BitcoinUnits::formatWithUnit(unit, node.getBlockSubsidy(height + 1), false, BitcoinUnits::SeparatorStyle::ALWAYS));

    // The network figures change once per block, so they are read less often.
    if (m_ticks++ % 10 == 0) fetchNetworkStats();

    if (status.state == State::MINING && status.hashes_per_second > 0 && m_network_hashps > 0) {
        // With a share s of the network hashrate a block is found every 60 s / s on average.
        const double share{std::min(1.0, status.hashes_per_second / (m_network_hashps + status.hashes_per_second))};
        m_estimate->setText(GUIUtil::formatNiceTimeOffset(qint64(60.0 / share)));
    } else {
        m_estimate->setText(QStringLiteral("—"));
    }
}
