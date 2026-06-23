#include "audio/DspProcessor.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace
{
    constexpr double pi = 3.14159265358979323846;
    constexpr std::array<double, 10> frequencies = { 31.0, 62.0, 125.0, 250.0, 500.0, 1000.0, 2000.0, 4000.0, 8000.0, 16000.0 };

    double dbToLinear(double value)
    {
        return std::pow(10.0, value / 20.0);
    }

    float clampSample(float value)
    {
        return std::clamp(value, -1.0f, 1.0f);
    }
}

void Biquad::reset()
{
    z1 = 0.0;
    z2 = 0.0;
}

void Biquad::setNormalized(double nb0, double nb1, double nb2, double na0, double na1, double na2)
{
    if (na0 == 0.0)
    {
        b0 = 1.0;
        b1 = 0.0;
        b2 = 0.0;
        a1 = 0.0;
        a2 = 0.0;
        return;
    }

    b0 = nb0 / na0;
    b1 = nb1 / na0;
    b2 = nb2 / na0;
    a1 = na1 / na0;
    a2 = na2 / na0;
}

void Biquad::setPeaking(double sampleRate, double frequency, double q, double gainDb)
{
    const double a = std::pow(10.0, gainDb / 40.0);
    const double w0 = std::clamp(2.0 * pi * frequency / sampleRate, 0.0, pi * 0.98);
    const double alpha = std::sin(w0) / (2.0 * q);
    const double cw = std::cos(w0);

    setNormalized(
        1.0 + alpha * a,
        -2.0 * cw,
        1.0 - alpha * a,
        1.0 + alpha / a,
        -2.0 * cw,
        1.0 - alpha / a
    );
}

void Biquad::setLowShelf(double sampleRate, double frequency, double q, double gainDb)
{
    const double a = std::pow(10.0, gainDb / 40.0);
    const double w0 = std::clamp(2.0 * pi * frequency / sampleRate, 0.0, pi * 0.98);
    const double sw = std::sin(w0);
    const double cw = std::cos(w0);
    const double beta = std::sqrt(a) / std::max(0.1, q) * sw;

    setNormalized(
        a * ((a + 1.0) - (a - 1.0) * cw + beta),
        2.0 * a * ((a - 1.0) - (a + 1.0) * cw),
        a * ((a + 1.0) - (a - 1.0) * cw - beta),
        (a + 1.0) + (a - 1.0) * cw + beta,
        -2.0 * ((a - 1.0) + (a + 1.0) * cw),
        (a + 1.0) + (a - 1.0) * cw - beta
    );
}

void Biquad::setHighShelf(double sampleRate, double frequency, double q, double gainDb)
{
    const double a = std::pow(10.0, gainDb / 40.0);
    const double w0 = std::clamp(2.0 * pi * frequency / sampleRate, 0.0, pi * 0.98);
    const double sw = std::sin(w0);
    const double cw = std::cos(w0);
    const double beta = std::sqrt(a) / std::max(0.1, q) * sw;

    setNormalized(
        a * ((a + 1.0) + (a - 1.0) * cw + beta),
        -2.0 * a * ((a - 1.0) + (a + 1.0) * cw),
        a * ((a + 1.0) + (a - 1.0) * cw - beta),
        (a + 1.0) - (a - 1.0) * cw + beta,
        2.0 * ((a - 1.0) - (a + 1.0) * cw),
        (a + 1.0) - (a - 1.0) * cw - beta
    );
}

void Biquad::setHighPass(double sampleRate, double frequency, double q)
{
    const double w0 = std::clamp(2.0 * pi * frequency / sampleRate, 0.0, pi * 0.98);
    const double alpha = std::sin(w0) / (2.0 * std::max(0.1, q));
    const double cw = std::cos(w0);
    setNormalized((1.0 + cw) * 0.5, -(1.0 + cw), (1.0 + cw) * 0.5, 1.0 + alpha, -2.0 * cw, 1.0 - alpha);
}

void Biquad::setLowPass(double sampleRate, double frequency, double q)
{
    const double w0 = std::clamp(2.0 * pi * frequency / sampleRate, 0.0, pi * 0.98);
    const double alpha = std::sin(w0) / (2.0 * std::max(0.1, q));
    const double cw = std::cos(w0);
    setNormalized((1.0 - cw) * 0.5, 1.0 - cw, (1.0 - cw) * 0.5, 1.0 + alpha, -2.0 * cw, 1.0 - alpha);
}

float Biquad::process(float input)
{
    const double output = input * b0 + z1;
    z1 = input * b1 + z2 - a1 * output;
    z2 = input * b2 - a2 * output;
    return static_cast<float>(output);
}

void DspProcessor::setSampleRate(double value)
{
    sampleRate = std::max(8000.0, value);
    rebuild();
}

void DspProcessor::setSettings(const DspSettings& value)
{
    current = value;
    current.preampDb = std::clamp(current.preampDb, -24.0, 12.0);
    current.balance = std::clamp(current.balance, -1.0, 1.0);
    current.stereoWidth = std::clamp(current.stereoWidth, 0.0, 2.0);
    current.crossfeed = std::clamp(current.crossfeed, 0.0, 1.0);
    current.midGainDb = std::clamp(current.midGainDb, -24.0, 12.0);
    current.sideGainDb = std::clamp(current.sideGainDb, -24.0, 12.0);
    current.drive = std::clamp(current.drive, 0.0, 1.0);
    current.lowCutHz = std::clamp(current.lowCutHz, 0.0, 400.0);
    current.highCutHz = std::clamp(current.highCutHz, 2000.0, 20000.0);
    current.bassBoostDb = std::clamp(current.bassBoostDb, -12.0, 12.0);
    current.trebleBoostDb = std::clamp(current.trebleBoostDb, -12.0, 12.0);

    if (current.eqDb.size() != 10)
    {
        current.eqDb.resize(10);
    }

    for (double& value : current.eqDb)
    {
        value = std::clamp(value, -18.0, 18.0);
    }

    rebuild();
}

