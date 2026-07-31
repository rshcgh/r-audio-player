#ifdef _WIN32
#define MA_WIN32_USE_WCHAR
#endif
#define MINIAUDIO_IMPLEMENTATION
#include <miniaudio.h>

#include "audio/PlaybackEngine.h"

#include "cd/RipCore.h"

#include <QFile>
#include <QMetaObject>
#include <QPointer>
#include <QRandomGenerator>
#include <QSet>
#include <QStringList>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <limits>
#include <memory>
#include <thread>

#include "media/AudioDecoder.h"

namespace
{
    constexpr int internalChannels = 2;
    constexpr int defaultOutputRate = 48000;
    constexpr int spectrumBandCount = 24;
    constexpr double pi = 3.14159265358979323846;

    void fillDeviceSilence(float* output, ma_uint32 frames, int channels)
    {
        std::memset(output, 0, sizeof(float) * frames * std::max(1, channels));
    }

    struct AudioSource
    {
        virtual ~AudioSource() = default;
        virtual qint64 read(float* out, qint64 frames) = 0;
        virtual void seek(qint64 ms) = 0;
        virtual qint64 positionMs() const = 0;
        virtual qint64 durationMs() const = 0;
        virtual bool valid() const = 0;
        virtual QString error() const = 0;
    };

    struct MiniaudioSource final : AudioSource
    {
        ma_decoder decoder{};
        bool ready = false;
        qint64 currentFrame = 0;
        qint64 totalFrames = 0;
        QString lastError;

        int sampleRate = defaultOutputRate;

        explicit MiniaudioSource(const QString& path, int outputRate) : sampleRate(outputRate)
        {
            if (path.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive) || path.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive))
            {
                lastError = QStringLiteral("remote file needs ffmpeg");
                return;
            }

            ma_decoder_config config = ma_decoder_config_init(ma_format_f32, internalChannels, sampleRate);
            ma_result result = MA_ERROR;

#ifdef _WIN32
            result = ma_decoder_init_file_w(reinterpret_cast<const wchar_t*>(path.utf16()), &config, &decoder);
#else
            const QByteArray localPath = QFile::encodeName(path);
            result = ma_decoder_init_file(localPath.constData(), &config, &decoder);
#endif

            if (result != MA_SUCCESS)
            {
                lastError = QStringLiteral("miniaudio could not open file");
                return;
            }

            ready = true;
            ma_uint64 length = 0;

