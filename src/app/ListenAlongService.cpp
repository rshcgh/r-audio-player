#include "app/ListenAlongService.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QMimeDatabase>
#include <QNetworkInterface>
#include <QNetworkReply>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QTcpSocket>
#include <QUrlQuery>

#include <memory>

namespace
{
class FileSender final : public QObject
{
public:
    FileSender(QTcpSocket* socket, const QString& path, qint64 start, qint64 count)
        : QObject(socket), socket(socket), file(path), remaining(count)
    {
        if (!file.open(QIODevice::ReadOnly) || !file.seek(start))
        {
            remaining = 0;
            socket->disconnectFromHost();
            return;
        }

        QObject::connect(socket, &QTcpSocket::bytesWritten, this, [this] { pump(); });
        pump();
    }

private:
    QPointer<QTcpSocket> socket;
    QFile file;
    qint64 remaining = 0;

    void pump()
    {
        if (!socket || !file.isOpen())
        {
            return;
        }

        while (remaining > 0 && socket->bytesToWrite() < 512 * 1024)
        {
            const QByteArray data = file.read(qMin<qint64>(remaining, 256 * 1024));

            if (data.isEmpty())
            {
                remaining = 0;
                break;
            }

            const qint64 written = socket->write(data);

            if (written <= 0)
            {
                return;
            }

            remaining -= written;

            if (written < data.size())
            {
                file.seek(file.pos() - (data.size() - written));
                return;
            }
        }

        if (remaining <= 0)
        {
            file.close();
            socket->disconnectFromHost();
        }
    }
};

QString localAddress()
{
    const QList<QHostAddress> addresses = QNetworkInterface::allAddresses();

    for (const QHostAddress& address : addresses)
    {
        if (address.protocol() == QAbstractSocket::IPv4Protocol && !address.isLoopback() && !address.isNull())
        {
            return address.toString();
        }
    }

    return QStringLiteral("127.0.0.1");
}

QString playbackStateName(PlaybackEngine::State state)
{
    if (state == PlaybackEngine::State::Playing)
    {
        return QStringLiteral("playing");
    }

    if (state == PlaybackEngine::State::Paused)
    {
        return QStringLiteral("paused");
    }

    return QStringLiteral("stopped");
}

QString trackGeneration(const Track& track)
{
    const QFileInfo info(track.path);
    QByteArray identity = track.path.toUtf8();
    identity += QByteArray::number(info.exists() ? info.size() : 0);
    identity += QByteArray::number(info.exists() ? info.lastModified().toMSecsSinceEpoch() : 0);
    return QString::fromLatin1(QCryptographicHash::hash(identity, QCryptographicHash::Sha256).toHex());
}
}

ListenAlongService::ListenAlongService(PlaybackEngine* playback, QObject* parent)
    : QObject(parent), player(playback)
{
    pollTimer.setInterval(750);
    pollTimer.setTimerType(Qt::CoarseTimer);
    QObject::connect(&server, &QTcpServer::newConnection, this, &ListenAlongService::acceptConnections);
    QObject::connect(&pollTimer, &QTimer::timeout, this, &ListenAlongService::pollHost);

    if (player)
    {
        QObject::connect(player, &PlaybackEngine::trackStarted, this, [this](const Track& track) {
            if (joinedInvite.isEmpty() || track.path != clientStream)
            {
                return;
            }

            player->seek(desiredPositionMs);

            if (desiredPaused)
            {
                player->pause();
            }
        });
    }
}

QString ListenAlongService::startHosting()
{
    leave();

    if (!server.isListening() && !server.listen(QHostAddress::AnyIPv4, 0))
    {
        setStatus(QStringLiteral("could not start listen-along host"));
        return {};
    }

    const quint64 first = QRandomGenerator::system()->generate64();
    const quint64 second = QRandomGenerator::system()->generate64();
    token = QByteArray::number(first, 16).rightJustified(16, '0') + QByteArray::number(second, 16).rightJustified(16, '0');
    hostInvite = QUrl(QStringLiteral("http://%1:%2/%3").arg(localAddress()).arg(server.serverPort()).arg(QString::fromLatin1(token)));
    setStatus(QStringLiteral("hosting on the local network"));
    return hostInvite.toString();
}

