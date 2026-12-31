// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <qt/coininfopage.h>

#include <consensus/amount.h>
#include <interfaces/node.h>
#include <qt/clientmodel.h>
#include <qt/optionsmodel.h>
#include <qt/platformstyle.h>
#include <qt/quidpayunits.h>

#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPixmap>
#include <QScrollArea>
#include <QVBoxLayout>

#include <array>

namespace {
//! First block of each later reward step (website, "Emission").
constexpr std::array<int, 3> REWARD_STEPS{512'500, 1'537'500, 3'587'500};

QLabel* MakeLabel(const QString& text, const char* name, QWidget* parent, bool wrap = false)
{
    auto* label = new QLabel(text, parent);
    label->setObjectName(QString::fromLatin1(name));
    label->setWordWrap(wrap);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return label;
}

QFrame* MakeCard(QWidget* parent)
{
    auto* card = new QFrame(parent);
    card->setObjectName(QStringLiteral("coinCard"));
    return card;
}

/** A card with a title and a value. Returns the value label. */
QLabel* AddFact(QGridLayout* grid, int index, int columns, const QString& title, const QString& value, QWidget* parent)
{
    QFrame* card{MakeCard(parent)};
    auto* box = new QVBoxLayout(card);
    box->setContentsMargins(16, 12, 16, 12);
    box->setSpacing(2);
    box->addWidget(MakeLabel(title, "cardTitle", card));
    QLabel* label{MakeLabel(value, "gold", card, /*wrap=*/true)};
    box->addWidget(label);
    grid->addWidget(card, index / columns, index % columns);
    grid->setColumnStretch(index % columns, 1);
    return label;
}

/** A card with a heading and a paragraph. */
void AddFeature(QGridLayout* grid, int index, int columns, const QString& eyebrow, const QString& title, const QString& text, QWidget* parent)
{
    QFrame* card{MakeCard(parent)};
    auto* box = new QVBoxLayout(card);
    box->setContentsMargins(18, 14, 18, 14);
    box->setSpacing(4);
    box->addWidget(MakeLabel(eyebrow.toUpper(), "eyebrow", card));
    box->addWidget(MakeLabel(title, "cardValue", card, /*wrap=*/true));
    box->addWidget(MakeLabel(text, "muted", card, /*wrap=*/true));
    box->addStretch();
    grid->addWidget(card, index / columns, index % columns);
    grid->setColumnStretch(index % columns, 1);
}
} // namespace

CoinInfoPage::CoinInfoPage(const PlatformStyle* platformStyle, QWidget* parent)
    : QWidget(parent)
{
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    outer->addWidget(scroll);
    auto* content = new QWidget(scroll);
    scroll->setWidget(content);
    auto* page = new QVBoxLayout(content);
    page->setContentsMargins(24, 20, 24, 20);
    page->setSpacing(16);

    // Header
    auto* hero = new QFrame(content);
    hero->setObjectName(QStringLiteral("heroCard"));
    auto* hero_row = new QHBoxLayout(hero);
    hero_row->setContentsMargins(24, 20, 24, 20);
    hero_row->setSpacing(20);
    auto* logo = new QLabel(hero);
    // The coin artwork (res/src/qpay-coin.png, edges faded to transparent).
    // Drawn at twice the size for sharp screens.
    QPixmap coin{QPixmap(QStringLiteral(":/icons/quidpay_coin")).scaled(280, 280, Qt::KeepAspectRatio, Qt::SmoothTransformation)};
    coin.setDevicePixelRatio(2);
    logo->setPixmap(coin);
    hero_row->addWidget(logo, 0, Qt::AlignTop);
    auto* hero_box = new QVBoxLayout();
    hero_box->setSpacing(6);
    hero_box->addWidget(MakeLabel(tr("THE QUANTUM COIN"), "eyebrow", hero));
    hero_box->addWidget(MakeLabel(tr("Quidpay (QPAY)"), "heroTitle", hero));
    hero_box->addWidget(MakeLabel(tr("Quidpay signs every payment with NIST post-quantum signatures from the very first block. "
                                     "Mined on ordinary CPUs. No premine. Miners paid forever."), "muted", hero, /*wrap=*/true));
    hero_box->addWidget(MakeLabel(tr("Designed to resist known quantum attacks. The independent audit by Ashar Iqbal, "
                                     "Independent Blockchain Security Auditor, covered version 1.0.0; the changes since then are to be reviewed. "
                                     "No audit can rule out every flaw."), "gold", hero, /*wrap=*/true));
    hero_row->addLayout(hero_box, 1);
    page->addWidget(hero);

    // Live values
    auto* live = new QGridLayout();
    live->setSpacing(12);
    m_height = AddFact(live, 0, 3, tr("Block height"), QStringLiteral("—"), content);
    m_reward = AddFact(live, 1, 3, tr("Current block reward"), QStringLiteral("—"), content);
    m_next_change = AddFact(live, 2, 3, tr("Next reward change"), QStringLiteral("—"), content);
    page->addLayout(live);

    // Emission
    page->addWidget(MakeLabel(tr("EMISSION"), "eyebrow", content));
    page->addWidget(MakeLabel(tr("40, 10 and 2.5 QPAY per block, then a permanent 0.625 QPAY tail, so miners are always paid. "
                                 "There is no hard cap: the tail adds a fixed 328,500 QPAY a year, so yearly inflation keeps falling, "
                                 "from about 0.9% when the tail starts. No premine, no founders' reward, no dev tax. "
                                 "The genesis block pays nobody."), "muted", content, /*wrap=*/true));
    auto* emission = new QGridLayout();
    emission->setSpacing(12);
    AddFact(emission, 0, 4, tr("Blocks 1 to 512,499 · year 0 to 1"), tr("40 QPAY per block"), content);
    AddFact(emission, 1, 4, tr("Blocks 512,500 to 1,537,499 · year 1 to 2.9"), tr("10 QPAY per block"), content);
    AddFact(emission, 2, 4, tr("Blocks 1,537,500 to 3,587,499 · year 2.9 to 6.8"), tr("2.5 QPAY per block"), content);
    AddFact(emission, 3, 4, tr("Block 3,587,500 onwards · forever"), tr("0.625 QPAY per block"), content);
    page->addLayout(emission);

    // Quantum security
    page->addWidget(MakeLabel(tr("QUANTUM SECURITY"), "eyebrow", content));
    page->addWidget(MakeLabel(tr("Quidpay has no ECDSA, Schnorr or secp256k1 code at all. Every spend uses a NIST-standard post-quantum scheme."), "muted", content, /*wrap=*/true));
    auto* features = new QGridLayout();
    features->setSpacing(12);
    AddFeature(features, 0, 3, tr("Default"), tr("ML-DSA-65 signatures"),
               tr("New addresses sign with ML-DSA-65 (FIPS 204, NIST category 3). ML-DSA-87 (category 5) can be chosen for large amounts on the Receive tab."), content);
    AddFeature(features, 1, 3, tr("Backup"), tr("SLH-DSA recovery keys and vaults"),
               tr("SLH-DSA (FIPS 205) rests only on a hash function. Every everyday address has an SLH-DSA recovery key, and a vault address needs an ML-DSA-87 and an SLH-DSA signature together."), content);
    AddFeature(features, 2, 3, tr("Network"), tr("ML-KEM-1024 and X25519 encrypted P2P"),
               tr("Nodes encrypt their connections with ML-KEM-1024 (FIPS 203) and X25519 together, so both would have to be broken to read a recording. Unencrypted connections are refused."), content);
    AddFeature(features, 3, 3, tr("Addresses"), tr("512-bit script hashes"),
               tr("qp1… addresses use SHA-512 script hashes. This wallet makes no other kind, and change goes to a fresh qp1… address. It warns when an address was used before."), content);
    AddFeature(features, 4, 3, tr("Mining"), tr("yespower on CPUs"),
               tr("Memory-hard yespower with its own Quidpay personalisation. Your laptop is a real miner. No ASICs, no merged mining."), content);
    AddFeature(features, 5, 3, tr("Honest status"), tr("Audited at version 1.0.0"),
               tr("The independent security audit by Ashar Iqbal, Independent Blockchain Security Auditor, covered version 1.0.0. Recovery keys, vault addresses, the larger SLH-DSA sets and the combined node encryption were added after it. No audit can rule out every flaw."), content);
    page->addLayout(features);

    // Specifications
    page->addWidget(MakeLabel(tr("SPECIFICATIONS"), "eyebrow", content));
    auto* specs = new QGridLayout();
    specs->setSpacing(12);
    const std::array<std::pair<QString, QString>, 16> rows{{
        {tr("Ticker"), QStringLiteral("QPAY")},
        {tr("Smallest unit"), tr("quidlet (0.00000001 QPAY)")},
        {tr("Block time"), tr("60 seconds")},
        {tr("Difficulty"), tr("Retargets every block")},
        {tr("Proof of work"), tr("yespower (CPU)")},
        {tr("Premine"), tr("None")},
        {tr("Emission"), tr("40 → 10 → 2.5 → 0.625 forever")},
        {tr("Supply cap"), tr("None (tail emission)")},
        {tr("Signatures"), tr("ML-DSA-65 (default), ML-DSA-87, SLH-DSA")},
        {tr("P2P encryption"), tr("ML-KEM-1024 with X25519")},
        {tr("Block size"), tr("Adaptive: 4 MWU base, 16 MWU ceiling")},
        {tr("Minimum fee"), tr("1 quidlet per vbyte (wallet default 2)")},
        {tr("P2P port"), QStringLiteral("41410")},
        {tr("Address prefix"), QStringLiteral("qp1…")},
        {tr("Privacy"), tr("None: a public ledger")},
        {tr("Code base"), tr("Open source, MIT licence")},
    }};
    int index{0};
    for (const auto& [title, value] : rows) AddFact(specs, index++, 4, title, value, content);
    page->addLayout(specs);

    page->addWidget(MakeLabel(tr("Protect your coins. Nobody from Quidpay will ever ask for your recovery words or private keys. "
                                 "Quidpay addresses work only on the Quidpay network. Quidpay is a public ledger, not a privacy coin. "
                                 "Nothing here is financial advice."), "muted", content, /*wrap=*/true));
    page->addStretch();
}

void CoinInfoPage::setClientModel(ClientModel* clientModel)
{
    m_client_model = clientModel;
    if (!clientModel) return;
    connect(clientModel, &ClientModel::numBlocksChanged, this, &CoinInfoPage::updateLive);
    updateLive();
}

void CoinInfoPage::updateLive()
{
    if (!m_client_model) return;
    const QLocale locale;
    const int height{m_client_model->getNumBlocks()};
    m_height->setText(locale.toString(height));
    const BitcoinUnit unit{m_client_model->getOptionsModel() ? m_client_model->getOptionsModel()->getDisplayUnit() : BitcoinUnit::BTC};
    m_reward->setText(BitcoinUnits::formatWithUnit(unit, m_client_model->node().getBlockSubsidy(height + 1), false, BitcoinUnits::SeparatorStyle::ALWAYS));
    QString next{tr("None: 0.625 QPAY per block forever")};
    interfaces::Node& node{m_client_model->node()};
    // Test networks use their own schedule, so the steps are only shown on a
    // chain that follows the published one.
    const bool published_schedule{node.getBlockSubsidy(REWARD_STEPS[0] - 1) == 40 * COIN && node.getBlockSubsidy(REWARD_STEPS[0]) == 10 * COIN};
    if (!published_schedule) next = QStringLiteral("—");
    for (const int step : REWARD_STEPS) {
        if (published_schedule && height + 1 < step) {
            next = tr("At block %1 (in %2 blocks)").arg(locale.toString(step), locale.toString(step - height - 1));
            break;
        }
    }
    m_next_change->setText(next);
}
