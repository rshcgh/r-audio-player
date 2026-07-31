#pragma once

#include <QObject>
#include <QStringList>
#include <QTimer>
#include <QVector>

#include <atomic>
#include <memory>
#include <mutex>

#include "audio/DspProcessor.h"
#include "media/MediaTypes.h"

class PlaybackEngine : public QObject
{
    Q_OBJECT
public:
    enum class State
    {
        Stopped,
        Playing,
        Paused,
        Loading,
        Error
    };

    explicit PlaybackEngine(QObject* parent = nullptr);
    ~PlaybackEngine() override;

    bool init();
    State state() const;
    QVector<Track> queue() const;
    Track currentTrack() const;
    qint64 positionMs() const;
    qint64 durationMs() const;
    double volume() const;
    float levelLeft() const;
    float levelRight() const;
    QVector<float> spectrumBands() const;
    DspSettings dspSettings() const;
    static QStringList outputDeviceNames();

public Q_SLOTS:
    void playNow(const Track& track);
    void playNowPaused(const Track& track);
    void enqueue(const Track& track);
    void enqueueNext(const Track& track);
    void clearQueue();
    void setQueue(const QVector<Track>& tracks);
    void shuffleQueue();
    void reverseQueue();
    void dedupeQueue();
    void removeQueueIndex(int index);
    void playQueueIndex(int index);
    void next();
    void stop();
    void pause();
    void resume();
    void toggle();
    void seek(qint64 ms);
    void setVolume(double value);
    void setDspSettings(const DspSettings& settings);
    void setQueuePlaybackEnabled(bool enabled);
    void setOutputConfig(const QString& deviceName, int sampleRate, int channels);
    void setPositionRefreshMs(int value);

Q_SIGNALS:
    void stateChanged(PlaybackEngine::State state);
    void trackStarted(const Track& track);
    void trackFinished(const Track& track);
    void queueChanged(const QVector<Track>& queue);
    void positionChanged(qint64 positionMs, qint64 durationMs);
    void errorOccured(const QString& message);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;

    bool startOutputDevice();
    void stopOutputDevice();
    void setState(State value);
    void setCurrentSource(const Track& track, std::shared_ptr<void> source, bool startPlayback);
    void beginPreload();
    void invalidatePreload();
    void emitQueue();
    void emitPosition();
    void notifyCurrentStarted(const Track& track);
    void notifyCurrentFinished(const Track& track);
};

Q_DECLARE_METATYPE(PlaybackEngine::State)
