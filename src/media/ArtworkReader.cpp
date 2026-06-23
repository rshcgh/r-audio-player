#include "media/ArtworkReader.h"

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>

#include <taglib/apefile.h>
#include <taglib/attachedpictureframe.h>
#include <taglib/flacfile.h>
#include <taglib/flacpicture.h>
#include <taglib/id3v2tag.h>
#include <taglib/mp4coverart.h>
#include <taglib/mp4file.h>
#include <taglib/mp4item.h>
#include <taglib/mp4tag.h>
#include <taglib/mpegfile.h>
#include <taglib/oggfile.h>
#include <taglib/tbytevector.h>
#include <taglib/vorbisfile.h>
#include <taglib/xiphcomment.h>

namespace
{
    QByteArray bytesFromVector(const TagLib::ByteVector& vector)
    {
        return QByteArray(vector.data(), static_cast<int>(vector.size()));
    }

    QPixmap pixmapFromBytes(const QByteArray& bytes, int size)
    {
        QPixmap pixmap;
        pixmap.loadFromData(bytes);

        if (pixmap.isNull() || size <= 0)
        {
            return pixmap;
        }

        return pixmap.scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }

#ifdef _WIN32
    std::wstring fileName(const QString& path)
    {
        return path.toStdWString();
    }
#else
    QByteArray fileName(const QString& path)
    {
        return QFile::encodeName(path);
    }
#endif

    QByteArray readMp3(const QString& path)
    {
#ifdef _WIN32
        TagLib::MPEG::File file(fileName(path).c_str());
#else
        const QByteArray name = fileName(path);
        TagLib::MPEG::File file(name.constData());
#endif
        if (!file.isValid() || !file.ID3v2Tag())
        {
            return {};
        }

        const TagLib::ID3v2::FrameList frames = file.ID3v2Tag()->frameListMap()["APIC"];

        for (TagLib::ID3v2::Frame* frame : frames)
        {
            auto* picture = dynamic_cast<TagLib::ID3v2::AttachedPictureFrame*>(frame);

            if (picture)
            {
                return bytesFromVector(picture->picture());
            }
        }

        return {};
    }

    QByteArray readFlac(const QString& path)
    {
#ifdef _WIN32
        TagLib::FLAC::File file(fileName(path).c_str());
#else
        const QByteArray name = fileName(path);
        TagLib::FLAC::File file(name.constData());
#endif
        if (!file.isValid())
        {
            return {};
        }

        const TagLib::List<TagLib::FLAC::Picture*>& pictures = file.pictureList();

        if (!pictures.isEmpty())
        {
            return bytesFromVector(pictures.front()->data());
        }

        return {};
    }

    QByteArray readOgg(const QString& path)
    {
#ifdef _WIN32
        TagLib::Ogg::Vorbis::File file(fileName(path).c_str());
#else
        const QByteArray name = fileName(path);
        TagLib::Ogg::Vorbis::File file(name.constData());
#endif
        if (!file.isValid() || !file.tag())
        {
            return {};
        }

        const TagLib::List<TagLib::FLAC::Picture*> pictures = file.tag()->pictureList();

        if (!pictures.isEmpty())
        {
            return bytesFromVector(pictures.front()->data());
        }

        return {};
    }

    QByteArray readMp4(const QString& path)
    {
#ifdef _WIN32
        TagLib::MP4::File file(fileName(path).c_str());
#else
        const QByteArray name = fileName(path);
        TagLib::MP4::File file(name.constData());
#endif
        if (!file.isValid() || !file.tag())
        {
            return {};
        }

        TagLib::MP4::ItemMap items = file.tag()->itemMap();
        auto it = items.find("covr");

        if (it == items.end())
        {
            return {};
        }

        const TagLib::MP4::CoverArtList covers = it->second.toCoverArtList();

        if (covers.isEmpty())
        {
            return {};
        }

        return bytesFromVector(covers.front().data());
    }

    QPixmap folderImage(const QString& path, int size)
    {
        const QFileInfo info(path);
        const QDir dir = info.dir();
        const QStringList names = {
            QStringLiteral("cover.jpg"),
            QStringLiteral("cover.png"),
            QStringLiteral("folder.jpg"),
            QStringLiteral("folder.png"),
            QStringLiteral("front.jpg"),
            QStringLiteral("front.png")
        };

        for (const QString& name : names)
        {
            const QString candidate = dir.filePath(name);

            if (QFileInfo::exists(candidate))
            {
                QPixmap pixmap(candidate);

                if (!pixmap.isNull())
                {
                    return size <= 0 ? pixmap : pixmap.scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                }
            }
        }

        return {};
    }
}

QPixmap ArtworkReader::read(const QString& path, int size, bool allowFolderFallback)
{
    const QString ext = QFileInfo(path).suffix().toLower();
    QByteArray bytes;

    if (ext == QStringLiteral("mp3"))
    {
        bytes = readMp3(path);
    }
    else if (ext == QStringLiteral("flac"))
    {
        bytes = readFlac(path);
    }
    else if (ext == QStringLiteral("ogg") || ext == QStringLiteral("oga"))
    {
        bytes = readOgg(path);
    }
    else if (ext == QStringLiteral("m4a") || ext == QStringLiteral("mp4") || ext == QStringLiteral("alac"))
    {
        bytes = readMp4(path);
    }

    QPixmap pixmap = pixmapFromBytes(bytes, size);

    if (!pixmap.isNull())
    {
        return pixmap;
    }

    if (allowFolderFallback)
    {
        pixmap = folderImage(path, size);

        if (!pixmap.isNull())
        {
            return pixmap;
        }
    }

    return {};
}