            if (ma_decoder_get_length_in_pcm_frames(&decoder, &length) == MA_SUCCESS)
            {
                totalFrames = qint64(length);
            }
        }

        ~MiniaudioSource() override
        {
            if (ready)
            {
                ma_decoder_uninit(&decoder);
                ready = false;
            }
        }

        qint64 read(float* out, qint64 frames) override
        {
            if (!ready || frames <= 0)
            {
                return 0;
            }

            ma_uint64 readFrames = 0;
            const ma_result result = ma_decoder_read_pcm_frames(&decoder, out, ma_uint64(frames), &readFrames);

            if (result != MA_SUCCESS && result != MA_AT_END)
            {
                lastError = QStringLiteral("miniaudio read failed");
                return 0;
            }

            currentFrame += qint64(readFrames);
            return qint64(readFrames);
        }

        void seek(qint64 ms) override
        {
            if (!ready)
            {
                return;
            }

            const qint64 frame = std::clamp<qint64>(ms * sampleRate / 1000, 0, totalFrames > 0 ? totalFrames : std::numeric_limits<qint64>::max());

            if (ma_decoder_seek_to_pcm_frame(&decoder, ma_uint64(frame)) == MA_SUCCESS)
            {
                currentFrame = frame;
            }
        }

        qint64 positionMs() const override
        {
            return currentFrame * 1000 / sampleRate;
        }

        qint64 durationMs() const override
        {
            return totalFrames > 0 ? totalFrames * 1000 / sampleRate : 0;
        }

        bool valid() const override
        {
            return ready;
        }

        QString error() const override
        {
            return lastError;
        }
    };


    QString metadataValue(const Track& track, const QString& prefix)
    {
        for (const QString& line : track.metadata)
        {
            if (line.startsWith(prefix, Qt::CaseInsensitive))
            {
                return line.mid(prefix.size()).trimmed();
            }
        }

        return {};
    }

    int metadataInt(const Track& track, const QString& prefix, int fallback)
    {
        bool ok = false;
        const int value = metadataValue(track, prefix).toInt(&ok);
        return ok ? value : fallback;
    }

    struct DecodedSource final : AudioSource
    {
        std::shared_ptr<DecodedAudio> audio;
        qint64 currentFrame = 0;
        QString lastError;

        explicit DecodedSource(std::shared_ptr<DecodedAudio> value) : audio(std::move(value))
        {
            if (!audio || !audio->valid())
            {
                lastError = audio ? audio->error : QStringLiteral("decode failed");
            }
        }

        qint64 read(float* out, qint64 frames) override
        {
            if (!valid() || frames <= 0)
            {
                return 0;
            }

            const qint64 available = audio->frameCount() - currentFrame;
            const qint64 copied = std::min<qint64>(frames, std::max<qint64>(0, available));

            if (copied > 0)
            {
                const float* source = audio->samples.constData() + currentFrame * audio->channels;

                if (audio->channels == internalChannels)
                {
                    std::copy(source, source + copied * internalChannels, out);
                }
                else
                {
                    for (qint64 i = 0; i < copied; ++i)
                    {
                        const float sample = source[i * audio->channels];
                        out[i * 2] = sample;
                        out[i * 2 + 1] = sample;
                    }
                }

                currentFrame += copied;
            }

            return copied;
        }

        void seek(qint64 ms) override
        {
            if (!valid())
            {
                return;
            }

            currentFrame = std::clamp<qint64>(ms * audio->sampleRate / 1000, 0, audio->frameCount());
        }

        qint64 positionMs() const override
        {
            return valid() ? currentFrame * 1000 / audio->sampleRate : 0;
        }

        qint64 durationMs() const override
        {
            return valid() ? audio->durationMs() : 0;
        }

        bool valid() const override
        {
            return audio && audio->valid();
        }

        QString error() const override
        {
            return lastError;
        }
    };


    struct CdAudioSource final : AudioSource
    {
        RapCdAudioStream* stream = nullptr;
        int outputRate = defaultOutputRate;
        double sourcePos = 0.0;
        qint64 bufferStart = 0;
        QVector<short> pcmBuffer;
        QString lastError;
        int sourceDuration = 0;
        std::thread reader;
        mutable std::mutex bufferMutex;
        std::condition_variable bufferChanged;
        bool closing = false;
        bool eof = false;
        bool seekPending = false;
        int seekFrame = 0;
        int bufferGeneration = 0;
        static constexpr int cdRate = 44100;
        static constexpr int initialBufferFrames = cdRate;
        static constexpr int targetBufferFrames = cdRate * 8;
        static constexpr int maxBufferFrames = cdRate * 12;
        static constexpr int readChunkFrames = cdRate / 2;

        explicit CdAudioSource(const Track& track, int rate) : outputRate(rate > 0 ? rate : defaultOutputRate)
        {
            const QString drive = metadataValue(track, QStringLiteral("cd.drive: "));
            const int number = metadataInt(track, QStringLiteral("cd.track: "), int(track.trackNo));
            QByteArray driveBytes = QFile::encodeName(drive);
            RapCdRipRequest request{};
            request.backend = RAP_CD_BACKEND_RCD;
            request.drive = driveBytes.isEmpty() ? nullptr : driveBytes.constData();
            request.error_correction = "none";
            char error[512] = { 0 };
            stream = rap_cd_open_audio_stream(&request, number, nullptr, error, sizeof(error));

            if (!stream)
            {
                lastError = QString::fromUtf8(error[0] ? error : "could not open cd stream");
                return;
            }

            sourceDuration = rap_cd_audio_stream_duration(stream);

            if (sourceDuration <= 0)
            {
                lastError = QStringLiteral("cd track is empty");
                rap_cd_close_audio_stream(stream);
                stream = nullptr;
                return;
            }

            reader = std::thread([this] { readAheadLoop(); });

            std::unique_lock lock(bufferMutex);
            bufferChanged.wait_for(lock, std::chrono::milliseconds(1500), [this] {
                return closing || eof || !lastError.isEmpty() || pcmBuffer.size() / 2 >= initialBufferFrames;
            });
        }

        ~CdAudioSource() override
        {
            {
                std::lock_guard lock(bufferMutex);
                closing = true;
                seekPending = false;
            }

            bufferChanged.notify_all();

            if (reader.joinable())
            {
                reader.join();
            }

            if (stream)
            {
                rap_cd_close_audio_stream(stream);
                stream = nullptr;
            }
        }

        void readAheadLoop()
        {
            QVector<short> temp(readChunkFrames * 2);

            for (;;)
            {
                int localSeek = -1;
                int want = 0;
                int localGeneration = 0;

                {
                    std::unique_lock lock(bufferMutex);
                    bufferChanged.wait(lock, [this] {
                        return closing || seekPending || (!eof && lastError.isEmpty() && pcmBuffer.size() / 2 < targetBufferFrames);
                    });

                    if (closing)
                    {
                        return;
                    }

                    if (seekPending)
                    {
                        localSeek = seekFrame;
                        seekPending = false;
                        eof = false;
                        ++bufferGeneration;
                        sourcePos = double(localSeek);
                        bufferStart = localSeek;
                        pcmBuffer.clear();
                    }

                    const int bufferedFrames = pcmBuffer.size() / 2;
                    const qint64 readPos = bufferStart + bufferedFrames;

                    if (!eof && lastError.isEmpty() && readPos < sourceDuration)
                    {
                        want = qMin(readChunkFrames, qMin(maxBufferFrames - bufferedFrames, sourceDuration - int(readPos)));
                        localGeneration = bufferGeneration;
                    }
                }

                if (localSeek >= 0 && !rap_cd_audio_stream_seek(stream, localSeek))
                {
                    std::lock_guard lock(bufferMutex);
                    lastError = QStringLiteral("could not seek cd stream");
                    bufferChanged.notify_all();
                    continue;
                }

                if (want <= 0)
                {
                    std::lock_guard lock(bufferMutex);
                    if (bufferStart + pcmBuffer.size() / 2 >= sourceDuration)
                    {
                        eof = true;
                    }
                    bufferChanged.notify_all();
                    continue;
                }

                char error[512] = { 0 };
                const int read = rap_cd_audio_stream_read(stream, temp.data(), want, error, sizeof(error));

                {
                    std::lock_guard lock(bufferMutex);

                    if (localGeneration != bufferGeneration)
                    {
                    }
                    else if (read <= 0)
                    {
                        if (bufferStart + pcmBuffer.size() / 2 >= sourceDuration)
                        {
                            eof = true;
                        }
                        else
                        {
                            lastError = QString::fromUtf8(error[0] ? error : "cd read failed");
                        }
                    }
                    else
                    {
                        const qsizetype oldSize = pcmBuffer.size();
                        pcmBuffer.resize(oldSize + read * 2);
                        std::copy(temp.constBegin(), temp.constBegin() + read * 2, pcmBuffer.begin() + oldSize);

                        if (bufferStart + pcmBuffer.size() / 2 >= sourceDuration)
                        {
                            eof = true;
                        }
                    }
                }

                bufferChanged.notify_all();
            }
        }

        bool hasFrameLocked(qint64 frame) const
        {
            return frame >= bufferStart && frame < bufferStart + pcmBuffer.size() / 2;
        }

        float sampleAtLocked(qint64 frame, int channel) const
        {
            const qint64 index = frame - bufferStart;

            if (index < 0 || index >= pcmBuffer.size() / 2)
            {
                return 0.0f;
            }

            return qBound(-1.0f, float(pcmBuffer[int(index) * 2 + channel]) / 32768.0f, 1.0f);
        }

        void trimBufferLocked()
        {
            const qint64 keepBefore = qMax<qint64>(0, qint64(std::floor(sourcePos)) - 4);
            const qint64 trim = keepBefore - bufferStart;

            if (trim <= 4096 || trim >= pcmBuffer.size() / 2)
            {
                return;
            }

            pcmBuffer.erase(pcmBuffer.begin(), pcmBuffer.begin() + int(trim * 2));
            bufferStart += trim;
        }

        qint64 read(float* out, qint64 frames) override
        {
            if (!out || frames <= 0)
            {
                return 0;
            }

            std::unique_lock lock(bufferMutex);

            if (!stream || sourceDuration <= 0 || !lastError.isEmpty())
            {
                return 0;
            }

            const double ratio = double(cdRate) / double(outputRate > 0 ? outputRate : cdRate);
            qint64 produced = 0;

            while (produced < frames && sourcePos < double(sourceDuration))
            {
                const qint64 base = qint64(std::floor(sourcePos));
                const qint64 next = qMin<qint64>(base + 1, sourceDuration - 1);
                const float frac = float(sourcePos - double(base));

                if (!hasFrameLocked(base) || !hasFrameLocked(next))
                {
                    break;
                }

                for (int channel = 0; channel < 2; ++channel)
                {
                    const float a = sampleAtLocked(base, channel);
                    const float b = sampleAtLocked(next, channel);
                    out[produced * 2 + channel] = a + (b - a) * frac;
                }

                sourcePos += ratio;
                ++produced;
            }

            trimBufferLocked();
            const bool atEnd = sourcePos >= double(sourceDuration) && eof;
            const bool underrun = produced < frames && !atEnd && lastError.isEmpty();

            if (underrun)
            {
                std::fill(out + produced * 2, out + frames * 2, 0.0f);
                produced = frames;
            }

            lock.unlock();
            bufferChanged.notify_all();
            return produced;
        }

        void seek(qint64 ms) override
        {
            if (!stream)
            {
                return;
            }

            const int frame = int(std::clamp<double>(double(ms) * double(cdRate) / 1000.0, 0.0, double(sourceDuration)));

            {
                std::lock_guard lock(bufferMutex);
                seekFrame = frame;
                seekPending = true;
                ++bufferGeneration;
                eof = false;
                lastError.clear();
                sourcePos = double(frame);
                bufferStart = frame;
                pcmBuffer.clear();
            }

            bufferChanged.notify_all();
        }

        qint64 positionMs() const override
        {
            std::lock_guard lock(bufferMutex);
            return qint64(sourcePos * 1000.0 / double(cdRate));
        }

        qint64 durationMs() const override
        {
            return qint64(double(sourceDuration) * 1000.0 / double(cdRate));
        }

        bool valid() const override
        {
            std::lock_guard lock(bufferMutex);
            return stream != nullptr && sourceDuration > 0 && lastError.isEmpty();
        }

        QString error() const override
        {
            std::lock_guard lock(bufferMutex);
            return lastError;
        }
    };


    std::shared_ptr<AudioSource> makeCdSource(const Track& track, int sampleRate)
    {
        return std::make_shared<CdAudioSource>(track, sampleRate);
    }

    std::shared_ptr<AudioSource> makeSource(const QString& path, int sampleRate)
    {
        auto stream = std::make_shared<MiniaudioSource>(path, sampleRate);

        if (stream->valid())
        {
            return stream;
        }

        auto decoded = std::make_shared<DecodedAudio>(AudioDecoder::decode(path, sampleRate, internalChannels));
        auto source = std::make_shared<DecodedSource>(decoded);
        return source;
    }
}

