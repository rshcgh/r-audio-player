#include "audio/LyricsSync.h"
#include "app/PortablePaths.h"

#include "media/AudioDecoder.h"
#include "audio/VocalActivityModel.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QStringList>
#include <QTemporaryDir>
#include <QStandardPaths>
#include <QThread>

#include <atomic>
#include <memory>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <limits>

namespace
{
struct VocalSegment
{
    qint64 startMs = 0;
    qint64 endMs = 0;
    double strength = 0.0;
};

QString cleanLyricLine(QString line)
{
    line.replace(QRegularExpression(QStringLiteral("\\[[^\\]]*\\]")), QString());
    line.replace(QRegularExpression(QStringLiteral("<[^>]+>")), QString());
    line.replace(QChar(0x2014), QLatin1Char('-'));
    line.replace(QChar(0x2013), QLatin1Char('-'));
    return line.simplified();
}

QVector<QString> splitPlainLyrics(const QString& lyrics)
{
    QVector<QString> lines;
    QString normalized = lyrics;
    normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    normalized.replace(QChar('\r'), QChar('\n'));

    for (const QString& raw : normalized.split(QChar('\n')))
    {
        const QString trimmed = raw.trimmed();

        if (trimmed.isEmpty())
        {
            continue;
        }

        if (QRegularExpression(QStringLiteral("^\\[[^\\]]+\\]$"), QRegularExpression::CaseInsensitiveOption).match(trimmed).hasMatch())
        {
            continue;
        }

        const QString cleaned = cleanLyricLine(trimmed);

        if (!cleaned.isEmpty())
        {
            lines << cleaned;
        }
    }

    return lines;
}

qint64 timestampMs(const QString& minutes, const QString& seconds, const QString& fraction)
{
    qint64 value = minutes.toLongLong() * 60000 + seconds.toLongLong() * 1000;

    if (!fraction.isEmpty())
    {
        QString padded = fraction.left(3);
        while (padded.size() < 3)
        {
            padded += QLatin1Char('0');
        }
        value += padded.toLongLong();
    }

    return value;
}

QVector<SyncedLyricLine> parseTimedLyrics(const QString& lyrics, qint64 durationHintMs)
{
    QVector<SyncedLyricLine> out;
    const QRegularExpression stamp(QStringLiteral("\\[(\\d{1,3}):(\\d{2})(?:[\\.:](\\d{1,3}))?\\]"));
    QString normalized = lyrics;
    normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    normalized.replace(QChar('\r'), QChar('\n'));

    for (const QString& raw : normalized.split(QChar('\n')))
    {
        QRegularExpressionMatchIterator it = stamp.globalMatch(raw);
        QVector<qint64> starts;

        while (it.hasNext())
        {
            const QRegularExpressionMatch match = it.next();
            starts << timestampMs(match.captured(1), match.captured(2), match.captured(3));
        }

        if (starts.isEmpty())
        {
            continue;
        }

        const QString text = cleanLyricLine(raw);

        if (text.isEmpty())
        {
            continue;
        }

        for (qint64 start : starts)
        {
            SyncedLyricLine line;
            line.startMs = qMax<qint64>(0, start);
            line.text = text;
            line.confidence = 1.0;
            out << line;
        }
    }

    std::sort(out.begin(), out.end(), [](const SyncedLyricLine& a, const SyncedLyricLine& b) { return a.startMs < b.startMs; });

    for (int i = 0; i < out.size(); ++i)
    {
        const qint64 next = i + 1 < out.size() ? out[i + 1].startMs : durationHintMs;
        out[i].endMs = next > out[i].startMs ? next - 80 : out[i].startMs + 2500;
    }

    return out;
}

int syllableWeight(const QString& text)
{
    const QString lower = text.toLower();
    int syllables = 0;
    bool inVowel = false;

    for (QChar c : lower)
    {
        const bool vowel = QStringLiteral("aeiouyáéíóúàèìòùäëïöüâêîôûæøå").contains(c);

        if (vowel && !inVowel)
        {
            ++syllables;
        }

        inVowel = vowel;
    }

    const int words = text.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts).size();
    return qMax(1, qMax(words, syllables));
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

struct VocalFrame
{
    qint64 timeMs = 0;
    double score = 0.0;
    double onset = 0.0;
    double energy = 0.0;
};

struct PhraseRegion
{
    qint64 startMs = 0;
    qint64 endMs = 0;
    double strength = 0.0;
};

QVector<VocalFrame> analyzeVocalFrames(const DecodedAudio& audio)
{
    QVector<VocalFrame> frames;
    const VocalActivityResult analysis = VocalActivityModel::analyze(audio);

    if (!analysis.valid)
    {
        return frames;
    }

    frames.reserve(analysis.frames.size());

    for (const VocalActivityFrame& source : analysis.frames)
    {
        VocalFrame frame;
        frame.timeMs = source.timeMs;
        frame.score = source.score;
        frame.onset = source.onset;
        frame.energy = source.energy;
        frames << frame;
    }

    return frames;
}

QVector<PhraseRegion> buildPhraseRegions(const QVector<VocalFrame>& frames, qint64 durationMs)
{
    QVector<PhraseRegion> regions;

    if (frames.isEmpty())
    {
        PhraseRegion full;
        full.startMs = 0;
        full.endMs = qMax<qint64>(durationMs, 1);
        full.strength = 0.15;
        regions << full;
        return regions;
    }

    QVector<double> scores;
    QVector<double> energies;
    scores.reserve(frames.size());
    energies.reserve(frames.size());

    for (const VocalFrame& frame : frames)
    {
        scores << frame.score;
        energies << frame.energy;
    }

    const double p60 = percentile(scores, 0.60);
    const double p74 = percentile(scores, 0.74);
    const double p90 = percentile(scores, 0.90);
    const double energyFloor = percentile(energies, 0.12);
    const double threshold = qBound(0.22, p60 * 0.42 + p74 * 0.38 + p90 * 0.20, 0.72);
    const double sustain = qMax(0.12, threshold * 0.62);
    bool active = false;
    PhraseRegion current;
    int weakRun = 0;

    const auto appendRegion = [&regions](PhraseRegion region) {
        if (region.endMs - region.startMs < 180)
        {
            return;
        }

        if (!regions.isEmpty() && region.startMs - regions.last().endMs <= 360)
        {
            regions.last().endMs = qMax(regions.last().endMs, region.endMs);
            regions.last().strength = qMax(regions.last().strength, region.strength);
        }
        else
        {
            regions << region;
        }
    };

    for (const VocalFrame& frame : frames)
    {
        const bool energeticEnough = frame.energy >= energyFloor * 0.62 || frame.score >= threshold * 1.12;
        const bool clearOnset = frame.onset >= 0.36 && frame.score >= qMax(sustain * 1.14, threshold * 0.72);
        const bool isStrong = frame.score >= threshold && energeticEnough;
        const bool isSustain = active && frame.score >= sustain && energeticEnough;
        const bool isActive = isStrong || clearOnset || isSustain;

        if (isActive && !active)
        {
            current = PhraseRegion{};
            current.startMs = qMax<qint64>(0, frame.timeMs - (clearOnset ? 70 : 130));
            current.endMs = frame.timeMs + 210;
            current.strength = qMax(frame.score, frame.onset * 0.72);
            active = true;
            weakRun = 0;
        }
        else if (isActive)
        {
            current.endMs = frame.timeMs + 220;
            current.strength = qMax(current.strength, qMax(frame.score, frame.onset * 0.72));
            weakRun = frame.score < threshold * 0.68 ? weakRun + 1 : 0;
        }
        else if (active)
        {
            ++weakRun;

            if (weakRun >= 3)
            {
                appendRegion(current);
                active = false;
                weakRun = 0;
            }
        }
    }

    if (active)
    {
        appendRegion(current);
    }

    if (regions.size() > 1)
    {
        QVector<PhraseRegion> pruned;
        const double keepStrength = qMax(0.16, percentile(scores, 0.52));

        for (const PhraseRegion& region : regions)
        {
            if (region.strength >= keepStrength || (region.endMs - region.startMs >= 900 && region.strength >= keepStrength * 0.78))
            {
                pruned << region;
            }
        }

        if (!pruned.isEmpty())
        {
            regions = pruned;
        }
    }

    if (regions.isEmpty())
    {
        PhraseRegion full;
        full.startMs = 0;
        full.endMs = durationMs > 0 ? durationMs : frames.last().timeMs + 2000;
        full.strength = qMax(0.12, p74);
        regions << full;
    }

    return regions;
}

double scoreAt(const QVector<VocalFrame>& frames, qint64 timeMs)
{
    if (frames.isEmpty())
    {
        return 0.0;
    }

    auto it = std::lower_bound(frames.begin(), frames.end(), timeMs, [](const VocalFrame& frame, qint64 value) { return frame.timeMs < value; });

    if (it == frames.begin())
    {
        return it->score;
    }

    if (it == frames.end())
    {
        return frames.last().score;
    }

    const VocalFrame& right = *it;
    const VocalFrame& left = *(it - 1);
    const qint64 span = qMax<qint64>(1, right.timeMs - left.timeMs);
    const double ratio = double(timeMs - left.timeMs) / double(span);
    return left.score * (1.0 - ratio) + right.score * ratio;
}

double onsetAt(const QVector<VocalFrame>& frames, qint64 timeMs)
{
    if (frames.isEmpty())
    {
        return 0.0;
    }

    auto it = std::lower_bound(frames.begin(), frames.end(), timeMs, [](const VocalFrame& frame, qint64 value) { return frame.timeMs < value; });

    if (it == frames.begin())
    {
        return it->onset;
    }

    if (it == frames.end())
    {
        return frames.last().onset;
    }

    const VocalFrame& right = *it;
    const VocalFrame& left = *(it - 1);
    const qint64 span = qMax<qint64>(1, right.timeMs - left.timeMs);
    const double ratio = double(timeMs - left.timeMs) / double(span);
    return left.onset * (1.0 - ratio) + right.onset * ratio;
}

QVector<qint64> buildOnsets(const QVector<VocalFrame>& frames, const QVector<PhraseRegion>& regions)
{
    QVector<qint64> onsets;

    if (frames.isEmpty())
    {
        for (const PhraseRegion& region : regions)
        {
            onsets << region.startMs;
        }

        return onsets;
    }

    QVector<double> onsetValues;
    QVector<double> scoreValues;
    onsetValues.reserve(frames.size());
    scoreValues.reserve(frames.size());

    for (const VocalFrame& frame : frames)
    {
        onsetValues << frame.onset;
        scoreValues << frame.score;
    }

    const double onsetGate = qBound(0.20, percentile(onsetValues, 0.80), 0.70);
    const double scoreGate = qBound(0.16, percentile(scoreValues, 0.54), 0.60);

    for (const PhraseRegion& region : regions)
    {
        onsets << region.startMs;
        qint64 last = region.startMs;
        double lastStrength = scoreAt(frames, region.startMs);

        for (const VocalFrame& frame : frames)
        {
            if (frame.timeMs < region.startMs + 80 || frame.timeMs > region.endMs - 70)
            {
                continue;
            }

            const bool enoughGap = frame.timeMs - last >= 135;
            const bool strongOnset = frame.onset >= onsetGate && frame.score >= scoreGate;
            const bool softOnset = frame.onset >= onsetGate * 0.68 && frame.score >= qMax(0.13, scoreGate * 0.74) && frame.score >= lastStrength * 0.76;

            if (enoughGap && (strongOnset || softOnset))
            {
                onsets << frame.timeMs;
                last = frame.timeMs;
                lastStrength = frame.score;
            }
        }
    }

    std::sort(onsets.begin(), onsets.end());
    QVector<qint64> unique;

    for (qint64 onset : onsets)
    {
        if (unique.isEmpty() || onset - unique.last() >= 105)
        {
            unique << onset;
        }
        else if (scoreAt(frames, onset) + onsetAt(frames, onset) > scoreAt(frames, unique.last()) + onsetAt(frames, unique.last()))
        {
            unique.last() = onset;
        }
    }

    return unique;
}

qint64 durationTargetForLine(const QString& line)
{
    const int weight = syllableWeight(line);
    const int chars = line.size();
    const int words = line.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts).size();
    const bool veryShort = words <= 2 && chars <= 14;
    const bool punctuationPause = line.endsWith(QLatin1Char('.')) || line.endsWith(QLatin1Char('!')) || line.endsWith(QLatin1Char('?')) || line.endsWith(QLatin1Char(',')) || line.endsWith(QLatin1Char(';')) || line.endsWith(QLatin1Char(':'));
    const qint64 base = veryShort ? qint64(120) : (words <= 4 && chars <= 26 ? qint64(190) : qint64(300));
    const qint64 target = base + weight * (veryShort ? qint64(118) : qint64(190)) + chars * 9 + (punctuationPause ? 130 : 0);
    return qBound<qint64>(veryShort ? qint64(170) : (words <= 4 ? qint64(270) : qint64(420)), target, qint64(6400));
}

