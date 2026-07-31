#include "app/DiscordRichPresence.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QLocalSocket>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcessEnvironment>
#include <QTimer>
#include <QUrlQuery>

namespace
{
    constexpr const char* discordApplicationId = "1523229181171994765";
    constexpr const char* lastfmKey = "73141291e72e8cd841e0fbe8937b5b85";

    bool isHttpUrl(const QString& value)
    {
        return value.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive) || value.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive);
    }

    QString trimmedLimited(QString value)
    {
        value = value.simplified();
        return value.left(128);
    }

    QString imageFromArray(const QJsonArray& images)
    {
        for (int i = images.size() - 1; i >= 0; --i)
        {
            const QString url = images.at(i).toObject().value(QStringLiteral("#text")).toString().trimmed();

            if (isHttpUrl(url))
            {
                return url;
            }
        }

        return QString();
    }

    QString imageFromLastfmObject(const QJsonObject& root)
    {
        QString url = imageFromArray(root.value(QStringLiteral("album")).toObject().value(QStringLiteral("image")).toArray());

        if (!url.isEmpty())
        {
            return url;
        }

        url = imageFromArray(root.value(QStringLiteral("track")).toObject().value(QStringLiteral("album")).toObject().value(QStringLiteral("image")).toArray());

        if (!url.isEmpty())
        {
            return url;
        }

        return imageFromArray(root.value(QStringLiteral("track")).toObject().value(QStringLiteral("image")).toArray());
    }

    QString lookupKeyForTrack(const Track& track)
    {
        const QString artist = track.displayArtist().simplified().toCaseFolded();
        const QString album = track.album.simplified().toCaseFolded();
        const QString title = track.title.simplified().toCaseFolded();

        if (artist.isEmpty() || (album.isEmpty() && title.isEmpty()))
        {
            return QString();
        }

        return artist + QChar(0x1f) + album + QChar(0x1f) + title;
    }
}

DiscordRichPresence::DiscordRichPresence(QObject* parent) : QObject(parent)
{
}

DiscordRichPresence::~DiscordRichPresence()
{
    clear();
    disconnectSocket();
}

void DiscordRichPresence::setEnabled(bool value)
{
    if (enabled == value)
    {
        return;
    }

    enabled = value;

    if (enabled)
    {
        reconnect();
        updateLargeImage();

        if (connected)
        {
            sendCurrentActivity();
        }
    }
    else
    {
        clear();

        if (socket && socket->state() == QLocalSocket::ConnectedState)
        {
            socket->waitForBytesWritten(120);
        }

        disconnectSocket();
    }
}

void DiscordRichPresence::setPlayback(const Track& track, bool playing, qint64 durationMs, qint64 positionMs, bool forceTimestamp)
{
    currentTrack = track;
    currentPlaying = playing;
    currentDurationMs = durationMs;
    currentPositionMs = positionMs;
    currentStartedAt = QDateTime::currentSecsSinceEpoch() - qMax<qint64>(0, positionMs) / 1000;
    updateLargeImage();

    if (!enabled)
    {
        return;
    }

    if (!connected)
    {
        reconnect();
        return;
    }

    if (!playing)
    {
        sendEmptyActivity();
        return;
    }

    if (forceTimestamp)
    {
        sendEmptyActivity();
        QTimer::singleShot(150, this, [this] {
            if (enabled && connected && currentPlaying && !currentTrack.path.isEmpty())
            {
                sendCurrentActivity();
            }
        });
        return;
    }

    sendCurrentActivity();
}

void DiscordRichPresence::clear()
{
    currentTrack = Track{};
    currentPlaying = false;
    currentDurationMs = 0;
    currentPositionMs = 0;
    currentStartedAt = 0;
    currentImageLookupKey.clear();
    currentLargeImageUrl.clear();
    sendEmptyActivity();
}

