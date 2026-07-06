#include "ui/DspPanel.h"

#include <array>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QSizePolicy>
#include <QSignalBlocker>
#include <QList>
#include <QVBoxLayout>
#include <QtAlgorithms>

namespace
{
    constexpr std::array<const char*, 10> bandNames = { "31", "62", "125", "250", "500", "1k", "2k", "4k", "8k", "16k" };

    QString dbText(int value)
    {
        const double db = value / 10.0;
        return QStringLiteral("%1 dB").arg(db, 0, 'f', 1);
    }

    QString percentText(int value)
    {
        return QStringLiteral("%1%").arg(value);
    }
}

DspPanel::DspPanel(QWidget* parent) : QWidget(parent)
{
    enabled = new QCheckBox(QStringLiteral("enable dsp"), this);
    limiter = new QCheckBox(QStringLiteral("limiter"), this);
    mono = new QCheckBox(QStringLiteral("mono"), this);
    invertPolarity = new QCheckBox(QStringLiteral("invert polarity"), this);
    softClip = new QCheckBox(QStringLiteral("soft clip"), this);
    swapChannels = new QCheckBox(QStringLiteral("swap"), this);
    vocalCut = new QCheckBox(QStringLiteral("vocal cut"), this);
    dcBlock = new QCheckBox(QStringLiteral("dc block"), this);
    enabled->setProperty("readable", true);
    limiter->setProperty("readable", true);
    mono->setProperty("readable", true);
    invertPolarity->setProperty("readable", true);
    softClip->setProperty("readable", true);
    swapChannels->setProperty("readable", true);
    vocalCut->setProperty("readable", true);
    dcBlock->setProperty("readable", true);
    preamp = slider(-240, 120);
    balance = slider(-100, 100);
    stereoWidth = slider(0, 200);
    crossfeed = slider(0, 100);
    midGain = slider(-240, 120);
    sideGain = slider(-240, 120);
    drive = slider(0, 100);
    lowCut = slider(0, 400);
    highCut = slider(20, 200);
    bassBoost = slider(-120, 120);
    trebleBoost = slider(-120, 120);
    preampValue = new QLabel(this);
    balanceValue = new QLabel(this);
    stereoWidthValue = new QLabel(this);
    crossfeedValue = new QLabel(this);
    midGainValue = new QLabel(this);
    sideGainValue = new QLabel(this);
    driveValue = new QLabel(this);
    lowCutValue = new QLabel(this);
    highCutValue = new QLabel(this);
    bassBoostValue = new QLabel(this);
    trebleBoostValue = new QLabel(this);
    preampValue->setProperty("dspText", true);
    balanceValue->setProperty("dspText", true);
    stereoWidthValue->setProperty("dspText", true);
    crossfeedValue->setProperty("dspText", true);
    midGainValue->setProperty("dspText", true);
    sideGainValue->setProperty("dspText", true);
    driveValue->setProperty("dspText", true);
    lowCutValue->setProperty("dspText", true);
    highCutValue->setProperty("dspText", true);
    bassBoostValue->setProperty("dspText", true);
    trebleBoostValue->setProperty("dspText", true);

    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(8);
    layout->addWidget(enabled);
    auto* quickToggles = new QWidget(this);
    auto* quickLayout = new QGridLayout(quickToggles);
    quickLayout->setContentsMargins(0, 0, 0, 0);
    quickLayout->setHorizontalSpacing(6);
    quickLayout->setVerticalSpacing(4);
    QList<QCheckBox*> toggles = { limiter, softClip, mono, invertPolarity, swapChannels, vocalCut, dcBlock };
    for (int i = 0; i < toggles.size(); ++i)
    {
        quickLayout->addWidget(toggles[i], i / 3, i % 3);
    }
    for (int column = 0; column < 3; ++column)
    {
        quickLayout->setColumnStretch(column, 1);
    }
    layout->addWidget(quickToggles);
    layout->addWidget(row(QStringLiteral("preamp"), preamp, preampValue));
    layout->addWidget(row(QStringLiteral("drive"), drive, driveValue));
    layout->addWidget(row(QStringLiteral("low cut"), lowCut, lowCutValue));
    layout->addWidget(row(QStringLiteral("high cut"), highCut, highCutValue));
    layout->addWidget(row(QStringLiteral("bass shelf"), bassBoost, bassBoostValue));
    layout->addWidget(row(QStringLiteral("treble shelf"), trebleBoost, trebleBoostValue));

    auto* eqBox = new QWidget(this);
    auto* eqLayout = new QGridLayout(eqBox);
    eqLayout->setContentsMargins(0, 0, 0, 0);
    eqLayout->setHorizontalSpacing(8);
    eqLayout->setVerticalSpacing(4);

    for (int i = 0; i < 10; ++i)
    {
        auto* s = slider(-180, 180);
        auto* v = new QLabel(eqBox);
        v->setProperty("dspText", true);
        eq << s;
        eqValues << v;
        auto* bandLabel = new QLabel(QString::fromLatin1(bandNames[static_cast<size_t>(i)]), eqBox);
        bandLabel->setProperty("dspText", true);
        eqLayout->addWidget(bandLabel, i, 0);
        eqLayout->addWidget(s, i, 1);
        eqLayout->addWidget(v, i, 2);
        v->setMinimumWidth(42);
        v->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    }

    layout->addWidget(eqBox);
    layout->addWidget(row(QStringLiteral("balance"), balance, balanceValue));
    layout->addWidget(row(QStringLiteral("stereo width"), stereoWidth, stereoWidthValue));
    layout->addWidget(row(QStringLiteral("mid gain"), midGain, midGainValue));
    layout->addWidget(row(QStringLiteral("side gain"), sideGain, sideGainValue));
    layout->addWidget(row(QStringLiteral("crossfeed"), crossfeed, crossfeedValue));
    layout->addStretch(1);

    const auto connectSlider = [this](QSlider* slider) {
        QObject::connect(slider, &QSlider::valueChanged, this, [this] { updateLabels(); notify(); });
    };

    QObject::connect(enabled, &QCheckBox::toggled, this, [this] { notify(); });
    QObject::connect(limiter, &QCheckBox::toggled, this, [this] { notify(); });
    QObject::connect(mono, &QCheckBox::toggled, this, [this] { notify(); });
    QObject::connect(invertPolarity, &QCheckBox::toggled, this, [this] { notify(); });
    QObject::connect(softClip, &QCheckBox::toggled, this, [this] { notify(); });
    QObject::connect(swapChannels, &QCheckBox::toggled, this, [this] { notify(); });
    QObject::connect(vocalCut, &QCheckBox::toggled, this, [this] { notify(); });
    QObject::connect(dcBlock, &QCheckBox::toggled, this, [this] { notify(); });
    connectSlider(preamp);
    connectSlider(balance);
    connectSlider(stereoWidth);
    connectSlider(crossfeed);
    connectSlider(midGain);
    connectSlider(sideGain);
    connectSlider(drive);
    connectSlider(lowCut);
    connectSlider(highCut);
    connectSlider(bassBoost);
    connectSlider(trebleBoost);

    for (QSlider* s : eq)
    {
        connectSlider(s);
    }

    updateLabels();
}