qint64 nearestOnset(const QVector<qint64>& onsets, qint64 expected, qint64 earliest, qint64 latest)
{
    qint64 best = expected;
    qint64 bestScore = std::numeric_limits<qint64>::max();

    for (qint64 onset : onsets)
    {
        if (onset < earliest || onset > latest)
        {
            continue;
        }

        const qint64 score = qAbs(onset - expected) + (onset > expected ? 70 : 0);

        if (score < bestScore)
        {
            bestScore = score;
            best = onset;
        }
    }

    return best;
}

qint64 bestHeuristicStart(const QVector<qint64>& onsets, const QVector<VocalFrame>& frames, const QVector<PhraseRegion>& regions, qint64 expected, qint64 earliest, qint64 latest, qint64 preferredGap)
{
    QVector<qint64> candidates;
    candidates << qBound(earliest, expected, latest);
    candidates << nearestOnset(onsets, expected, earliest, latest);

    for (qint64 onset : onsets)
    {
        if (onset >= earliest && onset <= latest && qAbs(onset - expected) <= preferredGap)
        {
            candidates << onset;
        }
    }

    for (const PhraseRegion& region : regions)
    {
        if (region.startMs >= earliest && region.startMs <= latest)
        {
            candidates << region.startMs;
        }
    }

    std::sort(candidates.begin(), candidates.end());
    candidates.erase(std::unique(candidates.begin(), candidates.end()), candidates.end());
    qint64 best = candidates.isEmpty() ? qBound(earliest, expected, latest) : candidates.first();
    double bestCost = std::numeric_limits<double>::max();

    for (qint64 candidate : candidates)
    {
        const double distance = double(qAbs(candidate - expected)) / double(qMax<qint64>(280, preferredGap));
        const double vocal = scoreAt(frames, candidate);
        const double onset = onsetAt(frames, candidate);
        double regionCost = 0.35;

        for (const PhraseRegion& region : regions)
        {
            if (candidate >= region.startMs - 160 && candidate <= region.endMs + 120)
            {
                regionCost = 0.0;
                break;
            }
        }

        const double cost = distance * 1.16 + (1.0 - vocal) * 0.92 + (1.0 - onset) * 0.28 + regionCost + (candidate > expected ? 0.10 : -0.03);

        if (cost < bestCost)
        {
            bestCost = cost;
            best = candidate;
        }
    }

    return best;
}

