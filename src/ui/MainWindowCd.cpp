#include "ui/MainWindow.h"

#include "app/Skin.h"
#include "cd/RipCore.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDirIterator>
#include <QEventLoop>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QProgressDialog>
#include <QRegularExpression>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QStandardPaths>
#include <QThread>
#include <QTableWidget>
#include <QTreeWidget>
#include <QUrl>
#include <QUrlQuery>
#include <QFutureWatcher>
#include <QVBoxLayout>
#include <QtConcurrent>

#include <taglib/audioproperties.h>
#include <taglib/fileref.h>
#include <taglib/tag.h>
#include <taglib/taglib.h>

#include <atomic>
#include <cstring>

namespace
{
    QPushButton* button(const QString& text, QWidget* parent)
    {
        auto* result = new QPushButton(text, parent);
        result->setCursor(Qt::ArrowCursor);
        result->setMinimumHeight(30);
        return result;
    }

    int qtCdFindExecutable(const char* name, char* outPath, size_t outSize, void*)
    {
        if (!name || !outPath || outSize == 0)
        {
            return 0;
        }

        const QString path = QStandardPaths::findExecutable(QString::fromUtf8(name));
        const QByteArray bytes = QFile::encodeName(path);

        if (bytes.isEmpty() || static_cast<size_t>(bytes.size() + 1) > outSize)
        {
            outPath[0] = '\0';
            return 0;
        }

        memcpy(outPath, bytes.constData(), static_cast<size_t>(bytes.size() + 1));
        return 1;
    }

    struct QtCdRipProgressContext
    {
        QPointer<QProgressDialog> dialog;
        std::atomic_bool cancelled { false };
    };

    int qtCdRipProgress(const RapCdProgress* progress, void* user)
    {
        auto* context = static_cast<QtCdRipProgressContext*>(user);

        if (!context || context->cancelled.load())
        {
            return 0;
        }

        if (progress && context->dialog)
        {
            const int value = qBound(0, progress->percent, 100);
            const QString text = QString::fromUtf8(progress->message ? progress->message : "ripping cd");
            QPointer<QProgressDialog> dialog = context->dialog;
            QMetaObject::invokeMethod(dialog.data(), [dialog, value, text] {
                if (dialog)
                {
                    dialog->setValue(value);
                    dialog->setLabelText(text);
                }
            }, Qt::QueuedConnection);
        }

        return 1;
    }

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
        while (value.endsWith(QLatin1Char('.')))
        {
            value.chop(1);
        }
        return value.isEmpty() ? QStringLiteral("untitled") : value;
    }

    QString inferredTitleFromPath(const QString& path)
    {
        QString title = QFileInfo(path).completeBaseName();
        title.remove(QRegularExpression(QStringLiteral("^\\s*\\d+\\s*[-._ ]*")));
        return title.simplified();
    }

    QString uniqueFilePath(const QString& requested)
    {
        if (!QFileInfo::exists(requested))
        {
            return requested;
        }

        const QFileInfo info(requested);
        const QString base = info.completeBaseName();
        const QString suffix = info.suffix();

        for (int i = 2; i < 10000; ++i)
        {
            const QString candidate = info.dir().filePath(base + QStringLiteral(" (%1)").arg(i) + (suffix.isEmpty() ? QString() : QStringLiteral(".") + suffix));

            if (!QFileInfo::exists(candidate))
            {
                return candidate;
            }
        }

        return requested;
    }

    QStringList recentlyChangedAudioFiles(const QString& root, const QDateTime& since, const QString& suffix)
    {
        QStringList result;
        const QString wantedSuffix = suffix.toLower();
        QDirIterator it(root, QDir::Files, QDirIterator::Subdirectories);

        while (it.hasNext())
        {
            const QString path = it.next();
            const QFileInfo info(path);

            if (!wantedSuffix.isEmpty() && info.suffix().compare(wantedSuffix, Qt::CaseInsensitive) != 0)
            {
                continue;
            }

            if (info.lastModified() >= since.addSecs(-2))
            {
                result << path;
            }
        }

        result.sort();
        return result;
    }
}

