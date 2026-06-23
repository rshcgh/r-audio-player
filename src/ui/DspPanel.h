#pragma once

#include <QCheckBox>
#include <QLabel>
#include <QSlider>
#include <QVector>
#include <QWidget>

#include "audio/DspProcessor.h"

class DspPanel : public QWidget
{
    Q_OBJECT
public:
    explicit DspPanel(QWidget* parent = nullptr);

    void setSettings(const DspSettings& settings);
    DspSettings settings() const;

Q_SIGNALS:
    void settingsChanged(const DspSettings& settings);

private:
    QCheckBox* enabled = nullptr;
    QCheckBox* limiter = nullptr;
    QSlider* preamp = nullptr;
    QSlider* balance = nullptr;
    QSlider* stereoWidth = nullptr;
    QSlider* crossfeed = nullptr;
    QSlider* midGain = nullptr;
    QSlider* sideGain = nullptr;
    QSlider* drive = nullptr;
    QSlider* lowCut = nullptr;
    QSlider* highCut = nullptr;
    QSlider* bassBoost = nullptr;
    QSlider* trebleBoost = nullptr;
    QCheckBox* mono = nullptr;
    QCheckBox* invertPolarity = nullptr;
    QCheckBox* softClip = nullptr;
    QCheckBox* swapChannels = nullptr;
    QCheckBox* vocalCut = nullptr;
    QCheckBox* dcBlock = nullptr;
    QLabel* preampValue = nullptr;
    QLabel* balanceValue = nullptr;
    QLabel* stereoWidthValue = nullptr;
    QLabel* crossfeedValue = nullptr;
    QLabel* midGainValue = nullptr;
    QLabel* sideGainValue = nullptr;
    QLabel* driveValue = nullptr;
    QLabel* lowCutValue = nullptr;
    QLabel* highCutValue = nullptr;
    QLabel* bassBoostValue = nullptr;
    QLabel* trebleBoostValue = nullptr;
    QVector<QSlider*> eq;
    QVector<QLabel*> eqValues;

    QSlider* slider(int min, int max);
    QWidget* row(const QString& title, QSlider* slider, QLabel* value);
    void updateLabels();
    void notify();
};