qint64 weightedRegionTime(const QVector<PhraseRegion>& regions, double ratio)
{
    if (regions.isEmpty())
    {
        return 0;
    }

    double total = 0.0;

    for (const PhraseRegion& region : regions)
    {
        total += qMax<qint64>(1, region.endMs - region.startMs) * qBound(0.18, region.strength, 1.0);
    }

    if (total <= 0.0)
    {
        return regions.first().startMs;
    }

    const double target = qBound(0.0, ratio, 1.0) * total;
    double consumed = 0.0;

    for (const PhraseRegion& region : regions)
    {
        const double strength = qBound(0.18, region.strength, 1.0);
        const double amount = qMax<qint64>(1, region.endMs - region.startMs) * strength;

        if (consumed + amount >= target)
        {
            const double local = (target - consumed) / qMax(0.000001, amount);
            return region.startMs + qint64((region.endMs - region.startMs) * local);
        }

        consumed += amount;
    }

    return regions.last().endMs;
}


struct PythonCommand
{
    QString program;
    QStringList arguments;
};

struct MlAttempt
{
    bool valid = false;
    LyricsSyncResult result;
    QString status;
};

bool cancelled(const std::shared_ptr<std::atomic_bool>& cancel)
{
    return cancel && cancel->load();
}

void drainProcessOutput(QProcess& process, QString* output)
{
    const QByteArray data = process.readAll();

    if (output && !data.isEmpty())
    {
        output->append(QString::fromUtf8(data));

        if (output->size() > 8000)
        {
            output->remove(0, output->size() - 8000);
        }
    }
}

