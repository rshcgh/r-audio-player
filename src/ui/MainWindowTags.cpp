#include "ui/MainWindow.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QLineEdit>
#include <QLayoutItem>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSpinBox>
#include <QVBoxLayout>

#include <taglib/fileref.h>
#include <taglib/tag.h>
#include <taglib/tpropertymap.h>

namespace
{
    TagLib::FileRef tagFileRef(const QString& path)
    {
        const QByteArray encoded = QFile::encodeName(path);
        return TagLib::FileRef(encoded.constData());
    }

    TagLib::String tagString(const QString& value)
    {
        return TagLib::String(value.toStdString(), TagLib::String::UTF8);
    }

    QString safeFileComponent(QString value)
    {
        value = value.simplified();
        value.replace(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|]+")), QStringLiteral("_"));
        value.replace(QRegularExpression(QStringLiteral("\\s+")), QStringLiteral(" "));
        value = value.trimmed();
        return value.isEmpty() ? QStringLiteral("untitled") : value;
    }

    QString inferredTitleFromPath(const QString& path)
    {
        QString title = QFileInfo(path).completeBaseName();
        title.remove(QRegularExpression(QStringLiteral("^\\s*\\d+\\s*[-._ ]*")));
        return title.simplified();
    }

    bool writeTrackTags(const QString& path, const QString& title, const QString& artist, const QString& album, const QString& albumArtist, int trackNo, int discNo, const QString& lyrics)
    {
        TagLib::FileRef ref = tagFileRef(path);

        if (ref.isNull() || !ref.tag())
        {
            return false;
        }

        ref.tag()->setTitle(tagString(title));
        ref.tag()->setArtist(tagString(artist));
        ref.tag()->setAlbum(tagString(album));
        ref.tag()->setTrack(static_cast<unsigned int>(qMax(0, trackNo)));
        TagLib::PropertyMap props = ref.file()->properties();
        props.replace("ALBUMARTIST", TagLib::StringList(tagString(albumArtist)));
        props.replace("DISCNUMBER", TagLib::StringList(tagString(discNo > 0 ? QString::number(discNo) : QString())));
        props.replace("LYRICS", TagLib::StringList(tagString(lyrics)));
        ref.file()->setProperties(props);
        return ref.save();
    }

    bool touchUpMissingTrackTags(const Track& track)
    {
        TagLib::FileRef ref = tagFileRef(track.path);

        if (ref.isNull() || !ref.tag())
        {
            return false;
        }

        bool changed = false;

        if (ref.tag()->title().isEmpty())
        {
            ref.tag()->setTitle(tagString(track.title.trimmed().isEmpty() ? inferredTitleFromPath(track.path) : track.title));
            changed = true;
        }

        if (ref.tag()->artist().isEmpty() && !track.displayArtist().trimmed().isEmpty())
        {
            ref.tag()->setArtist(tagString(track.displayArtist()));
            changed = true;
        }

        if (ref.tag()->album().isEmpty() && !track.album.trimmed().isEmpty())
        {
            ref.tag()->setAlbum(tagString(track.album));
            changed = true;
        }

        if (ref.tag()->track() == 0 && track.trackNo > 0)
        {
            ref.tag()->setTrack(static_cast<unsigned int>(track.trackNo));
            changed = true;
        }

        return changed && ref.save();
    }
}

