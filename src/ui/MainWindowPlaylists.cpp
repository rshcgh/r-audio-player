#include "ui/MainWindow.h"
#include "ui/PlaylistTrackTreeWidget.h"
#include "app/PortablePaths.h"

#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDropEvent>
#include <QFile>
#include <QFileInfo>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidgetItem>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

namespace
{
    QVector<int> idsFromMimeData(const QMimeData* mime, const char* format)
    {
        QVector<int> ids;

        if (!mime || !mime->hasFormat(format))
        {
            return ids;
        }

        const QByteArray data = mime->data(format);
        const QList<QByteArray> parts = data.split(',');

        for (const QByteArray& part : parts)
        {
            bool ok = false;
            const int id = QString::fromUtf8(part).toInt(&ok);

            if (ok)
            {
                ids << id;
            }
        }

        return ids;
    }
}

QVector<Track> MainWindow::tracksFromPlaylistDrop(const QDropEvent* event) const
{
    QVector<Track> result;
    QSet<int> seen;

    const auto appendTrack = [&](int id) {
        const Track* track = library.trackById(id);

        if (track && !seen.contains(id))
        {
            result << *track;
            seen.insert(id);
        }
    };

    const auto appendAlbum = [&](int albumIndex) {
        if (albumIndex < 0 || albumIndex >= library.albums().size())
        {
            return;
        }

        for (int id : library.searchTracksInAlbum(albumIndex, QString()))
        {
            appendTrack(id);
        }
    };

    const QMimeData* mime = event ? event->mimeData() : nullptr;

    for (int id : idsFromMimeData(mime, "application/x-r-audio-player-tracks"))
    {
        appendTrack(id);
    }

    if (!result.isEmpty())
    {
        return result;
    }

    for (int albumIndex : idsFromMimeData(mime, "application/x-r-audio-player-albums"))
    {
        appendAlbum(albumIndex);
    }

    if (!result.isEmpty())
    {
        return result;
    }

    if (event && event->source() == tracks)
    {
        for (int id : orderedSelectedTrackIds())
        {
            appendTrack(id);
        }
    }
    else if (event && event->source() == albums)
    {
        for (int albumIndex : orderedSelectedAlbumIndexes())
        {
            appendAlbum(albumIndex);
        }
    }

    return result;
}

QVector<int> MainWindow::orderedSelectedTrackIds() const
{
    QVector<int> result;
    QSet<int> selected;

    if (!tracks)
    {
        return result;
    }

    for (QTreeWidgetItem* item : tracks->selectedItems())
    {
        selected.insert(item->data(0, Qt::UserRole).toInt());
    }

    for (int id : selectedTrackOrder)
    {
        if (selected.contains(id) && !result.contains(id))
        {
            result << id;
        }
    }

    for (int row = 0; row < tracks->topLevelItemCount(); ++row)
    {
        QTreeWidgetItem* item = tracks->topLevelItem(row);
        const int id = item ? item->data(0, Qt::UserRole).toInt() : -1;

        if (selected.contains(id) && !result.contains(id))
        {
            result << id;
        }
    }

    return result;
}

QVector<int> MainWindow::orderedSelectedAlbumIndexes() const
{
    QVector<int> result;
    QSet<int> selected;

    if (!albums)
    {
        return result;
    }

    for (QListWidgetItem* item : albums->selectedItems())
    {
        selected.insert(item->data(Qt::UserRole).toInt());
    }

    for (int index : selectedAlbumOrder)
    {
        if (selected.contains(index) && !result.contains(index))
        {
            result << index;
        }
    }

    for (int row = 0; row < albums->count(); ++row)
    {
        QListWidgetItem* item = albums->item(row);
        const int index = item ? item->data(Qt::UserRole).toInt() : -1;

        if (selected.contains(index) && !result.contains(index))
        {
            result << index;
        }
    }

    return result;
}

QVector<Track> MainWindow::selectedPlaylistSourceTracks() const
{
    QVector<Track> result;
    QSet<int> seen;

    const auto appendTracks = [this, &result, &seen] {
        for (int id : orderedSelectedTrackIds())
        {
            const Track* track = library.trackById(id);

            if (track && !seen.contains(id))
            {
                result << *track;
                seen.insert(id);
            }
        }
    };

    const auto appendAlbums = [this, &result, &seen] {
        for (int albumIndex : orderedSelectedAlbumIndexes())
        {
            if (albumIndex < 0 || albumIndex >= library.albums().size())
            {
                continue;
            }

            for (int id : library.searchTracksInAlbum(albumIndex, QString()))
            {
                const Track* track = library.trackById(id);

                if (track && !seen.contains(id))
                {
                    result << *track;
                    seen.insert(id);
                }
            }
        }
    };

    if (recentSelectionSource == SelectionSource::Tracks)
    {
        appendTracks();

        if (!result.isEmpty())
        {
            return result;
        }
    }
    else if (recentSelectionSource == SelectionSource::Albums)
    {
        appendAlbums();

        if (!result.isEmpty())
        {
            return result;
        }
    }

    appendTracks();
    appendAlbums();
    return result;
}

