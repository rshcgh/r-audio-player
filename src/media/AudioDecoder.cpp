#include "media/AudioDecoder.h"

#include "cd/RipCore.h"

#include <QFile>
#include <QIODevice>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <limits>
#include <memory>

#ifdef _WIN32
#define MA_WIN32_USE_WCHAR
#endif
#include <miniaudio.h>

extern "C"
{
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/dict.h>
#include <libavutil/error.h>
#include <libavutil/mathematics.h>
#include <libavutil/opt.h>
#include <libavutil/samplefmt.h>
#include <libavutil/version.h>
#include <libswresample/swresample.h>
}

namespace
{
    QString ffError(int code)
    {
        char buffer[AV_ERROR_MAX_STRING_SIZE] = {};
        av_strerror(code, buffer, sizeof(buffer));
        return QString::fromUtf8(buffer);
    }

    void appendConverted(DecodedAudio& result, SwrContext* swr, AVFrame* frame, int targetSampleRate, int targetChannels)
    {
        const int delay = static_cast<int>(swr_get_delay(swr, frame->sample_rate));
        const int dstSamples = av_rescale_rnd(delay + frame->nb_samples, targetSampleRate, frame->sample_rate, AV_ROUND_UP);
        QVector<float> buffer(dstSamples * targetChannels);
        uint8_t* output[] = { reinterpret_cast<uint8_t*>(buffer.data()) };
        const int converted = swr_convert(swr, output, dstSamples, const_cast<const uint8_t**>(frame->extended_data), frame->nb_samples);

        if (converted > 0)
        {
            const qsizetype oldSize = result.samples.size();
            result.samples.resize(oldSize + converted * targetChannels);
            std::copy(buffer.constBegin(), buffer.constBegin() + converted * targetChannels, result.samples.begin() + oldSize);
        }
    }



    struct AvioData
    {
        QFile file;

        explicit AvioData(const QString& path) : file(path)
        {
        }
    };

    int avioRead(void* opaque, uint8_t* buffer, int bufferSize)
    {
        auto* data = static_cast<AvioData*>(opaque);
        const qint64 read = data->file.read(reinterpret_cast<char*>(buffer), bufferSize);

        if (read <= 0)
        {
            return AVERROR_EOF;
        }

        return int(read);
    }

    int64_t avioSeek(void* opaque, int64_t offset, int whence)
    {
        auto* data = static_cast<AvioData*>(opaque);

        if (whence == AVSEEK_SIZE)
        {
            return data->file.size();
        }

        whence &= ~AVSEEK_FORCE;
        qint64 target = offset;

        if (whence == SEEK_CUR)
        {
            target = data->file.pos() + offset;
        }
        else if (whence == SEEK_END)
        {
            target = data->file.size() + offset;
        }
        else if (whence != SEEK_SET)
        {
            return -1;
        }

        if (!data->file.seek(target))
        {
            return -1;
        }

        return data->file.pos();
    }


    bool parseCdPath(const QString& path, QString& drive, int& track)
    {
        if (!path.startsWith(QStringLiteral("rapcd://"), Qt::CaseInsensitive))
        {
            return false;
        }

        const QUrl url(path);
        const QUrlQuery query(url);
        track = query.queryItemValue(QStringLiteral("track")).toInt();
        drive = query.queryItemValue(QStringLiteral("drive"));
        return track > 0;
    }