struct PlaybackEngine::Impl
{
    ma_context context{};
    bool contextReady = false;
    ma_device device{};
    bool deviceReady = false;
    bool deviceRunning = false;
    mutable std::mutex mutex;
    PlaybackEngine::State state = PlaybackEngine::State::Stopped;
    Track currentTrack;
    std::shared_ptr<AudioSource> currentSource;
    QVector<Track> queue;
    Track nextTrack;
    std::shared_ptr<AudioSource> nextSource;
    bool hasNext = false;
    bool loadingNext = false;
    bool queuePlaybackEnabled = true;
    QString outputDeviceName;
    int sampleRate = defaultOutputRate;
    int deviceChannels = internalChannels;
    std::atomic_uint generation = 0;
    std::atomic<float> levelL = 0.0f;
    std::atomic<float> levelR = 0.0f;
    std::array<std::atomic<float>, spectrumBandCount> spectrum{};
    std::atomic_uint spectrumCounter = 0;
    double volume = 1.0;
    DspProcessor dsp;
    QTimer positionTimer;
};

bool PlaybackEngine::startOutputDevice()
{
    if (!impl || !impl->deviceReady)
    {
        return false;
    }

    if (impl->deviceRunning)
    {
        return true;
    }

    if (ma_device_start(&impl->device) != MA_SUCCESS)
    {
        return false;
    }

    impl->deviceRunning = true;
    return true;
}

void PlaybackEngine::stopOutputDevice()
{
    if (!impl || !impl->deviceReady || !impl->deviceRunning)
    {
        return;
    }

    ma_device_stop(&impl->device);
    impl->deviceRunning = false;
}

PlaybackEngine::PlaybackEngine(QObject* parent) : QObject(parent), impl(std::make_unique<Impl>())
{
    qRegisterMetaType<PlaybackEngine::State>();
    impl->dsp.setSampleRate(double(impl->sampleRate));
    impl->positionTimer.setInterval(250);
    impl->positionTimer.setTimerType(Qt::CoarseTimer);
    QObject::connect(&impl->positionTimer, &QTimer::timeout, this, &PlaybackEngine::emitPosition);
}

