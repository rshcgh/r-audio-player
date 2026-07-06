#pragma once

#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QNetworkAccessManager>

#include "media/MediaTypes.h"

class QLocalSocket;

class DiscordRichPresence : public QObject
{
public:
    explicit DiscordRichPresence(QObject* parent = nullptr);
    ~DiscordRichPresence() override;

    void setEnabled(bool value);
    void setPlayback(const Track& track, bool playing, qint64 durationMs, qint64 positionMs, bool forceTimestamp = false);
    void clear();

private:
    bool enabled = false;
    bool connected = false;
    Track currentTrack;
    bool currentPlaying = false;
    qint64 currentDurationMs = 0;
    qint64 currentPositionMs = 0;
    qint64 currentStartedAt = 0;
    int nonce = 0;
    QLocalSocket* socket = nullptr;
    QNetworkAccessManager network;
    QHash<QString, QString> imageCache;
    QSet<QString> pendingImageLookups;
    QString currentImageLookupKey;
    QString currentLargeImageUrl;

    void reconnect();
    void disconnectSocket();
    void sendHandshake();
    void sendCurrentActivity();
    void sendEmptyActivity();
    void sendFrame(int op, const QByteArray& payload);
    QStringList socketCandidates() const;
    void updateLargeImage();
    void fetchLastfmImage(const QString& key, const Track& track);
};
