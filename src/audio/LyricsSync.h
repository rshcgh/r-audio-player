#pragma once

#include <QString>
#include <QVector>

#include <atomic>
#include <memory>

struct SyncedLyricLine
{
    qint64 startMs = 0;
    qint64 endMs = 0;
    QString text;
    double confidence = 0.0;
};

struct LyricsSyncResult
{
    QVector<SyncedLyricLine> lines;
    QString status;
    bool timedFromTags = false;
    bool hasLyrics = false;
};

class LyricsSync
{
public:
    static LyricsSyncResult sync(const QString& lyrics, const QString& audioPath, qint64 durationHintMs = 0, bool useMl = true, std::shared_ptr<std::atomic_bool> cancel = {}, std::shared_ptr<std::atomic_int> progress = {});
    static bool hasCachedSync(const QString& lyrics, const QString& audioPath, qint64 durationHintMs = 0, bool useMl = true);
    static bool hasEmbeddedTiming(const QString& lyrics, qint64 durationHintMs = 0);
    static int deleteAllCachedLyrics();
};