PlaybackEngine::~PlaybackEngine()
{
    stop();

    if (impl->deviceReady)
    {
        stopOutputDevice();
        ma_device_uninit(&impl->device);
        impl->deviceReady = false;
    }

    if (impl->contextReady)
    {
        ma_context_uninit(&impl->context);
        impl->contextReady = false;
    }
}

QStringList PlaybackEngine::outputDeviceNames()
{
    ma_context context{};
    QStringList names;

    if (ma_context_init(nullptr, 0, nullptr, &context) != MA_SUCCESS)
    {
        return names;
    }

    ma_device_info* playbackInfos = nullptr;
    ma_uint32 playbackCount = 0;
    ma_device_info* captureInfos = nullptr;
    ma_uint32 captureCount = 0;

    if (ma_context_get_devices(&context, &playbackInfos, &playbackCount, &captureInfos, &captureCount) == MA_SUCCESS)
    {
        QSet<QString> seen;

        for (ma_uint32 i = 0; i < playbackCount; ++i)
        {
            const QString name = QString::fromUtf8(playbackInfos[i].name).trimmed();
            const QString key = name.toCaseFolded();

            if (!name.isEmpty() && !seen.contains(key))
            {
                seen.insert(key);
                names << name;
            }
        }
    }

    ma_context_uninit(&context);
    return names;
}

