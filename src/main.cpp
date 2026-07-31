#include <QApplication>
#include <QCoreApplication>
#include <QUrl>
#include <QUrlQuery>
#include <QSettings>
#include <QRegularExpression>
#include <QNetworkRequest>
#include <QNetworkReply>
#include <QNetworkAccessManager>
#include <QEventLoop>
#include <QCryptographicHash>
#include <QCursor>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QFileDevice>
#include <QGuiApplication>
#include <QHash>
#include <QFont>
#include <QKeyEvent>
#include <QIcon>
#include <QVersionNumber>
#include <QTextStream>
#include <QJsonObject>
#include <QJsonDocument>
#include <QJsonArray>
#include <QLineEdit>
#include <QLockFile>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QDialogButtonBox>
#include <QScreen>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <memory>

#include "app/AppSettings.h"
#include "app/DiscordRichPresence.h"
#include "app/ReleaseNotes.h"
#include "app/PortablePaths.h"
#include "app/Skin.h"
#include "audio/PlaybackEngine.h"
#include "cd/RipCore.h"
#include "media/LibraryScanner.h"
#include "lowend/LowEndLexer.h"
#include "lowend/LowEndValue.h"
#include "ui/MainWindow.h"

#ifndef APP_NAME
#define APP_NAME "r audio player"
#endif

#ifndef APP_VERSION
#define APP_VERSION "2.3.0"
#endif

namespace
{
    class LowercaseStandardButtonFilter final : public QObject
    {
    protected:
        bool eventFilter(QObject* watched, QEvent* event) override
        {
            if ((event->type() != QEvent::Show && event->type() != QEvent::Polish) || !qobject_cast<QPushButton*>(watched))
            {
                return QObject::eventFilter(watched, event);
            }

            auto* button = static_cast<QPushButton*>(watched);
            QDialogButtonBox* box = nullptr;

            for (QObject* parent = button->parent(); parent && !box; parent = parent->parent())
            {
                box = qobject_cast<QDialogButtonBox*>(parent);
            }

            if (!box)
            {
                return QObject::eventFilter(watched, event);
            }

            const QDialogButtonBox::StandardButton standard = box->standardButton(button);

            if (standard == QDialogButtonBox::Yes || standard == QDialogButtonBox::YesToAll)
            {
                button->setText(QStringLiteral("y"));
            }
            else if (standard == QDialogButtonBox::No || standard == QDialogButtonBox::NoToAll)
            {
                button->setText(QStringLiteral("x"));
            }
            else if (standard != QDialogButtonBox::NoButton)
            {
                button->setText(button->text().remove(QLatin1Char('&')).toLower());
            }

            return QObject::eventFilter(watched, event);
        }
    };

    int parseOneBased(const QString& text, bool* ok)
    {
        const QByteArray bytes = text.toLatin1();
        char* end = nullptr;
        const long value = std::strtol(bytes.constData(), &end, 10);
        const bool valid = end && *end == '\0' && value > 0 && value <= 2147483647L;

        if (ok)
        {
            *ok = valid;
        }

        return valid ? int(value - 1) : -1;
    }

    bool commandMatches(const QString& command, const char* names)
    {
        const QByteArray bytes = command.toUtf8();
        return lowend_command_matches(bytes.constData(), names) != 0;
    }

    QString htmlText(QString value)
    {
        value.replace(QRegularExpression(QStringLiteral("<br\\s*/?>"), QRegularExpression::CaseInsensitiveOption), QStringLiteral("\n"));
        value.remove(QRegularExpression(QStringLiteral("<[^>]+>")));
        value.replace(QStringLiteral("&amp;"), QStringLiteral("&"));
        value.replace(QStringLiteral("&quot;"), QStringLiteral("\""));
        value.replace(QStringLiteral("&#39;"), QStringLiteral("'"));
        value.replace(QStringLiteral("&lt;"), QStringLiteral("<"));
        value.replace(QStringLiteral("&gt;"), QStringLiteral(">"));
        return value.simplified();
    }

    QString durationCacheKey(const QString& url)
    {
        return QStringLiteral("absoluteDurations/") + QString::fromLatin1(QCryptographicHash::hash(url.toUtf8(), QCryptographicHash::Sha1).toHex());
    }

    QString absoluteDownloadDirForSettings(const AppSettings& settings)
    {
        const QString configured = settings.downloadLocation.trimmed();
        return QDir::cleanPath(configured.isEmpty() ? QCoreApplication::applicationDirPath() + QStringLiteral("/cache/downloads/absolute") : configured);
    }

    QString normalizedUpdateTag(QString tag)
    {
        tag = tag.trimmed().toLower();
        while (tag.startsWith(QLatin1Char('v')))
        {
            tag.remove(0, 1);
        }
        return tag;
    }

    QString appVersionText()
    {
        const QStringList candidates = {
            QCoreApplication::applicationDirPath() + QStringLiteral("/version.txt"),
            QCoreApplication::applicationDirPath() + QStringLiteral("/../version.txt")
        };

        for (const QString& path : candidates)
        {
            QFile file(path);

            if (file.open(QIODevice::ReadOnly | QIODevice::Text))
            {
                const QString text = QString::fromUtf8(file.readAll()).trimmed();

                if (!text.isEmpty())
                {
                    return text.split(QRegularExpression(QStringLiteral("\\s+"))).first();
                }
            }
        }

        return QStringLiteral(APP_VERSION);
    }

    bool remoteVersionIsNewer(const QString& tag, const QString& localText = appVersionText())
    {
        const QString remoteText = normalizedUpdateTag(tag);
        const QString localNormalized = normalizedUpdateTag(localText);

        if (remoteText.isEmpty())
        {
            return false;
        }

        const QVersionNumber remote = QVersionNumber::fromString(remoteText);
        const QVersionNumber local = QVersionNumber::fromString(localNormalized);

        if (!remote.isNull() && !local.isNull())
        {
            return QVersionNumber::compare(remote, local) > 0;
        }

        return remoteText != localNormalized;
    }

    QString escapedPowerShellSingleQuoted(QString value)
    {
        return value.replace(QLatin1Char('\''), QStringLiteral("''"));
    }


    QString escapedShellSingleQuoted(QString value)
    {
        value.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
        return QStringLiteral("'%1'").arg(value);
    }

    QString platformUpdateAssetName(bool ml)
    {
#if defined(Q_OS_WIN)
        return ml ? QStringLiteral("r-audio-player-windows-ml.zip") : QStringLiteral("r-audio-player-windows.zip");
#elif defined(Q_OS_MACOS)
        return ml ? QStringLiteral("r-audio-player-macos-ml.zip") : QStringLiteral("r-audio-player-macos.zip");
#else
        return ml ? QStringLiteral("r-audio-player-linux-ml.zip") : QStringLiteral("r-audio-player-linux.zip");
#endif
    }


    int audioQualityScore(const QString& path)
    {
        const QString ext = QFileInfo(QUrl(path).path()).suffix().toLower();
        if (ext == QStringLiteral("flac")) return 90;
        if (ext == QStringLiteral("wav")) return 80;
        if (ext == QStringLiteral("alac")) return 75;
        if (ext == QStringLiteral("m4a")) return 70;
        if (ext == QStringLiteral("opus")) return 65;
        if (ext == QStringLiteral("oga") || ext == QStringLiteral("ogg")) return 60;
        if (ext == QStringLiteral("aac")) return 55;
        if (ext == QStringLiteral("mp3")) return 50;
        if (ext == QStringLiteral("mp2")) return 40;
        return 0;
    }

    QStringList lexCommandLine(const QString& line, bool* ok)
    {
        QStringList out;
        const QByteArray bytes = line.toUtf8();
        LowEndTokens tokens = lowend_lex_line(bytes.constData());

        if (ok)
        {
            *ok = tokens.ok != 0;
        }

        if (!tokens.ok)
        {
            lowend_free_tokens(&tokens);
            return out;
        }

        for (int i = 0; i < tokens.count; ++i)
        {
            out << QString::fromUtf8(tokens.items[i]);
        }

        lowend_free_tokens(&tokens);
        return out;
    }

    class LowEndInputLine final : public QLineEdit
    {
    public:
        explicit LowEndInputLine(QWidget* parent = nullptr) : QLineEdit(parent)
        {
        }

        void remember(const QString& line)
        {
            const QString trimmed = line.trimmed();

            if (trimmed.isEmpty())
            {
                return;
            }

            if (history.isEmpty() || history.last() != trimmed)
            {
                history.append(trimmed);
            }

            historyIndex = history.size();
        }

    protected:
        void keyPressEvent(QKeyEvent* event) override
        {
            if (event->key() == Qt::Key_Up)
            {
                if (!history.isEmpty())
                {
                    historyIndex = qMax(0, historyIndex - 1);
                    setText(history.at(historyIndex));
                    end(false);
                }

                return;
            }

            if (event->key() == Qt::Key_Down)
            {
                if (!history.isEmpty())
                {
                    historyIndex = qMin(history.size(), historyIndex + 1);
                    setText(historyIndex < history.size() ? history.at(historyIndex) : QString());
                    end(false);
                }

                return;
            }

            QLineEdit::keyPressEvent(event);
        }

    private:
        QStringList history;
        int historyIndex = 0;
    };

    class LowEndConsole final : public QWidget
    {
    public:
        explicit LowEndConsole(QWidget* parent = nullptr) : QWidget(parent)
        {
            settings.load();
            rememberMode(QStringLiteral("lowend"));
            setWindowTitle(QStringLiteral("r audio player low-end"));
            resize(900, 560);
            auto* layout = new QVBoxLayout(this);
            layout->setContentsMargins(8, 8, 8, 8);
            layout->setSpacing(6);
            output = new QPlainTextEdit(this);
            input = new LowEndInputLine(this);
            output->setReadOnly(true);
            output->setUndoRedoEnabled(false);
            output->setLineWrapMode(QPlainTextEdit::NoWrap);
            input->setPlaceholderText(QStringLiteral("type help"));
            QFont mono(QStringLiteral("monospace"));
            mono.setStyleHint(QFont::Monospace);
            output->setFont(mono);
            input->setFont(mono);
            setStyleSheet(QStringLiteral("QWidget{background:#050505;color:#d0d0d0;}QPlainTextEdit,QLineEdit{background:#050505;color:#d0d0d0;border:1px solid #303030;padding:6px;selection-background-color:#404040;}"));
            layout->addWidget(output, 1);
            layout->addWidget(input, 0);
            applyRuntimeSettings();
            QObject::connect(input, &QLineEdit::returnPressed, this, [this] {
                const QString line = input->text();
                input->remember(line);
                input->clear();
                runCommand(line);
            });
            QObject::connect(&library, &LibraryScanner::scanFinished, this, [this] {
                write(QStringLiteral("scan complete: %1 albums, %2 tracks").arg(library.albums().size()).arg(library.tracks().size()));
                write(QStringLiteral("type albums, find text, or play album_number"));
            });
            QObject::connect(&player, &PlaybackEngine::trackStarted, this, [this](const Track& track) {
                write(QStringLiteral("playing: %1 - %2").arg(track.title, track.displayArtist()));
                refreshDiscordPresence(true);
            });
            QObject::connect(&player, &PlaybackEngine::stateChanged, this, [this] {
                refreshDiscordPresence(false);
            });
            QObject::connect(&player, &PlaybackEngine::positionChanged, this, [this] {
                refreshDiscordPresence(false);
            });
            QObject::connect(&player, &PlaybackEngine::queueChanged, this, [this](const QVector<Track>& tracks) {
                write(QStringLiteral("queue: %1").arg(tracks.size()));
            });
            QObject::connect(&player, &PlaybackEngine::errorOccured, this, [this](const QString& message) {
                write(QStringLiteral("error: %1").arg(message));
            });
            write(QStringLiteral("r audio player low-end mode"));
            write(QStringLiteral("commands use a c lexer, quotes, ranges, and aliases"));
            write(QStringLiteral("try: albums, tracks 1, play 1, queue 2 all, cd scan, absolute fetch, playlists, settings, mode, help"));
            QTimer::singleShot(0, this, [this] { scan(); });
            if (settings.checkForUpdates)
            {
                QTimer::singleShot(1500, this, [this] { checkForUpdates(false); });
            }
        }

    private:
        AppSettings settings;
        LibraryScanner library;
        PlaybackEngine player;
        DiscordRichPresence discordPresence;
        QNetworkAccessManager network;
        int absoluteFetchGeneration = 0;
        QSet<QString> pendingAbsoluteDownloads;
        QString pendingUpdateTag;
        QString pendingUpdateAssetUrl;
        QString pendingUpdateAssetName;
        QString pendingUpdateBaseAssetUrl;
        QString pendingUpdateBaseAssetName;
        QString pendingUpdateMlAssetUrl;
        QString pendingUpdateMlAssetName;
        QString pendingUpdateNotes;
        int updateDownloadLastPercent = -1;
        QElapsedTimer secretTimer;
        QPlainTextEdit* output = nullptr;
        LowEndInputLine* input = nullptr;

        void write(const QString& text) const
        {
            output->appendPlainText(text);
        }

        void flushOutput() const
        {
            if (output)
            {
                output->ensureCursorVisible();
                output->viewport()->update();
            }

            QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
        }

        void secretCommand()
        {
            const bool repeat = secretTimer.isValid() && secretTimer.elapsed() <= 60000;
            secretTimer.restart();

            if (repeat)
            {
                qApp->setProperty("restartMutilatedGuiMode", true);
                QTimer::singleShot(120, qApp, &QCoreApplication::quit);
                return;
            }

            write(QStringLiteral("there's nothing here"));
            write(QStringLiteral("... well, maybe there is, but ..."));
            write(QStringLiteral("how can you be sure, you know?"));
            write(QStringLiteral("... you know what i mean; you have to try to know, at least with most things from what i know."));
            write(QStringLiteral("it's all a circle after all."));
            write(QStringLiteral("oh, by the way, i'm always listening ... *wink*"));
        }

        void scan()
        {
            if (settings.folders.isEmpty())
            {
                write(QStringLiteral("no library folders configured; return to gui mode and add one in settings"));
                return;
            }

            write(QStringLiteral("fetching ..."));
            flushOutput();
            library.scan(settings.folders);
        }

        const Album* albumAt(int albumIndex) const
        {
            if (albumIndex < 0 || albumIndex >= library.albums().size())
            {
                return nullptr;
            }

            return &library.albums().at(albumIndex);
        }

        const Track* trackAt(const Album& album, int trackIndex) const
        {
            if (trackIndex < 0 || trackIndex >= album.trackIds.size())
            {
                return nullptr;
            }

            return library.trackById(album.trackIds.at(trackIndex));
        }

        QString cachedAudioPathForUrl(const QString& url) const
        {
            QUrl qurl(url);
            QString name = qurl.fileName(QUrl::FullyDecoded);

            if (name.isEmpty())
            {
                const QByteArray hash = QCryptographicHash::hash(url.toUtf8(), QCryptographicHash::Sha1).toHex();
                const QString suffix = QFileInfo(qurl.path()).suffix().toLower();
                name = QString::fromLatin1(hash) + (suffix.isEmpty() ? QStringLiteral(".audio") : QLatin1Char('.') + suffix);
            }

            name.replace(QRegularExpression(QStringLiteral("[\\/:*?\"<>|]+")), QStringLiteral("_"));
            QDir().mkpath(absoluteDownloadDirForSettings(settings));
            return QDir(absoluteDownloadDirForSettings(settings)).filePath(name);
        }