QSlider* DspPanel::slider(int min, int max)
{
    auto* s = new QSlider(Qt::Horizontal, this);
    s->setProperty("dspPlain", true);
    s->setMinimumWidth(20);
    s->setRange(min, max);
    s->setValue(0);
    return s;
}

QWidget* DspPanel::row(const QString& title, QSlider* slider, QLabel* value)
{
    auto* host = new QWidget(this);
    auto* layout = new QGridLayout(host);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setColumnStretch(1, 1);
    layout->setColumnMinimumWidth(0, 0);
    auto* titleLabel = new QLabel(title, host);
    titleLabel->setProperty("dspText", true);
    titleLabel->setMinimumWidth(0);
    titleLabel->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Preferred);
    layout->addWidget(titleLabel, 0, 0);
    layout->addWidget(slider, 0, 1);
    layout->addWidget(value, 0, 2);
    value->setMinimumWidth(42);
    value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    return host;
}

void DspPanel::setSettings(const DspSettings& settings)
{
    const QSignalBlocker b0(enabled);
    const QSignalBlocker b1(limiter);
    const QSignalBlocker b2(preamp);
    const QSignalBlocker b3(balance);
    const QSignalBlocker b4(stereoWidth);
    const QSignalBlocker b5(crossfeed);
    const QSignalBlocker b6(bassBoost);
    const QSignalBlocker b7(trebleBoost);
    const QSignalBlocker b8(mono);
    const QSignalBlocker b9(invertPolarity);
    const QSignalBlocker b10(softClip);
    const QSignalBlocker b11(swapChannels);
    const QSignalBlocker b12(vocalCut);
    const QSignalBlocker b13(dcBlock);
    const QSignalBlocker b14(midGain);
    const QSignalBlocker b15(sideGain);
    const QSignalBlocker b16(drive);
    const QSignalBlocker b17(lowCut);
    const QSignalBlocker b18(highCut);
    QVector<QSignalBlocker*> blockers;

    for (QSlider* s : eq)
    {
        blockers << new QSignalBlocker(s);
    }

    enabled->setChecked(settings.enabled);
    limiter->setChecked(settings.limiter);
    preamp->setValue(static_cast<int>(settings.preampDb * 10.0));
    balance->setValue(static_cast<int>(settings.balance * 100.0));
    stereoWidth->setValue(static_cast<int>(settings.stereoWidth * 100.0));
    crossfeed->setValue(static_cast<int>(settings.crossfeed * 100.0));
    midGain->setValue(static_cast<int>(settings.midGainDb * 10.0));
    sideGain->setValue(static_cast<int>(settings.sideGainDb * 10.0));
    drive->setValue(static_cast<int>(settings.drive * 100.0));
    lowCut->setValue(static_cast<int>(settings.lowCutHz));
    highCut->setValue(static_cast<int>(settings.highCutHz / 100.0));
    bassBoost->setValue(static_cast<int>(settings.bassBoostDb * 10.0));
    trebleBoost->setValue(static_cast<int>(settings.trebleBoostDb * 10.0));
    mono->setChecked(settings.mono);
    invertPolarity->setChecked(settings.invertPolarity);
    softClip->setChecked(settings.softClip);
    swapChannels->setChecked(settings.swapChannels);
    vocalCut->setChecked(settings.vocalCut);
    dcBlock->setChecked(settings.dcBlock);

    for (int i = 0; i < eq.size(); ++i)
    {
        const double value = i < settings.eqDb.size() ? settings.eqDb[i] : 0.0;
        eq[i]->setValue(static_cast<int>(value * 10.0));
    }

    qDeleteAll(blockers);
    updateLabels();
}

