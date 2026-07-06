#include "media/LibraryScanner.h"

#include <algorithm>
#include <QCollator>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QSet>
#include <QUrl>
#include <tuple>

#include <taglib/audioproperties.h>
#include <taglib/fileref.h>
#include <taglib/tag.h>
#include <taglib/taglib.h>
#include <taglib/tpropertymap.h>

namespace
{
    QString clean(QString value)
    {
        return value.simplified();
    }

    QString fromTag(const TagLib::String& value)
    {
        return QString::fromUtf8(value.to8Bit(true).c_str()).simplified();
    }

    QStringList splitArtists(const QString& artist)
    {
        QString normalized = artist;
        normalized.replace(QStringLiteral(";"), QStringLiteral(","));
        normalized.replace(QStringLiteral(" & "), QStringLiteral(","));
        QStringList parts;

        for (const QString& part : normalized.split(QChar(','), Qt::SkipEmptyParts))
        {
            const QString cleaned = part.simplified();

            if (!cleaned.isEmpty())
            {
                parts << cleaned;
            }
        }

        if (parts.isEmpty() && !artist.isEmpty())
        {
            parts << artist;
        }

        return parts;
    }

    QString propertyFirst(const TagLib::PropertyMap& properties, const QStringList& names)
    {
        for (const QString& name : names)
        {
            const QByteArray key = name.toUtf8().toUpper();
            const TagLib::String tagKey(key.constData(), TagLib::String::UTF8);
            const auto it = properties.find(tagKey);

            if (it != properties.end() && !it->second.isEmpty())
            {
                return fromTag(it->second.front());
            }
        }

        return {};
    }

    QString propertyLyrics(const TagLib::PropertyMap& properties)
    {
        QStringList chunks;
        for (const QString& name : { QStringLiteral("UNSYNCEDLYRICS"), QStringLiteral("UNSYNCED LYRICS"), QStringLiteral("LYRICS"), QStringLiteral("LYRIC") })
        {
            const QByteArray key = name.toUtf8().toUpper();
            const TagLib::String tagKey(key.constData(), TagLib::String::UTF8);
            const auto it = properties.find(tagKey);
            if (it == properties.end())
            {
                continue;
            }
            for (const TagLib::String& value : it->second)
            {
                const QString text = QString::fromUtf8(value.to8Bit(true).c_str()).trimmed();
                if (!text.isEmpty())
                {
                    chunks << text;
                }
            }
        }
        return chunks.join(QStringLiteral("\n")).trimmed();
    }

    unsigned int numberFromText(const QString& text)
    {
        const QRegularExpression re(QStringLiteral("^(\\d+)"));
        const QRegularExpressionMatch match = re.match(text.trimmed());

        if (match.hasMatch())
        {
            return match.captured(1).toUInt();
        }

        return 0;
    }

    TagLib::FileRef openRef(const QString& path)
    {
#ifdef _WIN32
        return TagLib::FileRef(reinterpret_cast<const wchar_t*>(path.utf16()), true, TagLib::AudioProperties::Average);
#else
        const QByteArray local = QFile::encodeName(path);
        return TagLib::FileRef(local.constData(), true, TagLib::AudioProperties::Average);
#endif
    }

    QString albumKey(const Track& track)
    {
        if (track.cdTrack)
        {
            return QStringLiteral("cd") + QChar(0x1f) + track.albumArtist.toCaseFolded() + QChar(0x1f) + track.album.toCaseFolded();
        }

        if (track.remoteSite)
        {
            return QStringLiteral("remote") + QChar(0x1f) + QString::number(track.releaseOrder) + QChar(0x1f) + track.album.toCaseFolded();
        }

        return QStringLiteral("local") + QChar(0x1f) + track.albumArtist.toCaseFolded() + QChar(0x1f) + track.album.toCaseFolded();
    }

    bool containsFolded(const QString& value, const QString& query)
    {
        return value.toCaseFolded().contains(query.toCaseFolded());
    }