void DiscordRichPresence::sendEmptyActivity()
{
    if (!connected)
    {
        return;
    }

    QJsonObject root;
    QJsonObject args;
    root.insert(QStringLiteral("cmd"), QStringLiteral("SET_ACTIVITY"));
    root.insert(QStringLiteral("nonce"), QString::number(++nonce));
    args.insert(QStringLiteral("pid"), int(QCoreApplication::applicationPid()));
    args.insert(QStringLiteral("activity"), QJsonValue());
    root.insert(QStringLiteral("args"), args);
    sendFrame(1, QJsonDocument(root).toJson(QJsonDocument::Compact));
}

QStringList DiscordRichPresence::socketCandidates() const
{
    QStringList result;

#ifdef Q_OS_WIN
    for (int i = 0; i < 10; ++i)
    {
        result << QStringLiteral("discord-ipc-%1").arg(i);
    }
#else
    const QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    QStringList roots;
    const QString runtime = env.value(QStringLiteral("XDG_RUNTIME_DIR")).trimmed();
    const QString tmp = env.value(QStringLiteral("TMPDIR")).trimmed();

    if (!runtime.isEmpty())
    {
        roots << runtime;
    }

    if (!tmp.isEmpty())
    {
        roots << tmp;
    }

    roots << QStringLiteral("/tmp") << QStringLiteral("/var/tmp");
    roots.removeDuplicates();

    for (const QString& root : roots)
    {
        for (int i = 0; i < 10; ++i)
        {
            result << QDir(root).filePath(QStringLiteral("discord-ipc-%1").arg(i));
        }
    }
#endif

    return result;
}

void DiscordRichPresence::reconnect()
{
    disconnectSocket();

    if (!enabled)
    {
        return;
    }

    socket = new QLocalSocket(this);
    QObject::connect(socket, &QLocalSocket::connected, this, [this] {
        connected = true;
        sendHandshake();
        sendCurrentActivity();
    });
    QObject::connect(socket, &QLocalSocket::disconnected, this, [this] {
        connected = false;
    });
    QObject::connect(socket, &QLocalSocket::readyRead, this, [this] {
        if (socket)
        {
            socket->readAll();
        }
    });

    for (const QString& name : socketCandidates())
    {
        socket->abort();
        socket->connectToServer(name);

        if (socket->waitForConnected(80))
        {
            return;
        }
    }

    disconnectSocket();
}

void DiscordRichPresence::disconnectSocket()
{
    if (!socket)
    {
        connected = false;
        return;
    }

    socket->disconnectFromServer();
    socket->deleteLater();
    socket = nullptr;
    connected = false;
}

void DiscordRichPresence::sendHandshake()
{
    QJsonObject root;
    root.insert(QStringLiteral("v"), 1);
    root.insert(QStringLiteral("client_id"), QString::fromLatin1(discordApplicationId));
    sendFrame(0, QJsonDocument(root).toJson(QJsonDocument::Compact));
}

void DiscordRichPresence::sendCurrentActivity()
{
    if (!connected)
    {
        return;
    }

    if (!currentPlaying || currentTrack.path.isEmpty())
    {
        sendEmptyActivity();
        return;
    }

    QJsonObject root;
    QJsonObject args;
    QJsonObject activity;
    QJsonObject timestamps;
    QJsonObject assets;
    const QString artist = trimmedLimited(currentTrack.displayArtist().trimmed().isEmpty() ? QStringLiteral("unknown artist") : currentTrack.displayArtist());
    const QString title = trimmedLimited(currentTrack.title.trimmed().isEmpty() ? QStringLiteral("unknown track") : currentTrack.title);
    const QString album = trimmedLimited(currentTrack.album);

    root.insert(QStringLiteral("cmd"), QStringLiteral("SET_ACTIVITY"));
    root.insert(QStringLiteral("nonce"), QString::number(++nonce));
    args.insert(QStringLiteral("pid"), int(QCoreApplication::applicationPid()));
    const QString state = album.isEmpty() || album.compare(title, Qt::CaseInsensitive) == 0
        ? QStringLiteral("playing")
        : album;

    activity.insert(QStringLiteral("type"), 2);
    activity.insert(QStringLiteral("name"), artist);
    activity.insert(QStringLiteral("details"), title);
    activity.insert(QStringLiteral("state"), state);

    if (currentStartedAt > 0)
    {
        timestamps.insert(QStringLiteral("start"), currentStartedAt);

        if (currentPlaying && currentDurationMs > 0)
        {
            timestamps.insert(QStringLiteral("end"), currentStartedAt + currentDurationMs / 1000);
        }

        activity.insert(QStringLiteral("timestamps"), timestamps);
    }

    if (!currentLargeImageUrl.isEmpty())
    {
        assets.insert(QStringLiteral("large_image"), currentLargeImageUrl);
        assets.insert(QStringLiteral("large_text"), trimmedLimited(title + QStringLiteral(" - ") + artist));
        activity.insert(QStringLiteral("assets"), assets);
    }

    args.insert(QStringLiteral("activity"), activity);
    root.insert(QStringLiteral("args"), args);
    sendFrame(1, QJsonDocument(root).toJson(QJsonDocument::Compact));
}