DspSettings DspProcessor::settings() const
{
    return current;
}

void DspProcessor::reset()
{
    for (Biquad& band : bandsL)
    {
        band.reset();
    }

    for (Biquad& band : bandsR)
    {
        band.reset();
    }

    bassL.reset();
    bassR.reset();
    trebleL.reset();
    trebleR.reset();
    lowCutL.reset();
    lowCutR.reset();
    highCutL.reset();
    highCutR.reset();
}

void DspProcessor::rebuild()
{
    bandsL.resize(10);
    bandsR.resize(10);

    if (current.eqDb.size() != 10)
    {
        current.eqDb.resize(10);
    }

    for (int i = 0; i < 10; ++i)
    {
        bandsL[i].setPeaking(sampleRate, frequencies[static_cast<size_t>(i)], 1.1, current.eqDb[i]);
        bandsR[i].setPeaking(sampleRate, frequencies[static_cast<size_t>(i)], 1.1, current.eqDb[i]);
    }

    bassL.setLowShelf(sampleRate, 120.0, 0.8, current.bassBoostDb);
    bassR.setLowShelf(sampleRate, 120.0, 0.8, current.bassBoostDb);
    trebleL.setHighShelf(sampleRate, 8000.0, 0.8, current.trebleBoostDb);
    trebleR.setHighShelf(sampleRate, 8000.0, 0.8, current.trebleBoostDb);
    lowCutL.setHighPass(sampleRate, current.dcBlock && current.lowCutHz < 20.0 ? 20.0 : std::max(20.0, current.lowCutHz), 0.707);
    lowCutR.setHighPass(sampleRate, current.dcBlock && current.lowCutHz < 20.0 ? 20.0 : std::max(20.0, current.lowCutHz), 0.707);
    highCutL.setLowPass(sampleRate, current.highCutHz, 0.707);
    highCutR.setLowPass(sampleRate, current.highCutHz, 0.707);
}

void DspProcessor::process(float* samples, qsizetype frames)
{
    if (!current.enabled)
    {
        return;
    }

    const float preamp = static_cast<float>(dbToLinear(current.preampDb));
    const float balance = static_cast<float>(current.balance);
    const float leftGain = balance > 0.0f ? 1.0f - balance : 1.0f;
    const float rightGain = balance < 0.0f ? 1.0f + balance : 1.0f;
    const float width = static_cast<float>(current.stereoWidth);
    const float crossfeed = static_cast<float>(current.crossfeed);
    const float midGain = static_cast<float>(dbToLinear(current.midGainDb));
    const float sideGain = static_cast<float>(dbToLinear(current.sideGainDb));
    const float drive = static_cast<float>(current.drive);
    const bool filterLow = current.dcBlock || current.lowCutHz > 0.0;
    const bool filterHigh = current.highCutHz < 19999.0;

    for (qsizetype i = 0; i < frames; ++i)
    {
        float l = samples[i * 2];
        float r = samples[i * 2 + 1];

        float mid = (l + r) * 0.5f * midGain;
        float side = (l - r) * 0.5f * width * sideGain;

        if (current.vocalCut)
        {
            mid = 0.0f;
        }

        l = mid + side;
        r = mid - side;

        const float cfL = l * (1.0f - crossfeed) + r * crossfeed;
        const float cfR = r * (1.0f - crossfeed) + l * crossfeed;
        l = cfL * preamp * leftGain;
        r = cfR * preamp * rightGain;

        if (current.mono)
        {
            const float mono = (l + r) * 0.5f;
            l = mono;
            r = mono;
        }

        if (filterLow)
        {
            l = lowCutL.process(l);
            r = lowCutR.process(r);
        }

        if (filterHigh)
        {
            l = highCutL.process(l);
            r = highCutR.process(r);
        }

        l = bassL.process(l);
        r = bassR.process(r);

        for (int band = 0; band < bandsL.size(); ++band)
        {
            l = bandsL[band].process(l);
            r = bandsR[band].process(r);
        }

        l = trebleL.process(l);
        r = trebleR.process(r);

        if (current.swapChannels)
        {
            std::swap(l, r);
        }

        if (current.invertPolarity)
        {
            l = -l;
            r = -r;
        }

        if (drive > 0.0f)
        {
            const float amount = 1.0f + drive * 5.0f;
            l = std::tanh(l * amount) / std::tanh(amount);
            r = std::tanh(r * amount) / std::tanh(amount);
        }

        if (current.softClip)
        {
            l = std::tanh(l * 1.15f) / std::tanh(1.15f);
            r = std::tanh(r * 1.15f) / std::tanh(1.15f);
        }

        if (current.limiter)
        {
            l = clampSample(l);
            r = clampSample(r);
        }

        samples[i * 2] = l;
        samples[i * 2 + 1] = r;
    }
}