    QString scanCacheKey(const QString& path)
    {
        return QStringLiteral("libraryScanCache/") + QString::fromLatin1(QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha1).toHex());
    }

    QJsonArray toJsonArray(const QStringList& values)
    {
        QJsonArray array;

        for (const QString& value : values)
        {
            array.append(value);
        }

        return array;
    }

    QStringList fromJsonStringArray(const QJsonArray& array)
    {
        QStringList values;

        for (const QJsonValue& value : array)
        {
            values << value.toString();
        }

        return values;
    }

    bool loadCachedTrack(const QString& path, const QFileInfo& info, int id, Track& track)
    {
        const QByteArray bytes = QSettings().value(scanCacheKey(info.absoluteFilePath())).toByteArray();

        if (bytes.isEmpty())
        {
            return false;
        }

        const QJsonObject object = QJsonDocument::fromJson(bytes).object();

        if (object.value(QStringLiteral("size")).toVariant().toLongLong() != info.size() || object.value(QStringLiteral("modified")).toVariant().toLongLong() != info.lastModified().toMSecsSinceEpoch())
        {
            return false;
        }

        track = Track{};
        track.id = id;
        track.discNo = object.value(QStringLiteral("discNo")).toInt();
        track.trackNo = object.value(QStringLiteral("trackNo")).toInt();
        track.durationMs = object.value(QStringLiteral("durationMs")).toVariant().toLongLong();
        track.album = object.value(QStringLiteral("album")).toString();
        track.albumArtist = object.value(QStringLiteral("albumArtist")).toString();
        track.title = object.value(QStringLiteral("title")).toString();
        track.path = path;
        track.artists = fromJsonStringArray(object.value(QStringLiteral("artists")).toArray());
        track.metadataComplete = object.value(QStringLiteral("metadataComplete")).toBool();
        track.metadata = fromJsonStringArray(object.value(QStringLiteral("metadata")).toArray());
        track.coverPath = object.value(QStringLiteral("coverPath")).toString();
        track.releaseDate = object.value(QStringLiteral("releaseDate")).toString();
        track.unsyncedLyrics = object.value(QStringLiteral("unsyncedLyrics")).toString();
        track.releaseOrder = object.value(QStringLiteral("releaseOrder")).toInt();
        track.remoteSite = object.value(QStringLiteral("remoteSite")).toBool();
        track.cdTrack = object.value(QStringLiteral("cdTrack")).toBool();
        return true;
    }

    void saveCachedTrack(const QFileInfo& info, const Track& track)
    {
        QJsonObject object;
        object.insert(QStringLiteral("size"), QString::number(info.size()));
        object.insert(QStringLiteral("modified"), QString::number(info.lastModified().toMSecsSinceEpoch()));
        object.insert(QStringLiteral("discNo"), int(track.discNo));
        object.insert(QStringLiteral("trackNo"), int(track.trackNo));
        object.insert(QStringLiteral("durationMs"), QString::number(track.durationMs));
        object.insert(QStringLiteral("album"), track.album);
        object.insert(QStringLiteral("albumArtist"), track.albumArtist);
        object.insert(QStringLiteral("title"), track.title);
        object.insert(QStringLiteral("artists"), toJsonArray(track.artists));
        object.insert(QStringLiteral("metadataComplete"), track.metadataComplete);
        object.insert(QStringLiteral("metadata"), toJsonArray(track.metadata));
        object.insert(QStringLiteral("coverPath"), track.coverPath);
        object.insert(QStringLiteral("releaseDate"), track.releaseDate);
        object.insert(QStringLiteral("unsyncedLyrics"), track.unsyncedLyrics);
        object.insert(QStringLiteral("releaseOrder"), track.releaseOrder);
        object.insert(QStringLiteral("remoteSite"), track.remoteSite);
        object.insert(QStringLiteral("cdTrack"), track.cdTrack);
        QSettings().setValue(scanCacheKey(info.absoluteFilePath()), QJsonDocument(object).toJson(QJsonDocument::Compact));
    }
}

LibraryScanner::LibraryScanner(QObject* parent) : QObject(parent)
{
}