    QVector<float> resampleCdPcm(const unsigned char* bytes, size_t byteCount, int targetSampleRate, int targetChannels)
    {
        constexpr int cdSampleRate = 44100;
        constexpr int cdChannels = 2;
        const qint64 sourceFrames = qint64(byteCount / 4);
        QVector<float> source;
        source.resize(sourceFrames * cdChannels);

        for (qint64 frame = 0; frame < sourceFrames; ++frame)
        {
            for (int channel = 0; channel < cdChannels; ++channel)
            {
                const qint64 offset = frame * 4 + channel * 2;
                const qint16 value = qint16(quint16(bytes[offset]) | (quint16(bytes[offset + 1]) << 8));
                source[frame * cdChannels + channel] = float(value) / 32768.0f;
            }
        }

        if (sourceFrames <= 0)
        {
            return {};
        }

        if (targetChannels <= 0)
        {
            targetChannels = 2;
        }

        if (targetSampleRate <= 0)
        {
            targetSampleRate = cdSampleRate;
        }

        const qint64 targetFrames = qMax<qint64>(1, sourceFrames * qint64(targetSampleRate) / cdSampleRate);
        QVector<float> out;
        out.resize(targetFrames * targetChannels);

        for (qint64 frame = 0; frame < targetFrames; ++frame)
        {
            const double sourcePosition = double(frame) * double(cdSampleRate) / double(targetSampleRate);
            const qint64 index = qBound<qint64>(0, qint64(sourcePosition), sourceFrames - 1);
            const qint64 next = qMin<qint64>(index + 1, sourceFrames - 1);
            const float mix = float(sourcePosition - double(index));
            const float left = source[index * 2] + (source[next * 2] - source[index * 2]) * mix;
            const float right = source[index * 2 + 1] + (source[next * 2 + 1] - source[index * 2 + 1]) * mix;

            if (targetChannels == 1)
            {
                out[frame] = (left + right) * 0.5f;
            }
            else
            {
                out[frame * targetChannels] = left;
                out[frame * targetChannels + 1] = right;

                for (int channel = 2; channel < targetChannels; ++channel)
                {
                    out[frame * targetChannels + channel] = 0.0f;
                }
            }
        }

        return out;
    }

    DecodedAudio decodeCdTrack(const QString& path, int targetSampleRate, int targetChannels)
    {
        DecodedAudio result;
        result.sampleRate = targetSampleRate;
        result.channels = targetChannels;
        QString drive;
        int trackNumber = 0;

        if (!parseCdPath(path, drive, trackNumber))
        {
            result.error = QStringLiteral("invalid cd track path");
            return result;
        }

        QByteArray driveBytes = QFile::encodeName(drive);
        RapCdRipRequest request{};
        request.backend = RAP_CD_BACKEND_RCD;
        request.drive = driveBytes.isEmpty() ? NULL : driveBytes.constData();
        RapCdDiscInfo disc{};

        if (!rap_cd_probe_disc(&request, &disc))
        {
            result.error = QStringLiteral("could not read audio cd");
            return result;
        }

        const RapCdTrackInfo* selected = nullptr;
        for (int i = 0; i < disc.track_count; ++i)
        {
            if (disc.tracks[i].number == trackNumber)
            {
                selected = &disc.tracks[i];
                break;
            }
        }

        if (!selected)
        {
            result.error = QStringLiteral("cd track not found");
            return result;
        }

        const size_t byteCount = size_t(selected->frames) * 2352u;
        QByteArray pcm;
        pcm.resize(qsizetype(byteCount));
        size_t readBytes = 0;
        char error[512] = {};

        if (!rap_cd_read_track_pcm(&request, trackNumber, reinterpret_cast<unsigned char*>(pcm.data()), byteCount, &readBytes, &disc, error, sizeof(error)))
        {
            result.error = QString::fromUtf8(error[0] ? error : "could not read cd track");
            return result;
        }

        result.samples = resampleCdPcm(reinterpret_cast<const unsigned char*>(pcm.constData()), readBytes, targetSampleRate, targetChannels);

        if (result.samples.isEmpty())
        {
            result.error = QStringLiteral("empty cd track");
        }

        return result;
    }

