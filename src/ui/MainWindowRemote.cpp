#include "ui/MainWindow.h"

#include "media/AudioDecoder.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHash>
#include <QImage>
#include <QImageReader>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPair>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QUrl>
#include <QtConcurrent>

#include <algorithm>
#include <memory>
#include <tuple>

namespace
{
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
        return QStringLiteral("absolute/duration/") + QString::fromLatin1(QCryptographicHash::hash(url.toUtf8(), QCryptographicHash::Sha1).toHex());
    }

    QString normalizedDirPath(QString path)
    {
        path = QDir::fromNativeSeparators(QDir::cleanPath(path));

#if defined(_WIN32) || defined(__APPLE__)
        path = path.toLower();
#endif

        return path;
    }

    QString downloadDirForSettings(const AppSettings& settings)
    {
        const QString configured = settings.downloadLocation.trimmed();
        return configured.isEmpty() ? QCoreApplication::applicationDirPath() + QStringLiteral("/cache/downloads/absolute") : configured;
    }

    void moveDirectoryContents(const QString& from, const QString& to)
    {
        if (from.isEmpty() || to.isEmpty() || QDir::cleanPath(from) == QDir::cleanPath(to) || !QDir(from).exists())
        {
            return;
        }

        QDir().mkpath(to);
        QDir source(from);
        const QFileInfoList entries = source.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);

        for (const QFileInfo& entry : entries)
        {
            const QString target = QDir(to).filePath(entry.fileName());

            if (entry.isDir())
            {
                moveDirectoryContents(entry.absoluteFilePath(), target);
                QDir(entry.absoluteFilePath()).removeRecursively();
            }
            else
            {
                if (QFileInfo::exists(target))
                {
                    QFile::remove(target);
                }

                QFile::rename(entry.absoluteFilePath(), target);
            }
        }
    }
}

QString MainWindow::cachedCoverPathForUrl(const QString& url) const
{
    const QByteArray hash = QCryptographicHash::hash(url.toUtf8(), QCryptographicHash::Sha1).toHex();
    const QString suffix = QFileInfo(QUrl(url).path()).suffix().toLower();
    const QString extension = suffix.isEmpty() ? QStringLiteral("png") : suffix;
    const QString dir = QCoreApplication::applicationDirPath() + QStringLiteral("/cache/covers/absolute/thumbs");
    QDir().mkpath(dir);
    return QDir(dir).filePath(QString::fromLatin1(hash) + QLatin1Char('.') + extension);
}

QString MainWindow::fullCoverPathForUrl(const QString& url) const
{
    const QByteArray hash = QCryptographicHash::hash(url.toUtf8(), QCryptographicHash::Sha1).toHex();
    const QString suffix = QFileInfo(QUrl(url).path()).suffix().toLower();
    const QString extension = suffix.isEmpty() ? QStringLiteral("png") : suffix;
    const QString dir = QCoreApplication::applicationDirPath() + QStringLiteral("/cache/covers/absolute/full");
    QDir().mkpath(dir);
    return QDir(dir).filePath(QString::fromLatin1(hash) + QLatin1Char('.') + extension);
}

QString MainWindow::absoluteDownloadDir() const
{
    const QString configured = settings->downloadLocation.trimmed();
    const QString dir = configured.isEmpty() ? QCoreApplication::applicationDirPath() + QStringLiteral("/cache/downloads/absolute") : configured;
    QDir().mkpath(dir);
    return dir;
}

QString MainWindow::cachedAudioPathForUrl(const QString& url) const
{
    const QUrl qurl(url);
    QString name = qurl.fileName(QUrl::FullyDecoded);

    if (name.isEmpty())
    {
        const QByteArray hash = QCryptographicHash::hash(url.toUtf8(), QCryptographicHash::Sha1).toHex();
        const QString suffix = QFileInfo(qurl.path()).suffix().toLower();
        name = QString::fromLatin1(hash) + (suffix.isEmpty() ? QStringLiteral(".audio") : QLatin1Char('.') + suffix);
    }

    name.replace(QRegularExpression(QStringLiteral("[\\/:*?\"<>|]+")), QStringLiteral("_"));
    return QDir(absoluteDownloadDir()).filePath(name);
}