void MainWindow::appendTracksToSelectedPlaylist(const QVector<Track>& tracksToAdd)
{
    if (tracksToAdd.isEmpty())
    {
        return;
    }

    QString path = selectedPlaylistPath();

    if (path.isEmpty())
    {
        QDir dir(playlistDir());
        QString name = QStringLiteral("new playlist");
        int suffix = 2;

        while (QFileInfo::exists(dir.filePath(name + QStringLiteral(".m3u8"))))
        {
            name = QStringLiteral("new playlist %1").arg(suffix++);
        }

        path = dir.filePath(name + QStringLiteral(".m3u8"));
        QFile created(path);

        if (!created.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
        {
            return;
        }

        created.write("#EXTM3U\n");
        created.close();
        populatePlaylists();

        if (playlists)
        {
            const int index = playlists->findText(name);

            if (index >= 0)
            {
                playlists->setCurrentIndex(index);
            }
        }
    }

    QSet<QString> existing;
    QFile readFile(path);

    if (readFile.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        while (!readFile.atEnd())
        {
            const QString line = QString::fromUtf8(readFile.readLine()).trimmed();

            if (!line.isEmpty() && !line.startsWith(QLatin1Char('#')))
            {
                existing.insert(line);
            }
        }
    }

    QFile file(path);

    if (!file.open(QIODevice::Append | QIODevice::Text))
    {
        return;
    }

    for (const Track& track : tracksToAdd)
    {
        if (track.path.isEmpty() || existing.contains(track.path))
        {
            continue;
        }

        file.write(track.path.toUtf8());
        file.write("\n");
        existing.insert(track.path);
    }

    file.flush();
    file.close();
    populatePlaylistTracks();
}

void MainWindow::playTracks(const QVector<Track>& items, int startIndex)
{
    if (items.isEmpty())
    {
        return;
    }

    const int start = qBound(0, startIndex, items.size() - 1);
    clearActivePlaylistPlayback();
    activePlaylistTrackIds.reserve(items.size());
    activePlaylistTracks.reserve(items.size());

    for (const Track& track : items)
    {
        activePlaylistTrackIds << track.id;
        activePlaylistTracks << track;
    }

    activePlaylistCurrentIndex = start;
    player.clearQueue();
    currentTrackId = items[start].id;
    player.playNow(playableTrack(items[start]));

    for (int i = start + 1; i < items.size(); ++i)
    {
        enqueueTrackId(items[i].id, false);
    }
}

QString MainWindow::playlistDir() const
{
    const QString dir = PortablePaths::playlistsDir();
    QDir().mkpath(dir);
    return dir;
}

QString MainWindow::selectedPlaylistPath() const
{
    if (!playlists || playlists->currentText().isEmpty())
    {
        return {};
    }

    return QDir(playlistDir()).filePath(playlists->currentText() + QStringLiteral(".m3u8"));
}

Track MainWindow::trackForPath(const QString& path) const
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

void MainWindow::populatePlaylists()
{
    if (!playlists)
    {
        return;
    }

    const QString keep = playlists->currentText();
    const QSignalBlocker block(playlists);
    playlists->clear();
    QDir dir(playlistDir());
    const QFileInfoList files = dir.entryInfoList({ QStringLiteral("*.m3u"), QStringLiteral("*.m3u8") }, QDir::Files, QDir::Name);

    for (const QFileInfo& file : files)
    {
        playlists->addItem(file.completeBaseName());
    }

    const int index = playlists->findText(keep);

    if (index >= 0)
    {
        playlists->setCurrentIndex(index);
    }

    populatePlaylistTracks();
}

void MainWindow::populatePlaylistTracks()
{
    if (!playlistTracks)
    {
        return;
    }

    playlistTracks->setUpdatesEnabled(false);
    playlistTracks->clear();
    const QString path = selectedPlaylistPath();
    static_cast<PlaylistTrackTreeWidget*>(playlistTracks)->setHintText(path.isEmpty() ? QStringLiteral("drag here") : QStringLiteral("[empty]"));
    QFile file(path);

    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        playlistTracks->setUpdatesEnabled(true);
        playlistTracks->viewport()->update();
        return;
    }

    QVector<Track> tracksInPlaylist;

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
            tracksInPlaylist << track;
        }
    }

    const int numberWidth = qMax(1, QString::number(qMax(1, tracksInPlaylist.size())).size());

    for (int i = 0; i < tracksInPlaylist.size(); ++i)
    {
        const Track& track = tracksInPlaylist[i];
        auto* item = new QTreeWidgetItem(playlistTracks);
        item->setText(0, QStringLiteral("%1").arg(i + 1, numberWidth, 10, QChar('0')));
        item->setText(1, QStringLiteral("%1 - %2").arg(track.title, track.displayArtist()));
        item->setText(2, formatDuration(displayDurationMs(track)));
        item->setTextAlignment(0, Qt::AlignLeft | Qt::AlignVCenter);
        item->setTextAlignment(1, Qt::AlignLeft | Qt::AlignVCenter);
        item->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
        item->setTextAlignment(3, Qt::AlignLeft | Qt::AlignVCenter);
        item->setData(0, Qt::UserRole, track.id);
    }

    playlistTracks->setUpdatesEnabled(true);
    playlistTracks->viewport()->update();
    playlistTracks->updateGeometry();
    refreshAuxiliaryPanelLayout();
}