const QVector<Track>& LibraryScanner::tracks() const
{
    return allTracks;
}

const QVector<Album>& LibraryScanner::albums() const
{
    return allAlbums;
}

void LibraryScanner::setRemoteTracks(const QVector<Track>& tracks)
{
    QHash<QString, Track> unique;
    QHash<QString, int> score;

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

    for (Track track : tracks)
    {
        track.remoteSite = true;
        QString titleKey = QFileInfo(QUrl(track.path).path()).completeBaseName().toCaseFolded();
        titleKey.remove(QRegularExpression(QStringLiteral("^\\d+\\s*[-._ ]*")));
        titleKey = titleKey.simplified();
        const QString key = track.albumArtist.toCaseFolded() + QChar(0x1f) + track.album.toCaseFolded() + QChar(0x1f) + QString::number(track.trackNo) + QChar(0x1f) + titleKey;
        const int candidateScore = qualityScore(track.path);

        if (!unique.contains(key) || score.value(key) < candidateScore)
        {
            unique.insert(key, track);
            score.insert(key, candidateScore);
        }
    }

    remoteTracks = unique.values();
    std::sort(remoteTracks.begin(), remoteTracks.end(), [](const Track& a, const Track& b) {
        return std::tie(a.releaseOrder, a.album, a.trackNo, a.title, a.path) < std::tie(b.releaseOrder, b.album, b.trackNo, b.title, b.path);
    });

    QVector<Track> locals;
    locals.reserve(allTracks.size());

    for (Track track : allTracks)
    {
        if (!track.remoteSite && !track.cdTrack)
        {
            track.id = locals.size();
            locals << track;
        }
    }

    allTracks = locals;

    for (int i = 0; i < remoteTracks.size(); ++i)
    {
        Track track = remoteTracks[i];
        track.id = allTracks.size();
        track.remoteSite = true;
        track.cdTrack = false;
        allTracks << track;
    }

    for (int i = 0; i < cdTracks.size(); ++i)
    {
        Track track = cdTracks[i];
        track.id = allTracks.size();
        track.remoteSite = false;
        track.cdTrack = true;
        allTracks << track;
    }

    rebuildAlbums();
    Q_EMIT scanFinished();
}

void LibraryScanner::setCdTracks(const QVector<Track>& tracks)
{
    cdTracks.clear();

    for (Track track : tracks)
    {
        track.remoteSite = false;
        track.cdTrack = true;
        cdTracks << track;
    }

    std::sort(cdTracks.begin(), cdTracks.end(), [](const Track& a, const Track& b) {
        return std::tie(a.album, a.discNo, a.trackNo, a.title, a.path) < std::tie(b.album, b.discNo, b.trackNo, b.title, b.path);
    });

    QVector<Track> locals;
    locals.reserve(allTracks.size());

    for (Track track : allTracks)
    {
        if (!track.remoteSite && !track.cdTrack)
        {
            track.id = locals.size();
            locals << track;
        }
    }

    allTracks = locals;

    for (Track track : remoteTracks)
    {
        track.id = allTracks.size();
        track.remoteSite = true;
        track.cdTrack = false;
        allTracks << track;
    }

    for (Track track : cdTracks)
    {
        track.id = allTracks.size();
        track.remoteSite = false;
        track.cdTrack = true;
        allTracks << track;
    }

    rebuildAlbums();
    Q_EMIT scanFinished();
}

void LibraryScanner::setIncludeIncompleteMetadata(bool enabled)
{
    includeIncompleteMetadata = enabled;
}

const Track* LibraryScanner::trackById(int id) const
{
    if (id < 0 || id >= allTracks.size())
    {
        return nullptr;
    }

    return &allTracks[id];
}

bool LibraryScanner::isAudioFile(const QString& path)
{
    const QString ext = QFileInfo(path).suffix().toLower();
    static const QSet<QString> extensions = {
        QStringLiteral("wav"),
        QStringLiteral("mp3"),
        QStringLiteral("flac"),
        QStringLiteral("ogg"),
        QStringLiteral("oga"),
        QStringLiteral("opus"),
        QStringLiteral("m4a"),
        QStringLiteral("mp4"),
        QStringLiteral("aac"),
        QStringLiteral("alac")
    };

    return extensions.contains(ext);
}