bool PlaybackEngine::init()
{
    if (impl->deviceReady)
    {
        return true;
    }

    if (!impl->contextReady)
    {
        if (ma_context_init(nullptr, 0, nullptr, &impl->context) != MA_SUCCESS)
        {
            setState(State::Error);
            Q_EMIT errorOccured(QStringLiteral("could not open audio context"));
            return false;
        }

        impl->contextReady = true;
    }

    ma_device_config config = ma_device_config_init(ma_device_type_playback);
    config.playback.format = ma_format_f32;
    config.playback.channels = qBound(1, impl->deviceChannels, 8);
    config.sampleRate = qBound(8000, impl->sampleRate, 384000);
    ma_device_id selectedDevice{};
    bool hasSelectedDevice = false;

    if (!impl->outputDeviceName.trimmed().isEmpty())
    {
        ma_device_info* playbackInfos = nullptr;
        ma_uint32 playbackCount = 0;
        ma_device_info* captureInfos = nullptr;
        ma_uint32 captureCount = 0;

        if (ma_context_get_devices(&impl->context, &playbackInfos, &playbackCount, &captureInfos, &captureCount) == MA_SUCCESS)
        {
            const QString wanted = impl->outputDeviceName.trimmed().toCaseFolded();

            for (ma_uint32 i = 0; i < playbackCount; ++i)
            {
                const QString name = QString::fromUtf8(playbackInfos[i].name).toCaseFolded();

                if (name == wanted || name.contains(wanted))
                {
                    selectedDevice = playbackInfos[i].id;
                    hasSelectedDevice = true;
                    break;
                }
            }
        }
    }

    if (hasSelectedDevice)
    {
        config.playback.pDeviceID = &selectedDevice;
    }

    config.pUserData = this;
    config.dataCallback = [](ma_device* device, void* output, const void*, ma_uint32 frameCount) {
        auto* self = static_cast<PlaybackEngine*>(device->pUserData);
        auto* deviceOut = static_cast<float*>(output);
        const int deviceChannels = std::max(1, self ? self->impl->deviceChannels : int(internalChannels));

        if (!self)
        {
            fillDeviceSilence(deviceOut, frameCount, deviceChannels);
            return;
        }

        thread_local QVector<float> mix;
        thread_local QVector<float> spectrumMix;
        mix.resize(int(frameCount) * internalChannels);
        spectrumMix.resize(int(frameCount) * internalChannels);
        std::fill(mix.begin(), mix.end(), 0.0f);
        std::fill(spectrumMix.begin(), spectrumMix.end(), 0.0f);
        float* out = mix.data();
        ma_uint32 written = 0;
        float peakL = 0.0f;
        float peakR = 0.0f;

        while (written < frameCount)
        {
            Track started;
            Track finished;
            bool hasStarted = false;
            bool hasFinished = false;
            bool switched = false;
            bool hasFallback = false;
            Track fallbackTrack;
            ma_uint32 copied = 0;

            {
                std::lock_guard lock(self->impl->mutex);

                if (self->impl->state != PlaybackEngine::State::Playing || !self->impl->currentSource)
                {
                    std::fill(out + written * internalChannels, out + frameCount * internalChannels, 0.0f);
                    break;
                }

                copied = ma_uint32(self->impl->currentSource->read(out + written * internalChannels, frameCount - written));

                if (copied == 0)
                {
                    finished = self->impl->currentTrack;
                    hasFinished = true;

                    if (self->impl->queuePlaybackEnabled && self->impl->hasNext && self->impl->nextSource)
                    {
                        self->impl->currentTrack = self->impl->nextTrack;
                        self->impl->currentSource = self->impl->nextSource;
                        self->impl->nextSource.reset();
                        self->impl->hasNext = false;
                        self->impl->dsp.reset();

                        if (!self->impl->queue.isEmpty() && (self->impl->queue.front().path == self->impl->currentTrack.path || self->impl->queue.front().id == self->impl->currentTrack.id))
                        {
                            self->impl->queue.removeFirst();
                        }

                        started = self->impl->currentTrack;
                        hasStarted = true;
                        switched = true;
                    }

                    if (!switched && self->impl->queuePlaybackEnabled && !self->impl->queue.isEmpty())
                    {
                        fallbackTrack = self->impl->queue.front();
                        self->impl->queue.removeFirst();
                        hasFallback = true;
                    }

                    if (!switched)
                    {
                        self->impl->state = PlaybackEngine::State::Stopped;
                        self->impl->currentSource.reset();
                        self->impl->currentTrack = Track{};
                        std::fill(out + written * internalChannels, out + frameCount * internalChannels, 0.0f);
                        QMetaObject::invokeMethod(self, [self, hasFallback, fallbackTrack] {
                            self->impl->positionTimer.stop();
                            self->stopOutputDevice();
                            self->impl->levelL.store(0.0f);
                            self->impl->levelR.store(0.0f);
                            for (auto& band : self->impl->spectrum) { band.store(0.0f); }
                            self->emitQueue();
                            Q_EMIT self->stateChanged(PlaybackEngine::State::Stopped);
                            self->emitPosition();

                            if (hasFallback)
                            {
                                self->playNow(fallbackTrack);
                            }
                        }, Qt::QueuedConnection);
                        break;
                    }
                }

                self->impl->dsp.process(out + written * internalChannels, copied);

                std::copy(out + written * internalChannels, out + (written + copied) * internalChannels, spectrumMix.begin() + written * internalChannels);

                if (self->impl->volume != 1.0)
                {
                    const float gain = static_cast<float>(self->impl->volume);

                    for (ma_uint32 i = 0; i < copied * internalChannels; ++i)
                    {
                        out[written * internalChannels + i] *= gain;
                    }
                }

                for (ma_uint32 i = 0; i < copied; ++i)
                {
                    peakL = std::max(peakL, std::abs(out[(written + i) * internalChannels]));
                    peakR = std::max(peakR, std::abs(out[(written + i) * internalChannels + 1]));
                }
            }

            if (hasFinished)
            {
                QMetaObject::invokeMethod(self, [self, finished] { self->notifyCurrentFinished(finished); }, Qt::QueuedConnection);
            }

            if (hasStarted)
            {
                QMetaObject::invokeMethod(self, [self, started] { self->notifyCurrentStarted(started); }, Qt::QueuedConnection);
            }

            if (switched)
            {
                continue;
            }

            written += copied;
        }

        const float oldL = self->impl->levelL.load();
        const float oldR = self->impl->levelR.load();
        self->impl->levelL.store(std::max(peakL, oldL * 0.82f));
        self->impl->levelR.store(std::max(peakR, oldR * 0.82f));

        const bool updateSpectrum = self->impl->spectrumCounter.fetch_add(1) % 10 == 0;

        if (frameCount > 0 && self->impl->state == PlaybackEngine::State::Playing && updateSpectrum)
        {
            const int n = qMin<int>(int(frameCount), 512);
            const double minHz = 20.0;
            const double nyquist = std::max(minHz + 1.0, double(self->impl->sampleRate) * 0.5 - 50.0);
            const double maxHz = std::min(20000.0, nyquist);
            double energy = 0.0;

            for (int i = 0; i < n; ++i)
            {
                const double sample = 0.5 * (double(spectrumMix[i * internalChannels]) + double(spectrumMix[i * internalChannels + 1]));
                energy += sample * sample;
            }

            const double rms = n > 0 ? std::sqrt(energy / double(n)) : 0.0;
            const double normalize = rms > 0.00005 ? std::clamp(0.20 / rms, 1.0, 80.0) : 1.0;

            for (int band = 0; band < spectrumBandCount; ++band)
            {
                const double ratio = spectrumBandCount <= 1 ? 0.0 : double(band) / double(spectrumBandCount - 1);
                const double hz = minHz * std::pow(maxHz / minHz, ratio);
                const double omega = 2.0 * pi * hz / double(self->impl->sampleRate);
                const double coeff = 2.0 * std::cos(omega);
                double q0 = 0.0;
                double q1 = 0.0;
                double q2 = 0.0;

                for (int i = 0; i < n; ++i)
                {
                    double sample = 0.5 * (double(spectrumMix[i * internalChannels]) + double(spectrumMix[i * internalChannels + 1]));
                    sample = std::clamp(sample * normalize, -1.0, 1.0);
                    q0 = coeff * q1 - q2 + sample;
                    q2 = q1;
                    q1 = q0;
                }

                const double power = q1 * q1 + q2 * q2 - coeff * q1 * q2;
                const float value = qBound(0.0f, float(std::sqrt(std::max(0.0, power)) / double(n) * 5.0), 1.0f);
                const float old = self->impl->spectrum[band].load();
                self->impl->spectrum[band].store(std::max(value, old * 0.78f));
            }
        }
        else if (updateSpectrum || self->impl->state != PlaybackEngine::State::Playing)
        {
            for (auto& band : self->impl->spectrum)
            {
                band.store(band.load() * 0.82f);
            }
        }

        for (ma_uint32 frame = 0; frame < frameCount; ++frame)
        {
            const float left = out[frame * internalChannels];
            const float right = out[frame * internalChannels + 1];

            if (deviceChannels == 1)
            {
                deviceOut[frame] = (left + right) * 0.5f;
            }
            else
            {
                deviceOut[frame * deviceChannels] = left;
                deviceOut[frame * deviceChannels + 1] = right;

                for (int ch = 2; ch < deviceChannels; ++ch)
                {
                    deviceOut[frame * deviceChannels + ch] = 0.0f;
                }
            }
        }
    };

    if (ma_device_init(&impl->context, &config, &impl->device) != MA_SUCCESS)
    {
        setState(State::Error);
        Q_EMIT errorOccured(QStringLiteral("could not open audio device"));
        return false;
    }

    impl->deviceReady = true;
    impl->deviceRunning = false;
    return true;
}

PlaybackEngine::State PlaybackEngine::state() const
{
    std::lock_guard lock(impl->mutex);
    return impl->state;
}

QVector<Track> PlaybackEngine::queue() const
{
    std::lock_guard lock(impl->mutex);
    return impl->queue;
}

