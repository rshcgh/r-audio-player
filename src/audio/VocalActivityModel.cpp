#include "audio/VocalActivityModel.h"

#include <QtGlobal>

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>

namespace
{
constexpr double pi = 3.1415926535897932384626433832795;
struct FrameFeatures
{
    qint64 timeMs = 0;
    double energy = 0.0;
    double flux = 0.0;
    double midRatio = 0.0;
    double zcr = 0.0;
    double harmonicity = 0.0;
    double voiceRatio = 0.0;
    double lowRatio = 0.0;
    double highRatio = 0.0;
    double sibilanceRatio = 0.0;
    double derivativeRatio = 0.0;
    double envelope = 0.0;
};

double logistic(double v)
{
    if (v > 30.0)
    {
        return 1.0;
    }

    if (v < -30.0)
    {
        return 0.0;
    }

    return 1.0 / (1.0 + std::exp(-v));
}

double percentile(QVector<double> values, double p)
{
    if (values.isEmpty())
    {
        return 0.0;
    }

    std::sort(values.begin(), values.end());
    const int index = qBound(0, int(std::round((values.size() - 1) * p)), values.size() - 1);
    return values[index];
}

QVector<double> smoothed(const QVector<double>& values, int radius)
{
    if (values.size() < 3 || radius <= 0)
    {
        return values;
    }

    QVector<double> out(values.size());

    for (int i = 0; i < values.size(); ++i)
    {
        double sum = 0.0;
        double weight = 0.0;

        for (int j = -radius; j <= radius; ++j)
        {
            const int index = i + j;

            if (index < 0 || index >= values.size())
            {
                continue;
            }

            const double w = double(radius + 1 - std::abs(j));
            sum += values[index] * w;
            weight += w;
        }

        out[i] = weight > 0.0 ? sum / weight : values[i];
    }

    return out;
}

double triangular(double value, double low, double mid, double high)
{
    if (value <= low || value >= high)
    {
        return 0.0;
    }

    if (value <= mid)
    {
        return (value - low) / qMax(0.000001, mid - low);
    }

    return (high - value) / qMax(0.000001, high - mid);
}

double goertzel(const DecodedAudio& audio, qint64 frame, int window, int channels, int sampleRate, double frequency)
{
    const double omega = 2.0 * pi * frequency / double(sampleRate);
    const double coeff = 2.0 * std::cos(omega);
    double q0 = 0.0;
    double q1 = 0.0;
    double q2 = 0.0;

    for (int i = 0; i < window; ++i)
    {
        const qint64 base = (frame + i) * channels;
        const double left = audio.samples[base];
        const double right = channels > 1 ? audio.samples[base + 1] : left;
        const double sample = (left + right) * 0.5 * (0.5 - 0.5 * std::cos(2.0 * pi * double(i) / qMax(1, window - 1)));
        q0 = coeff * q1 - q2 + sample;
        q2 = q1;
        q1 = q0;
    }

    return q1 * q1 + q2 * q2 - coeff * q1 * q2;
}

double harmonicity(const DecodedAudio& audio, qint64 frame, int window, int channels, int sampleRate)
{
    double energy = 0.0;

    for (int i = 0; i < window; ++i)
    {
        const qint64 base = (frame + i) * channels;
        const double left = audio.samples[base];
        const double right = channels > 1 ? audio.samples[base + 1] : left;
        const double sample = (left + right) * 0.5;
        energy += sample * sample;
    }

    if (energy <= 0.00000001)
    {
        return 0.0;
    }

    const int minLag = qMax(1, sampleRate / 420);
    const int maxLag = qMin(window - 2, sampleRate / 70);
    double best = 0.0;

    for (int lag = minLag; lag <= maxLag; lag += 3)
    {
        double correlation = 0.0;
        double lagEnergy = 0.0;

        for (int i = lag; i < window; i += 2)
        {
            const qint64 baseA = (frame + i) * channels;
            const qint64 baseB = (frame + i - lag) * channels;
            const double leftA = audio.samples[baseA];
            const double rightA = channels > 1 ? audio.samples[baseA + 1] : leftA;
            const double leftB = audio.samples[baseB];
            const double rightB = channels > 1 ? audio.samples[baseB + 1] : leftB;
            const double a = (leftA + rightA) * 0.5;
            const double b = (leftB + rightB) * 0.5;
            correlation += a * b;
            lagEnergy += b * b;
        }

        if (lagEnergy > 0.0)
        {
            best = qMax(best, correlation / std::sqrt(qMax(0.00000001, energy * lagEnergy)));
        }
    }

    return qBound(0.0, best, 1.0);
}

double vocalModelScore(const FrameFeatures& f, double energyNorm, double fluxNorm, double motion)
{
    const double zcrSpeech = triangular(f.zcr, 0.018, 0.074, 0.238);
    const double harmonicSpeech = qBound(0.0, (f.harmonicity - 0.16) / 0.50, 1.0);
    const double formantSpeech = qBound(0.0, (f.voiceRatio - 0.22) / 0.44, 1.0);
    const double midSpeech = qBound(0.0, (f.midRatio - 0.44) / 0.38, 1.0);
    const double consonantBody = qBound(0.0, (f.derivativeRatio - 0.045) / 0.30, 1.0);
    const double consonantAir = qBound(0.0, (f.sibilanceRatio - 0.012) / 0.14, 1.0);
    const double consonantSpeech = qBound(0.0, consonantBody * 0.72 + consonantAir * 0.42, 1.0);
    const double quietVoiceBoost = energyNorm < 0.38 ? qMin(0.30, formantSpeech * qMax(harmonicSpeech, zcrSpeech) * 0.34) : 0.0;
    const double percussivePenalty = qBound(0.0, (fluxNorm - 0.48) / 0.42, 1.0) * qBound(0.18, 1.12 - harmonicSpeech * 0.72 - formantSpeech * 0.34, 1.0);
    const double sidePenalty = qBound(0.0, (0.50 - f.midRatio) / 0.28, 1.0);
    const double highPenalty = qBound(0.0, (f.highRatio - 0.26) / 0.42, 1.0) * qBound(0.20, 1.0 - consonantSpeech * 0.56, 1.0);
    const double lowPenalty = qBound(0.0, (f.lowRatio - 0.30) / 0.42, 1.0) * qBound(0.20, 1.0 - harmonicSpeech * 0.42, 1.0);
    const double steadyInstrumentPenalty = motion < 0.040 && harmonicSpeech > 0.68 && consonantSpeech < 0.24 ? 0.42 : 0.0;
    const double transientInstrumentPenalty = fluxNorm > 0.58 && formantSpeech < 0.32 && consonantSpeech < 0.24 ? 0.46 : 0.0;
    const double x = -2.34
        + energyNorm * 0.72
        + formantSpeech * 1.54
        + midSpeech * 0.96
        + harmonicSpeech * 0.78
        + zcrSpeech * 0.62
        + consonantSpeech * 0.66
        + motion * 0.90
        + quietVoiceBoost
        - percussivePenalty * 1.10
        - sidePenalty * 0.64
        - highPenalty * 0.68
        - lowPenalty * 0.48
        - steadyInstrumentPenalty
        - transientInstrumentPenalty;
    return logistic(x);
}
}

