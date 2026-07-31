#pragma once

#include <QObject>
#include <QVector>
#include <QStringList>

#include "media/MediaTypes.h"

class LibraryScanner : public QObject
{
    Q_OBJECT
public:
    explicit LibraryScanner(QObject* parent = nullptr);

    void setIncludeIncompleteMetadata(bool enabled);
    void setRemoteTracks(const QVector<Track>& tracks);
    void setCdTracks(const QVector<Track>& tracks);
    void clearTransientTracks();
    void scan(const QStringList& roots);
    const QVector<Track>& tracks() const;
    const QVector<Album>& albums() const;
    const Track* trackById(int id) const;
    QVector<int> searchAlbums(const QString& query, bool extended = false) const;
    QVector<int> searchTracksInAlbum(int albumIndex, const QString& query, bool extended = false) const;

Q_SIGNALS:
    void scanFinished();

private:
    QVector<Track> allTracks;
    QVector<Album> allAlbums;
    QVector<Track> remoteTracks;
    QVector<Track> cdTracks;
    QVector<QString> basicTrackSearch;
    QVector<QString> extendedTrackSearch;
    QVector<QString> basicAlbumSearch;
    bool includeIncompleteMetadata = false;

    static bool isAudioFile(const QString& path);
    static Track readTrack(const QString& path, int id);
    void rebuildCombinedTracks();
    void rebuildAlbums();
    void rebuildSearchIndexes();
};