qint64 MainWindow::displayDurationMs(const Track& track) const
{
    if (track.durationMs > 0)
    {
        return track.durationMs;
    }

    if (!track.remoteSite || track.path.isEmpty())
    {
        return 0;
    }

    const qint64 cached = QSettings().value(durationCacheKey(track.path), 0).toLongLong();

    if (cached > 0)
    {
        return cached;
    }

    const QString local = remoteTrackLocalPath(track);

    if (!local.isEmpty())
    {
        const DecodedAudio decoded = AudioDecoder::decode(local);
        const qint64 duration = decoded.durationMs();
        saveRemoteTrackDuration(track.path, duration);
        return duration;
    }

    return 0;
}

void MainWindow::saveRemoteTrackDuration(const QString& url, qint64 durationMs) const
{
    if (url.isEmpty() || durationMs <= 0)
    {
        return;
    }

    QSettings().setValue(durationCacheKey(url), durationMs);
}

QString MainWindow::remoteTrackLocalPath(const Track& track) const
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

bool MainWindow::remoteTrackDownloaded(const Track& track) const
{
    return !remoteTrackLocalPath(track).isEmpty();
}

bool MainWindow::remoteAlbumDownloaded(const Album& album) const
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

Track MainWindow::playableTrack(const Track& track) const
{
    Track result = track;
    const QString local = remoteTrackLocalPath(track);

    if (!local.isEmpty())
    {
        result.path = local;
        result.metadata << QStringLiteral("remote source: %1").arg(track.path);
    }

    return result;
}

bool MainWindow::trackIsLooseLibraryRootFile(const Track& track) const
{
    if (track.remoteSite || track.path.isEmpty())
    {
        return false;
    }

    const QString trackDir = normalizedDirPath(QFileInfo(track.path).absolutePath());

    for (const QString& folder : settings->folders)
    {
        if (trackDir == normalizedDirPath(folder))
        {
            return true;
        }
    }

    return false;
}