Track LibraryScanner::readTrack(const QString& path, int id)
{
    QFileInfo info(path);
    Track track;
    track.id = id;
    track.path = info.absoluteFilePath();
    track.title.clear();
    track.album.clear();
    track.albumArtist.clear();
    bool titleFromMetadata = false;
    bool artistFromMetadata = false;
    bool albumFromMetadata = false;

    TagLib::FileRef ref = openRef(track.path);

    if (!ref.isNull())
    {
        if (ref.tag())
        {
            TagLib::Tag* tag = ref.tag();
            const QString title = fromTag(tag->title());
            const QString album = fromTag(tag->album());
            const QString artist = fromTag(tag->artist());

            if (!title.isEmpty())
            {
                track.title = title;
                titleFromMetadata = true;
            }

            if (!album.isEmpty())
            {
                track.album = album;
                albumFromMetadata = true;
            }

            if (!artist.isEmpty())
            {
                track.artists = splitArtists(artist);
                track.albumArtist = artist;
                artistFromMetadata = true;
            }

            track.trackNo = tag->track();
        }

        if (ref.file())
        {
            const TagLib::PropertyMap props = ref.file()->properties();

            for (auto it = props.begin(); it != props.end(); ++it)
            {
                QStringList values;

                for (const TagLib::String& value : it->second)
                {
                    const QString text = fromTag(value);

                    if (!text.isEmpty())
                    {
                        values << text;
                    }
                }

                if (!values.isEmpty())
                {
                    track.metadata << QStringLiteral("tag.%1: %2").arg(fromTag(it->first).toLower(), values.join(QStringLiteral(", ")));
                }
            }

            const QString albumArtist = propertyFirst(props, { QStringLiteral("ALBUMARTIST"), QStringLiteral("ALBUM ARTIST"), QStringLiteral("ENSEMBLE") });
            const QString artist = propertyFirst(props, { QStringLiteral("ARTIST"), QStringLiteral("ARTISTS"), QStringLiteral("COMPOSER") });
            const QString disc = propertyFirst(props, { QStringLiteral("DISCNUMBER"), QStringLiteral("DISC") });
            const QString trackNo = propertyFirst(props, { QStringLiteral("TRACKNUMBER"), QStringLiteral("TRACK") });
            track.unsyncedLyrics = propertyLyrics(props);

            if (!albumArtist.isEmpty())
            {
                track.albumArtist = albumArtist;

                if (track.artists.isEmpty())
                {
                    track.artists = splitArtists(albumArtist);
                    artistFromMetadata = !track.artists.isEmpty();
                }
            }

            if (!artist.isEmpty())
            {
                track.artists = splitArtists(artist);
                artistFromMetadata = true;
            }

            if (track.discNo == 0)
            {
                track.discNo = numberFromText(disc);
            }

            if (track.trackNo == 0)
            {
                track.trackNo = numberFromText(trackNo);
            }
        }

        if (ref.audioProperties())
        {
#if TAGLIB_MAJOR_VERSION >= 2
            track.durationMs = ref.audioProperties()->lengthInMilliseconds();
#else
            track.durationMs = static_cast<qint64>(ref.audioProperties()->length()) * 1000;
#endif
            track.metadata << QStringLiteral("audio.length: %1").arg(formatDuration(track.durationMs));
            track.metadata << QStringLiteral("audio.bitrate: %1 kbps").arg(ref.audioProperties()->bitrate());
            track.metadata << QStringLiteral("audio.sample rate: %1 hz").arg(ref.audioProperties()->sampleRate());
            track.metadata << QStringLiteral("audio.channels: %1").arg(ref.audioProperties()->channels());
        }
    }

    track.metadata << QStringLiteral("file.name: %1").arg(info.fileName());
    track.metadata << QStringLiteral("file.path: %1").arg(QDir::toNativeSeparators(info.absoluteFilePath()));
    track.metadata << QStringLiteral("file.extension: %1").arg(info.suffix().toLower());
    track.metadata << QStringLiteral("file.size: %1 bytes").arg(info.size());
    track.metadata << QStringLiteral("file.modified: %1").arg(info.lastModified().toString(Qt::ISODate));
    track.releaseDate = propertyFirst(ref.file() ? ref.file()->properties() : TagLib::PropertyMap(), { QStringLiteral("DATE"), QStringLiteral("YEAR"), QStringLiteral("ORIGINALDATE"), QStringLiteral("RELEASEDATE") });

    if (track.releaseDate.isEmpty())
    {
        track.releaseDate = info.lastModified().toString(Qt::ISODate);
    }

    track.title = clean(track.title);
    track.album = clean(track.album);
    track.albumArtist = clean(track.albumArtist);

    const bool hasTitle = titleFromMetadata && !track.title.isEmpty();
    const bool hasArtist = artistFromMetadata && !track.artists.isEmpty();
    const bool singleLike = !albumFromMetadata || track.album.isEmpty() || track.album.compare(track.title, Qt::CaseInsensitive) == 0;
    const bool hasUsableTrackNumber = track.trackNo > 0 || singleLike;
    track.metadataComplete = hasTitle && hasArtist && hasUsableTrackNumber;

    if (track.title.isEmpty())
    {
        track.title = info.completeBaseName();
    }

    if (track.artists.isEmpty())
    {
        track.artists = { QStringLiteral("unknown artist") };
    }

    if (track.trackNo == 0 && singleLike)
    {
        track.trackNo = 1;
    }

    if (track.album.isEmpty())
    {
        track.album = track.title;
    }

    if (track.albumArtist.isEmpty())
    {
        track.albumArtist = track.displayArtist();
    }

    return track;
}