QVector<Track> MainWindow::probeCdAudio() const
{
    RapCdRipRequest request{};
    request.backend = RAP_CD_BACKEND_RCD;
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
                const QString path = files[i];
                const QFileInfo info(path);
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
                const TagLib::FileRef ref = tagFileRef(track.path);
                if (!ref.isNull() && ref.audioProperties())
                {
#if TAGLIB_MAJOR_VERSION >= 2
                    track.durationMs = ref.audioProperties()->lengthInMilliseconds();
#else
                    track.durationMs = qint64(ref.audioProperties()->length()) * 1000;
#endif
                }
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

void MainWindow::fetchCdAudio()
{
    const int token = ++cdFetchGeneration;
    setAbsoluteFetching(true);
    auto* watcher = new QFutureWatcher<QVector<Track>>(this);
    QObject::connect(watcher, &QFutureWatcher<QVector<Track>>::finished, this, [this, watcher, token] {
        const QVector<Track> tracks = watcher->result();
        watcher->deleteLater();

        if (token != cdFetchGeneration)
        {
            return;
        }

        library.setCdTracks(tracks);
        setAbsoluteFetching(false);

        if (albumSort && albumSort->currentText() == QStringLiteral("cd"))
        {
            populateAlbums();
        }
    });
    watcher->setFuture(QtConcurrent::run([this] { return probeCdAudio(); }));
}

void MainWindow::ripCd()
{
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("rip cd"));
    dialog.resize(520, 420);
    dialog.setObjectName(QStringLiteral("ripCdDialog"));
    dialog.setAttribute(Qt::WA_StyledBackground, true);
    const bool ripBackgroundActive = !settings->backgroundImagePath.isEmpty() && QFileInfo::exists(settings->backgroundImagePath);
    const QString ripStyleSheet = SkinManager::styleSheet(SkinManager::load(settings->skinName), ripBackgroundActive);
    dialog.setStyleSheet(ripStyleSheet);
    auto* rootLayout = new QVBoxLayout(&dialog);
    rootLayout->setContentsMargins(10, 10, 10, 10);
    rootLayout->setSpacing(8);
    auto* scroll = new QScrollArea(&dialog);
    scroll->setObjectName(QStringLiteral("ripCdScroll"));
    scroll->setAttribute(Qt::WA_StyledBackground, true);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* body = new QWidget(scroll);
    body->setObjectName(QStringLiteral("ripCdBody"));
    body->setAttribute(Qt::WA_StyledBackground, true);
    auto* layout = new QVBoxLayout(body);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(8);

    auto* simple = new QWidget(body);
    simple->setObjectName(QStringLiteral("ripCdSection"));
    simple->setAttribute(Qt::WA_StyledBackground, true);
    auto* simpleForm = new QFormLayout(simple);
    simpleForm->setContentsMargins(0, 0, 0, 0);
    simpleForm->setSpacing(8);
    auto* drive = new QLineEdit(simple);
    auto* destination = new QLineEdit(QStandardPaths::writableLocation(QStandardPaths::MusicLocation), simple);
    auto* browse = button(QStringLiteral("browse"), simple);
    auto* destRow = new QWidget(simple);
    auto* destLayout = new QHBoxLayout(destRow);
    destLayout->setContentsMargins(0, 0, 0, 0);
    destLayout->setSpacing(6);
    destLayout->addWidget(destination, 1);
    destLayout->addWidget(browse);
    drive->setPlaceholderText(QStringLiteral("optional, like d:"));
    simpleForm->addRow(QStringLiteral("drive"), drive);
    simpleForm->addRow(QStringLiteral("destination"), destRow);

    auto* advanced = new QWidget(body);
    advanced->setObjectName(QStringLiteral("ripCdSection"));
    advanced->setAttribute(Qt::WA_StyledBackground, true);
    auto* form = new QFormLayout(advanced);
    form->setContentsMargins(0, 0, 0, 0);
    form->setSpacing(8);
    auto* format = new QComboBox(advanced);
    auto* metadata = new QComboBox(advanced);
    auto* correction = new QComboBox(advanced);
    auto* album = new QLineEdit(advanced);
    auto* artist = new QLineEdit(advanced);
    auto* genre = new QLineEdit(advanced);
    auto* year = new QLineEdit(advanced);
    auto* naming = new QLineEdit(QString::fromUtf8(rap_cd_default_naming_pattern()), advanced);
    auto* verify = new QCheckBox(QStringLiteral("verify after rip"), advanced);
    auto* eject = new QCheckBox(QStringLiteral("eject after rip"), advanced);
    auto* preview = new QPlainTextEdit(advanced);
    format->addItems({ QStringLiteral("wav"), QStringLiteral("flac"), QStringLiteral("mp3"), QStringLiteral("ogg"), QStringLiteral("m4a"), QStringLiteral("aac") });
    metadata->addItems({ QStringLiteral("cd-text/manual"), QStringLiteral("manual"), QStringLiteral("none") });
    correction->addItems({ QStringLiteral("c2"), QStringLiteral("secure"), QStringLiteral("burst") });
    verify->setChecked(true);
    preview->setReadOnly(true);
    preview->setProperty("readable", true);
    preview->setMinimumHeight(84);
    verify->setProperty("readable", true);
    eject->setProperty("readable", true);
    form->addRow(QStringLiteral("format"), format);
    form->addRow(QStringLiteral("metadata"), metadata);
    form->addRow(QStringLiteral("correction"), correction);
    form->addRow(QStringLiteral("album"), album);
    form->addRow(QStringLiteral("album artist"), artist);
    form->addRow(QStringLiteral("genre"), genre);
    form->addRow(QStringLiteral("year"), year);
    form->addRow(QStringLiteral("naming"), naming);
    form->addRow(QStringLiteral("verify"), verify);
    form->addRow(QStringLiteral("eject"), eject);
    form->addRow(QStringLiteral("plan"), preview);

    for (QFormLayout* activeForm : { simpleForm, form })
    {
        for (int row = 0; row < activeForm->rowCount(); ++row)
        {
            if (QLayoutItem* item = activeForm->itemAt(row, QFormLayout::LabelRole))
            {
                if (QWidget* widget = item->widget())
                {
                    widget->setProperty("formSignifier", true);
                }
            }
        }
    }

    auto* advancedToggle = button(QStringLiteral("show advanced"), body);
    advanced->hide();
    layout->addWidget(simple);
    layout->addWidget(advancedToggle);
    layout->addWidget(advanced);
    scroll->setWidget(body);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("rip"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("x"));
    rootLayout->addWidget(scroll, 1);
    rootLayout->addWidget(buttons);

    auto fillRequest = [&](RapCdRipRequest& request, QByteArray& destBytes, QByteArray& driveBytes, QByteArray& formatBytes, QByteArray& metadataBytes, QByteArray& correctionBytes, QByteArray& namingBytes, QByteArray& albumBytes, QByteArray& artistBytes, QByteArray& genreBytes, QByteArray& yearBytes) {
        destBytes = QFile::encodeName(destination->text().trimmed());
        driveBytes = QFile::encodeName(drive->text().trimmed());
        formatBytes = format->currentText().toUtf8();
        metadataBytes = metadata->currentText().toUtf8();
        correctionBytes = correction->currentText().toUtf8();
        namingBytes = naming->text().toUtf8();
        albumBytes = album->text().toUtf8();
        artistBytes = artist->text().toUtf8();
        genreBytes = genre->text().toUtf8();
        yearBytes = year->text().toUtf8();
        request = RapCdRipRequest{};
        request.backend = RAP_CD_BACKEND_RCD;
        request.destination = destBytes.constData();
        request.drive = driveBytes.constData();
        request.format = formatBytes.constData();
        request.metadata_provider = metadataBytes.constData();
        request.error_correction = correctionBytes.constData();
        request.naming_pattern = namingBytes.constData();
        request.album_title = albumBytes.constData();
        request.album_artist = artistBytes.constData();
        request.genre = genreBytes.constData();
        request.year = yearBytes.constData();
        request.verify = verify->isChecked() ? 1 : 0;
        request.eject = eject->isChecked() ? 1 : 0;
        request.accurate = correction->currentText() != QStringLiteral("burst") ? 1 : 0;
    };

    auto updatePreview = [&] {
        RapCdRipRequest request{};
        QByteArray destBytes;
        QByteArray driveBytes;
        QByteArray formatBytes;
        QByteArray metadataBytes;
        QByteArray correctionBytes;
        QByteArray namingBytes;
        QByteArray albumBytes;
        QByteArray artistBytes;
        QByteArray genreBytes;
        QByteArray yearBytes;
        fillRequest(request, destBytes, driveBytes, formatBytes, metadataBytes, correctionBytes, namingBytes, albumBytes, artistBytes, genreBytes, yearBytes);
        RapCdRipPlan plan{};
        rap_cd_build_rip_plan(&request, &plan, nullptr, nullptr);
        preview->setPlainText(QString::fromUtf8(plan.message));
    };

    QObject::connect(advancedToggle, &QPushButton::clicked, &dialog, [&] {
        const bool show = advanced->isHidden();
        advanced->setVisible(show);
        advancedToggle->setText(show ? QStringLiteral("hide advanced") : QStringLiteral("show advanced"));
    });
    QObject::connect(browse, &QPushButton::clicked, &dialog, [&] {
        const QString picked = QFileDialog::getExistingDirectory(&dialog, QStringLiteral("rip cd to"), destination->text());

        if (!picked.isEmpty())
        {
            destination->setText(picked);
        }
    });
    for (QWidget* widget : { static_cast<QWidget*>(format), static_cast<QWidget*>(metadata), static_cast<QWidget*>(correction), static_cast<QWidget*>(drive), static_cast<QWidget*>(destination), static_cast<QWidget*>(naming), static_cast<QWidget*>(album), static_cast<QWidget*>(artist), static_cast<QWidget*>(genre), static_cast<QWidget*>(year), static_cast<QWidget*>(verify), static_cast<QWidget*>(eject) })
    {
        if (auto* combo = qobject_cast<QComboBox*>(widget))
        {
            QObject::connect(combo, &QComboBox::currentTextChanged, &dialog, updatePreview);
        }
        else if (auto* edit = qobject_cast<QLineEdit*>(widget))
        {
            QObject::connect(edit, &QLineEdit::textChanged, &dialog, updatePreview);
        }
        else if (auto* check = qobject_cast<QCheckBox*>(widget))
        {
            QObject::connect(check, &QCheckBox::toggled, &dialog, updatePreview);
        }
    }
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    applyTargetDialogLook(&dialog);
    updatePreview();

    if (dialog.exec() != QDialog::Accepted)
    {
        return;
    }

    const QString dest = destination->text().trimmed();

    if (dest.isEmpty())
    {
        return;
    }

    QDir().mkpath(dest);
    const QDateTime ripStartedAt = QDateTime::currentDateTime();
    RapCdRipRequest request{};
    QByteArray destBytes;
    QByteArray driveBytes;
    QByteArray formatBytes;
    QByteArray metadataBytes;
    QByteArray correctionBytes;
    QByteArray namingBytes;
    QByteArray albumBytes;
    QByteArray artistBytes;
    QByteArray genreBytes;
    QByteArray yearBytes;
    fillRequest(request, destBytes, driveBytes, formatBytes, metadataBytes, correctionBytes, namingBytes, albumBytes, artistBytes, genreBytes, yearBytes);
    auto* progress = new QProgressDialog(QStringLiteral("starting cd rip ..."), QStringLiteral("cancel"), 0, 100, this);
    progress->setWindowTitle(QStringLiteral("rip cd"));
    progress->setObjectName(QStringLiteral("ripCdProgressDialog"));
    auto* progressLabel = new QLabel(QStringLiteral("starting cd rip ..."), progress);
    progressLabel->setProperty("formSignifier", true);
    progressLabel->setAlignment(Qt::AlignCenter);
    progress->setLabel(progressLabel);
    progress->setMinimumDuration(0);
    progress->setAutoClose(false);
    progress->setAutoReset(false);
    applyTargetDialogLook(progress);
    QtCdRipProgressContext context;
    context.dialog = progress;
    QObject::connect(progress, &QProgressDialog::canceled, progress, [&] { context.cancelled.store(true); });
    char errorBuffer[1024] = { 0 };
    auto future = QtConcurrent::run([request, destBytes, driveBytes, formatBytes, metadataBytes, correctionBytes, namingBytes, albumBytes, artistBytes, genreBytes, yearBytes, &context, &errorBuffer] () mutable {
        request.destination = destBytes.constData();
        request.drive = driveBytes.constData();
        request.format = formatBytes.constData();
        request.metadata_provider = metadataBytes.constData();
        request.error_correction = correctionBytes.constData();
        request.naming_pattern = namingBytes.constData();
        request.album_title = albumBytes.constData();
        request.album_artist = artistBytes.constData();
        request.genre = genreBytes.constData();
        request.year = yearBytes.constData();
        return rap_cd_rip_disc(&request, qtCdRipProgress, &context, errorBuffer, sizeof(errorBuffer));
    });

    while (!future.isFinished())
    {
        qApp->processEvents(QEventLoop::AllEvents, 50);
        if (progress->wasCanceled())
        {
            context.cancelled.store(true);
        }
        QThread::msleep(25);
    }

    progress->setValue(100);
    progress->deleteLater();
    const int ok = future.result();

    if (!ok)
    {
        QMessageBox::warning(this, QStringLiteral("cd"), QString::fromUtf8(errorBuffer[0] ? errorBuffer : "could not rip cd"));
        return;
    }

    const QStringList rippedFiles = recentlyChangedAudioFiles(dest, ripStartedAt, format->currentText().trimmed());

    if (!rippedFiles.isEmpty() && QMessageBox::question(this, QStringLiteral("cd"), QStringLiteral("cd rip complete. edit track names and titles?"), QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes) == QMessageBox::Yes)
    {
        QDialog editDialog(this);
        editDialog.setWindowTitle(QStringLiteral("ripped tracks"));
        editDialog.setObjectName(QStringLiteral("rippedTracksDialog"));
        auto* editLayout = new QVBoxLayout(&editDialog);
        editLayout->setContentsMargins(10, 10, 10, 10);
        editLayout->setSpacing(8);
        auto* table = new QTableWidget(rippedFiles.size(), 3, &editDialog);
        table->setObjectName(QStringLiteral("rippedTracksList"));
        table->setHorizontalHeaderLabels({ QStringLiteral("current"), QStringLiteral("title"), QStringLiteral("file name") });
        table->setAlternatingRowColors(false);
        table->setShowGrid(false);
        table->setSelectionMode(QAbstractItemView::NoSelection);
        table->setSelectionBehavior(QAbstractItemView::SelectItems);
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->setFocusPolicy(Qt::NoFocus);
        table->setStyleSheet(QStringLiteral("QTableWidget#rippedTracksList { outline: 0px; border: 0px; } QTableWidget#rippedTracksList::item { border: 0px; padding: 4px 6px; } QTableWidget#rippedTracksList::item:selected { background: transparent; color: palette(text); border: 0px; }"));
        table->verticalHeader()->setVisible(false);
        table->horizontalHeader()->setStretchLastSection(true);
        table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
        table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
        table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
        table->verticalHeader()->setDefaultSectionSize(38);
        table->setMinimumSize(620, 300);

        for (int row = 0; row < rippedFiles.size(); ++row)
        {
            const QString path = rippedFiles[row];
            const QFileInfo info(path);
            QString title = inferredTitleFromPath(path);
            TagLib::FileRef ref = tagFileRef(path);

            if (!ref.isNull() && ref.tag() && !ref.tag()->title().isEmpty())
            {
                title = QString::fromStdString(ref.tag()->title().to8Bit(true));
            }

            auto* currentItem = new QTableWidgetItem(info.fileName());
            currentItem->setToolTip(path);
            currentItem->setData(Qt::UserRole, path);
            currentItem->setFlags(Qt::ItemIsEnabled);
            table->setItem(row, 0, currentItem);

            auto* titleEdit = new QLineEdit(title, table);
            titleEdit->setObjectName(QStringLiteral("rippedTrackTitleEdit"));
            titleEdit->setFrame(false);
            titleEdit->setClearButtonEnabled(true);
            titleEdit->setMinimumHeight(qMax(30, titleEdit->fontMetrics().height() + 12));
            titleEdit->setStyleSheet(QStringLiteral("QLineEdit#rippedTrackTitleEdit { border: 0px; background: transparent; padding: 4px 6px; margin: 0px; }"));
            titleEdit->setProperty("originalPath", path);
            table->setCellWidget(row, 1, titleEdit);

            auto* fileEdit = new QLineEdit(info.fileName(), table);
            fileEdit->setObjectName(QStringLiteral("rippedTrackFileNameEdit"));
            fileEdit->setFrame(false);
            fileEdit->setClearButtonEnabled(true);
            fileEdit->setMinimumHeight(qMax(30, fileEdit->fontMetrics().height() + 12));
            fileEdit->setStyleSheet(QStringLiteral("QLineEdit#rippedTrackFileNameEdit { border: 0px; background: transparent; padding: 4px 6px; margin: 0px; }"));
            fileEdit->setProperty("originalPath", path);
            table->setCellWidget(row, 2, fileEdit);

            const int rowHeight = qMax(38, qMax(titleEdit->minimumHeight(), fileEdit->minimumHeight()) + 6);
            table->setRowHeight(row, rowHeight);
        }

        auto* editButtons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &editDialog);
        editButtons->button(QDialogButtonBox::Save)->setText(QStringLiteral("save"));
        editButtons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("x"));
        editLayout->addWidget(table, 1);
        editLayout->addWidget(editButtons);
        QObject::connect(editButtons, &QDialogButtonBox::accepted, &editDialog, &QDialog::accept);
        QObject::connect(editButtons, &QDialogButtonBox::rejected, &editDialog, &QDialog::reject);
        applyTargetDialogLook(&editDialog);

        if (editDialog.exec() == QDialog::Accepted)
        {
            for (int row = 0; row < table->rowCount(); ++row)
            {
                QTableWidgetItem* currentItem = table->item(row, 0);
                if (!currentItem)
                {
                    continue;
                }

                const QString originalPath = currentItem->data(Qt::UserRole).toString();
                if (originalPath.isEmpty())
                {
                    continue;
                }

                QString currentPath = originalPath;
                auto* titleEdit = qobject_cast<QLineEdit*>(table->cellWidget(row, 1));
                auto* fileEdit = qobject_cast<QLineEdit*>(table->cellWidget(row, 2));
                const QString title = titleEdit ? titleEdit->text().trimmed() : QString();
                QString fileName = fileEdit ? fileEdit->text().trimmed() : QString();

                if (!title.isEmpty())
                {
                    TagLib::FileRef ref = tagFileRef(currentPath);

                    if (!ref.isNull() && ref.tag())
                    {
                        ref.tag()->setTitle(tagString(title));
                        ref.save();
                    }
                }

                if (!fileName.isEmpty())
                {
                    QFileInfo info(currentPath);
                    fileName.replace(QLatin1Char('\\'), QLatin1Char('/'));
                    QFileInfo requestedInfo(fileName);

                    if (requestedInfo.suffix().isEmpty() && !info.suffix().isEmpty())
                    {
                        fileName += QLatin1Char('.') + info.suffix();
                        requestedInfo = QFileInfo(fileName);
                    }

                    const QString requestedBase = safeFileComponent(requestedInfo.completeBaseName());
                    QString requestedSuffix = requestedInfo.suffix().trimmed();
                    requestedSuffix.remove(QRegularExpression(QStringLiteral("[\\/:*?\"<>|]+")));
                    requestedSuffix = requestedSuffix.trimmed();
                    fileName = requestedBase + (requestedSuffix.isEmpty() ? QString() : QStringLiteral(".") + requestedSuffix);
                    const QString targetPath = info.dir().filePath(fileName);

                    if (QDir::cleanPath(targetPath) != QDir::cleanPath(currentPath))
                    {
                        const QString finalPath = QFileInfo::exists(targetPath) ? uniqueFilePath(targetPath) : targetPath;
                        QFile::rename(currentPath, finalPath);
                    }
                }
            }
        }
    }
    else
    {
        QMessageBox::information(this, QStringLiteral("cd"), QStringLiteral("cd rip complete"));
    }
}