void ListenAlongService::stopHosting()
{
    server.close();
    hostInvite = QUrl();
    token.clear();

    if (joinedInvite.isEmpty())
    {
        setStatus(QStringLiteral("inactive"));
    }
}

bool ListenAlongService::join(const QString& invite)
{
    QUrl url = QUrl::fromUserInput(invite.trimmed());

    if (!url.isValid() || (url.scheme() != QStringLiteral("http") && url.scheme() != QStringLiteral("https")) || url.host().isEmpty())
    {
        setStatus(QStringLiteral("invalid listen-along invite"));
        return false;
    }

    stopHosting();
    QString path = url.path();

    while (path.endsWith(QLatin1Char('/')))
    {
        path.chop(1);
    }

    url.setPath(path);
    url.setQuery(QString());
    url.setFragment(QString());
    joinedInvite = url;
    clientGeneration.clear();
    clientStream.clear();
    pollPending = false;
    setStatus(QStringLiteral("connecting"));
    pollTimer.start();
    pollHost();
    return true;
}

void ListenAlongService::leave()
{
    pollTimer.stop();
    joinedInvite = QUrl();
    clientGeneration.clear();
    clientStream.clear();
    pollPending = false;

    if (!server.isListening())
    {
        setStatus(QStringLiteral("inactive"));
    }
}

QString ListenAlongService::inviteUrl() const
{
    return hostInvite.toString();
}

QString ListenAlongService::statusText() const
{
    return currentStatus;
}

void ListenAlongService::acceptConnections()
{
    while (server.hasPendingConnections())
    {
        QTcpSocket* socket = server.nextPendingConnection();
        socket->setParent(this);
        QObject::connect(socket, &QTcpSocket::readyRead, this, [this, socket] { processRequest(socket); });
        QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
    }
}

void ListenAlongService::processRequest(QTcpSocket* socket)
{
    if (!socket)
    {
        return;
    }

    QByteArray request = socket->property("request").toByteArray();
    request += socket->readAll();

    if (request.size() > 64 * 1024)
    {
        sendResponse(socket, 431, "request header fields too large", "text/plain", "request too large");
        return;
    }

    if (!request.contains("\r\n\r\n"))
    {
        socket->setProperty("request", request);
        return;
    }

    socket->setProperty("request", QByteArray());
    const QByteArray firstLine = request.left(request.indexOf("\r\n"));
    const QList<QByteArray> parts = firstLine.split(' ');

    if (parts.size() < 2 || parts[0] != "GET")
    {
        sendResponse(socket, 405, "method not allowed", "text/plain", "get only");
        return;
    }

    const QByteArray expectedPrefix = "/" + token + "/";

    if (token.isEmpty() || !parts[1].startsWith(expectedPrefix))
    {
        sendResponse(socket, 404, "not found", "text/plain", "not found");
        return;
    }

    const QByteArray endpoint = parts[1].mid(expectedPrefix.size()).split('?').first();

    if (endpoint == "status")
    {
        sendStatus(socket);
    }
    else if (endpoint == "audio")
    {
        sendAudio(socket, request);
    }
    else
    {
        sendResponse(socket, 404, "not found", "text/plain", "not found");
    }
}