    DecodedAudio decodeWithMiniaudio(const QString& path, int targetSampleRate, int targetChannels)
    {
        DecodedAudio result;
        result.sampleRate = targetSampleRate;
        result.channels = targetChannels;

        ma_decoder_config config = ma_decoder_config_init(ma_format_f32, static_cast<ma_uint32>(targetChannels), static_cast<ma_uint32>(targetSampleRate));
        ma_decoder decoder;
        ma_result openResult = MA_ERROR;
#ifdef _WIN32
        openResult = ma_decoder_init_file_w(reinterpret_cast<const wchar_t*>(path.utf16()), &config, &decoder);
#else
        const QByteArray localPath = QFile::encodeName(path);
        openResult = ma_decoder_init_file(localPath.constData(), &config, &decoder);
#endif

        if (openResult != MA_SUCCESS)
        {
            result.error = QStringLiteral("miniaudio could not open file");
            return result;
        }

        ma_uint64 totalFrames = 0;
        ma_decoder_get_length_in_pcm_frames(&decoder, &totalFrames);

        if (totalFrames > 0 && totalFrames < ma_uint64(std::numeric_limits<int>::max() / qMax(1, targetChannels)))
        {
            result.samples.resize(int(totalFrames) * targetChannels);
            ma_uint64 framesRead = 0;
            ma_decoder_read_pcm_frames(&decoder, result.samples.data(), totalFrames, &framesRead);
            result.samples.resize(int(framesRead) * targetChannels);
        }
        else
        {
            QVector<float> chunk(4096 * targetChannels);

            for (;;)
            {
                ma_uint64 framesRead = 0;
                ma_decoder_read_pcm_frames(&decoder, chunk.data(), 4096, &framesRead);

                if (framesRead == 0)
                {
                    break;
                }

                const qsizetype oldSize = result.samples.size();
                result.samples.resize(oldSize + qsizetype(framesRead) * targetChannels);
                std::copy(chunk.constBegin(), chunk.constBegin() + qsizetype(framesRead) * targetChannels, result.samples.begin() + oldSize);
            }
        }

        ma_decoder_uninit(&decoder);

        if (result.samples.isEmpty())
        {
            result.error = QStringLiteral("empty decoded audio");
        }

        return result;
    }

    void flushConverted(DecodedAudio& result, SwrContext* swr, int targetSampleRate, int targetChannels)
    {
        for (;;)
        {
            const int delay = static_cast<int>(swr_get_delay(swr, targetSampleRate));

            if (delay <= 0)
            {
                break;
            }

            QVector<float> buffer(delay * targetChannels);
            uint8_t* output[] = { reinterpret_cast<uint8_t*>(buffer.data()) };
            const int converted = swr_convert(swr, output, delay, nullptr, 0);

            if (converted <= 0)
            {
                break;
            }

            const qsizetype oldSize = result.samples.size();
            result.samples.resize(oldSize + converted * targetChannels);
            std::copy(buffer.constBegin(), buffer.constBegin() + converted * targetChannels, result.samples.begin() + oldSize);
        }
    }
}