void MainWindow::requestCoverCache(const QString& url)
{
    if (url.isEmpty() || pendingCoverDownloads.contains(url))
    {
        return;
    }

    pendingCoverDownloads.insert(url);
    QNetworkRequest request{QUrl(url)};
    request.setRawHeader("User-Agent", "r audio player");
    QNetworkReply* reply = network.get(request);
    QObject::connect(reply, &QNetworkReply::finished, this, [this, reply, url] {
        pendingCoverDownloads.remove(url);
        const QByteArray bytes = reply->readAll();
        reply->deleteLater();
        QImage image;

        if (!image.loadFromData(bytes))
        {
            if (pendingAudioDownloads.isEmpty() && pendingCoverDownloads.isEmpty())
            {
                setAbsoluteFetching(false);
            }

            return;
        }

        const int target = qBound(96, settings->albumCoverSize * 4, 256);
        image = image.scaled(target, target, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        image.save(cachedCoverPathForUrl(url));

        const Track current = player.currentTrack();
        if (current.coverPath == url)
        {
            currentCover = QPixmap::fromImage(image);
            refreshCurrentTrackPresentation();
        }

        if (albums)
        {
            albums->setProperty("visibleAlbumIconSignature", QString());
        }

        refreshVisibleAlbumIcons();

        if (pendingAudioDownloads.isEmpty() && pendingCoverDownloads.isEmpty())
        {
            setAbsoluteFetching(false);
        }
    });
}

void MainWindow::requestFullCoverThenShow(const QString& url)
{
    if (url.isEmpty())
    {
        showCoverWindow();
        return;
    }

    const QString fullPath = fullCoverPathForUrl(url);

    if (QFileInfo::exists(fullPath))
    {
        QPixmap full(fullPath);

        if (!full.isNull())
        {
            currentCover = full;
        }

        showCoverWindow();
        return;
    }

    setAbsoluteFetching(true);
    pendingCoverDownloads.insert(url);
    QNetworkRequest request{QUrl(url)};
    request.setRawHeader("User-Agent", "r audio player");
    QNetworkReply* reply = network.get(request);
    QObject::connect(reply, &QNetworkReply::finished, this, [this, reply, url, fullPath] {
        pendingCoverDownloads.remove(url);
        const QByteArray bytes = reply->readAll();
        reply->deleteLater();

        if (!bytes.isEmpty())
        {
            QFile file(fullPath);

            if (file.open(QIODevice::WriteOnly))
            {
                file.write(bytes);
            }

            QPixmap full;
            full.loadFromData(bytes);

            if (!full.isNull())
            {
                currentCover = full;
            }
        }
        else if (!currentCover.isNull())
        {
            currentCover.save(fullPath);
        }

        if (pendingAudioDownloads.isEmpty() && pendingCoverDownloads.isEmpty())
        {
            setAbsoluteFetching(false);
        }

        showCoverWindow();
    });
}

void MainWindow::downloadAbsoluteTrack(int id, bool showOverlay)
{
    const Track* track = library.trackById(id);

    if (!track || !track->remoteSite || track->path.isEmpty())
    {
        return;
    }

    const QString target = cachedAudioPathForUrl(track->path);

    if (QFileInfo::exists(target) || pendingAudioDownloads.contains(track->path))
    {
        scheduleAbsoluteDownloadRefresh();
        return;
    }

    pendingAudioDownloads.insert(track->path);

    if (showOverlay)
    {
        setAbsoluteFetching(true);
    }

    QNetworkRequest request{QUrl(track->path)};
    request.setRawHeader("User-Agent", "r audio player");
    auto output = std::make_shared<QSaveFile>(target);

    if (!output->open(QIODevice::WriteOnly))
    {
        pendingAudioDownloads.remove(track->path);
        scheduleAbsoluteDownloadRefresh();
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
        pendingAudioDownloads.remove(url);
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

        if (downloaded)
        {
            auto* watcher = new QFutureWatcher<qint64>(this);
            QObject::connect(watcher, &QFutureWatcher<qint64>::finished, this, [this, watcher, url] {
                saveRemoteTrackDuration(url, watcher->result());
                watcher->deleteLater();
            });
            watcher->setFuture(QtConcurrent::run([target] {
                return AudioDecoder::decode(target).durationMs();
            }));
        }

        scheduleAbsoluteDownloadRefresh();

        if (pendingAudioDownloads.isEmpty() && pendingCoverDownloads.isEmpty())
        {
            setAbsoluteFetching(false);
        }
    });
}

void MainWindow::removeAbsoluteTrackDownload(int id)
{
    const Track* track = library.trackById(id);

    if (!track || !track->remoteSite)
    {
        return;
    }

    QFile::remove(cachedAudioPathForUrl(track->path));

    for (const QString& line : track->metadata)
    {
        if (line.startsWith(QStringLiteral("audio alternate: ")))
        {
            QFile::remove(cachedAudioPathForUrl(line.mid(QStringLiteral("audio alternate: ").size()).trimmed()));
        }
    }

    scheduleAbsoluteDownloadRefresh();
}

void MainWindow::toggleAbsoluteTrackDownload(int id)
{
    const Track* track = library.trackById(id);

    if (!track || !track->remoteSite)
    {
        return;
    }

    if (remoteTrackDownloaded(*track))
    {
        removeAbsoluteTrackDownload(id);
    }
    else
    {
        downloadAbsoluteTrack(id, true);
    }
}

void MainWindow::downloadAbsoluteAlbum(int albumIndex)
{
    if (albumIndex < 0 || albumIndex >= library.albums().size())
    {
        return;
    }

    const Album& album = library.albums()[albumIndex];

    if (!album.remoteSite)
    {
        return;
    }

    setAbsoluteFetching(true);

    for (int id : album.trackIds)
    {
        downloadAbsoluteTrack(id, false);
    }

    if (!album.coverPath.isEmpty() && !QFileInfo::exists(fullCoverPathForUrl(album.coverPath)))
    {
        QNetworkRequest request{QUrl(album.coverPath)};
        request.setRawHeader("User-Agent", "r audio player");
        QNetworkReply* reply = network.get(request);
        pendingCoverDownloads.insert(album.coverPath);
        QObject::connect(reply, &QNetworkReply::finished, this, [this, reply, url = album.coverPath] {
            pendingCoverDownloads.remove(url);
            const QByteArray bytes = reply->readAll();
            reply->deleteLater();

            if (!bytes.isEmpty())
            {
                QFile full(fullCoverPathForUrl(url));

                if (full.open(QIODevice::WriteOnly))
                {
                    full.write(bytes);
                }
            }

            if (albums)
            {
                albums->setProperty("visibleAlbumIconSignature", QString());
            }

            refreshVisibleAlbumIcons();

            if (pendingAudioDownloads.isEmpty() && pendingCoverDownloads.isEmpty())
            {
                setAbsoluteFetching(false);
            }
        });
    }

    scheduleAbsoluteDownloadRefresh();

    if (pendingAudioDownloads.isEmpty() && pendingCoverDownloads.isEmpty())
    {
        setAbsoluteFetching(false);
    }
}