QProcessEnvironment mlProcessEnvironment()
{
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("PYTHONUNBUFFERED"), QStringLiteral("1"));
    env.insert(QStringLiteral("PYTHONIOENCODING"), QStringLiteral("utf-8"));
    env.insert(QStringLiteral("TOKENIZERS_PARALLELISM"), QStringLiteral("false"));
    env.insert(QStringLiteral("R_AUDIO_PLAYER_LYRICSYNC_DEVICE"), QStringLiteral("cpu"));
    env.insert(QStringLiteral("R_AUDIO_PLAYER_LYRICSYNC_COMPUTE"), QStringLiteral("int8"));
    env.insert(QStringLiteral("OMP_NUM_THREADS"), QString::number(qBound(2, QThread::idealThreadCount(), 12)));
    env.insert(QStringLiteral("MKL_NUM_THREADS"), QString::number(qBound(2, QThread::idealThreadCount(), 12)));
    env.insert(QStringLiteral("R_AUDIO_PLAYER_LYRICSYNC_EARLY_STOP_QUALITY"), QStringLiteral("0.82"));
    env.insert(QStringLiteral("R_AUDIO_PLAYER_LYRICSYNC_EARLY_STOP_MATCHED"), QStringLiteral("0.62"));
    env.insert(QStringLiteral("R_AUDIO_PLAYER_LYRICSYNC_PASS_STOP_QUALITY"), QStringLiteral("0.82"));
    env.insert(QStringLiteral("R_AUDIO_PLAYER_LYRICSYNC_PASS_STOP_MATCHED"), QStringLiteral("0.62"));
    env.insert(QStringLiteral("R_AUDIO_PLAYER_LYRICSYNC_WHISPERX_MIN_QUALITY"), QStringLiteral("0.58"));
    env.insert(QStringLiteral("R_AUDIO_PLAYER_LYRICSYNC_DEMUCS_MIN_QUALITY"), QStringLiteral("0.52"));

    return env;
}

void stopProcess(QProcess& process)
{
    if (process.state() == QProcess::NotRunning)
    {
        return;
    }

    process.terminate();

    if (process.waitForFinished(1500))
    {
        drainProcessOutput(process, nullptr);
        return;
    }

#if defined(Q_OS_WIN)
    const qint64 pid = process.processId();

    if (pid > 0)
    {
        QProcess::execute(QStringLiteral("taskkill"), QStringList{ QStringLiteral("/PID"), QString::number(pid), QStringLiteral("/T"), QStringLiteral("/F") });
    }
#endif

    process.kill();
    process.waitForFinished(2500);
    drainProcessOutput(process, nullptr);
}

QString toolsDirPath()
{
    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
        appDir + QStringLiteral("/tools"),
        appDir + QStringLiteral("/../tools"),
        QDir::currentPath() + QStringLiteral("/tools")
    };

    for (const QString& candidate : candidates)
    {
        if (QFileInfo::exists(candidate + QStringLiteral("/lyricsync_ml.py")))
        {
            return QDir::cleanPath(candidate);
        }
    }

    return QString();
}

QString mlScriptPath()
{
    const QString tools = toolsDirPath();
    return tools.isEmpty() ? QString() : tools + QStringLiteral("/lyricsync_ml.py");
}

QString mlBootstrapPath()
{
    const QString tools = toolsDirPath();
    const QString path = tools.isEmpty() ? QString() : tools + QStringLiteral("/lyricsync_ml_bootstrap.py");
    return QFileInfo::exists(path) ? path : QString();
}

QString mlEnvRootPath()
{
    const QString forced = QString::fromLocal8Bit(qgetenv("R_AUDIO_PLAYER_LYRICSYNC_ENV_DIR")).trimmed();

    if (!forced.isEmpty())
    {
        return QDir::cleanPath(forced);
    }

    return PortablePaths::pathInData(QStringLiteral("lyricsync_venv"));
}

QVector<PythonCommand> venvPythonCommands(const QString&)
{
    QVector<PythonCommand> commands;
    const QString envRoot = mlEnvRootPath();
#ifdef Q_OS_WIN
    commands << PythonCommand{envRoot + QStringLiteral("/Scripts/python.exe"), {}};
#else
    commands << PythonCommand{envRoot + QStringLiteral("/bin/python"), {}};
#endif
    return commands;
}


bool pythonHasLyricsyncBackend(const PythonCommand& command)
{
    if (command.program.isEmpty())
    {
        return false;
    }

    if ((command.program.contains(QLatin1Char('/')) || command.program.contains(QLatin1Char('\\'))) && !QFileInfo::exists(command.program))
    {
        return false;
    }

    QStringList arguments = command.arguments;
    arguments << QStringLiteral("-c") << QStringLiteral("import faster_whisper, rapidfuzz");
    QProcess process;
    process.setProcessEnvironment(mlProcessEnvironment());
    process.setProgram(command.program);
    process.setArguments(arguments);
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start();

    if (!process.waitForStarted(3000))
    {
        return false;
    }

    QElapsedTimer timer;
    timer.start();

    while (!process.waitForFinished(100))
    {
        drainProcessOutput(process, nullptr);

        if (timer.elapsed() > 15000)
        {
            stopProcess(process);
            return false;
        }
    }

    drainProcessOutput(process, nullptr);
    return process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
}

PythonCommand pythonCommandFromProgram(const QString& program)
{
#ifdef Q_OS_WIN
    if (program == QStringLiteral("py") || QFileInfo(program).fileName().compare(QStringLiteral("py.exe"), Qt::CaseInsensitive) == 0)
    {
        return PythonCommand{program, {QStringLiteral("-3")}};
    }
#endif
    return PythonCommand{program, {}};
}

QVector<PythonCommand> systemPythonCommands()
{
    QVector<PythonCommand> commands;
#ifdef Q_OS_WIN
    commands << PythonCommand{QStringLiteral("py"), {QStringLiteral("-3")}};
    commands << PythonCommand{QStringLiteral("python"), {}};
#endif
    commands << PythonCommand{QStringLiteral("python3"), {}};
    commands << PythonCommand{QStringLiteral("python"), {}};
    return commands;
}