Track PlaybackEngine::currentTrack() const
{
    std::lock_guard lock(impl->mutex);
    return impl->currentTrack;
}

qint64 PlaybackEngine::positionMs() const
{
    std::lock_guard lock(impl->mutex);
    return impl->currentSource ? impl->currentSource->positionMs() : 0;
}

qint64 PlaybackEngine::durationMs() const
{
    std::lock_guard lock(impl->mutex);
    return impl->currentSource ? impl->currentSource->durationMs() : 0;
}

double PlaybackEngine::volume() const
{
    std::lock_guard lock(impl->mutex);
    return impl->volume;
}

float PlaybackEngine::levelLeft() const
{
    return impl->levelL.load();
}

float PlaybackEngine::levelRight() const
{
    return impl->levelR.load();
}

QVector<float> PlaybackEngine::spectrumBands() const
{
    QVector<float> values;
    values.reserve(spectrumBandCount);

    for (const auto& band : impl->spectrum)
    {
        values << band.load();
    }

    return values;
}

DspSettings PlaybackEngine::dspSettings() const
{
    std::lock_guard lock(impl->mutex);
    return impl->dsp.settings();
}

void PlaybackEngine::setState(State value)
{
    bool changed = false;

    {
        std::lock_guard lock(impl->mutex);

        if (impl->state != value)
        {
            impl->state = value;
            changed = true;
        }
    }

    if (changed)
    {
        if (value == State::Playing)
        {
            if (!startOutputDevice())
            {
                {
                    std::lock_guard lock(impl->mutex);
                    impl->state = State::Error;
                }

                impl->positionTimer.stop();
                Q_EMIT errorOccured(QStringLiteral("could not start audio device"));
                Q_EMIT stateChanged(State::Error);
                return;
            }

            impl->positionTimer.start();
        }
        else
        {
            impl->positionTimer.stop();
            stopOutputDevice();
        }

        Q_EMIT stateChanged(value);
    }
}

void PlaybackEngine::setCurrentSource(const Track& track, std::shared_ptr<void> source, bool startPlayback)
{
    auto audio = std::static_pointer_cast<AudioSource>(source);

    {
        std::lock_guard lock(impl->mutex);
        impl->currentTrack = track;
        impl->currentSource = std::move(audio);
        impl->dsp.reset();
    }

    notifyCurrentStarted(track);
    setState(startPlayback ? State::Playing : State::Paused);
    beginPreload();
}

void PlaybackEngine::playNow(const Track& track)
{
    if (!init())
    {
        return;
    }

    setState(State::Loading);
    invalidatePreload();
    QStringList attempts;
    attempts << track.path;

    for (const QString& line : track.metadata)
    {
        if (line.startsWith(QStringLiteral("audio alternate: ")))
        {
            attempts << line.mid(QStringLiteral("audio alternate: ").size()).trimmed();
        }
    }

    attempts.removeDuplicates();
    std::shared_ptr<AudioSource> source;
    QString lastError;
    Track playableTrack = track;

    if (track.cdTrack && metadataValue(track, QStringLiteral("cd.file: ")).compare(QStringLiteral("true"), Qt::CaseInsensitive) != 0)
    {
        source = makeCdSource(track, impl->sampleRate);

        if (source && source->valid())
        {
            playableTrack.durationMs = source->durationMs();
            setCurrentSource(playableTrack, std::static_pointer_cast<void>(source), true);
            return;
        }

        setState(State::Error);
        Q_EMIT errorOccured(QStringLiteral("could not decode %1: %2").arg(track.title, source ? source->error() : QStringLiteral("cd stream failed")));
        return;
    }

    for (const QString& attempt : attempts)
    {
        source = makeSource(attempt, impl->sampleRate);

        if (source && source->valid())
        {
            playableTrack.path = attempt;
            if (playableTrack.durationMs <= 0)
            {
                playableTrack.durationMs = source->durationMs();
            }
            break;
        }

        lastError = source ? source->error() : QStringLiteral("decode failed");
    }

    if (!source || !source->valid())
    {
        setState(State::Error);
        Q_EMIT errorOccured(QStringLiteral("could not decode %1: %2").arg(track.title, lastError.isEmpty() ? QStringLiteral("decode failed") : lastError));
        return;
    }

    setCurrentSource(playableTrack, std::static_pointer_cast<void>(source), true);
}

void PlaybackEngine::playNowPaused(const Track& track)
{
    if (!init())
    {
        return;
    }

    setState(State::Loading);
    invalidatePreload();
    QStringList attempts;
    attempts << track.path;

    for (const QString& line : track.metadata)
    {
        if (line.startsWith(QStringLiteral("audio alternate: ")))
        {
            attempts << line.mid(QStringLiteral("audio alternate: ").size()).trimmed();
        }
    }

    attempts.removeDuplicates();
    std::shared_ptr<AudioSource> source;
    QString lastError;
    Track playableTrack = track;

    if (track.cdTrack && metadataValue(track, QStringLiteral("cd.file: ")).compare(QStringLiteral("true"), Qt::CaseInsensitive) != 0)
    {
        source = makeCdSource(track, impl->sampleRate);

        if (source && source->valid())
        {
            playableTrack.durationMs = source->durationMs();
            setCurrentSource(playableTrack, std::static_pointer_cast<void>(source), false);
            return;
        }

        setState(State::Error);
        Q_EMIT errorOccured(QStringLiteral("could not decode %1: %2").arg(track.title, source ? source->error() : QStringLiteral("cd stream failed")));
        return;
    }

    for (const QString& attempt : attempts)
    {
        source = makeSource(attempt, impl->sampleRate);

        if (source && source->valid())
        {
            playableTrack.path = attempt;
            if (playableTrack.durationMs <= 0)
            {
                playableTrack.durationMs = source->durationMs();
            }
            break;
        }

        lastError = source ? source->error() : QStringLiteral("decode failed");
    }

    if (!source || !source->valid())
    {
        setState(State::Error);
        Q_EMIT errorOccured(QStringLiteral("could not decode %1: %2").arg(track.title, lastError.isEmpty() ? QStringLiteral("decode failed") : lastError));
        return;
    }

    setCurrentSource(playableTrack, std::static_pointer_cast<void>(source), false);
}

