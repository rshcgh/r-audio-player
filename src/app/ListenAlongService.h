#pragma once

#include <QElapsedTimer>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QTcpServer>
#include <QTimer>
#include <QUrl>

#include "audio/PlaybackEngine.h"

class QTcpSocket;

class ListenAlongService final : public QObject
{
    Q_OBJECT
public:
    explicit ListenAlongService(PlaybackEngine* player, QObject* parent = nullptr);

    QString startHosting();
    void stopHosting();
    bool join(const QString& invite);
    void leave();
    QString inviteUrl() const;
    QString statusText() const;

Q_SIGNALS:
    void statusChanged(const QString& status);

private:
    PlaybackEngine* player = nullptr;
    QTcpServer server;
    QNetworkAccessManager network;
    QTimer pollTimer;
    QUrl hostInvite;
    QUrl joinedInvite;
    QByteArray token;
    QString currentStatus = QStringLiteral("inactive");
    QString clientGeneration;
    QString clientStream;
    qint64 desiredPositionMs = 0;
    bool desiredPlaying = false;
    bool desiredPaused = false;
    bool pollPending = false;

    void acceptConnections();
    void processRequest(QTcpSocket* socket);
    void sendStatus(QTcpSocket* socket);
    void sendAudio(QTcpSocket* socket, const QByteArray& request);
    void sendResponse(QTcpSocket* socket, int status, const QByteArray& reason, const QByteArray& contentType, const QByteArray& body);
    void pollHost();
    void applyRemoteStatus(const QByteArray& bytes, qint64 requestMs);
    void setStatus(const QString& status);
    QUrl statusUrl() const;
};