QVector<PythonCommand> pythonCommands()
{
    QVector<PythonCommand> commands;
    const QString forced = QString::fromLocal8Bit(qgetenv("R_AUDIO_PLAYER_PYTHON")).trimmed();

    if (!forced.isEmpty())
    {
        commands << PythonCommand{forced, {}};
        return commands;
    }

    const QString tools = toolsDirPath();

    if (!tools.isEmpty())
    {
        for (const PythonCommand& venv : venvPythonCommands(tools))
        {
            if (QFileInfo::exists(venv.program))
            {
                commands << venv;
            }
        }
    }

    commands += systemPythonCommands();
    return commands;
}

QVector<PythonCommand> readyPythonCommands()
{
    QVector<PythonCommand> ready;
    const QString forced = QString::fromLocal8Bit(qgetenv("R_AUDIO_PLAYER_PYTHON")).trimmed();

    if (!forced.isEmpty())
    {
        const PythonCommand command = pythonCommandFromProgram(forced);

        if (pythonHasLyricsyncBackend(command))
        {
            ready << command;
        }

        return ready;
    }

    const QString tools = toolsDirPath();

    if (!tools.isEmpty())
    {
        for (const PythonCommand& venv : venvPythonCommands(tools))
        {
            if (pythonHasLyricsyncBackend(venv))
            {
                ready << venv;
            }
        }
    }

    for (const PythonCommand& system : systemPythonCommands())
    {
        if (pythonHasLyricsyncBackend(system))
        {
            ready << system;
        }
    }

    return ready;
}

int mlSetupTimeoutMs()
{
    bool ok = false;
    const int configured = qEnvironmentVariableIntValue("R_AUDIO_PLAYER_LYRICSYNC_SETUP_TIMEOUT_MS", &ok);
    return ok && configured > 0 ? configured : 1800000;
}

bool ensureMlBackendReady(QString* status, const std::shared_ptr<std::atomic_bool>& cancel)
{
    if (cancelled(cancel))
    {
        if (status)
        {
            *status = QStringLiteral("lyric sync cancelled");
        }

        return false;
    }

    if (!QString::fromLocal8Bit(qgetenv("R_AUDIO_PLAYER_PYTHON")).trimmed().isEmpty())
    {
        return true;
    }

    const QString tools = toolsDirPath();

    if (tools.isEmpty())
    {
        return false;
    }

    for (const PythonCommand& venv : venvPythonCommands(tools))
    {
        if (pythonHasLyricsyncBackend(venv))
        {
            return true;
        }
    }

    const QString bootstrap = mlBootstrapPath();

    if (bootstrap.isEmpty())
    {
        return false;
    }

    QString lastOutput;

    for (const PythonCommand& command : systemPythonCommands())
    {
        if (cancelled(cancel))
        {
            if (status)
            {
                *status = QStringLiteral("lyric sync cancelled");
            }

            return false;
        }

        QStringList arguments = command.arguments;
        arguments << bootstrap
                  << QStringLiteral("--tools-dir") << tools
                  << QStringLiteral("--env-dir") << mlEnvRootPath()
                  << QStringLiteral("--if-missing")
                  << QStringLiteral("--quiet");

        QProcess process;
        process.setProcessEnvironment(mlProcessEnvironment());
        process.setProgram(command.program);
        process.setArguments(arguments);
        process.setProcessChannelMode(QProcess::MergedChannels);
        process.start();

        if (!process.waitForStarted(5000))
        {
            continue;
        }

        QElapsedTimer timer;
        timer.start();
        QString output;

        while (!process.waitForFinished(250))
        {
            drainProcessOutput(process, &output);
            if (cancelled(cancel))
            {
                stopProcess(process);
                drainProcessOutput(process, &output);

                if (status)
                {
                    *status = QStringLiteral("lyric sync cancelled");
                }

                return false;
            }

            if (timer.elapsed() > mlSetupTimeoutMs())
            {
                stopProcess(process);
                drainProcessOutput(process, &output);
                lastOutput = output.trimmed().isEmpty() ? QStringLiteral("lyric sync ml setup timed out") : QStringLiteral("lyric sync ml setup timed out: %1").arg(output.trimmed().left(360));
                break;
            }
        }

        if (process.state() != QProcess::NotRunning)
        {
            continue;
        }

        drainProcessOutput(process, &output);
        lastOutput = output.trimmed();

        if (process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0 && !readyPythonCommands().isEmpty())
        {
            return true;
        }
    }

    if (status && !lastOutput.isEmpty())
    {
        *status = QStringLiteral("ml setup failed: %1").arg(lastOutput.left(360));
    }

    return false;
}

int mlTimeoutMs()
{
    bool ok = false;
    const int configured = qEnvironmentVariableIntValue("R_AUDIO_PLAYER_LYRICSYNC_TIMEOUT_MS", &ok);
    return ok && configured > 0 ? configured : 1800000;
}