        QString remoteTrackLocalPath(const Track& track) const
        {
            if (!track.remoteSite || track.path.isEmpty())
            {
                return {};
            }

            const QString main = cachedAudioPathForUrl(track.path);

            if (QFileInfo::exists(main))
            {
                return main;
            }

            for (const QString& line : track.metadata)
            {
                if (line.startsWith(QStringLiteral("audio alternate: ")))
                {
                    const QString alt = cachedAudioPathForUrl(line.mid(QStringLiteral("audio alternate: ").size()).trimmed());

                    if (QFileInfo::exists(alt))
                    {
                        return alt;
                    }
                }
            }

            return {};
        }

        bool remoteTrackDownloaded(const Track& track) const
        {
            return !remoteTrackLocalPath(track).isEmpty();
        }

        bool remoteAlbumDownloaded(const Album& album) const
        {
            if (!album.remoteSite || album.trackIds.isEmpty())
            {
                return false;
            }

            for (int id : album.trackIds)
            {
                const Track* track = library.trackById(id);

                if (!track || !remoteTrackDownloaded(*track))
                {
                    return false;
                }
            }

            return true;
        }

        qint64 displayDurationMs(const Track& track) const
        {
            if (track.durationMs > 0)
            {
                return track.durationMs;
            }

            if (!track.remoteSite || track.path.isEmpty())
            {
                return 0;
            }

            return QSettings().value(durationCacheKey(track.path), 0).toLongLong();
        }

        Track playbackReadyTrack(Track track) const
        {
            if (track.remoteSite)
            {
                const QString local = remoteTrackLocalPath(track);

                if (!local.isEmpty())
                {
                    track.metadata << QStringLiteral("playback source: local absolute download");
                    track.path = local;
                }
            }

            return track;
        }

        QVector<Track> playbackReadyTracks(const QVector<Track>& tracks) const
        {
            QVector<Track> out;
            out.reserve(tracks.size());

            for (Track track : tracks)
            {
                out << playbackReadyTrack(track);
            }

            return out;
        }

        QVector<Track> parseAbsoluteReleasePage(const QByteArray& bytes, const QString& releaseUrl, const QString& releaseTitleFallback, int releaseOrder) const
        {
            const QString html = QString::fromUtf8(bytes);
            QVector<Track> tracks;
            const QUrl baseUrl(releaseUrl);
            const QString slug = baseUrl.path().section(QLatin1Char('/'), -1);

            auto absoluteUrl = [&](QString href) {
                href = htmlText(href).trimmed();

                if (href.startsWith(QStringLiteral("//")))
                {
                    return QStringLiteral("https:") + href;
                }

                return baseUrl.resolved(QUrl(href)).toString();
            };

            auto decodedFileName = [](const QString& url) {
                QString name = QUrl(url).fileName(QUrl::FullyDecoded);

                if (name.isEmpty())
                {
                    name = QFileInfo(QUrl(url).path()).fileName();
                }

                return htmlText(name);
            };

            auto displayFromFile = [](QString file) {
                file = QFileInfo(file).completeBaseName().simplified();
                file.remove(QRegularExpression(QStringLiteral("^#?\\s*\\d+\\s*[-._ ]*")));
                return file.simplified();
            };

            auto titleKey = [&](QString value) {
                value = displayFromFile(value).toCaseFolded();
                value.replace(QRegularExpression(QStringLiteral("\\s+")), QStringLiteral(" "));
                return value;
            };

            QString releaseTitle = releaseTitleFallback;
            QRegularExpression h1Re(QStringLiteral("<h1[^>]*>(.*?)</h1>"), QRegularExpression::DotMatchesEverythingOption | QRegularExpression::CaseInsensitiveOption);
            QRegularExpressionMatch h1 = h1Re.match(html);

            if (h1.hasMatch())
            {
                const QString title = htmlText(h1.captured(1));

                if (!title.isEmpty())
                {
                    releaseTitle = title;
                }
            }

            QString artist = QStringLiteral("absolute incomprehension");
            QRegularExpression userRe(QStringLiteral("<a[^>]+href=[\\\"'][^\\\"']*/users?/[^\\\"']+[\\\"'][^>]*>(.*?)</a>"), QRegularExpression::DotMatchesEverythingOption | QRegularExpression::CaseInsensitiveOption);
            QRegularExpressionMatch user = userRe.match(html);

            if (user.hasMatch())
            {
                const QString parsed = htmlText(user.captured(1));

                if (!parsed.isEmpty())
                {
                    artist = parsed;
                }
            }

            QString coverUrl;
            QString firstUploadImage;
            QRegularExpression imageRe(QStringLiteral("<img[^>]+src=[\\\"']([^\\\"']+)[\\\"']"), QRegularExpression::CaseInsensitiveOption);
            auto images = imageRe.globalMatch(html);

            while (images.hasNext())
            {
                const QString url = absoluteUrl(images.next().captured(1));
                const QString file = decodedFileName(url).toLower();

                if (url.contains(QStringLiteral("/uploads/audio/")) && (slug.isEmpty() || url.contains(slug)))
                {
                    if (firstUploadImage.isEmpty())
                    {
                        firstUploadImage = url;
                    }

                    if (file.startsWith(QStringLiteral("cover.")) || file == QStringLiteral("cover"))
                    {
                        coverUrl = url;
                        break;
                    }
                }
            }

            if (coverUrl.isEmpty())
            {
                coverUrl = firstUploadImage;
            }

            QString uploadBase;

            if (!coverUrl.isEmpty() && coverUrl.contains(QStringLiteral("/uploads/audio/")))
            {
                uploadBase = coverUrl.left(coverUrl.lastIndexOf(QLatin1Char('/')) + 1);
            }

            if (uploadBase.isEmpty() && !slug.isEmpty())
            {
                uploadBase = QStringLiteral("https://absolute-incomprehension-bucket-534883914177-eu-north-1-an.s3.eu-north-1.amazonaws.com/uploads/audio/%1/").arg(slug);
            }

            struct TrackLine
            {
                unsigned int number = 0;
                QString fileName;
                QString title;
            };

            QVector<TrackLine> lines;
            QRegularExpression trackRe(QStringLiteral("#\\s*(\\d+)\\s*([^<\\n\\r]+?\\.(?:mp3|mp2|flac|wav|ogg|oga|opus|m4a|mp4|aac|alac))"), QRegularExpression::CaseInsensitiveOption);
            auto trackMatches = trackRe.globalMatch(html);

            while (trackMatches.hasNext())
            {
                const QRegularExpressionMatch match = trackMatches.next();
                TrackLine line;
                line.number = match.captured(1).toUInt();
                const QString visibleName = htmlText(match.captured(2));
                line.fileName = QStringLiteral("%1 %2").arg(line.number, 2, 10, QChar('0')).arg(visibleName);
                line.title = displayFromFile(line.fileName);

                if (!line.fileName.isEmpty())
                {
                    lines << line;
                }
            }

            QVector<QString> urls;
            QRegularExpression sourceRe(QStringLiteral("(?:src|href|data-src)=[\\\"']([^\\\"']+\\.(?:mp3|mp2|flac|wav|ogg|oga|opus|m4a|mp4|aac|alac)(?:\\?[^\\\"']*)?)[\\\"']"), QRegularExpression::CaseInsensitiveOption);
            auto sourceMatches = sourceRe.globalMatch(html);
            QSet<QString> seenUrls;

            while (sourceMatches.hasNext())
            {
                const QString url = absoluteUrl(sourceMatches.next().captured(1));

                if (!seenUrls.contains(url))
                {
                    seenUrls.insert(url);
                    urls << url;
                }
            }

            if (urls.isEmpty() && !uploadBase.isEmpty())
            {
                for (const TrackLine& line : lines)
                {
                    QString unnumbered = htmlText(line.fileName);
                    unnumbered.remove(QRegularExpression(QStringLiteral("^\\d+\\s+")));
                    const QStringList candidates = { line.fileName, unnumbered };

                    for (const QString& candidate : candidates)
                    {
                        if (candidate.trimmed().isEmpty())
                        {
                            continue;
                        }

                        const QString generated = uploadBase + QString::fromLatin1(QUrl::toPercentEncoding(candidate.trimmed(), QByteArray(), QByteArray("/")));

                        if (!seenUrls.contains(generated))
                        {
                            seenUrls.insert(generated);
                            urls << generated;
                        }
                    }
                }
            }

            if (lines.isEmpty())
            {
                for (int i = 0; i < urls.size(); ++i)
                {
                    TrackLine line;
                    line.number = i + 1;
                    line.fileName = decodedFileName(urls.at(i));
                    line.title = displayFromFile(line.fileName);
                    lines << line;
                }
            }

            QHash<QString, Track> bestTracks;
            QHash<QString, int> bestQuality;

            for (int i = 0; i < lines.size(); ++i)
            {
                const TrackLine& line = lines.at(i);
                QString chosen;
                const QString wantedKey = titleKey(line.fileName);

                for (const QString& url : urls)
                {
                    const QString name = decodedFileName(url);
                    const QString nameKey = titleKey(name);

                    if (nameKey == wantedKey || name.contains(line.fileName, Qt::CaseInsensitive) || line.fileName.contains(name, Qt::CaseInsensitive))
                    {
                        if (chosen.isEmpty() || audioQualityScore(url) > audioQualityScore(chosen))
                        {
                            chosen = url;
                        }
                    }
                }

                if (chosen.isEmpty() && i < urls.size())
                {
                    chosen = urls.at(i);
                }

                if (chosen.isEmpty())
                {
                    continue;
                }

                const QString key = QString::number(line.number) + QChar(0x1f) + wantedKey;
                const int score = audioQualityScore(chosen);

                if (bestTracks.contains(key) && bestQuality.value(key) >= score)
                {
                    continue;
                }

                Track track;
                track.id = tracks.size();
                track.remoteSite = true;
                track.path = chosen;
                track.durationMs = QSettings().value(durationCacheKey(track.path), 0).toLongLong();
                track.coverPath = coverUrl;
                track.album = releaseTitle;
                track.albumArtist = artist;
                track.artists = { artist };
                track.trackNo = line.number;
                track.title = line.title.isEmpty() ? displayFromFile(chosen) : line.title;
                track.metadataComplete = true;
                track.releaseOrder = releaseOrder;
                track.releaseDate = QStringLiteral("absolute-%1").arg(releaseOrder, 6, 10, QChar('0'));
                track.metadata << QStringLiteral("source: absolute incomprehension");
                track.metadata << QStringLiteral("release page: %1").arg(releaseUrl);
                track.metadata << QStringLiteral("audio: %1").arg(track.path);

                for (const QString& url : urls)
                {
                    if (url != track.path && titleKey(decodedFileName(url)) == wantedKey)
                    {
                        track.metadata << QStringLiteral("audio alternate: %1").arg(url);
                    }
                }

                bestTracks.insert(key, track);
                bestQuality.insert(key, score);
            }

            tracks = bestTracks.values();
            std::sort(tracks.begin(), tracks.end(), [](const Track& a, const Track& b) {
                if (a.trackNo != b.trackNo)
                {
                    return a.trackNo < b.trackNo;
                }

                return QString::localeAwareCompare(a.title, b.title) < 0;
            });

            for (int i = 0; i < tracks.size(); ++i)
            {
                tracks[i].id = i;
            }

            return tracks;
        }

        void checkForUpdates(bool manual)
        {
            if (!settings.checkForUpdates && !manual)
            {
                return;
            }

            if (manual)
            {
                write(QStringLiteral("checking updates ..."));
                flushOutput();
            }

            QNetworkRequest request{QUrl(QStringLiteral("https://api.github.com/repos/rshcgh/r-audio-player/releases/latest"))};
            request.setRawHeader("User-Agent", "r-audio-player-low-end");
            QNetworkReply* reply = network.get(request);
            QObject::connect(reply, &QNetworkReply::finished, this, [this, reply, manual] {
                reply->deleteLater();

                if (reply->error() != QNetworkReply::NoError)
                {
                    if (manual)
                    {
                        write(QStringLiteral("update check failed: %1").arg(reply->errorString()));
                    }

                    return;
                }

                const QJsonDocument doc = QJsonDocument::fromJson(reply->readAll());
                const QJsonObject root = doc.object();
                const QString tag = root.value(QStringLiteral("tag_name")).toString();
                const QString notes = root.value(QStringLiteral("body")).toString().trimmed();
                const QString local = appVersionText();

                if (!remoteVersionIsNewer(tag, local))
                {
                    if (manual)
                    {
                        write(QStringLiteral("newest version already installed: %1").arg(local));
                    }

                    return;
                }

                if (!manual && normalizedUpdateTag(QSettings().value(QStringLiteral("downloads/ignoredUpdateTag")).toString()) == normalizedUpdateTag(tag))
                {
                    return;
                }

                QString baseName;
                QString baseUrl;
                QString mlName;
                QString mlUrl;
                const QJsonArray assets = root.value(QStringLiteral("assets")).toArray();

                for (const QJsonValue& value : assets)
                {
                    const QJsonObject asset = value.toObject();
                    const QString name = asset.value(QStringLiteral("name")).toString();
                    const QString url = asset.value(QStringLiteral("browser_download_url")).toString();

                    if (url.isEmpty())
                    {
                        continue;
                    }

                    if (name.compare(platformUpdateAssetName(false), Qt::CaseInsensitive) == 0)
                    {
                        baseName = name;
                        baseUrl = url;
                    }
                    else if (name.compare(platformUpdateAssetName(true), Qt::CaseInsensitive) == 0)
                    {
                        mlName = name;
                        mlUrl = url;
                    }
                }

                pendingUpdateTag = tag;
                pendingUpdateBaseAssetName = baseName;
                pendingUpdateBaseAssetUrl = baseUrl;
                pendingUpdateMlAssetName = mlName;
                pendingUpdateMlAssetUrl = mlUrl;
                pendingUpdateAssetName = !baseUrl.isEmpty() ? baseName : mlName;
                pendingUpdateAssetUrl = !baseUrl.isEmpty() ? baseUrl : mlUrl;
                pendingUpdateNotes = notes;
                pendingUpdateNotes.replace(QChar(0x2014), QLatin1Char('-'));
                QStringList options;
                if (!pendingUpdateBaseAssetUrl.isEmpty()) options << QStringLiteral("base");
                if (!pendingUpdateMlAssetUrl.isEmpty()) options << QStringLiteral("base + ml");
                write(QStringLiteral("version %1 is available; install with update install%2 or skip with update no").arg(tag, options.isEmpty() ? QString() : QStringLiteral(" (") + options.join(QStringLiteral(", ")) + QStringLiteral(")")));
                if (!pendingUpdateNotes.isEmpty())
                {
                    write(QStringLiteral("release notes:"));
                    write(pendingUpdateNotes);
                }

                if (pendingUpdateBaseAssetUrl.isEmpty() && pendingUpdateMlAssetUrl.isEmpty())
                {
                    write(QStringLiteral("no release zip was found"));
                }
            });
        }