void ListenAlongService::sendStatus(QTcpSocket* socket)
{
    if (!player)
    {
        sendResponse(socket, 503, "service unavailable", "text/plain", "player unavailable");
        return;
    }

    const Track track = player->currentTrack();
    const QFileInfo info(track.path);
    const QString generation = trackGeneration(track);
    QString stream;

    if (info.isFile())
    {
        stream = hostInvite.toString() + QStringLiteral("/audio?g=") + generation;
    }
    else if (track.path.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive) || track.path.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive))
    {
        stream = track.path;
    }

    QJsonObject object;
    object.insert(QStringLiteral("generation"), generation);
    object.insert(QStringLiteral("title"), track.title);
    object.insert(QStringLiteral("album"), track.album);
    object.insert(QStringLiteral("albumArtist"), track.albumArtist);
    object.insert(QStringLiteral("artists"), QJsonArray::fromStringList(track.artists));
    object.insert(QStringLiteral("durationMs"), double(player->durationMs()));
    object.insert(QStringLiteral("positionMs"), double(player->positionMs()));
    object.insert(QStringLiteral("serverTimeMs"), double(QDateTime::currentMSecsSinceEpoch()));
    object.insert(QStringLiteral("state"), playbackStateName(player->state()));
    object.insert(QStringLiteral("stream"), stream);
    sendResponse(socket, 200, "ok", "application/json", QJsonDocument(object).toJson(QJsonDocument::Compact));
}

void ListenAlongService::sendAudio(QTcpSocket* socket, const QByteArray& request)
{
    const Track track = player ? player->currentTrack() : Track{};
    const QFileInfo info(track.path);

    if (!info.isFile())
    {
        sendResponse(socket, 404, "not found", "text/plain", "audio unavailable");
        return;
    }

    const QRegularExpression requestTargetExpression(QStringLiteral("^GET\\s+(\\S+)\\s+HTTP/"));
    const QRegularExpressionMatch requestTarget = requestTargetExpression.match(QString::fromLatin1(request));

    if (!requestTarget.hasMatch())
    {
        sendResponse(socket, 400, "bad request", "text/plain", "invalid request");
        return;
    }

    const QUrl requestUrl = QUrl::fromEncoded(requestTarget.captured(1).toLatin1());
    const QString requestedGeneration = QUrlQuery(requestUrl).queryItemValue(QStringLiteral("g"));

    if (requestedGeneration.isEmpty() || requestedGeneration != trackGeneration(track))
    {
        sendResponse(socket, 409, "conflict", "text/plain", "track changed");
        return;
    }

    const qint64 size = info.size();
    qint64 start = 0;
    qint64 end = qMax<qint64>(0, size - 1);
    const QRegularExpression rangeExpression(QStringLiteral("(?im)^Range:\\s*bytes=(\\d+)-(\\d*)\\s*$"));
    const QRegularExpressionMatch range = rangeExpression.match(QString::fromLatin1(request));
    bool partial = false;

    if (range.hasMatch())
    {
        start = range.captured(1).toLongLong();

        if (!range.captured(2).isEmpty())
        {
            end = range.captured(2).toLongLong();
        }

        partial = true;
    }

    if (start < 0 || start >= size || end < start)
    {
        socket->write("HTTP/1.1 416 range not satisfiable\r\nConnection: close\r\n\r\n");
        socket->disconnectFromHost();
        return;
    }

    end = qMin(end, size - 1);
    const qint64 count = end - start + 1;
    const QByteArray type = QMimeDatabase().mimeTypeForFile(info).name().toLatin1();
    QByteArray header = partial ? "HTTP/1.1 206 partial content\r\n" : "HTTP/1.1 200 ok\r\n";
    header += "Content-Type: " + (type.isEmpty() ? QByteArray("application/octet-stream") : type) + "\r\n";
    header += "Accept-Ranges: bytes\r\n";
    header += "Content-Length: " + QByteArray::number(count) + "\r\n";

    if (partial)
    {
        header += "Content-Range: bytes " + QByteArray::number(start) + "-" + QByteArray::number(end) + "/" + QByteArray::number(size) + "\r\n";
    }

    header += "Connection: close\r\n\r\n";
    socket->write(header);
    new FileSender(socket, info.absoluteFilePath(), start, count);
}

void ListenAlongService::sendResponse(QTcpSocket* socket, int status, const QByteArray& reason, const QByteArray& contentType, const QByteArray& body)
{
    if (!socket)
    {
        return;
    }

    QByteArray header = "HTTP/1.1 " + QByteArray::number(status) + " " + reason + "\r\n";
    header += "Content-Type: " + contentType + "\r\n";
    header += "Content-Length: " + QByteArray::number(body.size()) + "\r\n";
    header += "Cache-Control: no-store\r\nConnection: close\r\n\r\n";
    socket->write(header);
    socket->write(body);
    socket->disconnectFromHost();
}