MlAttempt tryMlLyricsSync(const QString& lyrics, const QString& audioPath, qint64 durationHintMs, const std::shared_ptr<std::atomic_bool>& cancel)
{
    MlAttempt attempt;

    if (cancelled(cancel) || audioPath.isEmpty())
    {
        return attempt;
    }

    const QString script = mlScriptPath();

    if (script.isEmpty())
    {
        return attempt;
    }

    if (!ensureMlBackendReady(&attempt.status, cancel))
    {
        return attempt;
    }

    const QVector<PythonCommand> commands = readyPythonCommands();

    if (commands.isEmpty())
    {
        attempt.status = QStringLiteral("ml backend failed; faster-whisper is not installed");
        return attempt;
    }

    QTemporaryDir dir;

    if (!dir.isValid())
    {
        return attempt;
    }

    const QString lyricsPath = dir.filePath(QStringLiteral("lyrics.txt"));
    const QString outPath = dir.filePath(QStringLiteral("synced.json"));
    QFile lyricsFile(lyricsPath);

    if (!lyricsFile.open(QIODevice::WriteOnly | QIODevice::Text))
    {
        return attempt;
    }

    lyricsFile.write(lyrics.toUtf8());
    lyricsFile.close();

    for (const PythonCommand& command : commands)
    {
        if (cancelled(cancel))
        {
            attempt.status = QStringLiteral("lyric sync cancelled");
            return attempt;
        }

        QStringList arguments = command.arguments;
        arguments << script
                  << QStringLiteral("--audio") << audioPath
                  << QStringLiteral("--lyrics") << lyricsPath
                  << QStringLiteral("--out") << outPath
                  << QStringLiteral("--duration-ms") << QString::number(qMax<qint64>(0, durationHintMs))
                  << QStringLiteral("--timeout-seconds") << QString::number(qMax(45, mlTimeoutMs() / 1000 - 10));

        QProcess process;
        process.setProcessEnvironment(mlProcessEnvironment());
        process.setProgram(command.program);
        process.setArguments(arguments);
        process.setProcessChannelMode(QProcess::MergedChannels);
        process.start();

        if (!process.waitForStarted(5000))
        {
            continue;
        }

        QElapsedTimer timer;
        timer.start();
        QString output;
        bool timedOut = false;

        while (!process.waitForFinished(250))
        {
            drainProcessOutput(process, &output);

            if (cancelled(cancel))
            {
                stopProcess(process);
                drainProcessOutput(process, &output);
                attempt.status = QStringLiteral("lyric sync cancelled");
                return attempt;
            }

            if (timer.elapsed() > mlTimeoutMs())
            {
                stopProcess(process);
                drainProcessOutput(process, &output);
                attempt.status = output.trimmed().isEmpty() ? QStringLiteral("ml backend timed out") : QStringLiteral("ml backend timed out: %1").arg(output.trimmed().left(360));
                timedOut = true;
                break;
            }
        }

        drainProcessOutput(process, &output);

        if (timedOut)
        {
            return attempt;
        }

        if (process.state() != QProcess::NotRunning || process.exitStatus() != QProcess::NormalExit)
        {
            attempt.status = output.trimmed().isEmpty() ? QStringLiteral("ml backend stopped unexpectedly") : QStringLiteral("ml backend stopped unexpectedly: %1").arg(output.trimmed().left(360));
            return attempt;
        }

        if (process.exitCode() == 124)
        {
            attempt.status = QStringLiteral("ml backend timed out");
            return attempt;
        }

        QFile outFile(outPath);

        if (!outFile.open(QIODevice::ReadOnly))
        {
            if (process.exitCode() != 0)
            {
                attempt.status = output.trimmed().isEmpty() ? QStringLiteral("ml backend failed") : QStringLiteral("ml backend failed: %1").arg(output.trimmed().left(360));
                return attempt;
            }

            continue;
        }

        const QJsonDocument document = QJsonDocument::fromJson(outFile.readAll());
        outFile.close();

        if (!document.isObject())
        {
            continue;
        }

        const QJsonObject root = document.object();
        const QJsonArray items = root.value(QStringLiteral("lines")).toArray();

        if (!root.value(QStringLiteral("ok")).toBool(false) || items.isEmpty())
        {
            attempt.status = root.value(QStringLiteral("status")).toString();
            continue;
        }

        LyricsSyncResult result;
        result.hasLyrics = true;
        result.status = root.value(QStringLiteral("status")).toString(QStringLiteral("matched with ml backend"));

        for (const QJsonValue& value : items)
        {
            const QJsonObject item = value.toObject();
            const QString text = item.value(QStringLiteral("text")).toString().simplified();

            if (text.isEmpty())
            {
                continue;
            }

            SyncedLyricLine line;
            line.startMs = qMax<qint64>(0, qint64(std::llround(item.value(QStringLiteral("start_ms")).toDouble())));
            line.endMs = qMax<qint64>(line.startMs + 420, qint64(std::llround(item.value(QStringLiteral("end_ms")).toDouble())));
            line.text = text;
            line.confidence = qBound(0.0, item.value(QStringLiteral("confidence")).toDouble(0.70), 1.0);
            result.lines << line;
        }

        if (result.lines.isEmpty())
        {
            continue;
        }

        std::sort(result.lines.begin(), result.lines.end(), [](const SyncedLyricLine& a, const SyncedLyricLine& b) { return a.startMs < b.startMs; });

        for (int i = 0; i + 1 < result.lines.size(); ++i)
        {
            result.lines[i].endMs = qBound(result.lines[i].startMs + qint64(420), result.lines[i].endMs, result.lines[i + 1].startMs - qint64(40));
        }

        attempt.valid = true;
        attempt.result = result;
        return attempt;
    }

    return attempt;
}