        void installPendingUpdate()
        {
            if (pendingUpdateAssetUrl.isEmpty())
            {
                write(QStringLiteral("no pending release zip; run update check"));
                return;
            }

            write(QStringLiteral("downloading update ..."));
            flushOutput();
            updateDownloadLastPercent = -1;
            const QString updateDir = PortablePaths::updatesDir();
            QDir().mkpath(updateDir);
            const QString safeName = pendingUpdateAssetName.isEmpty() ? QStringLiteral("r_audio_player_update.zip") : QFileInfo(pendingUpdateAssetName).fileName();
            const QString zipPath = QDir(updateDir).filePath(safeName);
            QFile::remove(zipPath);
            QNetworkRequest request{QUrl(pendingUpdateAssetUrl)};
            request.setRawHeader("User-Agent", "r-audio-player-low-end");
            auto output = std::make_shared<QSaveFile>(zipPath);

            if (!output->open(QIODevice::WriteOnly))
            {
                write(QStringLiteral("could not save update zip"));
                return;
            }

            auto writeFailed = std::make_shared<bool>(false);
            QNetworkReply* reply = network.get(request);
            QObject::connect(reply, &QIODevice::readyRead, this, [reply, output, writeFailed] {
                const QByteArray chunk = reply->readAll();

                if (!chunk.isEmpty() && output->write(chunk) != chunk.size())
                {
                    *writeFailed = true;
                }
            });
            QObject::connect(reply, &QNetworkReply::downloadProgress, this, [this](qint64 received, qint64 total) {
                if (total <= 0)
                {
                    return;
                }

                const int percent = int((received * 100) / total);

                if (percent >= updateDownloadLastPercent + 10 || percent == 100)
                {
                    updateDownloadLastPercent = percent;
                    write(QStringLiteral("download: %1%").arg(percent));
                    flushOutput();
                }
            });
            QObject::connect(reply, &QNetworkReply::finished, this, [this, reply, output, writeFailed, zipPath, updateDir] {
                const QByteArray tail = reply->readAll();

                if (!tail.isEmpty() && output->write(tail) != tail.size())
                {
                    *writeFailed = true;
                }

                const bool downloaded = reply->error() == QNetworkReply::NoError && !*writeFailed && output->commit();

                if (!downloaded)
                {
                    output->cancelWriting();
                }

                reply->deleteLater();

                if (!downloaded)
                {
                    const QString reason = reply->error() == QNetworkReply::NoError ? QStringLiteral("could not save update zip") : reply->errorString();
                    write(QStringLiteral("update download failed: %1").arg(reason));
                    return;
                }

                const QString targetDir = QCoreApplication::applicationDirPath();
                const QString exePath = QCoreApplication::applicationFilePath();
                const QString extractDir = QDir(updateDir).filePath(QStringLiteral("extracted"));
#if defined(Q_OS_WIN)
                const QString scriptPath = QDir(updateDir).filePath(QStringLiteral("apply-update.ps1"));
#else
                const QString scriptPath = QDir(updateDir).filePath(QStringLiteral("apply-update.sh"));
#endif
                QFile script(scriptPath);

                if (!script.open(QIODevice::WriteOnly | QIODevice::Text))
                {
                    write(QStringLiteral("could not write update script"));
                    return;
                }

                QTextStream out(&script);
#if defined(Q_OS_WIN)
                out << QStringLiteral("$pidToWait = %1\n").arg(QCoreApplication::applicationPid());
                out << QStringLiteral("$zip = '%1'\n").arg(escapedPowerShellSingleQuoted(QDir::toNativeSeparators(zipPath)));
                out << QStringLiteral("$target = '%1'\n").arg(escapedPowerShellSingleQuoted(QDir::toNativeSeparators(targetDir)));
                out << QStringLiteral("$exe = '%1'\n").arg(escapedPowerShellSingleQuoted(QDir::toNativeSeparators(exePath)));
                out << QStringLiteral("$extract = '%1'\n").arg(escapedPowerShellSingleQuoted(QDir::toNativeSeparators(extractDir)));
                out << QStringLiteral("while (Get-Process -Id $pidToWait -ErrorAction SilentlyContinue) { Start-Sleep -Milliseconds 250 }\n");
                out << QStringLiteral("if (Test-Path -LiteralPath $extract) { Remove-Item -LiteralPath $extract -Recurse -Force }\n");
                out << QStringLiteral("New-Item -ItemType Directory -Path $extract -Force | Out-Null\n");
                out << QStringLiteral("Expand-Archive -LiteralPath $zip -DestinationPath $extract -Force\n");
                out << QStringLiteral("$children = Get-ChildItem -LiteralPath $extract -Force\n");
                out << QStringLiteral("$dirs = @($children | Where-Object { $_.PSIsContainer })\n");
                out << QStringLiteral("if ($children.Count -eq 1 -and $dirs.Count -eq 1) { $source = $dirs[0].FullName } else { $source = $extract }\n");
                out << QStringLiteral("Get-ChildItem -LiteralPath $source -Force | Where-Object { $_.Name -ne '.github' -and $_.Name -ne '.vscode' } | ForEach-Object { Copy-Item -LiteralPath $_.FullName -Destination $target -Recurse -Force }\n");
                out << QStringLiteral("Start-Process -FilePath $exe\n");
#else
                out << QStringLiteral("pid_to_wait=%1\n").arg(QCoreApplication::applicationPid());
                out << QStringLiteral("zip=%1\n").arg(escapedShellSingleQuoted(zipPath));
                out << QStringLiteral("target=%1\n").arg(escapedShellSingleQuoted(targetDir));
                out << QStringLiteral("exe=%1\n").arg(escapedShellSingleQuoted(exePath));
                out << QStringLiteral("extract=%1\n").arg(escapedShellSingleQuoted(extractDir));
                out << QStringLiteral("while kill -0 \"$pid_to_wait\" 2>/dev/null; do sleep 0.25; done\n");
                out << QStringLiteral("rm -rf \"$extract\"\n");
                out << QStringLiteral("mkdir -p \"$extract\"\n");
                out << QStringLiteral("if command -v unzip >/dev/null 2>&1; then unzip -oq \"$zip\" -d \"$extract\"; else open \"$zip\" 2>/dev/null || xdg-open \"$zip\" 2>/dev/null || true; exit 0; fi\n");
                out << QStringLiteral("set -- \"$extract\"/*\n");
                out << QStringLiteral("if [ \"$#\" -eq 1 ] && [ -d \"$1\" ]; then source=\"$1\"; else source=\"$extract\"; fi\n");
                out << QStringLiteral("find \"$source\" -mindepth 1 -maxdepth 1 ! -name '.github' ! -name '.vscode' -exec cp -Rf {} \"$target\" \\;\n");
                out << QStringLiteral("chmod +x \"$exe\" 2>/dev/null || true\n");
                out << QStringLiteral("\"$exe\" >/dev/null 2>&1 &\n");
#endif
                script.close();
#if !defined(Q_OS_WIN)
                QFile::setPermissions(scriptPath, QFile::permissions(scriptPath) | QFileDevice::ExeOwner | QFileDevice::ExeGroup | QFileDevice::ExeOther);
#endif
                write(QStringLiteral("installing update ..."));
#if defined(Q_OS_WIN)
                QProcess::startDetached(QStringLiteral("powershell.exe"), QStringList{ QStringLiteral("-NoProfile"), QStringLiteral("-ExecutionPolicy"), QStringLiteral("Bypass"), QStringLiteral("-File"), QDir::toNativeSeparators(scriptPath) });
#else
                QProcess::startDetached(QStringLiteral("/bin/sh"), QStringList{ scriptPath });
#endif
                QCoreApplication::quit();
            });
        }


        void releaseNotesCommand()
        {
            write(QStringLiteral("fetching release notes ..."));
            flushOutput();
            QNetworkRequest request{QUrl(QStringLiteral("https://api.github.com/repos/rshcgh/r-audio-player/releases?per_page=100"))};
            request.setRawHeader("User-Agent", "r-audio-player-low-end");
            QNetworkReply* reply = network.get(request);
            QObject::connect(reply, &QNetworkReply::finished, this, [this, reply] {
                reply->deleteLater();

                if (reply->error() != QNetworkReply::NoError)
                {
                    write(QStringLiteral("release notes fetch failed: %1").arg(reply->errorString()));
                    return;
                }

                const QJsonDocument document = QJsonDocument::fromJson(reply->readAll());
                const QVector<ReleaseNoteItem> items = parseReleaseNotes(document.array());
                const QString text = releaseNotesPlainText(items);
                write(text.isEmpty() ? QStringLiteral("no release notes found") : text);
            });
        }

        void updateCommand(QStringList parts)
        {
            if (parts.isEmpty())
            {
                write(QStringLiteral("local version: %1").arg(appVersionText()));
                write(QStringLiteral("check updates: %1").arg(boolText(settings.checkForUpdates)));

                if (!pendingUpdateTag.isEmpty())
                {
                    write(QStringLiteral("pending update: %1").arg(pendingUpdateTag));
                }

                write(QStringLiteral("update check|install [base|ml]|no|on|off"));
                return;
            }

            const QString action = parts.takeFirst().toLower();

            if (commandMatches(action, "check|fetch|scan|refresh"))
            {
                checkForUpdates(true);
            }
            else if (commandMatches(action, "install|yes|y|apply"))
            {
                const QString variant = parts.isEmpty() ? QString() : parts.first().toLower();
                if (variant == QStringLiteral("ml") || variant == QStringLiteral("full") || variant == QStringLiteral("base+ml") || variant == QStringLiteral("base-ml"))
                {
                    pendingUpdateAssetName = pendingUpdateMlAssetName;
                    pendingUpdateAssetUrl = pendingUpdateMlAssetUrl;
                }
                else if (variant == QStringLiteral("base"))
                {
                    pendingUpdateAssetName = pendingUpdateBaseAssetName;
                    pendingUpdateAssetUrl = pendingUpdateBaseAssetUrl;
                }
                else if (pendingUpdateAssetUrl.isEmpty())
                {
                    pendingUpdateAssetName = !pendingUpdateBaseAssetUrl.isEmpty() ? pendingUpdateBaseAssetName : pendingUpdateMlAssetName;
                    pendingUpdateAssetUrl = !pendingUpdateBaseAssetUrl.isEmpty() ? pendingUpdateBaseAssetUrl : pendingUpdateMlAssetUrl;
                }
                installPendingUpdate();
            }
            else if (commandMatches(action, "no|skip"))
            {
                if (!pendingUpdateTag.isEmpty())
                {
                    QSettings().setValue(QStringLiteral("downloads/ignoredUpdateTag"), pendingUpdateTag);
                    write(QStringLiteral("skipping %1").arg(pendingUpdateTag));
                }

                pendingUpdateTag.clear();
                pendingUpdateAssetUrl.clear();
                pendingUpdateAssetName.clear();
                pendingUpdateNotes.clear();
            }
            else
            {
                bool value = false;

                if (!parseBoolValue(action, &value))
                {
                    write(QStringLiteral("update check|install [base|ml]|no|on|off"));
                    return;
                }

                settings.checkForUpdates = value;
                saveSettings();
                write(QStringLiteral("check updates: %1").arg(boolText(settings.checkForUpdates)));
            }
        }