void LibraryScanner::scan(const QStringList& roots)
{
    allTracks.clear();
    allAlbums.clear();

    QSet<QString> seen;

    for (const QString& root : roots)
    {
        QDirIterator it(root, QDir::Files | QDir::NoSymLinks, QDirIterator::Subdirectories);

        while (it.hasNext())
        {
            const QString path = QFileInfo(it.next()).absoluteFilePath();

            if (!isAudioFile(path))
            {
                continue;
            }

            const QString canonical = QFileInfo(path).canonicalFilePath();
            const QString key = canonical.isEmpty() ? path : canonical;

            if (seen.contains(key))
            {
                continue;
            }

            Track track;
            QFileInfo info(path);

            if (!loadCachedTrack(path, info, allTracks.size(), track))
            {
                track = readTrack(path, allTracks.size());
                saveCachedTrack(info, track);
            }

            if (!includeIncompleteMetadata && !track.metadataComplete)
            {
                continue;
            }

            seen.insert(key);
            track.id = allTracks.size();
            allTracks.push_back(std::move(track));
        }
    }

    for (Track track : remoteTracks)
    {
        track.id = allTracks.size();
        track.remoteSite = true;
        track.cdTrack = false;
        allTracks.push_back(std::move(track));
    }

    for (Track track : cdTracks)
    {
        track.id = allTracks.size();
        track.remoteSite = false;
        track.cdTrack = true;
        allTracks.push_back(std::move(track));
    }

    rebuildAlbums();
    Q_EMIT scanFinished();
}

