#pragma once

#include <QByteArray>
#include <QPixmap>
#include <QString>
#include <QStringList>
#include <QVector>

struct Track
{
    int id = -1;
    unsigned int discNo = 0;
    unsigned int trackNo = 0;
    qint64 durationMs = 0;
    QString album;
    QString albumArtist;
    QString title;
    QString path;
    QStringList artists;
    bool metadataComplete = false;
    QStringList metadata;
    QString coverPath;
    QString releaseDate;
    QString unsyncedLyrics;
    int releaseOrder = 0;
    bool remoteSite = false;
    bool cdTrack = false;

    bool lastfmEligible() const
    {
        return metadataComplete && !title.isEmpty() && !displayArtist().isEmpty();
    }

    QString displayArtist() const
    {
        if (!artists.isEmpty())
        {
            return artists.join(", ");
        }

        if (!albumArtist.isEmpty())
        {
            return albumArtist;
        }

        return QStringLiteral("unknown artist");
    }
};

struct Album
{
    QString key;
    QString title;
    QStringList artists;
    QVector<int> trackIds;
    bool variousArtists = false;
    QString coverPath;
    QString releaseDate;
    QString unsyncedLyrics;
    int releaseOrder = 0;
    bool remoteSite = false;
    bool cdTrack = false;

    QString displayArtist() const
    {
        if (variousArtists)
        {
            return QStringLiteral("various artists");
        }

        if (!artists.isEmpty())
        {
            return artists.join(", ");
        }

        return QStringLiteral("unknown artist");
    }
};

struct DecodedAudio
{
    QVector<float> samples;
    int sampleRate = 48000;
    int channels = 2;
    QString error;

    bool valid() const
    {
        return error.isEmpty() && !samples.isEmpty() && channels > 0 && sampleRate > 0;
    }

    qint64 frameCount() const
    {
        if (channels <= 0)
        {
            return 0;
        }

        return samples.size() / channels;
    }

    qint64 durationMs() const
    {
        if (sampleRate <= 0)
        {
            return 0;
        }

        return frameCount() * 1000 / sampleRate;
    }
};

inline QString formatDuration(qint64 ms)
{
    if (ms <= 0)
    {
        return QStringLiteral("--:--");
    }

    const qint64 total = (ms + 500) / 1000;
    const qint64 h = total / 3600;
    const qint64 m = (total % 3600) / 60;
    const qint64 s = total % 60;

    if (h > 0)
    {
        return QStringLiteral("%1:%2:%3")
            .arg(h)
            .arg(m, 2, 10, QChar('0'))
            .arg(s, 2, 10, QChar('0'));
    }

    return QStringLiteral("%1:%2")
        .arg(m)
        .arg(s, 2, 10, QChar('0'));
}