QVector<SyncedLyricLine> alignPlainLyrics(const QVector<QString>& textLines, const QVector<VocalFrame>& frames, const QVector<PhraseRegion>& regions, qint64 durationMs)
{
    QVector<SyncedLyricLine> out;

    if (textLines.isEmpty())
    {
        return out;
    }

    const qint64 firstMs = qMax<qint64>(0, regions.first().startMs - 240);
    const qint64 lastMs = qMax(firstMs + qint64(textLines.size()) * 280, qMax(durationMs, regions.last().endMs + 520));
    QVector<double> weights;
    weights.reserve(textLines.size());
    double totalWeight = 0.0;

    for (const QString& line : textLines)
    {
        const double weight = double(durationTargetForLine(line));
        weights << weight;
        totalWeight += weight;
    }

    const QVector<qint64> onsets = buildOnsets(frames, regions);
    qint64 cursor = firstMs;
    double consumed = 0.0;

    for (int i = 0; i < textLines.size(); ++i)
    {
        const qint64 nominalDuration = durationTargetForLine(textLines[i]);
        const int words = textLines[i].split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts).size();
        const bool veryShort = words <= 2 && textLines[i].size() <= 14;
        const bool compactRun = veryShort && ((i > 0 && textLines[i - 1].split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts).size() <= 3) || (i + 1 < textLines.size() && textLines[i + 1].split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts).size() <= 3));
        const double centerBias = compactRun ? 0.06 : (veryShort ? 0.10 : 0.22);
        const double centerRatio = totalWeight > 0.0 ? (consumed + weights[i] * centerBias) / totalWeight : double(i) / qMax(1, textLines.size());
        const qint64 expected = weightedRegionTime(regions, centerRatio);
        const qint64 remainingLines = textLines.size() - i - 1;
        const qint64 minimumGap = compactRun ? qint64(135) : (veryShort ? qint64(170) : qBound<qint64>(qint64(240), nominalDuration / 3, qint64(560)));
        const qint64 latest = qMax(cursor, lastMs - remainingLines * qint64(160));
        const qint64 earliest = qMax(firstMs, cursor - qMin<qint64>(compactRun ? qint64(520) : qint64(360), minimumGap * qint64(2)));
        const qint64 lookahead = qBound<qint64>(compactRun ? qint64(420) : qint64(760), nominalDuration + (compactRun ? qint64(900) : qint64(1500)), compactRun ? qint64(2400) : qint64(5200));
        const qint64 advanceBias = compactRun ? qint64(220) : (veryShort ? qint64(150) : qint64(90));
        const qint64 expectedStart = qMax(cursor - qMin<qint64>(minimumGap, advanceBias), expected - advanceBias);
        qint64 start = bestHeuristicStart(onsets, frames, regions, expectedStart, earliest, qMin(latest, expected + lookahead), lookahead);

        if (start < cursor - qMin<qint64>(compactRun ? qint64(520) : qint64(360), minimumGap * qint64(2)))
        {
            start = cursor - qMin<qint64>(compactRun ? qint64(260) : qint64(180), minimumGap);
        }

        if (qAbs(start - expected) > lookahead && cursor <= latest)
        {
            start = qMax(earliest, expectedStart);
        }

        SyncedLyricLine line;
        line.startMs = qBound(firstMs, start, latest);
        line.endMs = qMin(lastMs, line.startMs + nominalDuration);
        line.text = textLines[i];
        const double vocal = scoreAt(frames, line.startMs);
        const double onset = onsetAt(frames, line.startMs);
        line.confidence = frames.isEmpty() ? 0.22 : qBound(0.26, 0.38 + vocal * 0.34 + onset * 0.18 + (onsets.contains(line.startMs) ? 0.10 : 0.0), 0.94);
        out << line;
        cursor = line.startMs + minimumGap;
        consumed += weights[i];
    }

    for (int i = 0; i + 1 < out.size(); ++i)
    {
        const qint64 minLength = out[i].text.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts).size() <= 2 ? qint64(105) : qint64(170);
        const qint64 latestEnd = out[i + 1].startMs - qint64(28);
        out[i].endMs = latestEnd <= out[i].startMs + minLength ? qMax(out[i].startMs + qint64(75), latestEnd) : qBound(out[i].startMs + minLength, latestEnd, out[i].startMs + durationTargetForLine(out[i].text));
    }

    if (!out.isEmpty())
    {
        out.last().endMs = qMax(out.last().endMs, out.last().startMs + durationTargetForLine(out.last().text));
    }

    return out;
}


QString lyricsCacheRoot()
{
    const QString path = PortablePaths::pathInCache(QStringLiteral("lyricsync/cache"));
    QDir().mkpath(path);
    return path;
}

QString lyricsCachePath(const QString& lyrics, const QString& audioPath, qint64 durationHintMs, bool useMl)
{
    QFileInfo info(audioPath);
    QByteArray material;
    material += "lyricsync-v9\n";
    material += useMl ? "ml-software\n" : "heuristic\n";
    material += lyrics.toUtf8();
    material += "\n";
    material += audioPath.toUtf8();
    material += "\n";
    material += QByteArray::number(info.exists() ? info.size() : 0);
    material += "\n";
    material += QByteArray::number(info.exists() ? info.lastModified().toMSecsSinceEpoch() : 0);
    material += "\n";
    material += QByteArray::number(durationHintMs);
    const QString key = QString::fromLatin1(QCryptographicHash::hash(material, QCryptographicHash::Sha1).toHex());
    return QDir(lyricsCacheRoot()).filePath(key + QStringLiteral(".json"));
}

bool readLyricsCache(const QString& path, LyricsSyncResult* result)
{
    QFile file(path);

    if (!result || !file.open(QIODevice::ReadOnly))
    {
        return false;
    }

    const QJsonDocument document = QJsonDocument::fromJson(file.readAll());

    if (!document.isObject())
    {
        return false;
    }

    const QJsonObject root = document.object();
    LyricsSyncResult cached;
    cached.status = root.value(QStringLiteral("status")).toString();
    cached.timedFromTags = root.value(QStringLiteral("timedFromTags")).toBool(false);
    cached.hasLyrics = root.value(QStringLiteral("hasLyrics")).toBool(false);
    const QJsonArray lines = root.value(QStringLiteral("lines")).toArray();

    for (const QJsonValue& value : lines)
    {
        const QJsonObject item = value.toObject();
        SyncedLyricLine line;
        line.startMs = qint64(std::llround(item.value(QStringLiteral("startMs")).toDouble()));
        line.endMs = qint64(std::llround(item.value(QStringLiteral("endMs")).toDouble()));
        line.text = item.value(QStringLiteral("text")).toString();
        line.confidence = item.value(QStringLiteral("confidence")).toDouble();

        if (!line.text.isEmpty())
        {
            cached.lines << line;
        }
    }

    if (!cached.hasLyrics || cached.lines.isEmpty())
    {
        return false;
    }

    *result = cached;
    return true;
}