        void fetchAbsoluteAudio()
        {
            const int token = ++absoluteFetchGeneration;
            write(QStringLiteral("fetching absolute incomprehension ..."));
            flushOutput();
            library.setRemoteTracks({});
            QNetworkRequest request{QUrl(QStringLiteral("https://absoluteincomprehension.com/audio"))};
            request.setRawHeader("User-Agent", "r audio player low-end");
            QNetworkReply* indexReply = network.get(request);
            QObject::connect(indexReply, &QNetworkReply::finished, this, [this, indexReply, token] {
                const QByteArray bytes = indexReply->readAll();
                indexReply->deleteLater();

                if (token != absoluteFetchGeneration)
                {
                    return;
                }

                if (bytes.isEmpty())
                {
                    write(QStringLiteral("absolute fetch failed"));
                    return;
                }

                const QString html = QString::fromUtf8(bytes);
                QRegularExpression releaseRe(QStringLiteral("<a[^>]+href=[\\\"']([^\\\"']*/audio/[^\\\"']*)[\\\"'][^>]*>(.*?)</a>"), QRegularExpression::DotMatchesEverythingOption | QRegularExpression::CaseInsensitiveOption);
                auto makeAbsolute = [](QString href) {
                    href = htmlText(href).trimmed();

                    if (href.startsWith(QStringLiteral("//")))
                    {
                        return QStringLiteral("https:") + href;
                    }

                    if (href.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive) || href.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive))
                    {
                        return href;
                    }

                    if (!href.startsWith(QLatin1Char('/')))
                    {
                        href.prepend(QLatin1Char('/'));
                    }

                    return QStringLiteral("https://absoluteincomprehension.com") + href;
                };

                QVector<QPair<QString, QString>> releases;
                QSet<QString> seen;
                auto matches = releaseRe.globalMatch(html);

                while (matches.hasNext())
                {
                    const QRegularExpressionMatch match = matches.next();
                    const QString title = htmlText(match.captured(2));
                    const QString url = makeAbsolute(match.captured(1).trimmed());
                    const QString path = QUrl(url).path();

                    if (title.isEmpty() || title == QStringLiteral("*") || title.compare(QStringLiteral("audio"), Qt::CaseInsensitive) == 0 || path == QStringLiteral("/audio"))
                    {
                        continue;
                    }

                    if (!seen.contains(url))
                    {
                        seen.insert(url);
                        releases << qMakePair(url, title);
                    }
                }

                if (releases.isEmpty())
                {
                    write(QStringLiteral("absolute fetch found no releases"));
                    return;
                }

                auto remaining = std::make_shared<int>(releases.size());
                auto collected = std::make_shared<QVector<Track>>();

                for (int i = 0; i < releases.size(); ++i)
                {
                    const QString releaseUrl = releases.at(i).first;
                    const QString releaseTitle = releases.at(i).second;
                    QNetworkRequest pageRequest{QUrl(releaseUrl)};
                    pageRequest.setRawHeader("User-Agent", "r audio player low-end");
                    QNetworkReply* reply = network.get(pageRequest);
                    QObject::connect(reply, &QNetworkReply::finished, this, [this, reply, releaseUrl, releaseTitle, i, token, remaining, collected] {
                        const QByteArray page = reply->readAll();
                        reply->deleteLater();

                        if (token == absoluteFetchGeneration && !page.isEmpty())
                        {
                            const QVector<Track> pageTracks = parseAbsoluteReleasePage(page, releaseUrl, releaseTitle, i + 1);

                            for (const Track& track : pageTracks)
                            {
                                collected->append(track);
                            }
                        }

                        --(*remaining);

                        if (*remaining == 0 && token == absoluteFetchGeneration)
                        {
                            library.setRemoteTracks(*collected);
                            write(QStringLiteral("absolute ready: %1 tracks").arg(collected->size()));
                            write(QStringLiteral("try: absolute albums, absolute play 1, absolute download 1"));
                        }
                    });
                }
            });
        }

        QVector<int> remoteAlbumIndexes(const QString& filter = QString()) const
        {
            QVector<int> indexes;
            const QString needle = filter.trimmed().toLower();

            for (int i = 0; i < library.albums().size(); ++i)
            {
                const Album& album = library.albums().at(i);

                if (!album.remoteSite)
                {
                    continue;
                }

                const QString line = QStringLiteral("%1 - %2").arg(album.title, album.displayArtist()).toLower();

                if (needle.isEmpty() || line.contains(needle))
                {
                    indexes << i;
                }
            }

            return indexes;
        }

        int parseRemoteAlbumIndex(const QStringList& parts, int pos, bool* ok) const
        {
            if (pos < 0 || pos >= parts.size())
            {
                if (ok) *ok = false;
                return -1;
            }

            const QVector<int> remotes = remoteAlbumIndexes();
            bool numericOk = false;
            const int visibleIndex = parseOneBased(parts.at(pos), &numericOk);

            if (numericOk && visibleIndex >= 0 && visibleIndex < remotes.size())
            {
                if (ok) *ok = true;
                return remotes.at(visibleIndex);
            }

            const int albumIndex = parseOneBased(parts.at(pos), &numericOk);

            if (numericOk && albumAt(albumIndex) && albumAt(albumIndex)->remoteSite)
            {
                if (ok) *ok = true;
                return albumIndex;
            }

            if (ok) *ok = false;
            return -1;
        }

        void listAbsoluteAlbums(const QString& filter = QString()) const
        {
            const QVector<int> indexes = remoteAlbumIndexes(filter);

            if (indexes.isEmpty())
            {
                write(QStringLiteral("no absolute albums loaded; use absolute fetch"));
                return;
            }

            for (int i = 0; i < indexes.size(); ++i)
            {
                const Album& album = library.albums().at(indexes.at(i));
                write(QStringLiteral("%1. %2 - %3 (%4) [%5]").arg(i + 1).arg(album.title, album.displayArtist()).arg(album.trackIds.size()).arg(remoteAlbumDownloaded(album) ? QStringLiteral("downloaded") : QStringLiteral("remote")));
            }
        }

        void absoluteTracksCommand(const QStringList& parts) const
        {
            bool ok = false;
            const int albumIndex = parseRemoteAlbumIndex(parts, 0, &ok);

            if (!ok)
            {
                write(QStringLiteral("usage: absolute tracks album_number [filter]"));
                return;
            }

            const Album& album = *albumAt(albumIndex);
            const QString needle = parts.mid(1).join(QLatin1Char(' ')).trimmed().toLower();
            write(QStringLiteral("%1 - %2").arg(album.title, album.displayArtist()));

            for (int i = 0; i < album.trackIds.size(); ++i)
            {
                const Track* track = trackAt(album, i);

                if (!track)
                {
                    continue;
                }

                const QString line = QStringLiteral("%1. %2 - %3 [%4] [%5]").arg(i + 1).arg(track->title, track->displayArtist(), formatDuration(displayDurationMs(*track)), remoteTrackDownloaded(*track) ? QStringLiteral("downloaded") : QStringLiteral("remote"));

                if (needle.isEmpty() || line.toLower().contains(needle))
                {
                    write(line);
                }
            }
        }

        void downloadAbsoluteTrackId(int id)
        {
            const Track* track = library.trackById(id);

            if (!track || !track->remoteSite || track->path.isEmpty())
            {
                return;
            }

            const QString target = cachedAudioPathForUrl(track->path);

            if (QFileInfo::exists(target) || pendingAbsoluteDownloads.contains(track->path))
            {
                return;
            }

            pendingAbsoluteDownloads.insert(track->path);
            write(QStringLiteral("downloading: %1").arg(track->title));
            QNetworkRequest request{QUrl(track->path)};
            request.setRawHeader("User-Agent", "r audio player low-end");
            auto output = std::make_shared<QSaveFile>(target);

            if (!output->open(QIODevice::WriteOnly))
            {
                pendingAbsoluteDownloads.remove(track->path);
                write(QStringLiteral("download save failed: %1").arg(target));
                return;
            }

            auto writeFailed = std::make_shared<bool>(false);
            QNetworkReply* reply = network.get(request);
            QObject::connect(reply, &QIODevice::readyRead, this, [reply, output, writeFailed] {
                const QByteArray chunk = reply->readAll();

                if (!chunk.isEmpty() && output->write(chunk) != chunk.size())
                {
                    *writeFailed = true;
                }
            });
            QObject::connect(reply, &QNetworkReply::finished, this, [this, reply, output, writeFailed, url = track->path, target] {
                pendingAbsoluteDownloads.remove(url);
                const QByteArray tail = reply->readAll();

                if (!tail.isEmpty() && output->write(tail) != tail.size())
                {
                    *writeFailed = true;
                }

                const bool downloaded = reply->error() == QNetworkReply::NoError && !*writeFailed && output->commit();

                if (!downloaded)
                {
                    output->cancelWriting();
                }

                reply->deleteLater();

                if (!downloaded)
                {
                    write(QStringLiteral("download failed: %1").arg(url));
                    return;
                }
                write(QStringLiteral("downloaded: %1").arg(QFileInfo(target).fileName()));
            });
        }

        void removeAbsoluteTrackId(int id)
        {
            const Track* track = library.trackById(id);

            if (!track || !track->remoteSite)
            {
                return;
            }

            bool removed = false;
            const QString main = cachedAudioPathForUrl(track->path);

            if (QFileInfo::exists(main))
            {
                removed = QFile::remove(main) || removed;
            }

            for (const QString& line : track->metadata)
            {
                if (line.startsWith(QStringLiteral("audio alternate: ")))
                {
                    const QString alt = cachedAudioPathForUrl(line.mid(QStringLiteral("audio alternate: ").size()).trimmed());

                    if (QFileInfo::exists(alt))
                    {
                        removed = QFile::remove(alt) || removed;
                    }
                }
            }

            write(removed ? QStringLiteral("removed: %1").arg(track->title) : QStringLiteral("not downloaded: %1").arg(track->title));
        }

        void absoluteSelectionCommand(const QStringList& parts, const QString& usage, const std::function<void(const QVector<Track>&)>& action)
        {
            bool ok = false;
            const int albumIndex = parseRemoteAlbumIndex(parts, 0, &ok);

            if (!ok)
            {
                write(usage);
                return;
            }

            const Album& album = *albumAt(albumIndex);
            bool tracksOk = false;
            const QVector<int> indexes = parseTrackSelection(parts, 1, album.trackIds.size(), &tracksOk);

            if (!tracksOk)
            {
                write(QStringLiteral("track selection not found; use numbers, ranges, comma lists, or all"));
                return;
            }

            action(collectTracks(album, indexes));
        }

        void absoluteCommand(QStringList parts)
        {
            if (parts.isEmpty())
            {
                write(QStringLiteral("absolute: fetch, albums, tracks, play, queue, download, remove, downloaded"));
                write(QStringLiteral("album numbers in absolute commands use the absolute albums list"));
                return;
            }

            const QString action = parts.takeFirst().toLower();

            if (commandMatches(action, "fetch|scan|refresh"))
            {
                fetchAbsoluteAudio();
            }
            else if (commandMatches(action, "albums|album|a|ls"))
            {
                listAbsoluteAlbums(parts.join(QLatin1Char(' ')));
            }
            else if (commandMatches(action, "tracks|track|t"))
            {
                absoluteTracksCommand(parts);
            }
            else if (commandMatches(action, "play|p"))
            {
                absoluteSelectionCommand(parts, QStringLiteral("usage: absolute play album_number [track_numbers|all]"), [this](const QVector<Track>& tracks) { playTracks(tracks); });
            }
            else if (commandMatches(action, "queue|q"))
            {
                absoluteSelectionCommand(parts, QStringLiteral("usage: absolute queue album_number [track_numbers|all]"), [this](const QVector<Track>& tracks) { enqueueTracks(tracks); });
            }
            else if (commandMatches(action, "download|dl|d"))
            {
                absoluteSelectionCommand(parts, QStringLiteral("usage: absolute download album_number [track_numbers|all]"), [this](const QVector<Track>& tracks) {
                    for (const Track& track : tracks)
                    {
                        downloadAbsoluteTrackId(track.id);
                    }
                });
            }
            else if (commandMatches(action, "remove|rm|delete"))
            {
                absoluteSelectionCommand(parts, QStringLiteral("usage: absolute remove album_number [track_numbers|all]"), [this](const QVector<Track>& tracks) {
                    for (const Track& track : tracks)
                    {
                        removeAbsoluteTrackId(track.id);
                    }
                });
            }
            else if (commandMatches(action, "downloaded|local"))
            {
                int count = 0;

                for (const Track& track : library.tracks())
                {
                    if (track.remoteSite && remoteTrackDownloaded(track))
                    {
                        write(QStringLiteral("%1 - %2").arg(track.title, track.displayArtist()));
                        ++count;
                    }
                }

                if (!count)
                {
                    write(QStringLiteral("no absolute downloads found"));
                }
            }
            else
            {
                write(QStringLiteral("usage: absolute fetch|albums|tracks|play|queue|download|remove|downloaded"));
            }
        }

        QVector<Track> probeCdAudio(const QString& requestedDrive = QString()) const
        {
            RapCdRipRequest request{};
            request.backend = RAP_CD_BACKEND_RCD;
            QByteArray driveBytes = QFile::encodeName(requestedDrive.trimmed());
            request.drive = driveBytes.isEmpty() ? nullptr : driveBytes.constData();
            RapCdDiscInfo disc{};
            QVector<Track> result;

            if (!rap_cd_probe_disc(&request, &disc))
            {
#ifdef Q_OS_MACOS
                QDir volumes(QStringLiteral("/Volumes"));
                const QFileInfoList roots = volumes.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);

                for (const QFileInfo& root : roots)
                {
                    QStringList files;
                    QDirIterator it(root.absoluteFilePath(), QStringList{ QStringLiteral("*.aif"), QStringLiteral("*.aiff"), QStringLiteral("*.cdda") }, QDir::Files, QDirIterator::NoIteratorFlags);

                    while (it.hasNext())
                    {
                        files << it.next();
                    }

                    files.sort(Qt::CaseInsensitive);

                    if (files.isEmpty())
                    {
                        continue;
                    }

                    const QString albumTitle = root.fileName().isEmpty() ? QStringLiteral("audio cd") : root.fileName();
                    const int numberWidth = qMax(2, QString::number(files.size()).size());

                    for (int i = 0; i < files.size(); ++i)
                    {
                        const QFileInfo info(files.at(i));
                        Track track;
                        track.discNo = 1;
                        track.trackNo = unsigned(i + 1);
                        track.album = albumTitle;
                        track.albumArtist = QStringLiteral("unknown artist");
                        track.title = info.completeBaseName().simplified();
                        track.title.remove(QRegularExpression(QStringLiteral("^\\s*\\d+\\s*[-._ ]*")));
                        if (track.title.isEmpty())
                        {
                            track.title = QStringLiteral("track %1").arg(i + 1, numberWidth, 10, QChar('0'));
                        }
                        track.artists = { QStringLiteral("unknown artist") };
                        track.path = info.absoluteFilePath();
                        track.metadataComplete = true;
                        track.releaseDate = QStringLiteral("cd") + root.fileName();
                        track.cdTrack = true;
                        track.metadata << QStringLiteral("source: cd");
                        track.metadata << QStringLiteral("cd.file: true");
                        track.metadata << QStringLiteral("cd.drive: %1").arg(root.absoluteFilePath());
                        track.metadata << QStringLiteral("cd.track: %1").arg(i + 1);
                        result << track;
                    }
                }
#endif
                return result;
            }

            const QString drive = QFile::decodeName(disc.drive);
            const QString albumTitle = QString::fromUtf8(disc.album_title[0] ? disc.album_title : "audio cd");
            const QString albumArtist = QString::fromUtf8(disc.album_artist[0] ? disc.album_artist : "unknown artist");
            const QString discId = QString::fromUtf8(disc.disc_id);

            for (int i = 0; i < disc.track_count; ++i)
            {
                const RapCdTrackInfo& source = disc.tracks[i];
                QUrl url;
                url.setScheme(QStringLiteral("rapcd"));
                url.setHost(QStringLiteral("track"));
                QUrlQuery query;
                query.addQueryItem(QStringLiteral("track"), QString::number(source.number));
                if (!drive.isEmpty())
                {
                    query.addQueryItem(QStringLiteral("drive"), drive);
                }
                if (!discId.isEmpty())
                {
                    query.addQueryItem(QStringLiteral("disc"), discId);
                }
                url.setQuery(query);

                Track track;
                track.discNo = 1;
                track.trackNo = unsigned(source.number);
                track.durationMs = qint64(source.frames) * 588 * 1000 / 44100;
                track.album = albumTitle;
                track.albumArtist = albumArtist;
                track.title = QString::fromUtf8(source.title[0] ? source.title : "track").simplified();
                if (track.title.isEmpty())
                {
                    track.title = QStringLiteral("track %1").arg(source.number, 2, 10, QChar('0'));
                }
                const QString artist = QString::fromUtf8(source.artist[0] ? source.artist : disc.album_artist).simplified();
                track.artists = { artist.isEmpty() ? albumArtist : artist };
                track.path = url.toString();
                track.metadataComplete = true;
                track.releaseDate = QStringLiteral("cd") + discId;
                track.cdTrack = true;
                track.metadata << QStringLiteral("source: cd");
                track.metadata << QStringLiteral("cd.drive: %1").arg(drive.isEmpty() ? QStringLiteral("auto") : drive);
                track.metadata << QStringLiteral("cd.disc id: %1").arg(discId);
                track.metadata << QStringLiteral("cd.track: %1").arg(source.number);
                track.metadata << QStringLiteral("cd.start lba: %1").arg(source.start_lba);
                track.metadata << QStringLiteral("cd.end lba: %1").arg(source.end_lba);
                track.metadata << QStringLiteral("audio.sample rate: 44100 hz");
                track.metadata << QStringLiteral("audio.channels: 2");
                result << track;
            }

            return result;
        }

        void fetchCdAudio(const QString& drive = QString())
        {
            write(QStringLiteral("scanning cd ..."));
            flushOutput();
            const QVector<Track> tracks = probeCdAudio(drive);
            library.setCdTracks(tracks);

            if (tracks.isEmpty())
            {
                write(QStringLiteral("no playable cd tracks found"));
                return;
            }

            write(QStringLiteral("cd ready: %1 tracks").arg(tracks.size()));
            write(QStringLiteral("try: cd albums, cd tracks 1, cd play 1"));
        }

        QVector<int> cdAlbumIndexes(const QString& filter = QString()) const
        {
            QVector<int> result;
            const QString needle = filter.trimmed().toLower();

            for (int i = 0; i < library.albums().size(); ++i)
            {
                const Album& album = library.albums().at(i);

                if (!album.cdTrack)
                {
                    continue;
                }

                const QString line = QStringLiteral("%1 - %2").arg(album.title, album.displayArtist()).toLower();

                if (needle.isEmpty() || line.contains(needle))
                {
                    result << i;
                }
            }

            return result;
        }

        int parseCdAlbumIndex(const QStringList& parts, int pos, bool* ok) const
        {
            const QVector<int> albums = cdAlbumIndexes();

            if (pos < 0 || pos >= parts.size())
            {
                if (ok) *ok = false;
                return -1;
            }

            bool numericOk = false;
            const int visibleIndex = parseOneBased(parts.at(pos), &numericOk);

            if (numericOk && visibleIndex >= 0 && visibleIndex < albums.size())
            {
                if (ok) *ok = true;
                return albums.at(visibleIndex);
            }

            const int albumIndex = parseOneBased(parts.at(pos), &numericOk);

            if (numericOk && albumAt(albumIndex) && albumAt(albumIndex)->cdTrack)
            {
                if (ok) *ok = true;
                return albumIndex;
            }

            if (ok) *ok = false;
            return -1;
        }

        void listCdAlbums(const QString& filter = QString()) const
        {
            const QVector<int> indexes = cdAlbumIndexes(filter);

            if (indexes.isEmpty())
            {
                write(QStringLiteral("no cd albums loaded; use cd scan"));
                return;
            }

            for (int i = 0; i < indexes.size(); ++i)
            {
                const Album& album = library.albums().at(indexes.at(i));
                write(QStringLiteral("%1. %2 - %3 (%4)").arg(i + 1).arg(album.title, album.displayArtist()).arg(album.trackIds.size()));
            }
        }

        void cdTracksCommand(const QStringList& parts) const
        {
            bool ok = false;
            const int albumIndex = parseCdAlbumIndex(parts, 0, &ok);

            if (!ok)
            {
                write(QStringLiteral("usage: cd tracks album_number [filter]"));
                return;
            }

            const Album& album = *albumAt(albumIndex);
            const QString needle = parts.mid(1).join(QLatin1Char(' ')).trimmed().toLower();
            write(QStringLiteral("%1 - %2").arg(album.title, album.displayArtist()));

            for (int i = 0; i < album.trackIds.size(); ++i)
            {
                const Track* track = trackAt(album, i);

                if (!track)
                {
                    continue;
                }

                const QString line = trackLine(*track, i);

                if (needle.isEmpty() || line.toLower().contains(needle))
                {
                    write(line);
                }
            }
        }

        void cdSelectionCommand(const QStringList& parts, const QString& usage, const std::function<void(const QVector<Track>&)>& action)
        {
            bool ok = false;
            const int albumIndex = parseCdAlbumIndex(parts, 0, &ok);

            if (!ok)
            {
                write(usage);
                return;
            }

            const Album& album = *albumAt(albumIndex);
            bool tracksOk = false;
            const QVector<int> indexes = parseTrackSelection(parts, 1, album.trackIds.size(), &tracksOk);

            if (!tracksOk)
            {
                write(QStringLiteral("track selection not found; use numbers, ranges, comma lists, or all"));
                return;
            }

            action(collectTracks(album, indexes));
        }

        void lookupCd()
        {
            RapCdRipRequest request{};
            request.backend = RAP_CD_BACKEND_RCD;
            RapCdDiscInfo disc{};

            if (!rap_cd_probe_disc(&request, &disc))
            {
                write(QStringLiteral("no cd information available"));
                return;
            }

            write(QStringLiteral("drive: %1").arg(QString::fromUtf8(disc.drive)));
            write(QStringLiteral("album: %1").arg(QString::fromUtf8(disc.album_title)));
            write(QStringLiteral("artist: %1").arg(QString::fromUtf8(disc.album_artist)));
            write(QStringLiteral("disc id: %1").arg(QString::fromUtf8(disc.disc_id)));
            write(QStringLiteral("tracks: %1").arg(disc.track_count));

            for (int i = 0; i < disc.track_count; ++i)
            {
                const RapCdTrackInfo& track = disc.tracks[i];
                const int seconds = qMax(0, track.frames / 75);
                write(QStringLiteral("%1. %2:%3").arg(track.number, 2, 10, QChar('0')).arg(seconds / 60).arg(seconds % 60, 2, 10, QChar('0')));
            }
        }

        void ejectCd()
        {
#ifdef Q_OS_WIN
            const bool ok = QProcess::startDetached(QStringLiteral("powershell.exe"), QStringList{ QStringLiteral("-NoProfile"), QStringLiteral("-Command"), QStringLiteral("$d=(New-Object -ComObject WMPlayer.OCX.7).cdromCollection;if($d.Count -gt 0){$d.Item(0).Eject()}") });
#elif defined(Q_OS_MACOS)
            const bool ok = QProcess::startDetached(QStringLiteral("drutil"), QStringList{ QStringLiteral("tray"), QStringLiteral("eject") });
#else
            const bool ok = QProcess::startDetached(QStringLiteral("eject"), QStringList{});
#endif
            write(ok ? QStringLiteral("eject requested") : QStringLiteral("could not eject cd drive"));
        }

        void cdCommand(QStringList parts)
        {
            if (parts.isEmpty())
            {
                write(QStringLiteral("cd: scan, albums, tracks, play, queue, lookup, eject"));
                write(QStringLiteral("album numbers in cd commands use the cd albums list"));
                return;
            }

            const QString action = parts.takeFirst().toLower();

            if (commandMatches(action, "scan|fetch|refresh|load"))
            {
                fetchCdAudio(parts.join(QLatin1Char(' ')));
            }
            else if (commandMatches(action, "albums|album|a|ls"))
            {
                listCdAlbums(parts.join(QLatin1Char(' ')));
            }
            else if (commandMatches(action, "tracks|track|t"))
            {
                cdTracksCommand(parts);
            }
            else if (commandMatches(action, "play|p"))
            {
                cdSelectionCommand(parts, QStringLiteral("usage: cd play album_number [track_numbers|all]"), [this](const QVector<Track>& tracks) { playTracks(tracks); });
            }
            else if (commandMatches(action, "queue|q"))
            {
                cdSelectionCommand(parts, QStringLiteral("usage: cd queue album_number [track_numbers|all]"), [this](const QVector<Track>& tracks) { enqueueTracks(tracks); });
            }
            else if (commandMatches(action, "lookup|info|toc"))
            {
                lookupCd();
            }
            else if (commandMatches(action, "eject|open"))
            {
                ejectCd();
            }
            else
            {
                write(QStringLiteral("usage: cd scan|albums|tracks|play|queue|lookup|eject"));
            }
        }

        int parseAlbumIndex(const QStringList& parts, int pos, bool* ok) const
        {
            if (pos < 0 || pos >= parts.size())
            {
                if (ok)
                {
                    *ok = false;
                }

                return -1;
            }

            const int index = parseOneBased(parts.at(pos), ok);
            if (ok && *ok && !albumAt(index))
            {
                *ok = false;
            }

            return index;
        }

        QVector<int> parseTrackSelection(const QStringList& parts, int start, int trackCount, bool* ok) const
        {
            QVector<int> indexes;
            QSet<int> seen;

            if (ok)
            {
                *ok = true;
            }

            if (trackCount <= 0)
            {
                if (ok)
                {
                    *ok = false;
                }

                return indexes;
            }

            if (start >= parts.size())
            {
                for (int i = 0; i < trackCount; ++i)
                {
                    indexes.append(i);
                }

                return indexes;
            }

            for (int i = start; i < parts.size(); ++i)
            {
                const QStringList pieces = parts.at(i).split(QLatin1Char(','), Qt::SkipEmptyParts);

                for (QString piece : pieces)
                {
                    piece = piece.trimmed().toLower();

                    if (piece == QStringLiteral("all") || piece == QStringLiteral("*"))
                    {
                        for (int t = 0; t < trackCount; ++t)
                        {
                            if (!seen.contains(t))
                            {
                                indexes.append(t);
                                seen.insert(t);
                            }
                        }

                        continue;
                    }

                    piece.replace(QStringLiteral(".."), QStringLiteral("-"));
                    const int dash = piece.indexOf(QLatin1Char('-'));

                    if (dash > 0)
                    {
                        bool aOk = false;
                        bool bOk = false;
                        int a = parseOneBased(piece.left(dash), &aOk);
                        int b = parseOneBased(piece.mid(dash + 1), &bOk);

                        if (!aOk || !bOk || a < 0 || b < 0 || a >= trackCount || b >= trackCount)
                        {
                            if (ok)
                            {
                                *ok = false;
                            }

                            return indexes;
                        }

                        const int step = a <= b ? 1 : -1;

                        for (int t = a; ; t += step)
                        {
                            if (!seen.contains(t))
                            {
                                indexes.append(t);
                                seen.insert(t);
                            }

                            if (t == b)
                            {
                                break;
                            }
                        }

                        continue;
                    }

                    bool indexOk = false;
                    const int trackIndex = parseOneBased(piece, &indexOk);

                    if (!indexOk || trackIndex < 0 || trackIndex >= trackCount)
                    {
                        if (ok)
                        {
                            *ok = false;
                        }

                        return indexes;
                    }

                    if (!seen.contains(trackIndex))
                    {
                        indexes.append(trackIndex);
                        seen.insert(trackIndex);
                    }
                }
            }

            return indexes;
        }

        QVector<Track> collectTracks(const Album& album, const QVector<int>& indexes) const
        {
            QVector<Track> tracks;

            for (int index : indexes)
            {
                const Track* track = trackAt(album, index);

                if (track)
                {
                    tracks.append(*track);
                }
            }

            return tracks;
        }

        QString trackLine(const Track& track, int index) const
        {
            return QStringLiteral("%1. %2 - %3 [%4]").arg(index + 1).arg(track.title, track.displayArtist(), formatDuration(displayDurationMs(track)));
        }

        void playTracks(const QVector<Track>& tracks)
        {
            if (tracks.isEmpty())
            {
                write(QStringLiteral("nothing to play"));
                return;
            }

            const QVector<Track> ready = playbackReadyTracks(tracks);
            player.clearQueue();
            player.playNow(ready.first());

            for (int i = 1; i < ready.size(); ++i)
            {
                player.enqueue(ready.at(i));
            }

            write(QStringLiteral("loaded %1 track%2").arg(tracks.size()).arg(tracks.size() == 1 ? QString() : QStringLiteral("s")));
        }

        void enqueueTracks(const QVector<Track>& tracks)
        {
            if (tracks.isEmpty())
            {
                write(QStringLiteral("nothing to queue"));
                return;
            }

            const QVector<Track> ready = playbackReadyTracks(tracks);

            for (const Track& track : ready)
            {
                player.enqueue(track);
            }

            write(QStringLiteral("added %1 track%2").arg(tracks.size()).arg(tracks.size() == 1 ? QString() : QStringLiteral("s")));
        }

        void listAlbums(const QString& filter)
        {
            const QString needle = filter.trimmed().toLower();
            const QVector<Album>& albums = library.albums();
            int shown = 0;

            for (int i = 0; i < albums.size(); ++i)
            {
                const Album& album = albums.at(i);
                const QString line = QStringLiteral("%1. %2 - %3 (%4)").arg(i + 1).arg(album.title, album.displayArtist()).arg(album.trackIds.size());

                if (needle.isEmpty() || line.toLower().contains(needle))
                {
                    write(line);
                    ++shown;
                }
            }

            if (!shown)
            {
                write(QStringLiteral("no albums found"));
            }
        }

        void listTracks(const QStringList& parts)
        {
            bool ok = false;
            const int albumIndex = parseAlbumIndex(parts, 0, &ok);

            if (!ok)
            {
                write(QStringLiteral("usage: tracks album_number [filter]"));
                return;
            }

            const Album& album = *albumAt(albumIndex);
            const QString needle = parts.mid(1).join(QLatin1Char(' ')).trimmed().toLower();
            int shown = 0;
            write(QStringLiteral("%1. %2 - %3").arg(albumIndex + 1).arg(album.title, album.displayArtist()));

            for (int i = 0; i < album.trackIds.size(); ++i)
            {
                const Track* track = trackAt(album, i);

                if (track)
                {
                    const QString line = trackLine(*track, i);

                    if (needle.isEmpty() || line.toLower().contains(needle))
                    {
                        write(line);
                        ++shown;
                    }
                }
            }

            if (!shown)
            {
                write(QStringLiteral("no tracks found"));
            }
        }

        void findText(const QString& text)
        {
            const QString needle = text.trimmed().toLower();

            if (needle.isEmpty())
            {
                write(QStringLiteral("usage: find text"));
                return;
            }

            int albumHits = 0;
            int trackHits = 0;
            write(QStringLiteral("albums:"));

            for (int i = 0; i < library.albums().size(); ++i)
            {
                const Album& album = library.albums().at(i);
                const QString line = QStringLiteral("%1. %2 - %3 (%4)").arg(i + 1).arg(album.title, album.displayArtist()).arg(album.trackIds.size());

                if (line.toLower().contains(needle))
                {
                    write(line);
                    ++albumHits;
                }
            }

            if (!albumHits)
            {
                write(QStringLiteral("none"));
            }

            write(QStringLiteral("tracks:"));

            for (int a = 0; a < library.albums().size(); ++a)
            {
                const Album& album = library.albums().at(a);

                for (int t = 0; t < album.trackIds.size(); ++t)
                {
                    const Track* track = trackAt(album, t);

                    if (track)
                    {
                        const QString line = QStringLiteral("%1.%2. %3 - %4 [%5]").arg(a + 1).arg(t + 1).arg(track->title, track->displayArtist(), formatDuration(track->durationMs));

                        if (line.toLower().contains(needle))
                        {
                            write(line);
                            ++trackHits;
                        }
                    }
                }
            }

            if (!trackHits)
            {
                write(QStringLiteral("none"));
            }
        }

        void listQueue()
        {
            const QVector<Track> items = player.queue();

            if (items.isEmpty())
            {
                write(QStringLiteral("queue empty"));
                return;
            }

            for (int i = 0; i < items.size(); ++i)
            {
                const Track& track = items.at(i);
                write(QStringLiteral("%1. %2 - %3 [%4]").arg(i + 1).arg(track.title, track.displayArtist(), formatDuration(track.durationMs)));
            }
        }

        void doPlayOrQueue(const QStringList& parts, bool play)
        {
            if (parts.isEmpty())
            {
                if (play)
                {
                    write(QStringLiteral("usage: play album_number [track_numbers|all]"));
                }
                else
                {
                    listQueue();
                }

                return;
            }

            int arg = 0;

            if (commandMatches(parts.first(), "album|albums|a"))
            {
                arg = 1;
            }

            bool albumOk = false;
            const int albumIndex = parseAlbumIndex(parts, arg, &albumOk);

            if (!albumOk)
            {
                write(play ? QStringLiteral("usage: play album_number [track_numbers|all]") : QStringLiteral("usage: queue album_number [track_numbers|all]"));
                return;
            }

            const Album& album = *albumAt(albumIndex);
            bool tracksOk = false;
            QVector<int> indexes = parseTrackSelection(parts, arg + 1, album.trackIds.size(), &tracksOk);

            if (!tracksOk)
            {
                write(QStringLiteral("track selection not found; use numbers, ranges like 2-5, comma lists, or all"));
                return;
            }

            QVector<Track> tracks = collectTracks(album, indexes);

            if (play)
            {
                playTracks(tracks);
            }
            else
            {
                enqueueTracks(tracks);
            }
        }

        void removeQueueItems(const QStringList& parts)
        {
            if (parts.isEmpty())
            {
                write(QStringLiteral("usage: remove queue_number[,queue_number...]"));
                return;
            }

            QVector<int> indexes;
            bool ok = true;
            const int count = player.queue().size();
            indexes = parseTrackSelection(parts, 0, count, &ok);

            if (!ok)
            {
                write(QStringLiteral("queue item not found"));
                return;
            }

            std::sort(indexes.begin(), indexes.end(), std::greater<int>());

            for (int index : indexes)
            {
                player.removeQueueIndex(index);
            }
        }

        void seekCommand(const QStringList& parts)
        {
            if (parts.isEmpty())
            {
                write(QStringLiteral("position: %1/%2").arg(formatDuration(player.positionMs()), formatDuration(player.durationMs())));
                return;
            }

            QString text = parts.first().trimmed();
            const bool relative = text.startsWith(QLatin1Char('+')) || text.startsWith(QLatin1Char('-'));
            bool ok = false;
            qint64 seconds = 0;

            if (text.contains(QLatin1Char(':')))
            {
                const QStringList fields = text.split(QLatin1Char(':'), Qt::KeepEmptyParts);

                if (fields.size() == 2)
                {
                    bool mOk = false;
                    bool sOk = false;
                    const qint64 m = fields.at(0).toLongLong(&mOk);
                    const qint64 s = fields.at(1).toLongLong(&sOk);
                    ok = mOk && sOk;
                    seconds = m * 60 + s;
                }
                else if (fields.size() == 3)
                {
                    bool hOk = false;
                    bool mOk = false;
                    bool sOk = false;
                    const qint64 h = fields.at(0).toLongLong(&hOk);
                    const qint64 m = fields.at(1).toLongLong(&mOk);
                    const qint64 s = fields.at(2).toLongLong(&sOk);
                    ok = hOk && mOk && sOk;
                    seconds = h * 3600 + m * 60 + s;
                }
            }
            else
            {
                seconds = text.toLongLong(&ok);
            }

            if (!ok)
            {
                write(QStringLiteral("usage: seek seconds, seek +seconds, seek -seconds, or seek m:ss"));
                return;
            }

            qint64 target = seconds * 1000;

            if (relative)
            {
                target += player.positionMs();
            }

            player.seek(qMax<qint64>(0, target));
        }

        void status()
        {
            const Track track = player.currentTrack();
            QString state;

            switch (player.state())
            {
                case PlaybackEngine::State::Stopped: state = QStringLiteral("stopped"); break;
                case PlaybackEngine::State::Playing: state = QStringLiteral("playing"); break;
                case PlaybackEngine::State::Paused: state = QStringLiteral("paused"); break;
                case PlaybackEngine::State::Loading: state = QStringLiteral("loading"); break;
                case PlaybackEngine::State::Error: state = QStringLiteral("error"); break;
            }

            if (track.path.isEmpty())
            {
                write(state);
            }
            else
            {
                write(QStringLiteral("%1: %2 - %3 [%4/%5]").arg(state, track.title, track.displayArtist(), formatDuration(player.positionMs()), formatDuration(player.durationMs())));
            }

            write(QStringLiteral("queue: %1, volume: %2").arg(player.queue().size()).arg(int(player.volume() * 100.0 + 0.5)));
        }


        QString normalizedKey(QString key) const
        {
            key = key.toLower().trimmed();
            key.remove(QLatin1Char('-'));
            key.remove(QLatin1Char('_'));
            key.remove(QLatin1Char(' '));
            key.remove(QLatin1Char('.'));
            return key;
        }

        QString boolText(bool value) const
        {
            return QString::fromLatin1(lowend_bool_word(value ? 1 : 0));
        }

        bool parseBoolValue(const QString& text, bool* value) const
        {
            int parsed = 0;
            const QByteArray bytes = text.toUtf8();
            const bool ok = lowend_parse_bool(bytes.constData(), &parsed) != 0;

            if (ok && value)
            {
                *value = parsed != 0;
            }

            return ok;
        }

        bool parseIntValue(const QString& text, int minValue, int maxValue, int* value) const
        {
            const QByteArray bytes = text.toUtf8();
            return lowend_parse_int_range(bytes.constData(), minValue, maxValue, value) != 0;
        }

        bool parseDoubleValue(const QString& text, double minValue, double maxValue, double* value) const
        {
            const QByteArray bytes = text.toUtf8();
            return lowend_parse_double_range(bytes.constData(), minValue, maxValue, value) != 0;
        }

        void saveSettings()
        {
            settings.volume = player.volume();
            settings.dsp = player.dspSettings();
            settings.save();
        }

        void rememberMode(const QString& mode)
        {
            if (!settings.lowEndSaveMode)
            {
                return;
            }

            settings.savedInterfaceMode = mode == QStringLiteral("lowend") ? QStringLiteral("lowend") : QStringLiteral("gui");
            settings.save();
        }

        void applyRuntimeSettings()
        {
            player.setVolume(settings.volume);
            player.setDspSettings(settings.dsp);
            player.setOutputConfig(settings.outputDeviceName, settings.outputSampleRate, settings.outputChannels);
            player.setPositionRefreshMs(settings.progressBarRefreshMs);
            player.setQueuePlaybackEnabled(settings.autoplay);
            library.setIncludeIncompleteMetadata(settings.includeIncompleteMetadata);
            discordPresence.setEnabled(settings.discordRichPresence);
        }

        void refreshDiscordPresence(bool forceTimestamp)
        {
            discordPresence.setEnabled(settings.discordRichPresence);

            if (!settings.discordRichPresence)
            {
                discordPresence.clear();
                return;
            }

            const Track track = player.currentTrack();

            if (track.path.isEmpty() || player.state() == PlaybackEngine::State::Stopped || player.state() == PlaybackEngine::State::Error)
            {
                discordPresence.clear();
                return;
            }

            const qint64 duration = track.durationMs > 0 ? track.durationMs : player.durationMs();
            discordPresence.setPlayback(track, player.state() == PlaybackEngine::State::Playing, duration, player.positionMs(), forceTimestamp);
        }

        QString playlistDir() const
        {
            const QString dir = PortablePaths::playlistsDir();
            QDir().mkpath(dir);
            return dir;
        }

        QString safePlaylistName(QString name) const
        {
            name = name.trimmed();
            name.replace(QLatin1Char('/'), QLatin1Char('_'));
            name.replace(QLatin1Char('\\'), QLatin1Char('_'));
            name.replace(QLatin1Char(':'), QLatin1Char('_'));
            name.replace(QLatin1Char('*'), QLatin1Char('_'));
            name.replace(QLatin1Char('?'), QLatin1Char('_'));
            name.replace(QLatin1Char('"'), QLatin1Char('_'));
            name.replace(QLatin1Char('<'), QLatin1Char('_'));
            name.replace(QLatin1Char('>'), QLatin1Char('_'));
            name.replace(QLatin1Char('|'), QLatin1Char('_'));
            return name;
        }

        QString playlistPath(const QString& name) const
        {
            const QString safe = safePlaylistName(name);

            if (safe.isEmpty())
            {
                return {};
            }

            return QDir(playlistDir()).filePath(safe + QStringLiteral(".m3u8"));
        }

        Track trackForPath(const QString& path) const
        {
            const QString canonical = QFileInfo(path).canonicalFilePath();

            for (const Track& track : library.tracks())
            {
                const QString trackCanonical = QFileInfo(track.path).canonicalFilePath();

                if ((!canonical.isEmpty() && canonical == trackCanonical) || track.path == path)
                {
                    return track;
                }
            }

            return {};
        }

        QVector<Track> playlistTracks(const QString& name) const
        {
            QVector<Track> tracks;
            QFile file(playlistPath(name));

            if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
            {
                return tracks;
            }

            while (!file.atEnd())
            {
                const QString line = QString::fromUtf8(file.readLine()).trimmed();

                if (line.isEmpty() || line.startsWith(QLatin1Char('#')))
                {
                    continue;
                }

                const Track track = trackForPath(line);

                if (track.id >= 0)
                {
                    tracks << track;
                }
            }

            return tracks;
        }

        bool writePlaylist(const QString& name, const QVector<Track>& tracks, bool append)
        {
            const QString path = playlistPath(name);

            if (path.isEmpty())
            {
                return false;
            }

            QFile file(path);
            const bool existedBeforeWrite = file.exists();
            QSet<QString> existing;

            if (append && existedBeforeWrite && file.open(QIODevice::ReadOnly | QIODevice::Text))
            {
                while (!file.atEnd())
                {
                    const QString line = QString::fromUtf8(file.readLine()).trimmed();

                    if (!line.isEmpty() && !line.startsWith(QLatin1Char('#')))
                    {
                        existing.insert(QFileInfo(line).canonicalFilePath().isEmpty() ? line : QFileInfo(line).canonicalFilePath());
                    }
                }

                file.close();
            }

            if (!file.open(append ? QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text : QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
            {
                return false;
            }

            if (!append || !existedBeforeWrite)
            {
                file.write("#EXTM3U\n");
            }

            int wrote = 0;

            for (const Track& track : tracks)
            {
                const QString key = QFileInfo(track.path).canonicalFilePath().isEmpty() ? track.path : QFileInfo(track.path).canonicalFilePath();

                if (append && existing.contains(key))
                {
                    continue;
                }

                file.write(track.path.toUtf8());
                file.write("\n");
                existing.insert(key);
                ++wrote;
            }

            file.flush();
            file.close();
            write(QStringLiteral("playlist %1: %2 track%3").arg(safePlaylistName(name)).arg(wrote).arg(wrote == 1 ? QString() : QStringLiteral("s")));
            return true;
        }

        void listPlaylists(const QString& filter = QString())
        {
            QDir dir(playlistDir());
            const QString needle = filter.trimmed().toLower();
            const QFileInfoList files = dir.entryInfoList({ QStringLiteral("*.m3u"), QStringLiteral("*.m3u8") }, QDir::Files, QDir::Name);
            int shown = 0;

            for (const QFileInfo& file : files)
            {
                const QString name = file.completeBaseName();

                if (!needle.isEmpty() && !name.toLower().contains(needle))
                {
                    continue;
                }

                const int count = playlistTracks(name).size();
                write(QStringLiteral("%1. %2 (%3)").arg(++shown).arg(name).arg(count));
            }

            if (!shown)
            {
                write(QStringLiteral("no playlists found"));
            }
        }

        QString playlistNameFromArg(const QStringList& parts, int start) const
        {
            return safePlaylistName(parts.mid(start).join(QLatin1Char(' ')));
        }

        QVector<Track> tracksFromCommandParts(const QStringList& parts, int start, bool* ok) const
        {
            QVector<Track> tracks;
            int arg = start;

            if (ok)
            {
                *ok = false;
            }

            if (arg < parts.size() && commandMatches(parts.at(arg), "album|albums|a"))
            {
                ++arg;
            }

            bool albumOk = false;
            const int albumIndex = parseAlbumIndex(parts, arg, &albumOk);

            if (!albumOk)
            {
                return tracks;
            }

            const Album& album = *albumAt(albumIndex);
            bool tracksOk = false;
            const QVector<int> indexes = parseTrackSelection(parts, arg + 1, album.trackIds.size(), &tracksOk);

            if (!tracksOk)
            {
                return tracks;
            }

            if (ok)
            {
                *ok = true;
            }

            return collectTracks(album, indexes);
        }

        void playlistCommand(const QStringList& parts)
        {
            if (parts.isEmpty())
            {
                listPlaylists();
                return;
            }

            const QString sub = parts.first().toLower();

            if (commandMatches(sub, "list|ls|l"))
            {
                listPlaylists(parts.mid(1).join(QLatin1Char(' ')));
                return;
            }

            if (commandMatches(sub, "show|tracks|view|cat"))
            {
                const QString name = playlistNameFromArg(parts, 1);

                if (name.isEmpty())
                {
                    write(QStringLiteral("usage: playlists show name"));
                    return;
                }

                const QVector<Track> tracks = playlistTracks(name);

                if (tracks.isEmpty())
                {
                    write(QStringLiteral("playlist empty or not found"));
                    return;
                }

                for (int i = 0; i < tracks.size(); ++i)
                {
                    write(QStringLiteral("%1. %2 - %3 [%4]").arg(i + 1).arg(tracks.at(i).title, tracks.at(i).displayArtist(), formatDuration(tracks.at(i).durationMs)));
                }

                return;
            }

            if (commandMatches(sub, "play|p|load"))
            {
                const QString name = playlistNameFromArg(parts, 1);
                const QVector<Track> tracks = playlistTracks(name);
                playTracks(tracks);
                return;
            }

            if (commandMatches(sub, "queue|q"))
            {
                const QString name = playlistNameFromArg(parts, 1);
                const QVector<Track> tracks = playlistTracks(name);
                enqueueTracks(tracks);
                return;
            }

            if (commandMatches(sub, "save|write|sq"))
            {
                const QString name = playlistNameFromArg(parts, 1);
                QVector<Track> tracks = player.queue();

                if (tracks.isEmpty() && !player.currentTrack().path.isEmpty())
                {
                    tracks << player.currentTrack();
                }

                if (name.isEmpty())
                {
                    write(QStringLiteral("usage: playlists save name"));
                    return;
                }

                writePlaylist(name, tracks, false);
                return;
            }

            if (commandMatches(sub, "add|append"))
            {
                if (parts.size() < 3)
                {
                    write(QStringLiteral("usage: playlists add name album_number [tracks]"));
                    return;
                }

                QStringList remaining = parts.mid(2);
                QString name = safePlaylistName(parts.at(1));

                if (commandMatches(parts.at(2), "album|albums|a") || parts.at(2).toInt() > 0)
                {
                    remaining = parts.mid(2);
                }
                else
                {
                    name = safePlaylistName(parts.mid(1, parts.size() - 2).join(QLatin1Char(' ')));
                    remaining = parts.mid(parts.size() - 1);
                }

                bool ok = false;
                QVector<Track> tracks = tracksFromCommandParts(remaining, 0, &ok);

                if (!ok)
                {
                    write(QStringLiteral("usage: playlists add name album_number [tracks]"));
                    return;
                }

                writePlaylist(name, tracks, true);
                return;
            }

            if (commandMatches(sub, "delete|del|remove|rm"))
            {
                const QString name = playlistNameFromArg(parts, 1);
                const QString path = playlistPath(name);

                if (path.isEmpty() || !QFile::remove(path))
                {
                    write(QStringLiteral("playlist not found"));
                    return;
                }

                write(QStringLiteral("deleted playlist %1").arg(name));
                return;
            }

            write(QStringLiteral("playlist commands: list, show name, play name, queue name, save name, add name album [tracks], delete name"));
        }

        void folderCommand(const QStringList& parts)
        {
            if (parts.isEmpty() || commandMatches(parts.first(), "list|ls|l"))
            {
                if (settings.folders.isEmpty())
                {
                    write(QStringLiteral("no library folders"));
                    return;
                }

                for (int i = 0; i < settings.folders.size(); ++i)
                {
                    write(QStringLiteral("%1. %2").arg(i + 1).arg(settings.folders.at(i)));
                }

                return;
            }

            const QString sub = parts.first().toLower();

            if (commandMatches(sub, "add|a|+"))
            {
                const QString path = parts.mid(1).join(QLatin1Char(' ')).trimmed();

                if (path.isEmpty())
                {
                    write(QStringLiteral("usage: folders add path"));
                    return;
                }

                if (!settings.folders.contains(path))
                {
                    settings.folders << path;
                    saveSettings();
                }

                write(QStringLiteral("added folder: %1").arg(path));
                return;
            }

            if (commandMatches(sub, "remove|rm|delete|del|-"))
            {
                if (parts.size() < 2)
                {
                    write(QStringLiteral("usage: folders remove number|path"));
                    return;
                }

                bool ok = false;
                const int index = parseOneBased(parts.at(1), &ok);
                QString removed;

                if (ok && index >= 0 && index < settings.folders.size())
                {
                    removed = settings.folders.takeAt(index);
                }
                else
                {
                    const QString path = parts.mid(1).join(QLatin1Char(' ')).trimmed();
                    const int found = settings.folders.indexOf(path);

                    if (found >= 0)
                    {
                        removed = settings.folders.takeAt(found);
                    }
                }

                if (removed.isEmpty())
                {
                    write(QStringLiteral("folder not found"));
                    return;
                }

                saveSettings();
                write(QStringLiteral("removed folder: %1").arg(removed));
                return;
            }

            write(QStringLiteral("folder commands: list, add path, remove number|path"));
        }

        QString settingValueLine(const QString& key) const
        {
            const QString k = normalizedKey(key);

            if (k == QStringLiteral("savemode") || k == QStringLiteral("lowendsavemode")) return QStringLiteral("save mode: %1").arg(boolText(settings.lowEndSaveMode));
            if (k == QStringLiteral("savedmode") || k == QStringLiteral("interface") || k == QStringLiteral("mode")) return QStringLiteral("saved mode: %1").arg(settings.savedInterfaceMode);
            if (k == QStringLiteral("autoplay")) return QStringLiteral("autoplay: %1").arg(boolText(settings.autoplay));
            if (k == QStringLiteral("gapless") || k == QStringLiteral("gaplessqueue")) return QStringLiteral("gapless queue: %1").arg(boolText(settings.useGaplessQueue));
            if (k == QStringLiteral("restorequeue")) return QStringLiteral("restore queue: %1").arg(boolText(settings.restoreQueue));
            if (k == QStringLiteral("scanonstart")) return QStringLiteral("scan on start: %1").arg(boolText(settings.scanOnStart));
            if (k == QStringLiteral("incomplete") || k == QStringLiteral("incompletemetadata")) return QStringLiteral("incomplete metadata: %1").arg(boolText(settings.includeIncompleteMetadata));
            if (k == QStringLiteral("errors") || k == QStringLiteral("playbackerrors")) return QStringLiteral("playback errors: %1").arg(boolText(settings.showPlaybackErrors));
            if (k == QStringLiteral("absolutecovers")) return QStringLiteral("absolute covers: %1").arg(boolText(settings.absoluteCoverCache));
            if (k == QStringLiteral("checkupdates") || k == QStringLiteral("updates") || k == QStringLiteral("updatechecker")) return QStringLiteral("check updates: %1").arg(boolText(settings.checkForUpdates));
            if (k == QStringLiteral("lyricsml") || k == QStringLiteral("lyricsyncml") || k == QStringLiteral("mllyrics")) return QStringLiteral("lyric sync ml: %1").arg(boolText(settings.lyricsUseMl));
            if (k == QStringLiteral("discord") || k == QStringLiteral("discordpresence") || k == QStringLiteral("richpresence")) return QStringLiteral("discord rich presence: %1").arg(boolText(settings.discordRichPresence));
            if (k == QStringLiteral("watchdrives") || k == QStringLiteral("drivewatcher")) return QStringLiteral("drive watcher: %1").arg(boolText(settings.watchMountedVolumes));
            if (k == QStringLiteral("gpubackgrounds") || k == QStringLiteral("gpuanimatedbackground")) return QStringLiteral("gpu animated backgrounds: %1").arg(boolText(settings.gpuAnimatedBackground));
            if (k == QStringLiteral("visualizerrefresh")) return QStringLiteral("visualizer refresh: %1 ms").arg(settings.visualizerRefreshMs);
            if (k == QStringLiteral("visualizerslope")) return QStringLiteral("visualizer slope: %1 db/oct").arg(settings.visualizerSlopeDbPerOctave);
            if (k == QStringLiteral("visualizerfactor")) return QStringLiteral("visualizer factor: %1").arg(settings.visualizerFactor);
            if (k == QStringLiteral("visualizerweighting")) return QStringLiteral("visualizer weighting: %1").arg(settings.visualizerWeighting);
            if (k == QStringLiteral("progressrefresh") || k == QStringLiteral("progressbarrefresh")) return QStringLiteral("progress bar refresh: %1 ms").arg(settings.progressBarRefreshMs);
            if (k == QStringLiteral("volume")) return QStringLiteral("volume: %1").arg(int(player.volume() * 100.0 + 0.5));
            if (k == QStringLiteral("outputdevice")) return QStringLiteral("output device: %1").arg(settings.outputDeviceName.isEmpty() ? QStringLiteral("default") : settings.outputDeviceName);
            if (k == QStringLiteral("outputrate")) return QStringLiteral("output rate: %1").arg(settings.outputSampleRate);
            if (k == QStringLiteral("outputchannels")) return QStringLiteral("output channels: %1").arg(settings.outputChannels);
            if (k == QStringLiteral("drivepoll")) return QStringLiteral("drive poll interval: %1").arg(settings.drivePollIntervalMs);
            if (k == QStringLiteral("rescandebounce")) return QStringLiteral("rescan debounce: %1").arg(settings.rescanDebounceMs);
            if (k == QStringLiteral("downloads") || k == QStringLiteral("downloadlocation")) return QStringLiteral("download location: %1").arg(settings.downloadLocation);
            if (k == QStringLiteral("lastfmuser")) return QStringLiteral("last.fm username: %1").arg(settings.lastfmUsername.isEmpty() ? QStringLiteral("not set") : settings.lastfmUsername);
            if (k == QStringLiteral("lastfmsession")) return QStringLiteral("last.fm session key: %1").arg(settings.lastfmSessionKey.isEmpty() ? QStringLiteral("not set") : QStringLiteral("set"));
            if (k == QStringLiteral("dsp")) return QStringLiteral("dsp: %1").arg(boolText(settings.dsp.enabled));
            if (k == QStringLiteral("preamp")) return QStringLiteral("preamp: %1 db").arg(settings.dsp.preampDb);
            if (k == QStringLiteral("balance")) return QStringLiteral("balance: %1").arg(settings.dsp.balance);
            if (k == QStringLiteral("limiter")) return QStringLiteral("limiter: %1").arg(boolText(settings.dsp.limiter));
            if (k == QStringLiteral("mono")) return QStringLiteral("mono: %1").arg(boolText(settings.dsp.mono));
            if (k == QStringLiteral("softclip")) return QStringLiteral("soft clip: %1").arg(boolText(settings.dsp.softClip));
            if (k == QStringLiteral("swapchannels")) return QStringLiteral("swap channels: %1").arg(boolText(settings.dsp.swapChannels));
            if (k == QStringLiteral("vocalcut")) return QStringLiteral("vocal cut: %1").arg(boolText(settings.dsp.vocalCut));
            if (k == QStringLiteral("dcblock")) return QStringLiteral("dc block: %1").arg(boolText(settings.dsp.dcBlock));
            return QString();
        }

        void printSettingValue(const QString& key) const
        {
            const QString line = settingValueLine(key);

            if (line.isEmpty())
            {
                write(QStringLiteral("unknown low-end setting: %1").arg(key));
                return;
            }

            write(line);
        }

        bool settingMatches(const QString& key, const QString& line, const QString& needle) const
        {
            if (needle.isEmpty())
            {
                return true;
            }

            const QString compactNeedle = normalizedKey(needle);
            return key.toLower().contains(needle) || line.toLower().contains(needle) || normalizedKey(key).contains(compactNeedle) || normalizedKey(line).contains(compactNeedle);
        }

        void writeSettingCategory(const QString& name, const QStringList& keys, const QString& needle, bool* wroteAny) const
        {
            QStringList lines;

            for (const QString& key : keys)
            {
                const QString line = settingValueLine(key);

                if (!line.isEmpty() && settingMatches(key, line, needle))
                {
                    lines << line;
                }
            }

            if (lines.isEmpty())
            {
                return;
            }

            if (*wroteAny)
            {
                write(QString());
            }

            write(QStringLiteral("[%1]").arg(name));
            write(QString());

            const int width = 36;
            QString row;

            for (const QString& line : lines)
            {
                if (line.size() > width - 2)
                {
                    if (!row.isEmpty())
                    {
                        write(row.trimmed());
                        row.clear();
                    }

                    write(line);
                    continue;
                }

                if (row.size() + width > 108)
                {
                    write(row.trimmed());
                    row.clear();
                }

                row += line.leftJustified(width, QLatin1Char(' '));
            }

            if (!row.isEmpty())
            {
                write(row.trimmed());
            }

            *wroteAny = true;
        }

        void listSettings(const QString& filter = QString()) const
        {
            const QString needle = filter.trimmed().toLower();
            bool wroteAny = false;

            writeSettingCategory(QStringLiteral("mode"), QStringList{ QStringLiteral("save mode"), QStringLiteral("saved mode") }, needle, &wroteAny);
            writeSettingCategory(QStringLiteral("playback"), QStringList{ QStringLiteral("volume"), QStringLiteral("autoplay"), QStringLiteral("gapless"), QStringLiteral("restore queue"), QStringLiteral("playback errors") }, needle, &wroteAny);
            writeSettingCategory(QStringLiteral("library"), QStringList{ QStringLiteral("scan on start"), QStringLiteral("incomplete metadata"), QStringLiteral("drive watcher"), QStringLiteral("drive poll"), QStringLiteral("rescan debounce") }, needle, &wroteAny);
            writeSettingCategory(QStringLiteral("lyric sync"), QStringList{ QStringLiteral("gpu animated backgrounds"), QStringLiteral("lyric sync ml") }, needle, &wroteAny);
            writeSettingCategory(QStringLiteral("visualizer"), QStringList{ QStringLiteral("visualizer refresh"), QStringLiteral("visualizer slope"), QStringLiteral("visualizer factor"), QStringLiteral("visualizer weighting"), QStringLiteral("progress bar refresh") }, needle, &wroteAny);
            QStringList downloadSettings{ QStringLiteral("download location"), QStringLiteral("absolute covers"), QStringLiteral("check updates") };
            writeSettingCategory(QStringLiteral("downloads"), downloadSettings, needle, &wroteAny);
            writeSettingCategory(QStringLiteral("output"), QStringList{ QStringLiteral("output device"), QStringLiteral("output rate"), QStringLiteral("output channels") }, needle, &wroteAny);
            writeSettingCategory(QStringLiteral("integration"), QStringList{ QStringLiteral("lastfm user"), QStringLiteral("lastfm session"), QStringLiteral("discord rich presence") }, needle, &wroteAny);
            writeSettingCategory(QStringLiteral("dsp"), QStringList{ QStringLiteral("dsp"), QStringLiteral("preamp"), QStringLiteral("balance"), QStringLiteral("limiter"), QStringLiteral("mono"), QStringLiteral("soft clip"), QStringLiteral("swap channels"), QStringLiteral("vocal cut"), QStringLiteral("dc block") }, needle, &wroteAny);

            if (!wroteAny)
            {
                write(needle.isEmpty() ? QStringLiteral("no low-end settings") : QStringLiteral("no low-end settings match: %1").arg(filter));
            }
        }

        bool setBoolByKey(const QString& k, bool value)
        {
            if (k == QStringLiteral("savemode") || k == QStringLiteral("lowendsavemode")) settings.lowEndSaveMode = value;
            else if (k == QStringLiteral("autoplay")) settings.autoplay = value;
            else if (k == QStringLiteral("gapless") || k == QStringLiteral("gaplessqueue")) settings.useGaplessQueue = value;
            else if (k == QStringLiteral("restorequeue")) settings.restoreQueue = value;
            else if (k == QStringLiteral("scanonstart")) settings.scanOnStart = value;
            else if (k == QStringLiteral("incomplete") || k == QStringLiteral("incompletemetadata")) settings.includeIncompleteMetadata = value;
            else if (k == QStringLiteral("errors") || k == QStringLiteral("playbackerrors")) settings.showPlaybackErrors = value;
            else if (k == QStringLiteral("absolutecovers")) settings.absoluteCoverCache = value;
            else if (k == QStringLiteral("checkupdates") || k == QStringLiteral("updates") || k == QStringLiteral("updatechecker")) settings.checkForUpdates = value;
            else if (k == QStringLiteral("lyricsml") || k == QStringLiteral("lyricsyncml") || k == QStringLiteral("mllyrics")) settings.lyricsUseMl = value;
            else if (k == QStringLiteral("gpubackgrounds") || k == QStringLiteral("gpuanimatedbackground")) settings.gpuAnimatedBackground = value;
            else if (k == QStringLiteral("discord") || k == QStringLiteral("discordpresence") || k == QStringLiteral("richpresence")) settings.discordRichPresence = value;
            else if (k == QStringLiteral("watchdrives") || k == QStringLiteral("drivewatcher")) settings.watchMountedVolumes = value;
            else if (k == QStringLiteral("dsp")) settings.dsp.enabled = value;
            else if (k == QStringLiteral("limiter")) settings.dsp.limiter = value;
            else if (k == QStringLiteral("mono")) settings.dsp.mono = value;
            else if (k == QStringLiteral("softclip")) settings.dsp.softClip = value;
            else if (k == QStringLiteral("swapchannels")) settings.dsp.swapChannels = value;
            else if (k == QStringLiteral("vocalcut")) settings.dsp.vocalCut = value;
            else if (k == QStringLiteral("dcblock")) settings.dsp.dcBlock = value;
            else return false;

            applyRuntimeSettings();
            saveSettings();
            printSettingValue(k);
            return true;
        }

        bool setSettingValue(QString key, const QStringList& values)
        {
            const QString k = normalizedKey(key);
            const QString value = values.join(QLatin1Char(' ')).trimmed();

            if (value.isEmpty())
            {
                printSettingValue(key);
                return true;
            }

            bool b = false;

            if (parseBoolValue(value, &b) && setBoolByKey(k, b))
            {
                return true;
            }

            int ivalue = 0;
            double dvalue = 0.0;

            if (k == QStringLiteral("savedmode") || k == QStringLiteral("interface") || k == QStringLiteral("mode"))
            {
                const QString mode = value.toLower();

                if (mode != QStringLiteral("gui") && mode != QStringLiteral("lowend"))
                {
                    write(QStringLiteral("saved mode must be gui or lowend"));
                    return true;
                }

                settings.savedInterfaceMode = mode;
            }
            else if (k == QStringLiteral("volume"))
            {
                if (!parseIntValue(value, 0, 100, &ivalue)) return false;
                settings.volume = double(ivalue) / 100.0;
            }
            else if (k == QStringLiteral("outputrate"))
            {
                if (!parseIntValue(value, 8000, 384000, &ivalue)) return false;
                settings.outputSampleRate = ivalue;
            }
            else if (k == QStringLiteral("outputchannels"))
            {
                if (!parseIntValue(value, 1, 8, &ivalue)) return false;
                settings.outputChannels = ivalue;
            }
            else if (k == QStringLiteral("drivepoll"))
            {
                if (!parseIntValue(value, 1000, 30000, &ivalue)) return false;
                settings.drivePollIntervalMs = ivalue;
            }
            else if (k == QStringLiteral("rescandebounce"))
            {
                if (!parseIntValue(value, 250, 30000, &ivalue)) return false;
                settings.rescanDebounceMs = ivalue;
            }
            else if (k == QStringLiteral("visualizerrefresh"))
            {
                if (!parseIntValue(value, 1, 1000, &ivalue)) return false;
                settings.visualizerRefreshMs = ivalue;
            }
            else if (k == QStringLiteral("progressrefresh") || k == QStringLiteral("progressbarrefresh"))
            {
                if (!parseIntValue(value, 8, 1000, &ivalue)) return false;
                settings.progressBarRefreshMs = ivalue;
            }
            else if (k == QStringLiteral("visualizerslope"))
            {
                if (!parseDoubleValue(value, -24.0, 24.0, &dvalue)) return false;
                settings.visualizerSlopeDbPerOctave = dvalue;
            }
            else if (k == QStringLiteral("visualizerfactor"))
            {
                if (!parseDoubleValue(value, 0.05, 16.0, &dvalue)) return false;
                settings.visualizerFactor = dvalue;
            }
            else if (k == QStringLiteral("visualizerweighting"))
            {
                const QString weighting = value.toLower();

                if (weighting != QStringLiteral("none") && weighting != QStringLiteral("a") && weighting != QStringLiteral("bass")) return false;
                settings.visualizerWeighting = weighting;
            }
            else if (k == QStringLiteral("downloads") || k == QStringLiteral("downloadlocation")) settings.downloadLocation = value;
            else if (k == QStringLiteral("outputdevice")) settings.outputDeviceName = value == QStringLiteral("default") ? QString() : value;
            else if (k == QStringLiteral("lastfmuser")) settings.lastfmUsername = value;
            else if (k == QStringLiteral("lastfmsession")) settings.lastfmSessionKey = value;
            else if (k == QStringLiteral("discord") || k == QStringLiteral("discordpresence") || k == QStringLiteral("richpresence"))
            {
                if (!parseBoolValue(value, &b)) return false;
                settings.discordRichPresence = b;
            }
            else if (k == QStringLiteral("preamp"))
            {
                if (!parseDoubleValue(value, -24.0, 24.0, &dvalue)) return false;
                settings.dsp.preampDb = dvalue;
            }
            else if (k == QStringLiteral("balance"))
            {
                if (!parseDoubleValue(value, -1.0, 1.0, &dvalue)) return false;
                settings.dsp.balance = dvalue;
            }
            else
            {
                return false;
            }

            applyRuntimeSettings();
            saveSettings();
            printSettingValue(k);
            return true;
        }

        void toggleSetting(const QStringList& parts)
        {
            if (parts.isEmpty())
            {
                write(QStringLiteral("usage: toggle setting"));
                return;
            }

            const QString k = normalizedKey(parts.join(QLatin1Char(' ')));
            bool current = false;

            if (k == QStringLiteral("savemode") || k == QStringLiteral("lowendsavemode")) current = settings.lowEndSaveMode;
            else if (k == QStringLiteral("autoplay")) current = settings.autoplay;
            else if (k == QStringLiteral("gapless") || k == QStringLiteral("gaplessqueue")) current = settings.useGaplessQueue;
            else if (k == QStringLiteral("restorequeue")) current = settings.restoreQueue;
            else if (k == QStringLiteral("scanonstart")) current = settings.scanOnStart;
            else if (k == QStringLiteral("incomplete") || k == QStringLiteral("incompletemetadata")) current = settings.includeIncompleteMetadata;
            else if (k == QStringLiteral("errors") || k == QStringLiteral("playbackerrors")) current = settings.showPlaybackErrors;
            else if (k == QStringLiteral("absolutecovers")) current = settings.absoluteCoverCache;
            else if (k == QStringLiteral("lyricsml") || k == QStringLiteral("lyricsyncml") || k == QStringLiteral("mllyrics")) current = settings.lyricsUseMl;
            else if (k == QStringLiteral("discord") || k == QStringLiteral("discordpresence") || k == QStringLiteral("richpresence")) current = settings.discordRichPresence;
            else if (k == QStringLiteral("watchdrives") || k == QStringLiteral("drivewatcher")) current = settings.watchMountedVolumes;
            else if (k == QStringLiteral("dsp")) current = settings.dsp.enabled;
            else if (k == QStringLiteral("limiter")) current = settings.dsp.limiter;
            else if (k == QStringLiteral("mono")) current = settings.dsp.mono;
            else if (k == QStringLiteral("softclip")) current = settings.dsp.softClip;
            else if (k == QStringLiteral("swapchannels")) current = settings.dsp.swapChannels;
            else if (k == QStringLiteral("vocalcut")) current = settings.dsp.vocalCut;
            else if (k == QStringLiteral("dcblock")) current = settings.dsp.dcBlock;
            else
            {
                write(QStringLiteral("not a toggle setting: %1").arg(parts.join(QLatin1Char(' '))));
                return;
            }

            setBoolByKey(k, !current);
        }

        void settingsCommand(const QStringList& parts)
        {
            if (parts.isEmpty() || commandMatches(parts.first(), "list|ls|l"))
            {
                listSettings(parts.mid(parts.isEmpty() ? 0 : 1).join(QLatin1Char(' ')));
                return;
            }

            const QString sub = parts.first().toLower();

            if (commandMatches(sub, "get|show|read"))
            {
                if (parts.size() < 2)
                {
                    write(QStringLiteral("usage: settings get key"));
                    return;
                }

                printSettingValue(parts.mid(1).join(QLatin1Char(' ')));
                return;
            }

            if (commandMatches(sub, "set|write"))
            {
                if (parts.size() < 3)
                {
                    write(QStringLiteral("usage: settings set key value"));
                    return;
                }

                if (!setSettingValue(parts.at(1), parts.mid(2)))
                {
                    write(QStringLiteral("could not set %1").arg(parts.at(1)));
                }

                return;
            }

            if (commandMatches(sub, "toggle|flip"))
            {
                toggleSetting(parts.mid(1));
                return;
            }

            if (parts.size() >= 2)
            {
                if (!setSettingValue(parts.first(), parts.mid(1)))
                {
                    write(QStringLiteral("could not set %1").arg(parts.first()));
                }

                return;
            }

            printSettingValue(parts.first());
        }

        void modeCommand(const QStringList& parts)
        {
            if (parts.isEmpty())
            {
                write(QStringLiteral("current mode: lowend"));
                write(QStringLiteral("save mode: %1").arg(boolText(settings.lowEndSaveMode)));
                write(QStringLiteral("saved mode: %1").arg(settings.savedInterfaceMode));
                return;
            }

            const QString first = parts.first().toLower();

            if (commandMatches(first, "save|savemode"))
            {
                if (parts.size() == 1)
                {
                    write(QStringLiteral("save mode: %1").arg(boolText(settings.lowEndSaveMode)));
                    return;
                }

                bool value = false;

                if (!parseBoolValue(parts.at(1), &value))
                {
                    write(QStringLiteral("usage: mode save on|off"));
                    return;
                }

                settings.lowEndSaveMode = value;

                if (value)
                {
                    settings.savedInterfaceMode = QStringLiteral("lowend");
                }

                saveSettings();
                modeCommand(QStringList{});
                return;
            }

            if (commandMatches(first, "gui|normal"))
            {
                if (settings.lowEndSaveMode)
                {
                    settings.savedInterfaceMode = QStringLiteral("gui");
                    saveSettings();
                }

                qApp->setProperty("restartGuiMode", true);
                qApp->quit();
                return;
            }

            if (commandMatches(first, "lowend|console"))
            {
                settings.savedInterfaceMode = QStringLiteral("lowend");
                saveSettings();
                modeCommand(QStringList{});
                return;
            }

            write(QStringLiteral("mode commands: mode, mode save on|off, mode gui, mode lowend"));
        }

        void runCommand(QString line)
        {
            line = line.trimmed();

            if (line.isEmpty())
            {
                return;
            }

            write(QStringLiteral("> %1").arg(line));
            bool lexOk = false;
            QStringList parts = lexCommandLine(line, &lexOk);

            if (!lexOk)
            {
                write(QStringLiteral("parse error; check quotes"));
                return;
            }

            if (parts.isEmpty())
            {
                return;
            }

            const QString command = parts.takeFirst().toLower();

            if (commandMatches(command, "help|h|?"))
            {
                write(QStringLiteral("albums [text]                 list albums, optionally filtered"));
                write(QStringLiteral("tracks album [text]           list tracks in an album"));
                write(QStringLiteral("find text                     search albums and tracks"));
                write(QStringLiteral("play album [tracks]           play an album, range, list, or track"));
                write(QStringLiteral("queue album [tracks]          queue an album, range, list, or track"));
                write(QStringLiteral("queue                         show queue"));
                write(QStringLiteral("remove queue_items            remove queue numbers or ranges"));
                write(QStringLiteral("playqueue n                   start queue from item n"));
                write(QStringLiteral("clear/shuffle/reverse/dedupe  queue control"));
                write(QStringLiteral("pause/resume/toggle/next/stop playback control"));
                write(QStringLiteral("seek time|+seconds|-seconds   seek current track"));
                write(QStringLiteral("volume [0-100]                show or set volume"));
                write(QStringLiteral("status                        show current track, queue, volume"));
                write(QStringLiteral("playlists                     list/manage playlists"));
                write(QStringLiteral("folders                       list/add/remove library folders"));
                write(QStringLiteral("settings                      list/get/set/toggle settings"));
                write(QStringLiteral("absolute                      fetch/list/play/queue/download absolute audio"));
                write(QStringLiteral("cd                            scan/list/play/queue audio cd tracks"));
                write(QStringLiteral("update                        check/install/skip/toggle newer releases"));
                write(QStringLiteral("release notes                 list all github release notes newest first"));
                write(QStringLiteral("mode                          show or change save mode/gui"));
                write(QStringLiteral("scan                          rescan library"));
                write(QStringLiteral("gui                           restart normal gui"));
                write(QStringLiteral("quit                          close"));
                write(QStringLiteral("track selections: all, 3, 2-5, 5-2, 1,4,7"));
            }
            else if (commandMatches(command, "scan|rescan|refresh"))
            {
                if (!parts.isEmpty() && commandMatches(parts.first().toLower(), "absolute|abs|ai"))
                {
                    fetchAbsoluteAudio();
                }
                else if (!parts.isEmpty() && commandMatches(parts.first().toLower(), "cd|disc|cdda"))
                {
                    fetchCdAudio(parts.mid(1).join(QLatin1Char(' ')));
                }
                else
                {
                    scan();
                }
            }
            else if (commandMatches(command, "absolute|abs|ai"))
            {
                absoluteCommand(parts);
            }
            else if (commandMatches(command, "cd|disc|cdda"))
            {
                cdCommand(parts);
            }
            else if (commandMatches(command, "update|updates|version|newer"))
            {
                updateCommand(parts);
            }
            else if (commandMatches(command, "release|releases|notes|changelog"))
            {
                releaseNotesCommand();
            }
            else if (commandMatches(command, "playlists|playlist|pl"))
            {
                playlistCommand(parts);
            }
            else if (commandMatches(command, "folders|folder|dirs|dir"))
            {
                folderCommand(parts);
            }
            else if (commandMatches(command, "settings|setting|config|cfg"))
            {
                settingsCommand(parts);
            }
            else if (commandMatches(command, "set"))
            {
                if (parts.size() < 2 || !setSettingValue(parts.first(), parts.mid(1))) write(QStringLiteral("usage: set key value"));
            }
            else if (commandMatches(command, "get"))
            {
                if (parts.isEmpty()) listSettings(); else printSettingValue(parts.join(QLatin1Char(' ')));
            }
            else if (commandMatches(command, "toggle"))
            {
                toggleSetting(parts);
            }
            else if (commandMatches(command, "mode|savemode"))
            {
                if (commandMatches(command, "savemode")) parts.prepend(QStringLiteral("save"));
                modeCommand(parts);
            }
            else if (commandMatches(command, "albums|album|a|ls"))
            {
                listAlbums(parts.join(QLatin1Char(' ')));
            }
            else if (commandMatches(command, "tracks|track|t"))
            {
                listTracks(parts);
            }
            else if (commandMatches(command, "find|search|f|/"))
            {
                findText(parts.join(QLatin1Char(' ')));
            }
            else if (commandMatches(command, "play|p|playalbum|pa"))
            {
                doPlayOrQueue(parts, true);
            }
            else if (commandMatches(command, "queue|q|add|append|queuealbum|qa"))
            {
                doPlayOrQueue(parts, false);
            }
            else if (commandMatches(command, "clear|cq"))
            {
                player.clearQueue();
            }
            else if (commandMatches(command, "shuffle|shuf"))
            {
                player.shuffleQueue();
            }
            else if (commandMatches(command, "reverse|rev"))
            {
                player.reverseQueue();
            }
            else if (commandMatches(command, "dedupe|unique"))
            {
                player.dedupeQueue();
            }
            else if (commandMatches(command, "remove|rm|delete|del"))
            {
                removeQueueItems(parts);
            }
            else if (commandMatches(command, "playqueue|pq"))
            {
                if (parts.isEmpty())
                {
                    write(QStringLiteral("usage: playqueue queue_number"));
                    return;
                }

                bool ok = false;
                const int index = parseOneBased(parts.first(), &ok);

                if (!ok)
                {
                    write(QStringLiteral("usage: playqueue queue_number"));
                    return;
                }

                player.playQueueIndex(index);
            }
            else if (commandMatches(command, "pause"))
            {
                player.pause();
            }
            else if (commandMatches(command, "resume"))
            {
                player.resume();
            }
            else if (commandMatches(command, "toggle|space"))
            {
                player.toggle();
            }
            else if (commandMatches(command, "next|n|skip"))
            {
                player.next();
            }
            else if (commandMatches(command, "stop"))
            {
                player.stop();
            }
            else if (commandMatches(command, "seek|sk"))
            {
                seekCommand(parts);
            }
            else if (commandMatches(command, "volume|vol|v"))
            {
                if (parts.isEmpty())
                {
                    write(QStringLiteral("volume: %1").arg(int(player.volume() * 100.0 + 0.5)));
                    return;
                }

                bool ok = false;
                int value = parts.first().toInt(&ok);

                if (!ok)
                {
                    write(QStringLiteral("usage: volume 0-100"));
                    return;
                }

                value = qBound(0, value, 100);
                settings.volume = double(value) / 100.0;
                player.setVolume(settings.volume);
                saveSettings();
                write(QStringLiteral("volume: %1").arg(value));
            }
            else if (commandMatches(command, "status|s|now|current"))
            {
                status();
            }
            else if (commandMatches(command, "secret"))
            {
                secretCommand();
            }
            else if (commandMatches(command, "gui"))
            {
                modeCommand(QStringList{ QStringLiteral("gui") });
            }
            else if (commandMatches(command, "quit|exit|x"))
            {
                qApp->quit();
            }
            else if (!parts.isEmpty() && setSettingValue(command, parts))
            {
            }
            else
            {
                write(QStringLiteral("unknown command: %1").arg(command));
            }
        }
    };
}

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    LowercaseStandardButtonFilter lowercaseStandardButtons;
    app.installEventFilter(&lowercaseStandardButtons);
    QCoreApplication::setApplicationName(QStringLiteral(APP_NAME));
    QCoreApplication::setOrganizationName(QStringLiteral("rshc"));
    QCoreApplication::setOrganizationDomain(QStringLiteral("github.com/rshc/r-audio-player"));
    app.setWindowIcon(QIcon(QStringLiteral(":/icons/app.png")));

    QSettings legacySettings;
    PortablePaths::configureSettings();
    QSettings portableSettings;

    if (portableSettings.allKeys().isEmpty())
    {
        for (const QString& key : legacySettings.allKeys())
        {
            portableSettings.setValue(key, legacySettings.value(key));
        }

        portableSettings.sync();
    }

    const QString lockDir = PortablePaths::lockDir();
    QDir().mkpath(lockDir);
    QLockFile lock(QDir(lockDir).filePath(QStringLiteral("instance.lock")));