DecodedAudio AudioDecoder::decode(const QString& path, int targetSampleRate, int targetChannels)
{
    if (path.startsWith(QStringLiteral("rapcd://"), Qt::CaseInsensitive))
    {
        return decodeCdTrack(path, targetSampleRate, targetChannels);
    }

    const bool remote = path.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive) || path.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive);
    DecodedAudio preferred = remote ? DecodedAudio{} : decodeWithMiniaudio(path, targetSampleRate, targetChannels);

    if (preferred.valid())
    {
        return preferred;
    }

    DecodedAudio result;
    result.sampleRate = targetSampleRate;
    result.channels = targetChannels;

    std::unique_ptr<AvioData> io;

    if (!remote)
    {
        io = std::make_unique<AvioData>(path);

        if (!io->file.open(QIODevice::ReadOnly))
        {
            result.error = QStringLiteral("could not open file");
            DecodedAudio fallback = decodeWithMiniaudio(path, targetSampleRate, targetChannels);
            return fallback.valid() ? fallback : result;
        }
    }

    AVFormatContext* format = avformat_alloc_context();
    AVIOContext* avio = nullptr;
    uint8_t* avioBuffer = remote ? nullptr : static_cast<uint8_t*>(av_malloc(32768));

    if (!format || (!remote && !avioBuffer))
    {
        result.error = QStringLiteral("decode buffer allocation failed");
        avformat_free_context(format);
        av_free(avioBuffer);
        DecodedAudio fallback = decodeWithMiniaudio(path, targetSampleRate, targetChannels);
        return fallback.valid() ? fallback : result;
    }

    int status = 0;

    if (remote)
    {
        const QByteArray url = path.toUtf8();
        AVDictionary* options = nullptr;
        av_dict_set(&options, "user_agent", "r audio player", 0);
        av_dict_set(&options, "headers", "User-Agent: r audio player\r\nReferer: https://absoluteincomprehension.com/audio\r\n", 0);
        status = avformat_open_input(&format, url.constData(), nullptr, &options);
        av_dict_free(&options);
    }
    else
    {
        avio = avio_alloc_context(avioBuffer, 32768, 0, io.get(), &avioRead, nullptr, &avioSeek);

        if (!avio)
        {
            result.error = QStringLiteral("decode buffer allocation failed");
            avformat_free_context(format);
            av_free(avioBuffer);
            DecodedAudio fallback = decodeWithMiniaudio(path, targetSampleRate, targetChannels);
            return fallback.valid() ? fallback : result;
        }

        format->pb = avio;
        format->flags |= AVFMT_FLAG_CUSTOM_IO;
        status = avformat_open_input(&format, nullptr, nullptr, nullptr);
    }

    auto closeInput = [&] {
        if (format)
        {
            avformat_close_input(&format);
        }

        if (avio)
        {
            av_freep(&avio->buffer);
            avio_context_free(&avio);
        }
    };

    if (status < 0)
    {
        result.error = ffError(status);
        closeInput();
        DecodedAudio fallback = decodeWithMiniaudio(path, targetSampleRate, targetChannels);
        return fallback.valid() ? fallback : result;
    }

    status = avformat_find_stream_info(format, nullptr);

    if (status < 0)
    {
        result.error = ffError(status);
        closeInput();
        DecodedAudio fallback = decodeWithMiniaudio(path, targetSampleRate, targetChannels);
        return fallback.valid() ? fallback : result;
    }

    const int streamIndex = av_find_best_stream(format, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);

    if (streamIndex < 0)
    {
        result.error = QStringLiteral("no audio stream");
        closeInput();
        DecodedAudio fallback = decodeWithMiniaudio(path, targetSampleRate, targetChannels);
        return fallback.valid() ? fallback : result;
    }

    AVStream* stream = format->streams[streamIndex];
    const AVCodec* codec = avcodec_find_decoder(stream->codecpar->codec_id);

    if (!codec)
    {
        result.error = QStringLiteral("decoder not found");
        closeInput();
        DecodedAudio fallback = decodeWithMiniaudio(path, targetSampleRate, targetChannels);
        return fallback.valid() ? fallback : result;
    }

    AVCodecContext* codecContext = avcodec_alloc_context3(codec);

    if (!codecContext)
    {
        result.error = QStringLiteral("decoder allocation failed");
        closeInput();
        DecodedAudio fallback = decodeWithMiniaudio(path, targetSampleRate, targetChannels);
        return fallback.valid() ? fallback : result;
    }

    status = avcodec_parameters_to_context(codecContext, stream->codecpar);

    if (status < 0)
    {
        result.error = ffError(status);
        avcodec_free_context(&codecContext);
        closeInput();
        DecodedAudio fallback = decodeWithMiniaudio(path, targetSampleRate, targetChannels);
        return fallback.valid() ? fallback : result;
    }

    status = avcodec_open2(codecContext, codec, nullptr);

    if (status < 0)
    {
        result.error = ffError(status);
        avcodec_free_context(&codecContext);
        closeInput();
        DecodedAudio fallback = decodeWithMiniaudio(path, targetSampleRate, targetChannels);
        return fallback.valid() ? fallback : result;
    }

