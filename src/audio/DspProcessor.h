#pragma once

#include <QVector>
#include <QtGlobal>

struct DspSettings
{
    bool enabled = false;
    bool limiter = false;
    double preampDb = 0.0;
    double balance = 0.0;
    double stereoWidth = 1.0;
    double crossfeed = 0.0;
    double midGainDb = 0.0;
    double sideGainDb = 0.0;
    double drive = 0.0;
    double lowCutHz = 0.0;
    double highCutHz = 20000.0;
    double bassBoostDb = 0.0;
    double trebleBoostDb = 0.0;
    bool mono = false;
    bool invertPolarity = false;
    bool softClip = false;
    bool swapChannels = false;
    bool vocalCut = false;
    bool dcBlock = false;
    QVector<double> eqDb = QVector<double>(10, 0.0);
};

class Biquad
{
public:
    void reset();
    void setPeaking(double sampleRate, double frequency, double q, double gainDb);
    void setLowShelf(double sampleRate, double frequency, double q, double gainDb);
    void setHighShelf(double sampleRate, double frequency, double q, double gainDb);
    void setHighPass(double sampleRate, double frequency, double q);
    void setLowPass(double sampleRate, double frequency, double q);
    float process(float input);
private:
    double b0 = 1.0;
    double b1 = 0.0;
    double b2 = 0.0;
    double a1 = 0.0;
    double a2 = 0.0;
    double z1 = 0.0;
    double z2 = 0.0;

    void setNormalized(double nb0, double nb1, double nb2, double na0, double na1, double na2);
};

class DspProcessor
{
public:
    void setSampleRate(double value);
    void setSettings(const DspSettings& value);
    DspSettings settings() const;
    void reset();
    void process(float* samples, qsizetype frames);
private:
    double sampleRate = 48000.0;
    DspSettings current;
    QVector<Biquad> bandsL;
    QVector<Biquad> bandsR;
    Biquad bassL;
    Biquad bassR;
    Biquad trebleL;
    Biquad trebleR;
    Biquad lowCutL;
    Biquad lowCutR;
    Biquad highCutL;
    Biquad highCutR;

    void rebuild();
};