void MainWindow::createPlaylist()
{
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("playlist"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* name = new QLineEdit(&dialog);
    name->setPlaceholderText(QStringLiteral("playlist name"));
    name->setText(QStringLiteral("new playlist"));
    auto* includeCurrent = new QCheckBox(QStringLiteral("add current track or queue"), &dialog);
    includeCurrent->setProperty("readable", true);
    includeCurrent->setChecked(true);
    auto* hint = new QLabel(QStringLiteral("create an empty playlist, or start it from the current queue/current track"), &dialog);
    hint->setWordWrap(true);
    hint->setProperty("formSignifier", true);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("create"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("cancel"));
    layout->addWidget(hint);
    layout->addWidget(name);
    layout->addWidget(includeCurrent);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    refreshBackground(&dialog);

    if (dialog.exec() != QDialog::Accepted)
    {
        return;
    }

    const QString playlistName = name->text().trimmed();

    if (playlistName.isEmpty())
    {
        return;
    }

    QFile file(QDir(playlistDir()).filePath(playlistName + QStringLiteral(".m3u8")));

    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
    {
        QMessageBox::warning(this, QStringLiteral("playlist"), QStringLiteral("could not create playlist"));
        return;
    }

    file.write("#EXTM3U\n");

    if (includeCurrent->isChecked())
    {
        QVector<Track> items = player.queue();

        if (items.isEmpty() && !player.currentTrack().path.isEmpty())
        {
            items << player.currentTrack();
        }

        for (const Track& track : items)
        {
            file.write(track.path.toUtf8());
            file.write("\n");
        }
    }

    file.flush();
    file.close();
    populatePlaylists();
    const int index = playlists->findText(playlistName);

    if (index >= 0)
    {
        playlists->setCurrentIndex(index);
        populatePlaylistTracks();
    }
}

void MainWindow::saveQueueAsPlaylist()
{
    QVector<Track> items = selectedPlaylistSourceTracks();

    if (items.isEmpty())
    {
        items = player.queue();
    }

    if (items.isEmpty() && !player.currentTrack().path.isEmpty())
    {
        items << player.currentTrack();
    }

    bool ok = false;
    const QString suggested = playlists && !playlists->currentText().isEmpty() ? playlists->currentText() : QStringLiteral("new playlist");
    const QString name = QInputDialog::getText(this, QStringLiteral("playlist"), QStringLiteral("playlist name"), QLineEdit::Normal, suggested, &ok).trimmed();

    if (!ok || name.isEmpty())
    {
        return;
    }

    QFile file(QDir(playlistDir()).filePath(name + QStringLiteral(".m3u8")));

    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
    {
        QMessageBox::warning(this, QStringLiteral("playlist"), QStringLiteral("could not save playlist"));
        return;
    }

    file.write("#EXTM3U\n");

    for (const Track& track : items)
    {
        file.write(track.path.toUtf8());
        file.write("\n");
    }

    file.flush();
    file.close();
    populatePlaylists();
    const int index = playlists->findText(name);

    if (index >= 0)
    {
        playlists->setCurrentIndex(index);
        populatePlaylistTracks();
    }
}

void MainWindow::loadSelectedPlaylist()
{
    QFile file(selectedPlaylistPath());

    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        return;
    }

    QVector<Track> items;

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
            items << track;
        }
    }

    playTracks(items);
}

void MainWindow::deleteSelectedPlaylist()
{
    const QString path = selectedPlaylistPath();

    if (!path.isEmpty())
    {
        QFile::remove(path);
        populatePlaylists();
    }
}