VocalActivityResult VocalActivityModel::analyze(const DecodedAudio& audio)
{
    VocalActivityResult result;

    if (!audio.valid())
    {
        return result;
    }

    const int sampleRate = qMax(1, audio.sampleRate);
    const int channels = qMax(1, audio.channels);
    const int window = qBound(768, sampleRate / 12, 1536);
    const int hop = qBound(160, sampleRate / 50, 384);
    const qint64 totalFrames = audio.frameCount();
    result.durationMs = audio.durationMs();
    QVector<FrameFeatures> features;
    QVector<double> energies;
    QVector<double> fluxes;
    double previousEnergy = 0.0;

    for (qint64 frame = 0; frame + window <= totalFrames; frame += hop)
    {
        FrameFeatures f;
        f.timeMs = frame * 1000 / sampleRate;
        double midEnergy = 0.0;
        double sideEnergy = 0.0;
        double derivativeEnergy = 0.0;
        double envelope = 0.0;
        double previous = 0.0;
        int zeroCross = 0;

        for (int i = 0; i < window; ++i)
        {
            const qint64 base = (frame + i) * channels;
            const double left = audio.samples[base];
            const double right = channels > 1 ? audio.samples[base + 1] : left;
            const double mid = (left + right) * 0.5;
            const double side = (left - right) * 0.5;
            midEnergy += mid * mid;
            sideEnergy += side * side;
            envelope += std::abs(mid);

            if (i > 0)
            {
                const double diff = mid - previous;
                derivativeEnergy += diff * diff;

                if ((mid >= 0.0) != (previous >= 0.0))
                {
                    ++zeroCross;
                }
            }

            previous = mid;
        }

        midEnergy /= window;
        sideEnergy /= window;
        derivativeEnergy /= window;
        envelope /= window;
        f.energy = std::log1p(midEnergy * 4200.0);
        f.flux = qMax(0.0, f.energy - previousEnergy);
        previousEnergy = previousEnergy * 0.72 + f.energy * 0.28;
        f.midRatio = midEnergy / qMax(0.00000001, midEnergy + sideEnergy * 1.35);
        f.zcr = double(zeroCross) / double(window);
        f.derivativeRatio = derivativeEnergy / qMax(0.00000001, derivativeEnergy + midEnergy);
        f.envelope = envelope;

        const std::array<double, 12> bands = {
            goertzel(audio, frame, window, channels, sampleRate, 95.0),
            goertzel(audio, frame, window, channels, sampleRate, 150.0),
            goertzel(audio, frame, window, channels, sampleRate, 230.0),
            goertzel(audio, frame, window, channels, sampleRate, 360.0),
            goertzel(audio, frame, window, channels, sampleRate, 540.0),
            goertzel(audio, frame, window, channels, sampleRate, 760.0),
            goertzel(audio, frame, window, channels, sampleRate, 1100.0),
            goertzel(audio, frame, window, channels, sampleRate, 1650.0),
            goertzel(audio, frame, window, channels, sampleRate, 2450.0),
            goertzel(audio, frame, window, channels, sampleRate, 3400.0),
            goertzel(audio, frame, window, channels, sampleRate, 4800.0),
            goertzel(audio, frame, window, channels, sampleRate, 6500.0)
        };
        const double low = bands[0] + bands[1];
        const double voice = bands[2] + bands[3] + bands[4] + bands[5] + bands[6] + bands[7] + bands[8];
        const double sibilance = bands[9] + bands[10];
        const double high = bands[10] + bands[11];
        const double total = qMax(0.00000001, low + voice + sibilance + high);
        f.voiceRatio = voice / total;
        f.lowRatio = low / total;
        f.highRatio = high / total;
        f.sibilanceRatio = sibilance / total;
        f.harmonicity = harmonicity(audio, frame, window, channels, sampleRate);
        features << f;
        energies << f.energy;
        fluxes << f.flux;
    }

    if (features.isEmpty())
    {
        return result;
    }

    const double energyLow = percentile(energies, 0.15);
    const double energyHigh = percentile(energies, 0.94);
    const double fluxHigh = qMax(0.000001, percentile(fluxes, 0.93));
    const double energySpan = qMax(0.000001, energyHigh - energyLow);
    QVector<double> raw;
    raw.reserve(features.size());

    for (int i = 0; i < features.size(); ++i)
    {
        const double energyNorm = qBound(0.0, (features[i].energy - energyLow) / energySpan, 1.0);
        const double fluxNorm = qBound(0.0, features[i].flux / fluxHigh, 1.0);
        const double leftEnergy = i > 0 ? features[i - 1].energy : features[i].energy;
        const double rightEnergy = i + 1 < features.size() ? features[i + 1].energy : features[i].energy;
        const double motion = qBound(0.0, (std::abs(features[i].energy - leftEnergy) + std::abs(rightEnergy - features[i].energy)) / (energySpan * 1.45), 1.0);
        raw << vocalModelScore(features[i], energyNorm, fluxNorm, motion);
    }

    const QVector<double> local = smoothed(raw, 1);
    const QVector<double> regional = smoothed(raw, 4);
    double previous = 0.0;

    for (int i = 0; i < features.size(); ++i)
    {
        VocalActivityFrame frame;
        frame.timeMs = features[i].timeMs;
        frame.energy = qBound(0.0, (features[i].energy - energyLow) / energySpan, 1.0);
        frame.score = qBound(0.0, local[i] * 0.72 + regional[i] * 0.28, 1.0);
        frame.onset = qBound(0.0, (frame.score - previous) * 3.15 + qMin(0.42, features[i].flux / fluxHigh) * 0.46, 1.0);
        previous = previous * 0.38 + frame.score * 0.62;
        result.frames << frame;
    }

    result.valid = true;
    return result;
}