void LibraryScanner::rebuildAlbums()
{
    allAlbums.clear();
    QHash<QString, int> indexes;

    for (const Track& track : allTracks)
    {
        const QString key = albumKey(track);
        int albumIndex = indexes.value(key, -1);

        if (albumIndex < 0)
        {
            Album album;
            album.key = key;
            album.title = track.album;
            album.artists = { track.albumArtist };
            albumIndex = allAlbums.size();
            allAlbums.push_back(album);
            indexes.insert(key, albumIndex);
        }

        allAlbums[albumIndex].trackIds.push_back(track.id);
    }

    for (Album& album : allAlbums)
    {
        QSet<QString> artists;

        for (int id : album.trackIds)
        {
            const Track* track = trackById(id);

            if (track)
            {
                artists.insert(track->displayArtist().toCaseFolded());
            }
        }

        album.variousArtists = artists.size() > 1 && album.artists.value(0).compare(QStringLiteral("various artists"), Qt::CaseInsensitive) == 0;

        for (int id : album.trackIds)
        {
            const Track* track = trackById(id);

            if (!track)
            {
                continue;
            }

            album.remoteSite = album.remoteSite || track->remoteSite;
            album.cdTrack = album.cdTrack || track->cdTrack;

            if (album.coverPath.isEmpty())
            {
                album.coverPath = track->coverPath;
            }

            if (album.releaseDate.isEmpty() || (!track->releaseDate.isEmpty() && track->releaseDate < album.releaseDate))
            {
                album.releaseDate = track->releaseDate;
            }

            if (album.releaseOrder == 0 || (track->releaseOrder > 0 && track->releaseOrder < album.releaseOrder))
            {
                album.releaseOrder = track->releaseOrder;
            }
        }

        std::sort(album.trackIds.begin(), album.trackIds.end(), [this](int a, int b) {
            const Track& left = allTracks[a];
            const Track& right = allTracks[b];

            if (left.discNo != right.discNo)
            {
                return left.discNo < right.discNo;
            }

            if (left.trackNo != right.trackNo)
            {
                return left.trackNo < right.trackNo;
            }

            return QString::localeAwareCompare(left.title, right.title) < 0;
        });
    }

    std::sort(allAlbums.begin(), allAlbums.end(), [](const Album& a, const Album& b) {
        const QString left = a.displayArtist().toCaseFolded() + QChar(0x1f) + a.title.toCaseFolded();
        const QString right = b.displayArtist().toCaseFolded() + QChar(0x1f) + b.title.toCaseFolded();
        return left < right;
    });
}

QVector<int> LibraryScanner::searchAlbums(const QString& query, bool extended) const
{
    QVector<int> result;
    const QString q = query.simplified();

    for (int i = 0; i < allAlbums.size(); ++i)
    {
        const Album& album = allAlbums[i];

        if (q.isEmpty() || containsFolded(album.title, q) || containsFolded(album.displayArtist(), q))
        {
            result.push_back(i);
            continue;
        }

        for (int id : album.trackIds)
        {
            const Track& track = allTracks[id];

            bool match = containsFolded(track.title, q) || containsFolded(track.displayArtist(), q);

            if (!match && extended)
            {
                match = containsFolded(track.album, q) || containsFolded(track.albumArtist, q) || containsFolded(track.releaseDate, q) || containsFolded(track.path, q) || containsFolded(track.unsyncedLyrics, q);

                if (!match)
                {
                    for (const QString& meta : track.metadata)
                    {
                        if (containsFolded(meta, q))
                        {
                            match = true;
                            break;
                        }
                    }
                }
            }

            if (match)
            {
                result.push_back(i);
                break;
            }
        }
    }

    return result;
}

QVector<int> LibraryScanner::searchTracksInAlbum(int albumIndex, const QString& query, bool extended) const
{
    QVector<int> result;

    if (albumIndex < 0 || albumIndex >= allAlbums.size())
    {
        return result;
    }

    const QString q = query.simplified();
    const Album& album = allAlbums[albumIndex];

    for (int id : album.trackIds)
    {
        const Track& track = allTracks[id];

        bool match = q.isEmpty() || containsFolded(track.title, q) || containsFolded(track.displayArtist(), q) || containsFolded(track.album, q);

        if (!match && extended)
        {
            match = containsFolded(track.albumArtist, q) || containsFolded(track.releaseDate, q) || containsFolded(track.path, q) || containsFolded(track.unsyncedLyrics, q);

            if (!match)
            {
                for (const QString& meta : track.metadata)
                {
                    if (containsFolded(meta, q))
                    {
                        match = true;
                        break;
                    }
                }
            }
        }

        if (match)
        {
            result.push_back(id);
        }
    }

    return result;
}