void MainWindow::removeAbsoluteAlbumDownload(int albumIndex)
{
    if (albumIndex < 0 || albumIndex >= library.albums().size())
    {
        return;
    }

    const Album& album = library.albums()[albumIndex];

    if (!album.remoteSite)
    {
        return;
    }

    for (int id : album.trackIds)
    {
        removeAbsoluteTrackDownload(id);
    }

    if (!album.coverPath.isEmpty())
    {
        QFile::remove(fullCoverPathForUrl(album.coverPath));
    }

    scheduleAbsoluteDownloadRefresh();
}

void MainWindow::toggleAbsoluteAlbumDownload(int albumIndex)
{
    if (albumIndex < 0 || albumIndex >= library.albums().size())
    {
        return;
    }

    const Album& album = library.albums()[albumIndex];

    if (remoteAlbumDownloaded(album))
    {
        removeAbsoluteAlbumDownload(albumIndex);
    }
    else
    {
        downloadAbsoluteAlbum(albumIndex);
    }
}

void MainWindow::fetchAbsoluteAudio()
{
    const int token = ++absoluteFetchGeneration;
    setAbsoluteFetching(true);
    library.setRemoteTracks({});
    QNetworkRequest request{QUrl(QStringLiteral("https://absoluteincomprehension.com/audio"))};
    request.setRawHeader("User-Agent", "r audio player");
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
            setAbsoluteFetching(false);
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
            const QString href = match.captured(1).trimmed();
            const QString title = htmlText(match.captured(2));
            const QString url = makeAbsolute(href);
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
            library.setRemoteTracks(parseAbsoluteAudioPage(bytes));
            setAbsoluteFetching(false);
            return;
        }

        auto remaining = std::make_shared<int>(releases.size());
        auto collected = std::make_shared<QVector<Track>>();

        for (int i = 0; i < releases.size(); ++i)
        {
            const QString releaseUrl = releases[i].first;
            const QString releaseTitle = releases[i].second;
            QNetworkRequest pageRequest{QUrl(releaseUrl)};
            pageRequest.setRawHeader("User-Agent", "r audio player");
            QNetworkReply* reply = network.get(pageRequest);

            QObject::connect(reply, &QNetworkReply::finished, this, [this, reply, releaseUrl, releaseTitle, i, token, remaining, collected] {
                const QByteArray page = reply->readAll();
                reply->deleteLater();

                if (token == absoluteFetchGeneration && !page.isEmpty())
                {
                    QVector<Track> pageTracks = parseAbsoluteReleasePage(page, releaseUrl, releaseTitle, i + 1);

                    for (Track track : pageTracks)
                    {
                        collected->append(track);
                    }
                }

                --(*remaining);

                if (*remaining == 0 && token == absoluteFetchGeneration)
                {
                    QHash<QString, Track> best;
                    QHash<QString, int> bestScore;
                    auto qualityScore = [](const QString& path) {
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
                    };

                    for (const Track& track : *collected)
                    {
                        QString key = track.albumArtist.toCaseFolded() + QChar(0x1f) + track.album.toCaseFolded() + QChar(0x1f) + QString::number(track.trackNo) + QChar(0x1f) + QFileInfo(QUrl(track.path).path()).completeBaseName().toCaseFolded();
                        const int score = qualityScore(track.path);

                        if (!best.contains(key) || bestScore.value(key) < score)
                        {
                            best.insert(key, track);
                            bestScore.insert(key, score);
                        }
                    }

                    QVector<Track> tracks = best.values();
                    std::sort(tracks.begin(), tracks.end(), [](const Track& a, const Track& b) {
                        return std::tie(a.releaseOrder, a.album, a.trackNo, a.title) < std::tie(b.releaseOrder, b.album, b.trackNo, b.title);
                    });

                    for (int j = 0; j < tracks.size(); ++j)
                    {
                        tracks[j].id = j;
                    }

                    library.setRemoteTracks(tracks);

                    if (pendingCoverDownloads.isEmpty())
                    {
                        setAbsoluteFetching(false);
                    }
                }
            });
        }
    });
}