#ifdef _WIN32
    lock.setStaleLockTime(0);
#else
    lock.setStaleLockTime(1);
#endif

    if (!lock.tryLock(0))
    {
        return 0;
    }

    AppSettings settings;
    settings.load();
    const QStringList args = app.arguments();
    const bool explicitLowEndMode = args.contains(QStringLiteral("--low-end-mode"));
    const bool explicitGuiMode = args.contains(QStringLiteral("--gui-mode"));
    const bool lowEndMode = explicitLowEndMode || (!explicitGuiMode && settings.lowEndSaveMode && settings.savedInterfaceMode == QStringLiteral("lowend"));

    if (lowEndMode)
    {
        LowEndConsole window;
        window.show();
        const int result = app.exec();
        settings.load();
        const bool restartGuiMode = qApp->property("restartGuiMode").toBool();
        const bool restartMutilatedGuiMode = qApp->property("restartMutilatedGuiMode").toBool();
        const bool restartApp = qApp->property("restartAppRequested").toBool();
        lock.unlock();

        if (restartMutilatedGuiMode)
        {
            QProcess::startDetached(QCoreApplication::applicationFilePath(), QStringList{ QStringLiteral("--gui-mode"), QStringLiteral("--secret-gui") });
        }
        else if (restartGuiMode)
        {
            QProcess::startDetached(QCoreApplication::applicationFilePath(), QStringList{ QStringLiteral("--gui-mode") });
        }
        else if (restartApp)
        {
            QProcess::startDetached(QCoreApplication::applicationFilePath(), QStringList{});
        }

        return result;
    }

    if (settings.lowEndSaveMode)
    {
        settings.savedInterfaceMode = QStringLiteral("gui");
        settings.save();
    }

    SkinManager::apply(SkinManager::load(settings.skinName));

    MainWindow window(&settings);
    QScreen* screen = QGuiApplication::screenAt(QCursor::pos());

    if (!screen)
    {
        screen = QGuiApplication::primaryScreen();
    }

    if (screen)
    {
        const QRect available = screen->availableGeometry();
        window.resize(available.width() * 0.62, available.height() * 0.62);
        window.move(available.center() - window.rect().center());
    }

    window.show();
    const int result = app.exec();
    if (!qApp->property("settingsResetRequested").toBool())
    {
        settings.save();
    }
    const bool restartLowEndMode = qApp->property("restartLowEndMode").toBool();
    const bool restartApp = qApp->property("restartAppRequested").toBool();
    lock.unlock();

    if (restartLowEndMode)
    {
        QProcess::startDetached(QCoreApplication::applicationFilePath(), QStringList{ QStringLiteral("--low-end-mode") });
    }
    else if (restartApp)
    {
        QProcess::startDetached(QCoreApplication::applicationFilePath(), QStringList{});
    }

    return result;
}