#if LIBAVUTIL_VERSION_MAJOR >= 57
    AVChannelLayout inputLayout;
    if (codecContext->ch_layout.nb_channels > 0)
    {
        av_channel_layout_copy(&inputLayout, &codecContext->ch_layout);
    }
    else
    {
        av_channel_layout_default(&inputLayout, 2);
    }

    AVChannelLayout outputLayout;
    av_channel_layout_default(&outputLayout, targetChannels);

    SwrContext* swr = nullptr;
    status = swr_alloc_set_opts2(&swr, &outputLayout, AV_SAMPLE_FMT_FLT, targetSampleRate, &inputLayout, codecContext->sample_fmt, codecContext->sample_rate, 0, nullptr);
    av_channel_layout_uninit(&inputLayout);
    av_channel_layout_uninit(&outputLayout);
#else
    const uint64_t inputLayout = codecContext->channel_layout ? codecContext->channel_layout : av_get_default_channel_layout(codecContext->channels);
    const uint64_t outputLayout = targetChannels == 1 ? AV_CH_LAYOUT_MONO : AV_CH_LAYOUT_STEREO;
    SwrContext* swr = swr_alloc_set_opts(nullptr, outputLayout, AV_SAMPLE_FMT_FLT, targetSampleRate, inputLayout, codecContext->sample_fmt, codecContext->sample_rate, 0, nullptr);
    status = swr ? 0 : AVERROR(ENOMEM);
#endif

    if (status < 0 || !swr)
    {
        result.error = ffError(status < 0 ? status : AVERROR(ENOMEM));
        swr_free(&swr);
        avcodec_free_context(&codecContext);
        closeInput();
        DecodedAudio fallback = decodeWithMiniaudio(path, targetSampleRate, targetChannels);
        return fallback.valid() ? fallback : result;
    }

    status = swr_init(swr);

    if (status < 0)
    {
        result.error = ffError(status);
        swr_free(&swr);
        avcodec_free_context(&codecContext);
        closeInput();
        DecodedAudio fallback = decodeWithMiniaudio(path, targetSampleRate, targetChannels);
        return fallback.valid() ? fallback : result;
    }

    AVPacket* packet = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();

    if (!packet || !frame)
    {
        result.error = QStringLiteral("decode buffer allocation failed");
        av_frame_free(&frame);
        av_packet_free(&packet);
        swr_free(&swr);
        avcodec_free_context(&codecContext);
        closeInput();
        DecodedAudio fallback = decodeWithMiniaudio(path, targetSampleRate, targetChannels);
        return fallback.valid() ? fallback : result;
    }

    while ((status = av_read_frame(format, packet)) >= 0)
    {
        if (packet->stream_index == streamIndex)
        {
            status = avcodec_send_packet(codecContext, packet);

            if (status >= 0)
            {
                for (;;)
                {
                    status = avcodec_receive_frame(codecContext, frame);

                    if (status == AVERROR(EAGAIN) || status == AVERROR_EOF)
                    {
                        break;
                    }

                    if (status < 0)
                    {
                        result.error = ffError(status);
                        break;
                    }

                    appendConverted(result, swr, frame, targetSampleRate, targetChannels);
                    av_frame_unref(frame);
                }
            }
        }

        av_packet_unref(packet);

        if (!result.error.isEmpty())
        {
            break;
        }
    }

    if (result.error.isEmpty())
    {
        avcodec_send_packet(codecContext, nullptr);

        for (;;)
        {
            status = avcodec_receive_frame(codecContext, frame);

            if (status == AVERROR_EOF || status == AVERROR(EAGAIN))
            {
                break;
            }

            if (status < 0)
            {
                result.error = ffError(status);
                break;
            }

            appendConverted(result, swr, frame, targetSampleRate, targetChannels);
            av_frame_unref(frame);
        }

        flushConverted(result, swr, targetSampleRate, targetChannels);
    }

    if (result.samples.isEmpty() && result.error.isEmpty())
    {
        result.error = QStringLiteral("empty decoded audio");
    }

    av_frame_free(&frame);
    av_packet_free(&packet);
    swr_free(&swr);
    avcodec_free_context(&codecContext);
    closeInput();

    if (!result.valid())
    {
        DecodedAudio fallback = decodeWithMiniaudio(path, targetSampleRate, targetChannels);

        if (fallback.valid())
        {
            return fallback;
        }
    }

    return result;
}