void DiscordRichPresence::sendFrame(int op, const QByteArray& payload)
{
    if (!socket || socket->state() != QLocalSocket::ConnectedState)
    {
        connected = false;
        return;
    }

    QByteArray frame;
    const quint32 opcode = quint32(op);
    const quint32 length = quint32(payload.size());
    frame.append(reinterpret_cast<const char*>(&opcode), sizeof(opcode));
    frame.append(reinterpret_cast<const char*>(&length), sizeof(length));
    frame.append(payload);
    socket->write(frame);
    socket->flush();
}

void DiscordRichPresence::updateLargeImage()
{
    const QString cover = currentTrack.coverPath.trimmed();

    if (isHttpUrl(cover))
    {
        currentImageLookupKey.clear();
        currentLargeImageUrl = cover;
        return;
    }

    const QString key = lookupKeyForTrack(currentTrack);
    currentImageLookupKey = key;

    if (key.isEmpty())
    {
        currentLargeImageUrl.clear();
        return;
    }

    if (imageCache.contains(key))
    {
        currentLargeImageUrl = imageCache.value(key);
        return;
    }

    currentLargeImageUrl.clear();

    if (enabled && !pendingImageLookups.contains(key))
    {
        fetchLastfmImage(key, currentTrack);
    }
}

void DiscordRichPresence::fetchLastfmImage(const QString& key, const Track& track)
{
    pendingImageLookups.insert(key);
    const QString artist = track.displayArtist().simplified();
    QUrl url(QStringLiteral("https://ws.audioscrobbler.com/2.0/"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("api_key"), QString::fromLatin1(lastfmKey));
    query.addQueryItem(QStringLiteral("format"), QStringLiteral("json"));
    query.addQueryItem(QStringLiteral("autocorrect"), QStringLiteral("1"));

    if (!track.album.simplified().isEmpty())
    {
        query.addQueryItem(QStringLiteral("method"), QStringLiteral("album.getInfo"));
        query.addQueryItem(QStringLiteral("artist"), artist);
        query.addQueryItem(QStringLiteral("album"), track.album.simplified());
    }
    else
    {
        query.addQueryItem(QStringLiteral("method"), QStringLiteral("track.getInfo"));
        query.addQueryItem(QStringLiteral("artist"), artist);
        query.addQueryItem(QStringLiteral("track"), track.title.simplified());
    }

    url.setQuery(query);
    QNetworkRequest request(url);
    request.setRawHeader("User-Agent", "r-audio-player");
    QNetworkReply* reply = network.get(request);
    QObject::connect(reply, &QNetworkReply::finished, this, [this, reply, key, track] {
        reply->deleteLater();
        pendingImageLookups.remove(key);
        QString image;

        if (reply->error() == QNetworkReply::NoError)
        {
            image = imageFromLastfmObject(QJsonDocument::fromJson(reply->readAll()).object());
        }

        if (image.isEmpty() && !track.album.simplified().isEmpty())
        {
            Track fallback = track;
            fallback.album.clear();
            fetchLastfmImage(key, fallback);
            return;
        }

        imageCache.insert(key, image);

        if (currentImageLookupKey == key)
        {
            currentLargeImageUrl = image;

            if (enabled && connected)
            {
                sendCurrentActivity();
            }
        }
    });
}