void MainWindow::lookupCd()
{
    RapCdRipRequest request{};
    request.backend = RAP_CD_BACKEND_RCD;
    RapCdDiscInfo disc{};

    if (!rap_cd_probe_disc(&request, &disc))
    {
        QMessageBox::information(this, QStringLiteral("cd"), QStringLiteral("no readable cd was found"));
        return;
    }

    QStringList lines;
    lines << QStringLiteral("drive: %1").arg(QString::fromUtf8(disc.drive));
    lines << QStringLiteral("disc id: %1").arg(QString::fromUtf8(disc.disc_id));
    lines << QStringLiteral("tracks: %1").arg(disc.track_count);
    lines << QString();

    for (int i = 0; i < disc.track_count; ++i)
    {
        const RapCdTrackInfo& track = disc.tracks[i];
        const int seconds = qMax(0, track.frames / 75);
        lines << QStringLiteral("%1. %2:%3").arg(track.number, 2, 10, QChar('0')).arg(seconds / 60).arg(seconds % 60, 2, 10, QChar('0'));
    }

    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("cd"));
    dialog.setObjectName(QStringLiteral("lookupCdDialog"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* text = new QPlainTextEdit(&dialog);
    text->setReadOnly(true);
    text->setProperty("readable", true);
    text->setPlainText(lines.join(QStringLiteral("\n")));
    text->setMinimumSize(420, 300);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok, &dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("x"));
    layout->addWidget(text);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    applyTargetDialogLook(&dialog);
    dialog.exec();
}

void MainWindow::ejectCd()
{
#ifdef Q_OS_WIN
    const bool ok = QProcess::startDetached(QStringLiteral("powershell.exe"), QStringList{ QStringLiteral("-NoProfile"), QStringLiteral("-Command"), QStringLiteral("$d=(New-Object -ComObject WMPlayer.OCX.7).cdromCollection;if($d.Count -gt 0){$d.Item(0).Eject()}") });
#elif defined(Q_OS_MACOS)
    const bool ok = QProcess::startDetached(QStringLiteral("drutil"), QStringList{ QStringLiteral("tray"), QStringLiteral("eject") });
#else
    const bool ok = QProcess::startDetached(QStringLiteral("eject"), QStringList{});
#endif

    if (!ok)
    {
        QMessageBox::warning(this, QStringLiteral("cd"), QStringLiteral("could not eject cd drive"));
    }
}