void PlaybackEngine::enqueue(const Track& track)
{
    {
        std::lock_guard lock(impl->mutex);
        impl->queue.append(track);
    }

    emitQueue();
    beginPreload();
}

void PlaybackEngine::enqueueNext(const Track& track)
{
    {
        std::lock_guard lock(impl->mutex);
        impl->queue.prepend(track);
    }

    invalidatePreload();
    emitQueue();
    beginPreload();
}

void PlaybackEngine::clearQueue()
{
    {
        std::lock_guard lock(impl->mutex);
        impl->queue.clear();
        impl->nextSource.reset();
        impl->hasNext = false;
    }

    invalidatePreload();
    emitQueue();
}

void PlaybackEngine::setQueue(const QVector<Track>& tracks)
{
    {
        std::lock_guard lock(impl->mutex);
        impl->queue = tracks;
    }

    emitQueue();
    beginPreload();
}

void PlaybackEngine::shuffleQueue()
{
    bool changed = false;

    {
        impl->generation.fetch_add(1);
        std::lock_guard lock(impl->mutex);

        for (int i = impl->queue.size() - 1; i > 0; --i)
        {
            impl->queue.swapItemsAt(i, QRandomGenerator::global()->bounded(i + 1));
        }

        impl->loadingNext = false;
        impl->nextSource.reset();
        impl->hasNext = false;
        changed = impl->queue.size() > 1;
    }

    if (changed)
    {
        emitQueue();
        beginPreload();
    }
}

void PlaybackEngine::reverseQueue()
{
    bool changed = false;

    {
        impl->generation.fetch_add(1);
        std::lock_guard lock(impl->mutex);
        std::reverse(impl->queue.begin(), impl->queue.end());
        impl->loadingNext = false;
        impl->nextSource.reset();
        impl->hasNext = false;
        changed = impl->queue.size() > 1;
    }

    if (changed)
    {
        emitQueue();
        beginPreload();
    }
}

void PlaybackEngine::dedupeQueue()
{
    bool changed = false;

    {
        impl->generation.fetch_add(1);
        std::lock_guard lock(impl->mutex);
        QSet<QString> seen;
        QVector<Track> unique;
        unique.reserve(impl->queue.size());

        for (const Track& track : impl->queue)
        {
            const QString key = track.path.toCaseFolded();

            if (!seen.contains(key))
            {
                seen.insert(key);
                unique.append(track);
            }
        }

        changed = unique.size() != impl->queue.size();

        if (changed)
        {
            impl->queue = unique;
            impl->loadingNext = false;
            impl->nextSource.reset();
            impl->hasNext = false;
        }
    }

    if (changed)
    {
        emitQueue();
        beginPreload();
    }
}

void PlaybackEngine::removeQueueIndex(int index)
{
    bool changed = false;

    {
        std::lock_guard lock(impl->mutex);

        if (index >= 0 && index < impl->queue.size())
        {
            impl->queue.removeAt(index);
            changed = true;
        }
    }

    if (changed)
    {
        invalidatePreload();
        emitQueue();
        beginPreload();
    }
}

void PlaybackEngine::playQueueIndex(int index)
{
    Track track;
    bool ok = false;

    {
        std::lock_guard lock(impl->mutex);

        if (index >= 0 && index < impl->queue.size())
        {
            track = impl->queue[index];
            impl->queue.erase(impl->queue.begin(), impl->queue.begin() + index + 1);
            ok = true;
        }
    }

    if (ok)
    {
        emitQueue();
        playNow(track);
    }
}

void PlaybackEngine::next()
{
    Track track;
    std::shared_ptr<AudioSource> source;
    bool haveSource = false;
    bool haveTrack = false;

    {
        std::lock_guard lock(impl->mutex);

        if (impl->hasNext && impl->nextSource)
        {
            track = impl->nextTrack;
            source = impl->nextSource;
            impl->nextSource.reset();
            impl->hasNext = false;
            haveSource = true;

            if (!impl->queue.isEmpty() && (impl->queue.front().path == track.path || impl->queue.front().id == track.id))
            {
                impl->queue.removeFirst();
            }
        }
        else if (!impl->queue.isEmpty())
        {
            track = impl->queue.front();
            impl->queue.removeFirst();
            haveTrack = true;
        }
    }

    if (haveSource)
    {
        emitQueue();
        setCurrentSource(track, std::static_pointer_cast<void>(source), true);
    }
    else if (haveTrack)
    {
        emitQueue();
        playNow(track);
    }
    else
    {
        stop();
    }
}

void PlaybackEngine::stop()
{
    invalidatePreload();

    {
        std::lock_guard lock(impl->mutex);
        impl->currentTrack = Track{};
        impl->currentSource.reset();
        impl->nextSource.reset();
        impl->hasNext = false;
        impl->dsp.reset();
        impl->levelL.store(0.0f);
        impl->levelR.store(0.0f);
        for (auto& band : impl->spectrum) { band.store(0.0f); }
    }

    setState(State::Stopped);
    emitPosition();
}

void PlaybackEngine::pause()
{
    setState(State::Paused);
}

void PlaybackEngine::resume()
{
    bool canResume = false;

    {
        std::lock_guard lock(impl->mutex);
        canResume = impl->currentSource != nullptr;
    }

    if (canResume)
    {
        setState(State::Playing);
    }
}

void PlaybackEngine::toggle()
{
    const State s = state();

    if (s == State::Playing)
    {
        pause();
    }
    else if (s == State::Paused)
    {
        resume();
    }
}

