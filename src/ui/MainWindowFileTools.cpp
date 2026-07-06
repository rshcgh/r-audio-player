#include "ui/MainWindow.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHash>
#include <QInputDialog>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QVBoxLayout>

namespace
{
    QString safeFileComponent(QString value)
    {
        value = value.simplified();
        value.replace(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|]+")), QStringLiteral("_"));
        value.replace(QRegularExpression(QStringLiteral("\\s+")), QStringLiteral(" "));
        value = value.trimmed();
        return value.isEmpty() ? QStringLiteral("untitled") : value;
    }
}

QVector<Track> MainWindow::localSelectedOrCurrentTracks() const
{
    QVector<Track> tracksToUse = selectedPlaylistSourceTracks();

    if (tracksToUse.isEmpty())
    {
        const Track selected = selectedTrack();

        if (selected.id >= 0)
        {
            tracksToUse << selected;
        }
    }

    if (tracksToUse.isEmpty() && !player.currentTrack().path.isEmpty())
    {
        tracksToUse << player.currentTrack();
    }

    QVector<Track> result;
    QSet<QString> seen;

    for (const Track& track : tracksToUse)
    {
        const QString path = QFileInfo(track.path).canonicalFilePath();

        if (track.remoteSite || track.path.isEmpty() || !QFileInfo::exists(track.path) || seen.contains(path.isEmpty() ? track.path : path))
        {
            continue;
        }

        result << track;
        seen.insert(path.isEmpty() ? track.path : path);
    }

    return result;
}

void MainWindow::convertSelectedFiles()
{
    const QVector<Track> items = localSelectedOrCurrentTracks();

    if (items.isEmpty())
    {
        QMessageBox::information(this, QStringLiteral("files"), QStringLiteral("select local tracks first"));
        return;
    }

    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));

    if (ffmpeg.isEmpty())
    {
        QMessageBox::information(this, QStringLiteral("files"), QStringLiteral("ffmpeg was not found"));
        return;
    }

    bool ok = false;
    const QString format = QInputDialog::getItem(this, QStringLiteral("convert"), QStringLiteral("format"), QStringList{ QStringLiteral("flac"), QStringLiteral("wav"), QStringLiteral("mp3"), QStringLiteral("opus") }, 0, false, &ok);

    if (!ok || format.isEmpty())
    {
        return;
    }

    const QString destination = QFileDialog::getExistingDirectory(this, QStringLiteral("convert to"));

    if (destination.isEmpty())
    {
        return;
    }

    int started = 0;

    for (const Track& track : items)
    {
        const QFileInfo info(track.path);
        const QString outPath = QDir(destination).filePath(safeFileComponent(info.completeBaseName()) + QLatin1Char('.') + format);
        QStringList args{ QStringLiteral("-y"), QStringLiteral("-i"), track.path };

        if (format == QStringLiteral("mp3"))
        {
            args << QStringLiteral("-codec:a") << QStringLiteral("libmp3lame") << QStringLiteral("-q:a") << QStringLiteral("2");
        }
        else if (format == QStringLiteral("opus"))
        {
            args << QStringLiteral("-codec:a") << QStringLiteral("libopus") << QStringLiteral("-b:a") << QStringLiteral("160k");
        }

        args << outPath;

        if (QProcess::startDetached(ffmpeg, args))
        {
            ++started;
        }
    }

    QMessageBox::information(this, QStringLiteral("files"), started == 1 ? QStringLiteral("started 1 conversion") : QStringLiteral("started %1 conversions").arg(started));
}

void MainWindow::verifySelectedFiles()
{
    const QVector<Track> items = localSelectedOrCurrentTracks();

    if (items.isEmpty())
    {
        QMessageBox::information(this, QStringLiteral("files"), QStringLiteral("select local tracks first"));
        return;
    }

    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));

    if (ffmpeg.isEmpty())
    {
        QMessageBox::information(this, QStringLiteral("files"), QStringLiteral("ffmpeg was not found"));
        return;
    }

    QStringList failures;

    for (const Track& track : items)
    {
        QProcess process;
        process.setProgram(ffmpeg);
        process.setArguments(QStringList{ QStringLiteral("-v"), QStringLiteral("error"), QStringLiteral("-i"), track.path, QStringLiteral("-f"), QStringLiteral("null"), QStringLiteral("-") });
        process.setProcessChannelMode(QProcess::MergedChannels);
        process.start();

        if (!process.waitForFinished(30000) || process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0)
        {
            process.kill();
            failures << QFileInfo(track.path).fileName();
        }
    }

    if (failures.isEmpty())
    {
        QMessageBox::information(this, QStringLiteral("files"), QStringLiteral("all selected files verified"));
    }
    else
    {
        QMessageBox::warning(this, QStringLiteral("files"), QStringLiteral("failed verification:\n%1").arg(failures.join(QStringLiteral("\n"))));
    }
}

void MainWindow::findDuplicateTracks()
{
    QHash<QString, QStringList> groups;

    for (const Track& track : library.tracks())
    {
        if (track.remoteSite || track.path.isEmpty())
        {
            continue;
        }

        const QString key = QStringList{ track.displayArtist().toCaseFolded().simplified(), track.album.toCaseFolded().simplified(), track.title.toCaseFolded().simplified(), QString::number(qMax<qint64>(0, displayDurationMs(track)) / 2000) }.join(QChar(0x1f));
        groups[key] << QDir::toNativeSeparators(track.path);
    }

    QStringList lines;

    for (auto it = groups.cbegin(); it != groups.cend(); ++it)
    {
        if (it.value().size() > 1)
        {
            lines << it.value().join(QStringLiteral("\n"));
            lines << QString();
        }
    }

    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("dedupe"));
    dialog.setObjectName(QStringLiteral("dedupeDialog"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* text = new QPlainTextEdit(&dialog);
    text->setProperty("readable", true);
    text->setReadOnly(true);
    text->setPlainText(lines.isEmpty() ? QStringLiteral("no likely duplicates found") : lines.join(QStringLiteral("\n")));
    text->setMinimumSize(520, 320);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok, &dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("x"));
    layout->addWidget(text);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    applyTargetDialogLook(&dialog);
    dialog.exec();
}