void writeLyricsCache(const QString& path, const LyricsSyncResult& result)
{
    if (!result.hasLyrics || result.lines.isEmpty())
    {
        return;
    }

    QFile file(path);

    if (!file.open(QIODevice::WriteOnly))
    {
        return;
    }

    QJsonObject root;
    root.insert(QStringLiteral("status"), result.status);
    root.insert(QStringLiteral("timedFromTags"), result.timedFromTags);
    root.insert(QStringLiteral("hasLyrics"), result.hasLyrics);
    QJsonArray lines;

    for (const SyncedLyricLine& line : result.lines)
    {
        QJsonObject item;
        item.insert(QStringLiteral("startMs"), double(line.startMs));
        item.insert(QStringLiteral("endMs"), double(line.endMs));
        item.insert(QStringLiteral("text"), line.text);
        item.insert(QStringLiteral("confidence"), line.confidence);
        lines.append(item);
    }

    root.insert(QStringLiteral("lines"), lines);
    file.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
}

}

bool LyricsSync::hasCachedSync(const QString& lyrics, const QString& audioPath, qint64 durationHintMs, bool useMl)
{
    LyricsSyncResult cached;
    return readLyricsCache(lyricsCachePath(lyrics.trimmed(), audioPath, durationHintMs, useMl), &cached);
}

bool LyricsSync::hasEmbeddedTiming(const QString& lyrics, qint64 durationHintMs)
{
    return !parseTimedLyrics(lyrics.trimmed(), durationHintMs).isEmpty();
}

int LyricsSync::deleteAllCachedLyrics()
{
    int removed = 0;
    const QStringList roots = {
        lyricsCacheRoot(),
        toolsDirPath().isEmpty() ? QString() : QDir(toolsDirPath()).filePath(QStringLiteral("lyricsync_cache"))
    };

    for (const QString& root : roots)
    {
        if (root.isEmpty())
        {
            continue;
        }

        QDir dir(root);

        if (!dir.exists())
        {
            continue;
        }

        const QFileInfoList files = dir.entryInfoList({ QStringLiteral("*.json") }, QDir::Files | QDir::NoDotAndDotDot);

        for (const QFileInfo& file : files)
        {
            if (QFile::remove(file.absoluteFilePath()))
            {
                ++removed;
            }
        }
    }

    return removed;
}

LyricsSyncResult LyricsSync::sync(const QString& lyrics, const QString& audioPath, qint64 durationHintMs, bool useMl, std::shared_ptr<std::atomic_bool> cancel)
{
    LyricsSyncResult result;
    const QString trimmed = lyrics.trimmed();
    result.hasLyrics = !trimmed.isEmpty();

    if (trimmed.isEmpty())
    {
        result.status = QStringLiteral("no unsynced lyrics tag");
        return result;
    }

    if (cancelled(cancel))
    {
        result.status = QStringLiteral("lyric sync cancelled");
        return result;
    }

    QVector<SyncedLyricLine> timed = parseTimedLyrics(trimmed, durationHintMs);

    if (!timed.isEmpty())
    {
        result.lines = timed;
        result.timedFromTags = true;
        result.status = QStringLiteral("using embedded lyric timestamps");
        return result;
    }

    const QVector<QString> plain = splitPlainLyrics(trimmed);

    if (plain.isEmpty())
    {
        result.status = QStringLiteral("lyrics tag has no usable lyric lines");
        return result;
    }

    const QString cachePath = lyricsCachePath(trimmed, audioPath, durationHintMs, useMl);

    if (readLyricsCache(cachePath, &result))
    {
        result.status = result.status.isEmpty() ? QStringLiteral("loaded lyric cache") : result.status + QStringLiteral("; cached");
        return result;
    }

    if (cancelled(cancel))
    {
        result.status = QStringLiteral("lyric sync cancelled");
        return result;
    }

    MlAttempt ml;

    if (useMl && !cancelled(cancel))
    {
        ml = tryMlLyricsSync(trimmed, audioPath, durationHintMs, cancel);

        if (cancelled(cancel))
        {
            result.status = QStringLiteral("lyric sync cancelled");
            return result;
        }

        if (ml.valid)
        {
            writeLyricsCache(cachePath, ml.result);
            return ml.result;
        }
    }

    DecodedAudio audio;
    if (!audioPath.isEmpty() && !cancelled(cancel))
    {
        audio = AudioDecoder::decode(audioPath, 16000, 2);
    }

    if (cancelled(cancel))
    {
        result.status = QStringLiteral("lyric sync cancelled");
        return result;
    }

    const qint64 durationMs = audio.valid() ? audio.durationMs() : durationHintMs;
    const QVector<VocalFrame> frames = analyzeVocalFrames(audio);

    if (cancelled(cancel))
    {
        result.status = QStringLiteral("lyric sync cancelled");
        return result;
    }

    const QVector<PhraseRegion> regions = buildPhraseRegions(frames, durationMs);
    result.lines = alignPlainLyrics(plain, frames, regions, durationMs);

    const QString mlSummary = ml.status.isEmpty() ? QString() : QStringLiteral("ml hybrid unavailable");

    if (audio.valid())
    {
        result.status = mlSummary.isEmpty() ? QStringLiteral("heuristic lyric sync") : QStringLiteral("%1; heuristic lyric sync").arg(mlSummary);
    }
    else
    {
        result.status = mlSummary.isEmpty() ? QStringLiteral("audio decode failed; heuristic lyric timing") : QStringLiteral("%1; audio decode failed; heuristic lyric timing").arg(mlSummary);
    }

    writeLyricsCache(cachePath, result);
    return result;
}