void PlaybackEngine::seek(qint64 ms)
{
    {
        std::lock_guard lock(impl->mutex);

        if (impl->currentSource)
        {
            impl->currentSource->seek(ms);
            impl->dsp.reset();
        }
    }

    emitPosition();
}

void PlaybackEngine::setVolume(double value)
{
    std::lock_guard lock(impl->mutex);
    impl->volume = std::clamp(value, 0.0, 1.0);
}

void PlaybackEngine::setDspSettings(const DspSettings& settings)
{
    std::lock_guard lock(impl->mutex);
    impl->dsp.setSettings(settings);
}

void PlaybackEngine::setQueuePlaybackEnabled(bool enabled)
{
    bool changed = false;

    {
        std::lock_guard lock(impl->mutex);

        if (impl->queuePlaybackEnabled != enabled)
        {
            impl->queuePlaybackEnabled = enabled;
            changed = true;
        }
    }

    if (!changed)
    {
        return;
    }

    if (enabled)
    {
        beginPreload();
    }
    else
    {
        invalidatePreload();
    }
}

void PlaybackEngine::setOutputConfig(const QString& deviceName, int sampleRate, int channels)
{
    sampleRate = qBound(8000, sampleRate, 384000);
    channels = qBound(1, channels, 8);
    bool changed = false;

    {
        std::lock_guard lock(impl->mutex);
        changed = impl->outputDeviceName != deviceName || impl->sampleRate != sampleRate || impl->deviceChannels != channels;
        impl->outputDeviceName = deviceName;
        impl->sampleRate = sampleRate;
        impl->deviceChannels = channels;
        impl->dsp.setSampleRate(double(sampleRate));
    }

    if (!changed)
    {
        return;
    }

    const bool wasReady = impl->deviceReady;

    if (wasReady)
    {
        stop();
        stopOutputDevice();
        ma_device_uninit(&impl->device);
        impl->deviceReady = false;
        impl->deviceRunning = false;
        init();
    }
}

void PlaybackEngine::setPositionRefreshMs(int value)
{
    const int interval = qBound(8, value, 1000);
    impl->positionTimer.setInterval(interval);
    impl->positionTimer.setTimerType(interval <= 50 ? Qt::PreciseTimer : Qt::CoarseTimer);
}

void PlaybackEngine::invalidatePreload()
{
    impl->generation.fetch_add(1);

    std::lock_guard lock(impl->mutex);
    impl->loadingNext = false;
    impl->nextSource.reset();
    impl->hasNext = false;
}

void PlaybackEngine::beginPreload()
{
    Track target;
    unsigned int generation = impl->generation.load();

    {
        std::lock_guard lock(impl->mutex);

        if (!impl->queuePlaybackEnabled || impl->loadingNext || impl->hasNext || impl->queue.isEmpty() || !impl->currentSource)
        {
            return;
        }

        target = impl->queue.front();

        if (target.cdTrack && metadataValue(target, QStringLiteral("cd.file: ")).compare(QStringLiteral("true"), Qt::CaseInsensitive) != 0)
        {
            return;
        }

        impl->loadingNext = true;
    }

    QPointer<PlaybackEngine> guard(this);
    std::thread([guard, target, generation] {
        QStringList attempts;
        attempts << target.path;

        for (const QString& line : target.metadata)
        {
            if (line.startsWith(QStringLiteral("audio alternate: ")))
            {
                attempts << line.mid(QStringLiteral("audio alternate: ").size()).trimmed();
            }
        }

        attempts.removeDuplicates();
        std::shared_ptr<AudioSource> source;
        Track playableTarget = target;

        if (target.cdTrack && metadataValue(target, QStringLiteral("cd.file: ")).compare(QStringLiteral("true"), Qt::CaseInsensitive) != 0)
        {
            source = makeCdSource(target, guard ? guard->impl->sampleRate : defaultOutputRate);

            if (source && source->valid())
            {
                playableTarget.durationMs = source->durationMs();
            }
        }
        else
        {
            for (const QString& attempt : attempts)
            {
                source = makeSource(attempt, guard ? guard->impl->sampleRate : defaultOutputRate);

                if (source && source->valid())
                {
                    playableTarget.path = attempt;
                    if (playableTarget.durationMs <= 0)
                    {
                        playableTarget.durationMs = source->durationMs();
                    }
                    break;
                }
            }
        }

        if (!guard)
        {
            return;
        }

        PlaybackEngine* object = guard.data();
        QMetaObject::invokeMethod(object, [guard, target, playableTarget, source, generation] {
            if (!guard)
            {
                return;
            }

            {
                std::lock_guard lock(guard->impl->mutex);
                guard->impl->loadingNext = false;

                if (generation != guard->impl->generation.load() || guard->impl->queue.isEmpty() || (guard->impl->queue.front().path != target.path && guard->impl->queue.front().id != target.id))
                {
                    return;
                }

                if (source && source->valid())
                {
                    guard->impl->nextTrack = playableTarget;
                    guard->impl->nextSource = source;
                    guard->impl->hasNext = true;
                }
            }
        }, Qt::QueuedConnection);
    }).detach();
}

void PlaybackEngine::emitQueue()
{
    QVector<Track> copy;

    {
        std::lock_guard lock(impl->mutex);
        copy = impl->queue;
    }

    Q_EMIT queueChanged(copy);
}

void PlaybackEngine::emitPosition()
{
    Q_EMIT positionChanged(positionMs(), durationMs());
}

void PlaybackEngine::notifyCurrentStarted(const Track& track)
{
    impl->levelL.store(0.0f);
    impl->levelR.store(0.0f);
    Q_EMIT trackStarted(track);
    emitPosition();
    emitQueue();
}

void PlaybackEngine::notifyCurrentFinished(const Track& track)
{
    Q_EMIT trackFinished(track);
}