QVector<Track> MainWindow::parseAbsoluteAudioPage(const QByteArray&) const
{
    return {};
}

QVector<Track> MainWindow::parseAbsoluteReleasePage(const QByteArray& bytes, const QString& releaseUrl, const QString& releaseTitleFallback, int releaseOrder) const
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

    auto qualityScore = [](const QString& filename) {
        const QString ext = QFileInfo(QUrl(filename).path()).suffix().toLower();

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
    QString firstImage;
    QRegularExpression imageRe(QStringLiteral("<img[^>]+src=[\\\"']([^\\\"']+)[\\\"']"), QRegularExpression::CaseInsensitiveOption);
    auto images = imageRe.globalMatch(html);

    while (images.hasNext())
    {
        const QString url = absoluteUrl(images.next().captured(1));
        const QString file = decodedFileName(url).toLower();

        if (firstImage.isEmpty())
        {
            firstImage = url;
        }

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
        const QString numberedName = QStringLiteral("%1 %2").arg(line.number, 2, 10, QChar('0')).arg(visibleName);
        line.fileName = numberedName;
        line.title = displayFromFile(numberedName);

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
            const QStringList candidates = {
                line.fileName,
                QStringLiteral("%1 %2").arg(line.number).arg(displayFromFile(line.fileName) + QLatin1Char('.') + QFileInfo(line.fileName).suffix()),
                unnumbered
            };

            for (const QString& candidate : candidates)
            {
                if (candidate.trimmed().isEmpty())
                {
                    continue;
                }

                const QByteArray encoded = QUrl::toPercentEncoding(candidate.trimmed(), QByteArray(), QByteArray("/"));
                const QString generated = uploadBase + QString::fromLatin1(encoded);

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
            line.fileName = decodedFileName(urls[i]);
            line.title = displayFromFile(line.fileName);
            lines << line;
        }
    }

    QHash<QString, Track> bestTracks;
    QHash<QString, int> bestQuality;

    for (int i = 0; i < lines.size(); ++i)
    {
        const TrackLine& line = lines[i];
        QString chosen;
        const QString wantedKey = titleKey(line.fileName);

        for (const QString& url : urls)
        {
            const QString name = decodedFileName(url);
            const QString nameKey = titleKey(name);

            if (nameKey == wantedKey || name.contains(line.fileName, Qt::CaseInsensitive) || line.fileName.contains(name, Qt::CaseInsensitive))
            {
                if (chosen.isEmpty() || qualityScore(url) > qualityScore(chosen))
                {
                    chosen = url;
                }
            }
        }

        if (chosen.isEmpty() && i < urls.size())
        {
            chosen = urls[i];
        }

        if (chosen.isEmpty())
        {
            continue;
        }

        const QString key = QString::number(line.number) + QChar(0x1f) + wantedKey;
        const int score = qualityScore(chosen);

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

        if (!coverUrl.isEmpty())
        {
            track.metadata << QStringLiteral("cover: %1").arg(coverUrl);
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

void MainWindow::migrateAbsoluteDownloads(const AppSettings& from, const AppSettings& to) const
{
    const QString target = downloadDirForSettings(to);
    QStringList sources;
    sources << downloadDirForSettings(from);
    sources << QCoreApplication::applicationDirPath() + QStringLiteral("/cache/absolute/downloads");
    sources << QCoreApplication::applicationDirPath() + QStringLiteral("/cache/absolute");

    for (const QString& source : sources)
    {
        moveDirectoryContents(source, target);
    }
}