void MainWindow::editSelectedTags()
{
    const QVector<Track> items = localSelectedOrCurrentTracks();

    if (items.isEmpty())
    {
        QMessageBox::information(this, QStringLiteral("tagging"), QStringLiteral("select a local track first"));
        return;
    }

    const Track track = items.first();
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("edit tags"));
    dialog.setObjectName(QStringLiteral("editTagsDialog"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* form = new QFormLayout;
    auto* title = new QLineEdit(track.title, &dialog);
    auto* artist = new QLineEdit(track.displayArtist(), &dialog);
    auto* album = new QLineEdit(track.album, &dialog);
    auto* albumArtist = new QLineEdit(track.albumArtist, &dialog);
    auto* trackNo = new QSpinBox(&dialog);
    auto* discNo = new QSpinBox(&dialog);
    auto* lyrics = new QPlainTextEdit(track.unsyncedLyrics, &dialog);
    lyrics->setProperty("readable", true);
    trackNo->setRange(0, 999);
    discNo->setRange(0, 99);
    trackNo->setValue(track.trackNo);
    discNo->setValue(track.discNo);
    lyrics->setMinimumHeight(130);
    form->addRow(QStringLiteral("title"), title);
    form->addRow(QStringLiteral("artist"), artist);
    form->addRow(QStringLiteral("album"), album);
    form->addRow(QStringLiteral("album artist"), albumArtist);
    form->addRow(QStringLiteral("track"), trackNo);
    form->addRow(QStringLiteral("disc"), discNo);
    form->addRow(QStringLiteral("lyrics"), lyrics);
    for (int row = 0; row < form->rowCount(); ++row)
    {
        if (QLayoutItem* item = form->itemAt(row, QFormLayout::LabelRole))
        {
            if (QWidget* widget = item->widget())
            {
                widget->setProperty("formSignifier", true);
            }
        }
    }
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("save"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("x"));
    layout->addLayout(form);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    applyTargetDialogLook(&dialog);

    if (dialog.exec() != QDialog::Accepted)
    {
        return;
    }

    if (!writeTrackTags(track.path, title->text(), artist->text(), album->text(), albumArtist->text(), trackNo->value(), discNo->value(), lyrics->toPlainText()))
    {
        QMessageBox::warning(this, QStringLiteral("tagging"), QStringLiteral("could not write tags"));
        return;
    }

    scanLibrary();
}

void MainWindow::fillMissingSelectedTags()
{
    const QVector<Track> items = localSelectedOrCurrentTracks();

    if (items.isEmpty())
    {
        QMessageBox::information(this, QStringLiteral("tagging"), QStringLiteral("select local tracks first"));
        return;
    }

    int changed = 0;

    for (const Track& track : items)
    {
        if (touchUpMissingTrackTags(track))
        {
            ++changed;
        }
    }

    QMessageBox::information(this, QStringLiteral("tagging"), changed == 1 ? QStringLiteral("filled missing tags for 1 track") : QStringLiteral("filled missing tags for %1 tracks").arg(changed));

    if (changed > 0)
    {
        scanLibrary();
    }
}

void MainWindow::renameSelectedFilesFromTags()
{
    const QVector<Track> items = localSelectedOrCurrentTracks();

    if (items.isEmpty())
    {
        QMessageBox::information(this, QStringLiteral("files"), QStringLiteral("select local tracks first"));
        return;
    }

    if (QMessageBox::question(this, QStringLiteral("files"), QStringLiteral("rename selected files from their tags")) != QMessageBox::Yes)
    {
        return;
    }

    int renamed = 0;

    for (const Track& track : items)
    {
        QFileInfo info(track.path);
        const QString prefix = track.trackNo > 0 ? QStringLiteral("%1 - ").arg(track.trackNo, 2, 10, QChar('0')) : QString();
        const QString targetName = safeFileComponent(prefix + (track.title.trimmed().isEmpty() ? inferredTitleFromPath(track.path) : track.title)) + QLatin1Char('.') + info.suffix();
        const QString targetPath = info.dir().filePath(targetName);

        if (QDir::cleanPath(targetPath) == QDir::cleanPath(track.path) || QFileInfo::exists(targetPath))
        {
            continue;
        }

        if (QFile::rename(track.path, targetPath))
        {
            ++renamed;
        }
    }

    QMessageBox::information(this, QStringLiteral("files"), renamed == 1 ? QStringLiteral("renamed 1 file") : QStringLiteral("renamed %1 files").arg(renamed));

    if (renamed > 0)
    {
        scanLibrary();
    }
}