QUrl ListenAlongService::statusUrl() const
{
    QUrl url = joinedInvite;
    QString path = url.path();

    if (!path.endsWith(QLatin1Char('/')))
    {
        path += QLatin1Char('/');
    }

    url.setPath(path + QStringLiteral("status"));
    return url;
}

void ListenAlongService::pollHost()
{
    if (joinedInvite.isEmpty() || pollPending)
    {
        return;
    }

    pollPending = true;
    auto* elapsed = new QElapsedTimer;
    elapsed->start();
    QNetworkReply* reply = network.get(QNetworkRequest(statusUrl()));
    QObject::connect(reply, &QNetworkReply::finished, this, [this, reply, elapsed] {
        const qint64 requestMs = elapsed->elapsed();
        delete elapsed;
        pollPending = false;
        const QByteArray bytes = reply->readAll();
        const QNetworkReply::NetworkError error = reply->error();
        reply->deleteLater();

        if (joinedInvite.isEmpty())
        {
            return;
        }

        if (error != QNetworkReply::NoError)
        {
            setStatus(QStringLiteral("listen-along connection lost"));
            return;
        }

        applyRemoteStatus(bytes, requestMs);
    });
}

void ListenAlongService::applyRemoteStatus(const QByteArray& bytes, qint64 requestMs)
{
    const QJsonObject object = QJsonDocument::fromJson(bytes).object();
    const QString generation = object.value(QStringLiteral("generation")).toString();
    const QString stream = object.value(QStringLiteral("stream")).toString();
    const QString state = object.value(QStringLiteral("state")).toString();

    if (generation.isEmpty() || stream.isEmpty() || !player)
    {
        setStatus(QStringLiteral("host is not playing a shareable track"));
        return;
    }

    desiredPlaying = state == QStringLiteral("playing");
    desiredPaused = state == QStringLiteral("paused");
    desiredPositionMs = qMax<qint64>(0, qint64(object.value(QStringLiteral("positionMs")).toDouble()) + (desiredPlaying ? requestMs / 2 : 0));

    if (generation != clientGeneration || stream != clientStream)
    {
        clientGeneration = generation;
        clientStream = stream;
        Track track;
        track.title = object.value(QStringLiteral("title")).toString();
        track.album = object.value(QStringLiteral("album")).toString();
        track.albumArtist = object.value(QStringLiteral("albumArtist")).toString();
        track.durationMs = qint64(object.value(QStringLiteral("durationMs")).toDouble());
        track.path = stream;

        for (const QJsonValue& artist : object.value(QStringLiteral("artists")).toArray())
        {
            track.artists << artist.toString();
        }

        track.metadataComplete = !track.title.isEmpty();

        if (desiredPaused)
        {
            player->playNowPaused(track);
        }
        else
        {
            player->playNow(track);
        }

        setStatus(QStringLiteral("buffering listen-along audio"));
        return;
    }

    const PlaybackEngine::State localState = player->state();

    if (!desiredPlaying && !desiredPaused)
    {
        if (localState != PlaybackEngine::State::Stopped)
        {
            player->stop();
        }
    }
    else
    {
        if (desiredPlaying && localState == PlaybackEngine::State::Paused)
        {
            player->resume();
        }
        else if (desiredPaused && localState == PlaybackEngine::State::Playing)
        {
            player->pause();
        }

        if ((localState == PlaybackEngine::State::Playing || localState == PlaybackEngine::State::Paused)
            && qAbs(player->positionMs() - desiredPositionMs) > 900)
        {
            player->seek(desiredPositionMs);
        }
    }

    setStatus(QStringLiteral("listening along"));
}

void ListenAlongService::setStatus(const QString& status)
{
    if (currentStatus == status)
    {
        return;
    }

    currentStatus = status;
    Q_EMIT statusChanged(currentStatus);
}