DspSettings DspPanel::settings() const
{
    DspSettings value;
    value.enabled = enabled->isChecked();
    value.limiter = limiter->isChecked();
    value.preampDb = preamp->value() / 10.0;
    value.balance = balance->value() / 100.0;
    value.stereoWidth = stereoWidth->value() / 100.0;
    value.crossfeed = crossfeed->value() / 100.0;
    value.midGainDb = midGain->value() / 10.0;
    value.sideGainDb = sideGain->value() / 10.0;
    value.drive = drive->value() / 100.0;
    value.lowCutHz = lowCut->value();
    value.highCutHz = highCut->value() * 100.0;
    value.bassBoostDb = bassBoost->value() / 10.0;
    value.trebleBoostDb = trebleBoost->value() / 10.0;
    value.mono = mono->isChecked();
    value.invertPolarity = invertPolarity->isChecked();
    value.softClip = softClip->isChecked();
    value.swapChannels = swapChannels->isChecked();
    value.vocalCut = vocalCut->isChecked();
    value.dcBlock = dcBlock->isChecked();
    value.eqDb.clear();

    for (QSlider* s : eq)
    {
        value.eqDb << s->value() / 10.0;
    }

    return value;
}

void DspPanel::updateLabels()
{
    preampValue->setText(dbText(preamp->value()));
    balanceValue->setText(QStringLiteral("%1").arg(balance->value() / 100.0, 0, 'f', 2));
    stereoWidthValue->setText(percentText(stereoWidth->value()));
    crossfeedValue->setText(percentText(crossfeed->value()));
    midGainValue->setText(dbText(midGain->value()));
    sideGainValue->setText(dbText(sideGain->value()));
    driveValue->setText(percentText(drive->value()));
    lowCutValue->setText(QStringLiteral("%1 hz").arg(lowCut->value()));
    highCutValue->setText(QStringLiteral("%1 khz").arg(highCut->value() / 10.0, 0, 'f', 1));
    bassBoostValue->setText(dbText(bassBoost->value()));
    trebleBoostValue->setText(dbText(trebleBoost->value()));

    for (int i = 0; i < eqValues.size(); ++i)
    {
        eqValues[i]->setText(dbText(eq[i]->value()));
    }
}

void DspPanel::notify()
{
    Q_EMIT settingsChanged(settings());
}
