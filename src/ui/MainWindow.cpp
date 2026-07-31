#include "ui/MainWindow.h"
#include "app/BackgroundImage.h"

#include <QAction>
#include <QAbstractButton>
#include <QAbstractScrollArea>
#include <QAbstractAnimation>
#include <QAbstractSpinBox>
#include <QApplication>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <atomic>
#include <memory>
#include <tuple>
#include <QBoxLayout>
#include <QClipboard>
#include <QColor>
#include <QCryptographicHash>
#include <QCursor>
#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QMap>
#include <QDialog>
#include <QDialogButtonBox>
#include <QSettings>
#include <QParallelAnimationGroup>
#include <QProcess>
#include <QPropertyAnimation>
#include <QProgressBar>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPersistentModelIndex>
#include <QProgressDialog>
#include <QPixmapCache>
#include <QQueue>
#include <QMimeData>
#include <QMouseEvent>
#include <QMoveEvent>
#include <QDropEvent>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QEvent>
#include <QEventLoop>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QFuture>
#include <QFontMetrics>
#include <QFormLayout>
#include <QSignalBlocker>
#include <QTextStream>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextLayout>
#include <QAbstractTextDocumentLayout>
#include <QTimer>
#include <QTabBar>
#include <QTabWidget>
#include <QThread>
#include <QStandardPaths>
#include <QInputDialog>
#include <QGraphicsEffect>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHeaderView>
#include <QImageReader>
#include <QHash>
#include <QIcon>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMetaObject>
#include <QMovie>
#include <QNetworkReply>
#include <QPainter>
#include <QPaintEvent>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScreen>
#include <QScrollBar>
#include <QShortcut>
#include <QShowEvent>
#include <QSizePolicy>
#include <QStyledItemDelegate>
#include <QSplitter>
#include <QStorageInfo>
#include <QStyle>
#include <QStyleOptionButton>
#include <QUrlQuery>
#include <QUrl>
#include <QVariant>
#include <QWheelEvent>
#include <QVersionNumber>
#include <QtConcurrent>

#include <taglib/audioproperties.h>
#include <taglib/fileref.h>
#include <taglib/tag.h>
#include <taglib/tpropertymap.h>

#include "app/Skin.h"
#include "app/DiscordRichPresence.h"
#include "app/ListenAlongService.h"
#include "app/PortablePaths.h"
#include "media/ArtworkReader.h"
#include "media/AudioDecoder.h"
#include "ui/ExactRowScroll.h"
#include "ui/GpuBackgroundWidget.h"
#include "ui/SettingsDialog.h"
#include "ui/PlaylistTrackTreeWidget.h"
#include "cd/RipCore.h"

#ifndef APP_VERSION
#define APP_VERSION "2.3.0"
#endif

namespace
{
    constexpr const char* lastfmKey = "73141291e72e8cd841e0fbe8937b5b85";
    constexpr const char* lastfmSecret = "4859b947234fcddff386febc1f73b579";

    QLabel* mutedLabel(const QString& text, QWidget* parent)
    {
        auto* label = new QLabel(text, parent);
        label->setProperty("muted", true);
        return label;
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

    QStringList qtCdPlanArguments(const RapCdRipPlan& plan)
    {
        QStringList out;

        for (int i = 0; i < plan.argument_count; ++i)
        {
            out << QFile::decodeName(plan.arguments[i]);
        }

        return out;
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

    bool animatedBackgroundPath(const QString& path)
    {
        const QString suffix = QFileInfo(path).suffix().toLower();
        return suffix == QStringLiteral("gif") || suffix == QStringLiteral("webp") || suffix == QStringLiteral("mng");
    }

    QPixmap normalizedPixmap(const QPixmap& pixmap)
    {
        if (pixmap.isNull())
        {
            return {};
        }

        QImage image = pixmap.toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
        QPixmap out = QPixmap::fromImage(image);
        out.setDevicePixelRatio(pixmap.devicePixelRatioF());
        return out;
    }

    QPixmap loadPixmapPreservingAlpha(const QString& path)
    {
        QImageReader reader(path);
        reader.setAutoTransform(true);
        QImage image = reader.read();

        if (!image.isNull())
        {
            return QPixmap::fromImage(image.convertToFormat(QImage::Format_ARGB32_Premultiplied));
        }

        QPixmap pixmap;
        pixmap.load(path);
        return normalizedPixmap(pixmap);
    }

    QString normalizedDirPath(QString path)
    {
        QFileInfo info(path);
        path = info.exists() ? info.canonicalFilePath() : info.absoluteFilePath();
        path = QDir::fromNativeSeparators(QDir::cleanPath(path));
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
        path = path.toLower();
#endif
        return path;
    }

    QPushButton* button(const QString& text, QWidget* parent)
    {
        auto* b = new QPushButton(text, parent);
        b->setMinimumHeight(32);
        return b;
    }

    void repolishTree(QWidget* root)
    {
        if (!root || !qApp || !qApp->style())
        {
            return;
        }

        const QList<QWidget*> widgets = root->findChildren<QWidget*>();
        QList<QWidget*> all;
        all.reserve(widgets.size() + 1);
        all << root;
        all << widgets;

        for (QWidget* widget : all)
        {
            widget->style()->unpolish(widget);
            widget->style()->polish(widget);
            widget->update();
        }
    }

    QString durationCacheKey(const QString& url)
    {
        return QStringLiteral("absoluteDurations/") + QString::fromLatin1(QCryptographicHash::hash(url.toUtf8(), QCryptographicHash::Sha1).toHex());
    }

    QString downloadDirForSettings(const AppSettings& settings)
    {
        const QString configured = settings.downloadLocation.trimmed();
        const QString dir = configured.isEmpty() ? QCoreApplication::applicationDirPath() + QStringLiteral("/cache/downloads/absolute") : configured;
        return QDir::cleanPath(dir);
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

    TagLib::FileRef tagFileRef(const QString& path)
    {
#ifdef Q_OS_WIN
        return TagLib::FileRef(reinterpret_cast<const wchar_t*>(path.utf16()), true, TagLib::AudioProperties::Average);
#else
        const QByteArray local = QFile::encodeName(path);
        return TagLib::FileRef(local.constData(), true, TagLib::AudioProperties::Average);
#endif
    }

    TagLib::String tagString(const QString& value)
    {
        return TagLib::String(value.toUtf8().constData(), TagLib::String::UTF8);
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
        title.remove(QRegularExpression(QStringLiteral("^\\s*\\d+[\\s._-]+")));
        title.replace(QRegularExpression(QStringLiteral("[_]+")), QStringLiteral(" "));
        return title.simplified();
    }

    int inferredTrackNumberFromPath(const QString& path)
    {
        const QRegularExpressionMatch match = QRegularExpression(QStringLiteral("^(\\d{1,3})")).match(QFileInfo(path).completeBaseName().trimmed());
        return match.hasMatch() ? match.captured(1).toInt() : 0;
    }

    QString uniqueFilePath(const QString& requested)
    {
        QFileInfo info(requested);
        QDir dir = info.dir();
        const QString base = info.completeBaseName();
        const QString suffix = info.suffix();
        QString candidate = requested;
        int index = 2;

        while (QFileInfo::exists(candidate))
        {
            candidate = dir.filePath(QStringLiteral("%1 %2%3%4").arg(base).arg(index++).arg(suffix.isEmpty() ? QString() : QStringLiteral(".")).arg(suffix));
        }

        return candidate;
    }

    QStringList recentlyChangedAudioFiles(const QString& root, const QDateTime& since, const QString& suffix)
    {
        QStringList files;
        const QString trimmedSuffix = suffix.trimmed();
        const QStringList filters = trimmedSuffix.isEmpty()
            ? QStringList{ QStringLiteral("*.wav"), QStringLiteral("*.flac"), QStringLiteral("*.mp3"), QStringLiteral("*.ogg"), QStringLiteral("*.m4a"), QStringLiteral("*.aac") }
            : QStringList{ QStringLiteral("*.") + trimmedSuffix };
        QDirIterator it(root, filters, QDir::Files, QDirIterator::Subdirectories);

        while (it.hasNext())
        {
            const QString path = it.next();
            const QFileInfo info(path);

            if (info.lastModified() >= since.addSecs(-10))
            {
                files << path;
            }
        }

        files.sort(Qt::CaseInsensitive);
        return files;
    }

    bool writeTrackTags(const QString& path, const QString& title, const QString& artist, const QString& album, const QString& albumArtist, int trackNo, int discNo, const QString& lyrics)
    {
        TagLib::FileRef ref = tagFileRef(path);

        if (ref.isNull() || !ref.file() || !ref.tag())
        {
            return false;
        }

        TagLib::Tag* tag = ref.tag();
        tag->setTitle(tagString(title));
        tag->setArtist(tagString(artist));
        tag->setAlbum(tagString(album));
        tag->setTrack(trackNo > 0 ? static_cast<unsigned int>(trackNo) : 0U);

        TagLib::PropertyMap properties = ref.file()->properties();
        properties.replace(TagLib::String("ALBUMARTIST", TagLib::String::UTF8), TagLib::StringList(tagString(albumArtist)));
        properties.replace(TagLib::String("DISCNUMBER", TagLib::String::UTF8), TagLib::StringList(tagString(discNo > 0 ? QString::number(discNo) : QString())));
        properties.replace(TagLib::String("UNSYNCEDLYRICS", TagLib::String::UTF8), TagLib::StringList(tagString(lyrics)));
        ref.file()->setProperties(properties);
        return ref.save();
    }

    bool touchUpMissingTrackTags(const Track& track)
    {
        if (track.remoteSite || track.path.isEmpty() || !QFileInfo::exists(track.path))
        {
            return false;
        }

        QFileInfo info(track.path);
        const QString inferredTitle = inferredTitleFromPath(track.path);
        const QString inferredAlbum = info.dir().dirName().simplified();
        QDir artistDir = info.dir();
        artistDir.cdUp();
        const QString inferredArtist = artistDir.dirName().simplified();
        const int inferredNumber = inferredTrackNumberFromPath(track.path);
        const QString title = track.title.trimmed().isEmpty() ? inferredTitle : track.title;
        const QString artist = track.displayArtist().trimmed().isEmpty() ? inferredArtist : track.displayArtist();
        const QString album = track.album.trimmed().isEmpty() ? inferredAlbum : track.album;
        const QString albumArtist = track.albumArtist.trimmed().isEmpty() ? artist : track.albumArtist;
        const int trackNo = track.trackNo > 0 ? track.trackNo : inferredNumber;
        const int discNo = track.discNo;

        if (title == track.title && artist == track.displayArtist() && album == track.album && albumArtist == track.albumArtist && trackNo == track.trackNo && discNo == track.discNo)
        {
            return false;
        }

        return writeTrackTags(track.path, title, artist, album, albumArtist, trackNo, discNo, track.unsyncedLyrics);
    }

    void moveDirectoryContents(const QString& from, const QString& to)
    {
        if (from.isEmpty() || to.isEmpty() || normalizedDirPath(from) == normalizedDirPath(to))
        {
            return;
        }

        QDir source(from);

        if (!source.exists())
        {
            return;
        }

        QDir().mkpath(to);
        const QFileInfoList entries = source.entryInfoList(QDir::Files | QDir::NoDotAndDotDot | QDir::Dirs, QDir::Name);

        for (const QFileInfo& entry : entries)
        {
            const QString target = QDir(to).filePath(entry.fileName());

            if (entry.isDir())
            {
                moveDirectoryContents(entry.absoluteFilePath(), target);
                QDir(entry.absoluteFilePath()).removeRecursively();
            }
            else if (!QFileInfo::exists(target))
            {
                QFile::rename(entry.absoluteFilePath(), target);
            }
        }
    }

    class CoverPopupLabel final : public QLabel
    {
    public:
        explicit CoverPopupLabel(QWidget* parent = nullptr) : QLabel(parent)
        {
            setAlignment(Qt::AlignCenter);
            setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        }

        void setSourcePixmap(const QPixmap& pixmap)
        {
            source = pixmap;
            updatePixmap();
        }

    protected:
        void resizeEvent(QResizeEvent* event) override
        {
            QLabel::resizeEvent(event);
            updatePixmap();
        }

    private:
        QPixmap source;

        void updatePixmap()
        {
            if (source.isNull())
            {
                clear();
                return;
            }

            const QSize limit(qMax(1, width() - 12), qMax(1, height() - 12));
            setPixmap(source.scaled(limit, Qt::KeepAspectRatio, Qt::SmoothTransformation));
        }
    };

    class CoverPopupDialog final : public QDialog
    {
    public:
        using QDialog::QDialog;

    protected:
        void showEvent(QShowEvent* event) override
        {
            QDialog::showEvent(event);
            rememberNormalGeometry();
        }

        void moveEvent(QMoveEvent* event) override
        {
            QDialog::moveEvent(event);
            rememberNormalGeometry();
        }

        void resizeEvent(QResizeEvent* event) override
        {
            QDialog::resizeEvent(event);
            rememberNormalGeometry();
        }

        void changeEvent(QEvent* event) override
        {
            if (event->type() == QEvent::WindowStateChange)
            {
                const auto* stateEvent = static_cast<QWindowStateChangeEvent*>(event);
                const bool wasMaximized = stateEvent->oldState().testFlag(Qt::WindowMaximized);
                const bool isMaximized = windowState().testFlag(Qt::WindowMaximized);
                const bool isMinimized = windowState().testFlag(Qt::WindowMinimized);
                const bool leavingMaximized = wasMaximized && !isMaximized && !isMinimized && restoreRect.isValid();

                if (!wasMaximized && isMaximized)
                {
                    const QRect current = normalGeometry();

                    if (current.isValid())
                    {
                        restoreRect = current;
                    }
                }

                if (leavingMaximized)
                {
                    restoring = true;
                }

                QDialog::changeEvent(event);

                if (leavingMaximized)
                {
                    const QRect target = restoreRect;
                    QTimer::singleShot(0, this, [this, target] {
                        if (!this->isMaximized() && !this->isMinimized())
                        {
                            setWindowState(Qt::WindowNoState);
                            setGeometry(target);
                            QTimer::singleShot(0, this, [this, target] {
                                if (!this->isMaximized() && !this->isMinimized())
                                {
                                    setGeometry(target);
                                }

                                restoring = false;
                            });
                        }
                        else
                        {
                            restoring = false;
                        }
                    });
                }

                return;
            }

            QDialog::changeEvent(event);
        }

    private:
        QRect restoreRect;
        bool restoring = false;

        void rememberNormalGeometry()
        {
            if (!restoring && isVisible() && !isMaximized() && !isMinimized())
            {
                const QRect current = geometry();

                if (current.isValid())
                {
                    restoreRect = current;
                }
            }
        }
    };

    void showSlidingOverlay(QWidget* parent, const QString& text)
    {
        if (!parent)
        {
            return;
        }

        auto* label = new QLabel(text, parent);
        label->setObjectName(QStringLiteral("coverCopiedOverlay"));
        label->setAlignment(Qt::AlignCenter);
        label->setProperty("readable", true);
        label->setAttribute(Qt::WA_DeleteOnClose);
        label->adjustSize();
        const int w = qMax(label->width() + 36, 160);
        const int h = qMax(label->height() + 20, 42);
        const QRect start((parent->width() - w) / 2, 16, w, h);
        const QRect end(start.x(), -h - 8, w, h);
        label->setGeometry(start);
        label->show();
        label->raise();
        auto* stay = new QTimer(label);
        stay->setSingleShot(true);
        QObject::connect(stay, &QTimer::timeout, label, [label, end] {
            auto* animation = new QPropertyAnimation(label, "geometry", label);
            animation->setDuration(260);
            animation->setStartValue(label->geometry());
            animation->setEndValue(end);
            QObject::connect(animation, &QPropertyAnimation::finished, label, &QLabel::close);
            animation->start(QAbstractAnimation::DeleteWhenStopped);
        });
        stay->start(1000);
    }

    QVector<int> idsFromMimeData(const QMimeData* mime, const char* format)
    {
        QVector<int> result;

        if (!mime || !mime->hasFormat(format))
        {
            return result;
        }

        const QList<QByteArray> lines = mime->data(format).split('\n');

        for (const QByteArray& line : lines)
        {
            bool ok = false;
            const int value = QString::fromUtf8(line).trimmed().toInt(&ok);

            if (ok && !result.contains(value))
            {
                result << value;
            }
        }

        return result;
    }

    QByteArray mimeDataForIds(const QVector<int>& ids)
    {
        QStringList lines;

        for (int id : ids)
        {
            lines << QString::number(id);
        }

        return lines.join(QLatin1Char('\n')).toUtf8();
    }

    class ExactScrollArea final : public QScrollArea
    {
    public:
        using QScrollArea::QScrollArea;

    protected:
        void wheelEvent(QWheelEvent* event) override
        {
            const int step = property("exactScrollStep").toInt();

            if (!ExactRowScroll::handlePixels(this, event, step > 0 ? step : fontMetrics().height() + 22))
            {
                QScrollArea::wheelEvent(event);
            }
        }
    };

    class PlaylistAlbumListWidget : public QListWidget
    {
    public:
        explicit PlaylistAlbumListWidget(QWidget* parent = nullptr)
            : QListWidget(parent)
        {
        }

    protected:
        void wheelEvent(QWheelEvent* event) override
        {
            if (!ExactRowScroll::handle(this, event))
            {
                QListWidget::wheelEvent(event);
            }
        }

        void startDrag(Qt::DropActions supportedActions) override
        {
            QVector<int> ids;

            for (QListWidgetItem* item : selectedItems())
            {
                if (item)
                {
                    const int id = item->data(Qt::UserRole).toInt();

                    if (!ids.contains(id))
                    {
                        ids << id;
                    }
                }
            }

            if (ids.isEmpty() && currentItem())
            {
                ids << currentItem()->data(Qt::UserRole).toInt();
            }

            if (ids.isEmpty())
            {
                QListWidget::startDrag(supportedActions);
                return;
            }

            auto* mime = new QMimeData;
            mime->setData("application/x-r-audio-player-albums", mimeDataForIds(ids));
            auto* drag = new QDrag(this);
            drag->setMimeData(mime);
            drag->exec(Qt::CopyAction);
        }
    };

    class QueueTreeWidget : public QTreeWidget
    {
    public:
        explicit QueueTreeWidget(QWidget* parent = nullptr)
            : QTreeWidget(parent)
        {
        }

    protected:
        void wheelEvent(QWheelEvent* event) override
        {
            if (!ExactRowScroll::handle(this, event))
            {
                QTreeWidget::wheelEvent(event);
            }
        }

        void startDrag(Qt::DropActions supportedActions) override
        {
            QVector<int> indexes;

            for (QTreeWidgetItem* item : selectedItems())
            {
                if (item)
                {
                    const int index = item->data(0, Qt::UserRole).toInt();

                    if (!indexes.contains(index))
                    {
                        indexes << index;
                    }
                }
            }

            if (indexes.isEmpty() && currentItem())
            {
                indexes << currentItem()->data(0, Qt::UserRole).toInt();
            }

            if (indexes.isEmpty())
            {
                QTreeWidget::startDrag(supportedActions);
                return;
            }

            auto* mime = new QMimeData;
            mime->setData("application/x-r-audio-player-queue-indexes", mimeDataForIds(indexes));
            auto* drag = new QDrag(this);
            drag->setMimeData(mime);
            drag->exec(Qt::MoveAction);
        }
    };

    void paintAbsoluteItemContent(QPainter* painter, const QStyleOptionViewItem& option, QRect bounds, bool decoration)
    {
        if (!painter || !bounds.isValid())
        {
            return;
        }

        const int padding = qMax(6, option.fontMetrics.horizontalAdvance(QLatin1Char(' ')));
        bounds.adjust(padding, 0, -padding, 0);

        painter->save();
        painter->setClipRect(bounds);
        painter->setFont(option.font);

        const bool selected = option.state.testFlag(QStyle::State_Selected);
        const QPalette::ColorGroup group = !option.state.testFlag(QStyle::State_Enabled)
            ? QPalette::Disabled
            : (option.state.testFlag(QStyle::State_Active) ? QPalette::Active : QPalette::Inactive);
        painter->setPen(option.palette.color(group, selected ? QPalette::HighlightedText : QPalette::Text));

        if (decoration && !option.icon.isNull())
        {
            QSize iconSize = option.decorationSize;
            iconSize.scale(qMax(1, bounds.width()), qMax(1, bounds.height() - 4), Qt::KeepAspectRatio);
            const QRect iconRect(bounds.left(), bounds.center().y() - iconSize.height() / 2, iconSize.width(), iconSize.height());
            option.icon.paint(painter, iconRect, Qt::AlignCenter,
                              selected ? QIcon::Selected : QIcon::Normal, QIcon::Off);
            bounds.setLeft(iconRect.right() + padding);
        }

        if (bounds.width() > 0 && !option.text.isEmpty())
        {
            const QString text = option.fontMetrics.elidedText(option.text, Qt::ElideRight, bounds.width());
            painter->drawText(bounds, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine, text);
        }

        painter->restore();
    }

    void paintAbsoluteItemOption(QPainter* painter, const QStyleOptionViewItem& option)
    {
        const QStyle* style = option.widget ? option.widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &option, painter, option.widget);
    }

    class AbsoluteActionDelegate : public QStyledItemDelegate
    {
    public:
        explicit AbsoluteActionDelegate(QAbstractItemView* view)
            : QStyledItemDelegate(view),
              view(view),
              button(new QPushButton(view))
        {
            button->setObjectName(QStringLiteral("absoluteDownloadButton"));
            button->hide();

            if (view && view->viewport())
            {
                view->setMouseTracking(true);
                view->viewport()->setMouseTracking(true);
                view->viewport()->installEventFilter(this);
            }
        }

    protected:
        virtual bool hasAction(const QModelIndex& index) const = 0;
        virtual QRect actionRect(const QRect& itemRect, const QModelIndex& index) const = 0;

        void paintAction(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index,
                         const QRect& rect, const QString& text, const QFont& font) const
        {
            button->setText(text);
            button->setFont(font);
            button->setPalette(option.palette);
            button->resize(rect.size());
            button->ensurePolished();

            QStyleOptionButton buttonOption;
            buttonOption.initFrom(button);
            buttonOption.rect = QRect(QPoint(), rect.size());
            buttonOption.text = text;
            buttonOption.state &= ~(QStyle::State_MouseOver | QStyle::State_Sunken | QStyle::State_On);

            if (hoveredIndex == index)
            {
                buttonOption.state |= QStyle::State_MouseOver;

                if (pressedIndex == index)
                {
                    buttonOption.state |= QStyle::State_Sunken;
                }
            }

            painter->save();
            painter->translate(rect.topLeft());
            button->style()->drawControl(QStyle::CE_PushButton, &buttonOption, painter, button);
            painter->restore();
        }

        bool eventFilter(QObject* watched, QEvent* event) override
        {
            if (!view || watched != view->viewport())
            {
                return QStyledItemDelegate::eventFilter(watched, event);
            }

            const QEvent::Type type = event->type();

            if (type != QEvent::MouseMove && type != QEvent::Enter && type != QEvent::Leave
                && type != QEvent::MouseButtonPress && type != QEvent::MouseButtonRelease)
            {
                return QStyledItemDelegate::eventFilter(watched, event);
            }

            QPersistentModelIndex nextHovered;

            if (type != QEvent::Leave)
            {
                const QPoint position = type == QEvent::Enter
                    ? view->viewport()->mapFromGlobal(QCursor::pos())
                    : static_cast<QMouseEvent*>(event)->position().toPoint();
                const QModelIndex index = view->indexAt(position);

                if (index.isValid() && hasAction(index))
                {
                    const QRect rect = actionRect(view->visualRect(index), index);

                    if (rect.contains(position))
                    {
                        nextHovered = index;
                    }
                }
            }

            const QPersistentModelIndex oldHovered = hoveredIndex;
            hoveredIndex = nextHovered;

            if (type == QEvent::MouseButtonPress)
            {
                const auto* mouse = static_cast<QMouseEvent*>(event);

                if (mouse->button() == Qt::LeftButton)
                {
                    pressedIndex = hoveredIndex;
                }
            }
            else if (type == QEvent::MouseButtonRelease || type == QEvent::Leave)
            {
                const QPersistentModelIndex oldPressed = pressedIndex;
                pressedIndex = QPersistentModelIndex();
                updateIndex(oldPressed);
            }

            updateIndex(oldHovered);
            updateIndex(hoveredIndex);
            return QStyledItemDelegate::eventFilter(watched, event);
        }

    private:
        void updateIndex(const QPersistentModelIndex& index) const
        {
            if (index.isValid() && view && view->viewport())
            {
                view->viewport()->update(view->visualRect(index));
            }
        }

        QAbstractItemView* view = nullptr;
        QPushButton* button = nullptr;
        QPersistentModelIndex hoveredIndex;
        QPersistentModelIndex pressedIndex;
    };

    class AbsoluteTrackActionDelegate final : public AbsoluteActionDelegate
    {
    public:
        explicit AbsoluteTrackActionDelegate(QObject* parent = nullptr)
            : AbsoluteActionDelegate(qobject_cast<QAbstractItemView*>(parent))
        {}

        QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override
        {
            QSize size = AbsoluteActionDelegate::sizeHint(option, index);

            if (index.column() == 3 && !index.data(Qt::UserRole + 3).toString().isEmpty())
            {
                const int width = index.data(Qt::UserRole + 1).toInt();
                const int height = index.data(Qt::UserRole + 2).toInt();

                if (width > 0 && height > 0)
                {
                    size = QSize(qMax(size.width(), width + 20), qMax(size.height(), height + 6));
                }
            }

            return size;
        }

        void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override
        {
            if (index.column() != 3)
            {
                QStyledItemDelegate::paint(painter, option, index);
                return;
            }

            QStyleOptionViewItem itemOption(option);
            initStyleOption(&itemOption, index);
            const QString text = index.data(Qt::UserRole + 3).toString();
            itemOption.text.clear();
            itemOption.icon = QIcon();
            itemOption.features &= ~QStyleOptionViewItem::HasDisplay;
            itemOption.features &= ~QStyleOptionViewItem::HasDecoration;
            paintAbsoluteItemOption(painter, itemOption);

            if (text.isEmpty())
            {
                return;
            }

            const int width = qMax(index.data(Qt::UserRole + 1).toInt(), 1);
            const int height = qMax(index.data(Qt::UserRole + 2).toInt(), 1);
            const QRect rect = actionRect(option.rect, index);
            const QFont buttonFont = index.data(Qt::UserRole + 4).value<QFont>();
            paintAction(painter, itemOption, index, rect, text, buttonFont.family().isEmpty() ? itemOption.font : buttonFont);
        }

    private:
        bool hasAction(const QModelIndex& index) const override
        {
            return index.column() == 3 && !index.data(Qt::UserRole + 3).toString().isEmpty();
        }

        QRect actionRect(const QRect& itemRect, const QModelIndex& index) const override
        {
            const int width = qMax(index.data(Qt::UserRole + 1).toInt(), 1);
            const int height = qMax(index.data(Qt::UserRole + 2).toInt(), 1);
            QRect rect(0, 0, width, height);
            rect.moveCenter(itemRect.center());
            return rect;
        }
    };

    class AbsoluteTrackTitleDelegate final : public QStyledItemDelegate
    {
    public:
        using QStyledItemDelegate::QStyledItemDelegate;

        void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override
        {
            const QModelIndex actionIndex = index.sibling(index.row(), 3);

            if (!actionIndex.data(Qt::UserRole).toBool())
            {
                QStyledItemDelegate::paint(painter, option, index);
                return;
            }

            QStyleOptionViewItem content(option);
            initStyleOption(&content, index);
            QStyleOptionViewItem background(content);
            background.text.clear();
            background.icon = QIcon();
            background.features &= ~QStyleOptionViewItem::HasDisplay;
            background.features &= ~QStyleOptionViewItem::HasDecoration;
            paintAbsoluteItemOption(painter, background);
            paintAbsoluteItemContent(painter, content, option.rect.adjusted(0, 0, -12, 0), false);
        }
    };

    constexpr int absoluteAlbumRole = Qt::UserRole + 10;
    constexpr int absoluteAlbumButtonTextRole = Qt::UserRole + 11;
    constexpr int absoluteAlbumButtonWidthRole = Qt::UserRole + 12;
    constexpr int absoluteAlbumButtonHeightRole = Qt::UserRole + 13;
    constexpr int absoluteAlbumButtonFontRole = Qt::UserRole + 14;
    constexpr int absoluteAlbumDownloadedRole = Qt::UserRole + 15;

    class AbsoluteAlbumDelegate final : public AbsoluteActionDelegate
    {
    public:
        AbsoluteAlbumDelegate(std::function<void(int)> action, QObject* parent)
            : AbsoluteActionDelegate(qobject_cast<QAbstractItemView*>(parent)),
              action(std::move(action))
        {}

        QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override
        {
            QSize size = AbsoluteActionDelegate::sizeHint(option, index);

            if (index.data(absoluteAlbumRole).toBool())
            {
                size.setHeight(qMax(size.height(), index.data(absoluteAlbumButtonHeightRole).toInt() + 6));
            }

            return size;
        }

        void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override
        {
            if (!index.data(absoluteAlbumRole).toBool())
            {
                QStyledItemDelegate::paint(painter, option, index);
                return;
            }

            const QRect actionRect = buttonRect(option, index);
            QStyleOptionViewItem background(option);
            initStyleOption(&background, index);
            background.text.clear();
            background.icon = QIcon();
            background.features &= ~QStyleOptionViewItem::HasDisplay;
            background.features &= ~QStyleOptionViewItem::HasDecoration;
            paintAbsoluteItemOption(painter, background);

            QStyleOptionViewItem content(option);
            initStyleOption(&content, index);
            QRect contentRect = option.rect;
            contentRect.setRight(qMax(contentRect.left(), actionRect.left() - 20));
            paintAbsoluteItemContent(painter, content, contentRect, true);
            const QString text = index.data(absoluteAlbumButtonTextRole).toString();
            const QFont buttonFont = index.data(absoluteAlbumButtonFontRole).value<QFont>();
            paintAction(painter, option, index, actionRect, text, buttonFont.family().isEmpty() ? option.font : buttonFont);
        }

        bool editorEvent(QEvent* event, QAbstractItemModel*, const QStyleOptionViewItem& option, const QModelIndex& index) override
        {
            if (!index.data(absoluteAlbumRole).toBool() || event->type() != QEvent::MouseButtonRelease)
            {
                return false;
            }

            const auto* mouse = static_cast<QMouseEvent*>(event);

            if (mouse->button() != Qt::LeftButton || !buttonRect(option, index).contains(mouse->position().toPoint()))
            {
                return false;
            }

            if (action)
            {
                action(index.data(Qt::UserRole).toInt());
            }

            return true;
        }

    private:
        bool hasAction(const QModelIndex& index) const override
        {
            return index.data(absoluteAlbumRole).toBool();
        }

        QRect actionRect(const QRect& itemRect, const QModelIndex& index) const override
        {
            const int width = qMax(1, index.data(absoluteAlbumButtonWidthRole).toInt());
            const int height = qMax(1, index.data(absoluteAlbumButtonHeightRole).toInt());
            QRect rect(0, 0, width, height);
            rect.moveCenter(QPoint(itemRect.right() - width / 2 - 4, itemRect.center().y()));
            return rect;
        }

        QRect buttonRect(const QStyleOptionViewItem& option, const QModelIndex& index) const
        {
            return actionRect(option.rect, index);
        }

        std::function<void(int)> action;
    };

    QString signParams(QMap<QString, QString> params)
    {
        QString material;

        for (auto it = params.cbegin(); it != params.cend(); ++it)
        {
            material += it.key();
            material += it.value();
        }

        material += QString::fromLatin1(lastfmSecret);
        return QString::fromLatin1(QCryptographicHash::hash(material.toUtf8(), QCryptographicHash::Md5).toHex());
    }


    QImage boxBlurred(QImage image, int radius)
    {
        radius = qBound(0, radius, 64);

        if (radius <= 0 || image.isNull())
        {
            return image;
        }

        image = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        QImage temp(image.size(), image.format());
        QImage out(image.size(), image.format());
        const int w = image.width();
        const int h = image.height();
        const int passes = 3;

        for (int pass = 0; pass < passes; ++pass)
        {
            const QImage& srcH = pass == 0 ? image : out;

            for (int y = 0; y < h; ++y)
            {
                const QRgb* src = reinterpret_cast<const QRgb*>(srcH.constScanLine(y));
                QRgb* dst = reinterpret_cast<QRgb*>(temp.scanLine(y));
                int a = 0;
                int r = 0;
                int g = 0;
                int b = 0;
                int count = 0;

                for (int x = -radius; x <= radius && x < w; ++x)
                {
                    if (x >= 0)
                    {
                        const QRgb px = src[x];
                        a += qAlpha(px);
                        r += qRed(px);
                        g += qGreen(px);
                        b += qBlue(px);
                        ++count;
                    }
                }

                for (int x = 0; x < w; ++x)
                {
                    dst[x] = qRgba(r / count, g / count, b / count, a / count);
                    const int remove = x - radius;
                    const int add = x + radius + 1;

                    if (remove >= 0)
                    {
                        const QRgb px = src[remove];
                        a -= qAlpha(px);
                        r -= qRed(px);
                        g -= qGreen(px);
                        b -= qBlue(px);
                        --count;
                    }

                    if (add < w)
                    {
                        const QRgb px = src[add];
                        a += qAlpha(px);
                        r += qRed(px);
                        g += qGreen(px);
                        b += qBlue(px);
                        ++count;
                    }
                }
            }

            for (int x = 0; x < w; ++x)
            {
                int a = 0;
                int r = 0;
                int g = 0;
                int b = 0;
                int count = 0;

                for (int y = -radius; y <= radius && y < h; ++y)
                {
                    if (y >= 0)
                    {
                        const QRgb px = reinterpret_cast<const QRgb*>(temp.constScanLine(y))[x];
                        a += qAlpha(px);
                        r += qRed(px);
                        g += qGreen(px);
                        b += qBlue(px);
                        ++count;
                    }
                }

                for (int y = 0; y < h; ++y)
                {
                    reinterpret_cast<QRgb*>(out.scanLine(y))[x] = qRgba(r / count, g / count, b / count, a / count);
                    const int remove = y - radius;
                    const int add = y + radius + 1;

                    if (remove >= 0)
                    {
                        const QRgb px = reinterpret_cast<const QRgb*>(temp.constScanLine(remove))[x];
                        a -= qAlpha(px);
                        r -= qRed(px);
                        g -= qGreen(px);
                        b -= qBlue(px);
                        --count;
                    }

                    if (add < h)
                    {
                        const QRgb px = reinterpret_cast<const QRgb*>(temp.constScanLine(add))[x];
                        a += qAlpha(px);
                        r += qRed(px);
                        g += qGreen(px);
                        b += qBlue(px);
                        ++count;
                    }
                }
            }
        }

        return out;
    }

    struct ImageBackgroundFilter final : QObject
    {
        QWidget* host = nullptr;
        QString path;
        bool fill = true;
        QPixmap source;
        QPixmap cached;
        QSize lastSize;
        QMovie* movie = nullptr;
        QPointer<GpuBackgroundWidget> gpu;
        bool gpuFailed = false;
        qint64 lastMovieFrameMs = 0;
        qint64 lastSourceKey = 0;
        qint64 lastRebuildMs = 0;
        int lastBlurRadius = -1;
        bool lastBlur = false;

        ~ImageBackgroundFilter() override
        {
            if (gpu)
            {
                gpu->setFailureHandler({});
                gpu->hide();
                gpu->deleteLater();
            }
        }

        bool activeHost() const
        {
            if (!host || !host->isVisible())
            {
                return false;
            }

            QWidget* win = host->window();

            if (win && (win->isMinimized() || !win->isVisible()))
            {
                return false;
            }

            return true;
        }

        void updateMovieRunning()
        {
            if (!movie)
            {
                return;
            }

            if (activeHost())
            {
                movie->setPaused(false);
            }
            else
            {
                movie->setPaused(true);
            }
        }

        ImageBackgroundFilter(QWidget* h, const QString& p, bool f) : QObject(h), host(h), path(p), fill(f)
        {
            setObjectName(QStringLiteral("__r_background_filter"));
            const QString suffix = QFileInfo(path).suffix().toLower();

            if (suffix == QStringLiteral("gif") || suffix == QStringLiteral("webp") || suffix == QStringLiteral("mng"))
            {
                if (host->property("gpuAnimatedBackground").toBool())
                {
                    gpu = new GpuBackgroundWidget(host);
                    gpu->setObjectName(QStringLiteral("__r_gpu_background"));
                    gpu->setGeometry(host->rect());
                    gpu->setFailureHandler([this] {
                        gpuFailed = true;

                        if (gpu)
                        {
                            gpu->hide();
                        }

                        lastSize = QSize();
                        rebuild();

                        if (host)
                        {
                            host->update();
                        }
                    });
                    gpu->lower();
                    gpu->show();
                    QTimer::singleShot(500, this, [this] {
                        if (gpu && activeHost() && !gpu->rendererReady())
                        {
                            gpuFailed = true;
                            gpu->hide();
                            lastSize = QSize();
                            rebuild();

                            if (host)
                            {
                                host->update();
                            }
                        }
                    });
                }

                movie = new QMovie(path, QByteArray(), this);
                movie->setCacheMode(QMovie::CacheNone);

                if (movie->isValid())
                {
                    QObject::connect(movie, &QMovie::frameChanged, this, [this](int) {
                        if (!activeHost())
                        {
                            updateMovieRunning();
                            return;
                        }

                        const qint64 now = QDateTime::currentMSecsSinceEpoch();
                        const int minFrameMs = 66;

                        if (lastMovieFrameMs > 0 && now - lastMovieFrameMs < minFrameMs)
                        {
                            return;
                        }

                        QImage frameImage = movie->currentImage();

                        if (frameImage.isNull())
                        {
                            return;
                        }

                        lastMovieFrameMs = now;
                        source = QPixmap::fromImage(frameImage.convertToFormat(QImage::Format_ARGB32_Premultiplied));
                        lastSourceKey = 0;

                        if (gpu && !gpuFailed)
                        {
                            gpu->setFrame(frameImage, fill);
                        }
                        else
                        {
                            rebuild();

                            if (host)
                            {
                                host->update();
                            }
                        }
                    });

                    movie->start();
                    updateMovieRunning();
                    QImage frameImage = movie->currentImage();

                    if (!frameImage.isNull())
                    {
                        source = QPixmap::fromImage(frameImage.convertToFormat(QImage::Format_ARGB32_Premultiplied));

                        if (gpu && !gpuFailed)
                        {
                            gpu->setFrame(frameImage, fill);
                        }
                    }
                }
                else
                {
                    movie->deleteLater();
                    movie = nullptr;
                }
            }

            if (source.isNull())
            {
                source = loadPixmapPreservingAlpha(path);
            }

            rebuild();
        }

        void rebuild()
        {
            if (!host || source.isNull())
            {
                cached = QPixmap();
                return;
            }

            if (gpu && !gpuFailed)
            {
                gpu->setGeometry(host->rect());
                gpu->lower();
                cached = QPixmap();
                return;
            }

            const qreal dpr = host->devicePixelRatioF();
            const QSize targetPx(qMax(1, int(host->width() * dpr)), qMax(1, int(host->height() * dpr)));
            const int blurRadius = host->property("backgroundBlurRadius").toInt();
            const bool animated = movie != nullptr;
            const bool blur = host->property("backgroundBlur").toBool() && !animated;
            const qint64 key = source.cacheKey();
            const qint64 now = QDateTime::currentMSecsSinceEpoch();

            if (movie && lastRebuildMs > 0 && now - lastRebuildMs < 66 && targetPx == lastSize && blurRadius == lastBlurRadius && blur == lastBlur)
            {
                return;
            }

            if (targetPx == lastSize && key == lastSourceKey && blurRadius == lastBlurRadius && blur == lastBlur)
            {
                return;
            }

            lastSize = targetPx;
            lastSourceKey = key;
            lastBlurRadius = blurRadius;
            lastBlur = blur;
            lastRebuildMs = now;

            if (!fill)
            {
                cached = normalizedPixmap(source).scaled(targetPx, Qt::IgnoreAspectRatio, animated ? Qt::FastTransformation : Qt::SmoothTransformation);
                cached.setDevicePixelRatio(dpr);

                if (blur && blurRadius > 0 && !cached.isNull())
                {
                    cached = QPixmap::fromImage(boxBlurred(cached.toImage(), blurRadius));
                    cached.setDevicePixelRatio(dpr);
                }

                return;
            }

            const QPixmap sourcePixmap = normalizedPixmap(source);
            const int sw = sourcePixmap.width();
            const int sh = sourcePixmap.height();
            const int dw = targetPx.width();
            const int dh = targetPx.height();

            if (sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0)
            {
                cached = QPixmap();
                return;
            }

            QRect src;

            if (sw * dh > dw * sh)
            {
                const int cw = sh * dw / dh;
                src = QRect((sw - cw) / 2, 0, cw, sh);
            }
            else
            {
                const int ch = sw * dh / dw;
                src = QRect(0, (sh - ch) / 2, sw, ch);
            }

            cached = sourcePixmap.copy(src).scaled(targetPx, Qt::IgnoreAspectRatio, animated ? Qt::FastTransformation : Qt::SmoothTransformation);
            cached.setDevicePixelRatio(dpr);

            if (blur && blurRadius > 0 && !cached.isNull())
            {
                cached = QPixmap::fromImage(boxBlurred(cached.toImage(), blurRadius));
                cached.setDevicePixelRatio(dpr);
            }
        }

        bool eventFilter(QObject* object, QEvent* event) override
        {
            if (object != host)
            {
                return QObject::eventFilter(object, event);
            }

            if (event->type() == QEvent::Resize || event->type() == QEvent::Show || event->type() == QEvent::WindowStateChange || event->type() == QEvent::Hide)
            {
                updateMovieRunning();
                lastSize = QSize();

                if (gpu && !gpuFailed)
                {
                    gpu->setGeometry(host->rect());
                    gpu->lower();
                    gpu->setVisible(activeHost());
                }

                if (activeHost())
                {
                    rebuild();
                }
            }
            else if (event->type() == QEvent::Paint && !cached.isNull())
            {
                QPainter painter(host);
                painter.setCompositionMode(QPainter::CompositionMode_Source);
                painter.fillRect(host->rect(), host->palette().brush(QPalette::Window));
                painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
                painter.drawPixmap(0, 0, cached);
            }

            return QObject::eventFilter(object, event);
        }
    };

    void updateBackgroundFilter(QWidget* host, const QString& path, bool fill)
    {
        if (!host)
        {
            return;
        }

        const QObjectList children = host->children();

        for (QObject* child : children)
        {
            if (child && child->objectName() == QStringLiteral("__r_background_filter"))
            {
                host->removeEventFilter(child);
                child->deleteLater();
            }

            if (auto* gpu = dynamic_cast<GpuBackgroundWidget*>(child); gpu && gpu->objectName() == QStringLiteral("__r_gpu_background"))
            {
                gpu->hide();
                gpu->deleteLater();
            }
        }

        if (!BackgroundImage::isActive(path))
        {
            host->setAttribute(Qt::WA_NoSystemBackground, false);
            host->setAttribute(Qt::WA_OpaquePaintEvent, false);
            host->update();
            return;
        }

        host->setAutoFillBackground(false);
        host->setAttribute(Qt::WA_NoSystemBackground, true);
        host->setAttribute(Qt::WA_OpaquePaintEvent, false);
        host->setAttribute(Qt::WA_StyledBackground, true);
        auto* filter = new ImageBackgroundFilter(host, path, fill);
        host->installEventFilter(filter);
        host->update();
    }


    class ElidedLabel final : public QLabel
    {
    public:
        using QLabel::QLabel;

    protected:
        void paintEvent(QPaintEvent*) override
        {
            QPainter painter(this);
            painter.setFont(font());
            painter.setPen(palette().color(QPalette::WindowText));
            painter.drawText(contentsRect(), alignment(), fontMetrics().elidedText(text(), Qt::ElideRight, contentsRect().width()));
        }
    };

    class TextChipLabel final : public QLabel
    {
    public:
        using QLabel::QLabel;

    protected:
        void paintEvent(QPaintEvent* event) override
        {
            if (!property("chipActive").toBool() || text().isEmpty())
            {
                QLabel::paintEvent(event);
                return;
            }

            QPainter painter(this);
            painter.setRenderHint(QPainter::Antialiasing);
            const QRect area = contentsRect();
            const int padding = std::max(2, property("chipPadding").toInt());
            const int radius = qMax(0, property("chipRadius").toInt());
            QColor background(property("chipColor").toString());

            if (!background.isValid())
            {
                background = QColor(0, 0, 0, 128);
            }

            const int flags = Qt::TextWordWrap | Qt::AlignCenter;
            QFontMetrics metrics(font());
            QRect textRect = metrics.boundingRect(QRect(0, 0, qMax(1, area.width()), qMax(1, area.height())), flags, text());

            if (textRect.height() > area.height())
            {
                textRect = metrics.boundingRect(QRect(0, 0, qMax(1, area.width()), 10000), flags, text());
            }

            const int singleLineWidth = metrics.horizontalAdvance(text());
            textRect.setWidth(qMin(area.width(), qMax(textRect.width(), singleLineWidth)));
            textRect.setHeight(qMax(metrics.height(), textRect.height()));
            textRect.moveLeft(area.left() + (area.width() - textRect.width()) / 2);
            textRect.moveTop(area.top() + qMax(0, (area.height() - textRect.height()) / 2));
            const QRect backgroundRect = textRect.adjusted(-padding, -padding, padding, padding).intersected(rect());
            painter.setBrush(background);
            painter.setPen(Qt::NoPen);
            painter.drawRoundedRect(backgroundRect, radius, radius);
            painter.setPen(palette().color(QPalette::WindowText));
            painter.drawText(textRect, flags, text());
        }
    };

    class VisualizerWidget final : public QWidget
    {
    public:
        explicit VisualizerWidget(int refreshMs, QWidget* parent = nullptr) : QWidget(parent), bars(24, 0.0f)
        {
            setObjectName(QStringLiteral("visualizer"));
            setMinimumSize(96, 44);
            setMaximumWidth(170);
            setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
            timer.setInterval(qBound(1, refreshMs, 1000));
            timer.setTimerType(Qt::CoarseTimer);
            QObject::connect(&timer, &QTimer::timeout, this, [this] { tick(); });
            updateTimerState();
        }

        void setVisible(bool visible) override
        {
            QWidget::setVisible(visible);
            updateTimerState();
        }

        void setEngine(PlaybackEngine* value)
        {
            engine = value;
        }

        void setRefreshMs(int value)
        {
            timer.setInterval(qBound(1, value, 1000));
        }

        void setSlope(double value)
        {
            slopeDbPerOctave = qBound(-24.0, value, 24.0);
        }

        void setFactor(double value)
        {
            factor = qBound(0.05, value, 16.0);
        }

        void setWeighting(const QString& value)
        {
            weighting = value.trimmed().toLower();
        }

    protected:
        bool event(QEvent* event) override
        {
            const bool handled = QWidget::event(event);

            if (event->type() == QEvent::Show || event->type() == QEvent::Hide || event->type() == QEvent::WindowStateChange)
            {
                updateTimerState();
            }

            return handled;
        }

        void paintEvent(QPaintEvent*) override
        {
            QPainter painter(this);
            painter.setRenderHint(QPainter::Antialiasing);
            QColor color = palette().color(QPalette::WindowText);
            color.setAlpha(210);
            painter.setPen(Qt::NoPen);
            painter.setBrush(color);
            const int count = bars.size();
            const int gap = 2;
            const int w = qMax(2, (width() - gap * (count - 1)) / count);
            const int base = height() - 2;

            for (int i = 0; i < count; ++i)
            {
                const int h = qMax(2, int((height() - 4) * qBound(0.0f, bars[i], 1.0f)));
                const int x = i * (w + gap);
                painter.drawRoundedRect(QRect(x, base - h, w, h), 1.5, 1.5);
            }
        }

    private:
        PlaybackEngine* engine = nullptr;
        QTimer timer;
        QVector<float> bars;
        double slopeDbPerOctave = 4.5;
        double factor = 1.0;
        QString weighting = QStringLiteral("none");

        void updateTimerState()
        {
            const bool active = isVisible() && (!window() || window()->isVisible()) && engine && engine->state() == PlaybackEngine::State::Playing;

            if (active && !timer.isActive())
            {
                timer.start();
            }
            else if (!active && timer.isActive())
            {
                timer.stop();
            }
        }

        void tick()
        {
            if (!isVisible() || (window() && !window()->isVisible()) || !engine || engine->state() != PlaybackEngine::State::Playing)
            {
                updateTimerState();
                return;
            }

            const QVector<float> spectrum = engine ? engine->spectrumBands() : QVector<float>();

            if (!spectrum.isEmpty())
            {
                if (bars.size() != spectrum.size())
                {
                    bars.fill(0.0f, spectrum.size());
                }

                for (int i = 0; i < bars.size(); ++i)
                {
                    const double ratio = bars.size() <= 1 ? 0.0 : double(i) / double(bars.size() - 1);
                    const double hz = 20.0 * std::pow(20000.0 / 20.0, ratio);
                    double db = slopeDbPerOctave * std::log2(std::max(1.0, hz) / 1000.0);

                    if (weighting == QStringLiteral("a"))
                    {
                        db += hz < 1000.0 ? -8.0 * std::log2(1000.0 / std::max(20.0, hz)) : 0.0;
                    }
                    else if (weighting == QStringLiteral("bass"))
                    {
                        db += hz < 220.0 ? 6.0 : 0.0;
                    }

                    const float target = qBound(0.0f, float(double(spectrum.value(i)) * factor * std::pow(10.0, db / 20.0)), 1.0f);
                    bars[i] = std::max(target, bars[i] * 0.82f);
                }
            }
            else
            {
                for (float& bar : bars)
                {
                    bar *= 0.82f;
                }
            }

            update();
        }
    };

    class TargetDialogBackgroundFilter final : public QObject
    {
    public:
        TargetDialogBackgroundFilter(QWidget* host, const AppSettings& settings) : QObject(host), host(host), settings(settings)
        {
            load();
        }

    private:
        QWidget* host = nullptr;
        AppSettings settings;
        QPixmap source;
        QPixmap cached;
        QMovie* movie = nullptr;
        QSize lastSize;
        qint64 lastSourceKey = 0;
        qint64 lastRebuildMs = 0;
        qint64 lastMovieFrameMs = 0;

        bool activeHost() const
        {
            return host && host->isVisible() && (!host->window() || !host->window()->isMinimized());
        }

        void updateMovieRunning()
        {
            if (!movie)
            {
                return;
            }

            if (activeHost())
            {
                if (movie->state() != QMovie::Running)
                {
                    movie->start();
                }
            }
            else if (movie->state() == QMovie::Running)
            {
                movie->setPaused(true);
            }
        }

        void load()
        {
            const QString path = settings.backgroundImagePath;

            if (path.isEmpty() || !QFileInfo::exists(path))
            {
                return;
            }

            const QString suffix = QFileInfo(path).suffix().toLower();

            if (suffix == QStringLiteral("gif") || suffix == QStringLiteral("webp") || suffix == QStringLiteral("mng"))
            {
                movie = new QMovie(path, QByteArray(), this);
                movie->setCacheMode(QMovie::CacheNone);

                if (movie->isValid())
                {
                    QObject::connect(movie, &QMovie::frameChanged, this, [this] {
                        if (!activeHost())
                        {
                            updateMovieRunning();
                            return;
                        }

                        const qint64 now = QDateTime::currentMSecsSinceEpoch();

                        if (lastMovieFrameMs > 0 && now - lastMovieFrameMs < 66)
                        {
                            return;
                        }

                        QPixmap frame = movie->currentPixmap();

                        if (frame.isNull() || frame.cacheKey() == lastSourceKey)
                        {
                            return;
                        }

                        lastMovieFrameMs = now;
                        source = frame;
                        rebuild();

                        if (host)
                        {
                            host->update();
                        }
                    });

                    movie->start();
                    updateMovieRunning();
                    source = movie->currentPixmap();
                }
                else
                {
                    movie->deleteLater();
                    movie = nullptr;
                }
            }

            if (source.isNull())
            {
                source = loadPixmapPreservingAlpha(path);
            }

            rebuild();
        }

        void rebuild()
        {
            if (!host || source.isNull())
            {
                cached = QPixmap();
                return;
            }

            const qreal dpr = host->devicePixelRatioF();
            const QSize targetPx(qMax(1, int(host->width() * dpr)), qMax(1, int(host->height() * dpr)));
            const qint64 key = source.cacheKey();
            const qint64 now = QDateTime::currentMSecsSinceEpoch();

            if (movie && lastRebuildMs > 0 && now - lastRebuildMs < 66 && targetPx == lastSize)
            {
                return;
            }

            if (targetPx == lastSize && key == lastSourceKey)
            {
                return;
            }

            lastSize = targetPx;
            lastSourceKey = key;
            lastRebuildMs = now;

            if (settings.fillBackground)
            {
                QPixmap scaled = normalizedPixmap(source).scaled(targetPx, Qt::KeepAspectRatioByExpanding, movie ? Qt::FastTransformation : Qt::SmoothTransformation);
                const QRect crop((scaled.width() - targetPx.width()) / 2, (scaled.height() - targetPx.height()) / 2, targetPx.width(), targetPx.height());
                cached = scaled.copy(crop);
            }
            else
            {
                cached = normalizedPixmap(source).scaled(targetPx, Qt::IgnoreAspectRatio, movie ? Qt::FastTransformation : Qt::SmoothTransformation);
            }

            const int blur = movie ? 0 : qMax(12, SkinManager::load(settings.skinName).backgroundBlurRadius);

            if (blur > 0 && !cached.isNull())
            {
                cached = QPixmap::fromImage(boxBlurred(cached.toImage(), blur));
            }

            cached.setDevicePixelRatio(dpr);
        }

        bool eventFilter(QObject* object, QEvent* event) override
        {
            if (object != host)
            {
                return QObject::eventFilter(object, event);
            }

            if (event->type() == QEvent::Resize || event->type() == QEvent::Show || event->type() == QEvent::WindowStateChange || event->type() == QEvent::Hide)
            {
                updateMovieRunning();
                lastSize = QSize();

                if (activeHost())
                {
                    rebuild();
                }
            }
            else if (event->type() == QEvent::Paint && !cached.isNull())
            {
                QPainter painter(host);
                painter.drawPixmap(0, 0, cached);
                const Skin skin = SkinManager::load(settings.skinName);
                QColor dim(skin.panel);
                dim.setAlpha(settings.backgroundImagePath.isEmpty() ? skin.panelOpacity : skin.backgroundPanelOpacity);
                painter.fillRect(host->rect(), dim);
                return true;
            }

            return QObject::eventFilter(object, event);

        }
    };

    class SecretDeveloperOverlay : public QWidget
    {
    public:
        explicit SecretDeveloperOverlay(QWidget* target) : QWidget(target), host(target)
        {
            setAttribute(Qt::WA_TransparentForMouseEvents, true);
            setAttribute(Qt::WA_NoSystemBackground, true);
            setAttribute(Qt::WA_TranslucentBackground, true);
            setMouseTracking(true);
            if (host)
            {
                setGeometry(host->rect());
                host->installEventFilter(this);
            }
            qApp->installEventFilter(this);
            refreshTimer.setInterval(980);
            connect(&refreshTimer, &QTimer::timeout, this, [this]
            {
                ++frame;
                update();
            });
            refreshTimer.start();
            raise();
            show();
        }

        ~SecretDeveloperOverlay() override
        {
            qApp->removeEventFilter(this);
            if (host)
            {
                host->removeEventFilter(this);
            }
        }

    protected:
        bool eventFilter(QObject* object, QEvent* event) override
        {
            if (object == host && event->type() == QEvent::Resize && host)
            {
                setGeometry(host->rect());
                raise();
                update();
            }
            else if ((event->type() == QEvent::MouseMove || event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonRelease) && host)
            {
                auto* mouse = static_cast<QMouseEvent*>(event);
                pointer = mapFromGlobal(mouse->globalPosition().toPoint());
                pointerTrail.enqueue(pointer);
                while (pointerTrail.size() > 18)
                {
                    pointerTrail.dequeue();
                }
                update();
            }
            return QWidget::eventFilter(object, event);
        }

        void paintEvent(QPaintEvent*) override
        {
            if (!host)
            {
                return;
            }

            QPainter painter(this);
            painter.setRenderHint(QPainter::Antialiasing, false);
            const int w = width();
            const int h = height();
            const QVector<QColor> colors{
                QColor(255, 0, 255, 170),
                QColor(0, 255, 255, 160),
                QColor(255, 255, 0, 150),
                QColor(0, 255, 0, 145),
                QColor(255, 80, 0, 145)
            };

            painter.setPen(QPen(QColor(80, 255, 80, 80), 1, Qt::DashLine));
            for (int x = int(frame % 24); x < w; x += 24)
            {
                painter.drawLine(x, 0, x, h);
            }
            for (int y = int((frame * 2) % 24); y < h; y += 24)
            {
                painter.drawLine(0, y, w, y);
            }

            const QList<QWidget*> widgets = host->findChildren<QWidget*>();
            for (int i = 0; i < widgets.size(); ++i)
            {
                QWidget* widget = widgets.at(i);
                if (!widget || widget == this || !widget->isVisible() || widget->property("secretIgnored").toBool())
                {
                    continue;
                }
                const QPoint topLeft = widget->mapTo(host, QPoint(0, 0));
                QRect rect(topLeft, widget->size());
                if (!rect.intersects(this->rect()))
                {
                    continue;
                }
                QColor color = colors.at(i % colors.size());
                painter.setPen(QPen(color, 1 + (i % 3), i % 2 ? Qt::DashLine : Qt::SolidLine));
                painter.drawRect(rect.adjusted(0, 0, -1, -1));
                if (i % 5 == 0)
                {
                    QColor fill = color;
                    fill.setAlpha(22 + int((frame + i) % 35));
                    painter.fillRect(rect.adjusted(2, 2, -2, -2), fill);
                }
                if (i % 7 == 0 && rect.width() > 34 && rect.height() > 18)
                {
                    painter.setPen(QPen(color, 1));
                    painter.drawLine(rect.left(), rect.center().y(), rect.right(), rect.center().y());
                    painter.drawLine(rect.center().x(), rect.top(), rect.center().x(), rect.bottom());
                }
                if (i % 11 == 0 && rect.width() > 64 && rect.height() > 22)
                {
                    const QString name = widget->objectName().isEmpty() ? QString::fromLatin1(widget->metaObject()->className()) : widget->objectName();
                    QFont font = painter.font();
                    font.setPointSize(7);
                    font.setBold(true);
                    painter.setFont(font);
                    painter.setPen(color.lighter(130));
                    painter.drawText(rect.adjusted(3, 2, -3, -2), Qt::AlignLeft | Qt::AlignTop, name.left(28));
                }
            }

            for (int i = 0; i < 12; ++i)
            {
                const int barH = 4 + ((i + int(frame)) % 13);
                const int x = 12 + i * qMax(16, w / 16);
                const int y = 4 + ((i * 17 + int(frame) * 3) % qMax(20, h / 5));
                QColor color = colors.at(i % colors.size());
                color.setAlpha(120);
                painter.fillRect(QRect(x, y, qMax(8, w / 40), barH), color);
            }

            painter.setPen(QPen(QColor(255, 255, 255, 190), 1));
            for (int i = 0; i < pointerTrail.size(); ++i)
            {
                QColor color(255, 255, 255, 50 + i * 10);
                painter.setPen(QPen(color, 1 + (i % 4)));
                painter.drawEllipse(pointerTrail.at(i), 5 + i, 5 + i);
            }

            if (!pointer.isNull())
            {
                painter.setPen(QPen(QColor(255, 255, 255, 210), 1));
                painter.drawLine(pointer.x(), 0, pointer.x(), h);
                painter.drawLine(0, pointer.y(), w, pointer.y());
                painter.drawEllipse(pointer, 18, 18);
            }

            QFont hudFont = painter.font();
            hudFont.setPointSize(8);
            hudFont.setBold(true);
            painter.setFont(hudFont);
            painter.setPen(QColor(0, 0, 0, 220));
            painter.fillRect(QRect(7, 7, 292, 82), QColor(255, 255, 0, 150));
            painter.drawText(QRect(13, 10, 280, 18), QStringLiteral("show taps | pointer location | layout bounds"));
            painter.drawText(QRect(13, 30, 280, 18), QStringLiteral("strict mode | gpu bars | overdraw debug"));
            painter.drawText(QRect(13, 50, 280, 18), QStringLiteral("x:%1 y:%2 frame:%3").arg(pointer.x()).arg(pointer.y()).arg(frame));
            painter.drawText(QRect(13, 70, 280, 18), QStringLiteral("debugging debugging itself"));
        }

    private:
        QWidget* host = nullptr;
        QTimer refreshTimer;
        quint64 frame = 0;
        QPoint pointer;
        QQueue<QPoint> pointerTrail;
    };

}

MainWindow::MainWindow(AppSettings* settings, QWidget* parent) : QMainWindow(parent), settings(settings)
{
    setObjectName(QStringLiteral("root"));
    setWindowTitle(QStringLiteral("r audio player"));
    setWindowIcon(QIcon(QStringLiteral(":/icons/app.png")));
    setMinimumSize(640, 480);
    player.setVolume(settings->volume);
    player.setDspSettings(settings->dsp);
    player.setOutputConfig(settings->outputDeviceName, settings->outputSampleRate, settings->outputChannels);
    player.setPositionRefreshMs(settings->progressBarRefreshMs);
    player.setQueuePlaybackEnabled(settings->autoplay);
    discordPresence = new DiscordRichPresence(this);
    discordPresence->setEnabled(settings->discordRichPresence);
    listenAlong = new ListenAlongService(&player, this);
    absoluteDownloadRefreshTimer.setSingleShot(true);
    absoluteDownloadRefreshTimer.setInterval(35);
    QObject::connect(&absoluteDownloadRefreshTimer, &QTimer::timeout, this, [this] {
        refreshAbsoluteTrackDownloadButtons();
        refreshAbsoluteAlbumDownloadButtons(true);
    });
    const QStringList declinedLyrics = QSettings().value(QStringLiteral("lyrics/declinedBuildTracks")).toStringList();
    for (const QString& key : declinedLyrics)
    {
        if (!key.isEmpty())
        {
            declinedLyricsBuildTrackKeys.insert(key);
        }
    }
    buildUi();
    connectUi();
    applySkinAndBackground();
    refreshCurrentTrackPresentation();
    refreshNowPlayingBalance();

    if (QCoreApplication::arguments().contains(QStringLiteral("--secret-gui")))
    {
        applySecretMutilation();
    }

    if (nowPlayingContainer && nowPlayingContainer->layout())
    {
        nowPlayingContainer->layout()->activate();
    }

    if (nowPlayingContainer)
    {
        nowPlayingContainer->updateGeometry();
        nowPlayingContainer->update();
    }

    if (this->settings->folders.isEmpty())
    {
        QTimer::singleShot(0, this, [this] { openSettings(); });
    }
    else if (this->settings->scanOnStart)
    {
        scanLibrary();
    }

    initDriveWatcher();
    QTimer::singleShot(1600, this, &MainWindow::checkForUpdates);
}

void MainWindow::applySecretMutilation()
{
    setProperty("secretMutilated", true);
    const QString mutilationStyle = QStringLiteral(R"(
QWidget {
    font-style: italic;
    letter-spacing: 2px;
}
QLineEdit, QComboBox, QPushButton, QToolButton, QTreeWidget, QListWidget, QTabWidget::pane, QPlainTextEdit, QScrollArea, QFrame {
    border-width: 5px;
    border-style: dashed;
    padding: 8px;
    margin: 2px;
}
QTreeView::item, QListView::item {
    padding: 13px;
    margin: 5px;
}
QHeaderView::section {
    padding: 11px;
    margin: 3px;
}
QSplitter::handle {
    width: 31px;
    height: 31px;
}
QSlider::groove:horizontal {
    height: 24px;
}
QSlider::handle:horizontal {
    width: 46px;
    margin: -14px 0;
}
QScrollBar:vertical, QScrollBar:horizontal {
    width: 28px;
    height: 28px;
}
QWidget[secretDevEnabled="true"] {
    selection-background-color: rgba(255, 255, 0, 190);
    selection-color: rgba(0, 0, 0, 255);
}
QWidget[secretDevPhase="0"] {
    background-color: rgba(255, 0, 255, 16);
}
QWidget[secretDevPhase="1"] {
    background-color: rgba(0, 255, 255, 16);
}
QWidget[secretDevPhase="2"] {
    background-color: rgba(255, 255, 0, 18);
}
QWidget:focus {
    border-style: double;
    border-width: 8px;
}
QProgressBar::chunk {
    margin: 3px;
}
QTabBar::tab {
    min-width: 24px;
    max-width: 220px;
    padding: 14px;
}
)");
    setStyleSheet(styleSheet() + mutilationStyle);
    auto* developerOverlay = new SecretDeveloperOverlay(this);
    developerOverlay->setObjectName(QStringLiteral("secretDeveloperOverlay"));
    developerOverlay->setProperty("secretIgnored", true);

    auto mutilateText = [](const QString& text) {
        QString source = text.simplified();
        if (source.isEmpty())
        {
            return text;
        }

        if (source.size() > 90)
        {
            source = source.left(90);
        }

        QString out;
        out.reserve(source.size() * 3);
        for (int i = 0; i < source.size(); ++i)
        {
            const QChar ch = source.at(i);
            if (i % 9 == 0)
            {
                out += QStringLiteral("/");
            }
            if (i % 2 == 0)
            {
                out += ch.toUpper();
            }
            else
            {
                out += ch.toLower();
            }
            if (i % 4 == 1)
            {
                out += QStringLiteral(" ");
            }
            if (i % 7 == 3)
            {
                out += QStringLiteral("?");
            }
            if (i % 11 == 5)
            {
                out += QStringLiteral("\\");
            }
        }
        return out;
    };

    auto distortItems = [mutilateText](QTreeWidget* tree) {
        if (!tree)
        {
            return;
        }

        const auto distort = [&](QTreeWidgetItem* item, const auto& distortRef) -> void {
            if (!item)
            {
                return;
            }

            for (int c = 0; c < item->columnCount(); ++c)
            {
                const QString text = item->text(c);
                if (!text.isEmpty() && text.size() < 120 && !item->data(c, Qt::UserRole + 77).toBool())
                {
                    item->setData(c, Qt::UserRole + 77, true);
                    item->setText(c, mutilateText(text));
                }
            }

            for (int i = 0; i < item->childCount(); ++i)
            {
                distortRef(item->child(i), distortRef);
            }
        };

        for (int i = 0; i < tree->topLevelItemCount(); ++i)
        {
            distort(tree->topLevelItem(i), distort);
        }
    };

    auto distortWidgets = [this, mutilateText, distortItems] {
        const QList<QWidget*> widgets = findChildren<QWidget*>();
        for (int i = 0; i < widgets.size(); ++i)
        {
            QWidget* widget = widgets.at(i);
            if (!widget || widget == this || widget->property("secretIgnored").toBool())
            {
                continue;
            }

            widget->setProperty("secretDevEnabled", true);
            widget->setProperty("secretDevPhase", QString::number((i + int(QRandomGenerator::global()->bounded(3))) % 3));
            widget->setMouseTracking(true);
            widget->setToolTip(QStringLiteral("%1 | %2x%3 | %4,%5").arg(QString::fromLatin1(widget->metaObject()->className())).arg(widget->width()).arg(widget->height()).arg(widget->x()).arg(widget->y()));
            widget->setLayoutDirection(i % 3 == 0 ? Qt::RightToLeft : Qt::LeftToRight);
            widget->style()->unpolish(widget);
            widget->style()->polish(widget);
            QFont font = widget->font();
            const int pointSize = font.pointSize() > 0 ? font.pointSize() : 10;
            font.setPointSize(qBound(5, pointSize + int(QRandomGenerator::global()->bounded(9)) - 4, 26));
            font.setItalic(true);
            font.setBold(i % 4 == 0);
            font.setStretch(qBound(50, 75 + int(QRandomGenerator::global()->bounded(90)), 200));
            font.setLetterSpacing(QFont::PercentageSpacing, 80.0 + double(QRandomGenerator::global()->bounded(95)));
            widget->setFont(font);
            widget->setContentsMargins(int(QRandomGenerator::global()->bounded(18)), int(QRandomGenerator::global()->bounded(18)), int(QRandomGenerator::global()->bounded(18)), int(QRandomGenerator::global()->bounded(18)));

            if (auto* layout = widget->layout())
            {
                layout->setSpacing(int(QRandomGenerator::global()->bounded(24)) - 4);
                layout->setContentsMargins(int(QRandomGenerator::global()->bounded(20)), int(QRandomGenerator::global()->bounded(20)), int(QRandomGenerator::global()->bounded(20)), int(QRandomGenerator::global()->bounded(20)));
            }

            if (auto* label = qobject_cast<QLabel*>(widget))
            {
                if (!label->text().isEmpty() && !label->property("secretMutilatedText").toBool())
                {
                    label->setProperty("secretMutilatedText", true);
                    label->setText(mutilateText(label->text()));
                    label->setWordWrap(true);
                }
                label->setAlignment(static_cast<Qt::Alignment>((i % 2 ? Qt::AlignRight : Qt::AlignLeft) | (i % 3 ? Qt::AlignBottom : Qt::AlignTop)));
            }

            if (auto* button = qobject_cast<QAbstractButton*>(widget))
            {
                if (!button->text().isEmpty() && !button->property("secretMutilatedText").toBool())
                {
                    button->setProperty("secretMutilatedText", true);
                    button->setText(mutilateText(button->text()));
                }
            }

            if (auto* edit = qobject_cast<QLineEdit*>(widget))
            {
                if (!edit->placeholderText().isEmpty() && !edit->property("secretMutilatedPlaceholder").toBool())
                {
                    edit->setProperty("secretMutilatedPlaceholder", true);
                    edit->setPlaceholderText(mutilateText(edit->placeholderText()));
                }
                edit->setAlignment(i % 2 ? Qt::AlignRight : Qt::AlignCenter);
            }

            if (auto* tree = qobject_cast<QTreeWidget*>(widget))
            {
                tree->setIndentation(6 + int(QRandomGenerator::global()->bounded(34)));
                tree->setUniformRowHeights(false);
                tree->header()->setStretchLastSection(i % 2 == 0);
                tree->setAlternatingRowColors(true);
                tree->setAllColumnsShowFocus(true);
                tree->setRootIsDecorated(i % 2 == 0);
                tree->setTextElideMode(i % 2 ? Qt::ElideLeft : Qt::ElideMiddle);
                distortItems(tree);
            }

            if (auto* list = qobject_cast<QListWidget*>(widget))
            {
                for (int r = 0; r < list->count(); ++r)
                {
                    QListWidgetItem* item = list->item(r);
                    if (item && !item->data(Qt::UserRole + 77).toBool())
                    {
                        item->setData(Qt::UserRole + 77, true);
                        item->setText(mutilateText(item->text()));
                    }
                }
            }

            if (auto* combo = qobject_cast<QComboBox*>(widget))
            {
                combo->setMinimumContentsLength(2 + int(QRandomGenerator::global()->bounded(30)));
                combo->view()->setTextElideMode(i % 2 ? Qt::ElideLeft : Qt::ElideMiddle);
                combo->setEditable(i % 5 == 0);
                if (combo->lineEdit())
                {
                    combo->lineEdit()->setReadOnly(true);
                }
            }

            if (auto* slider = qobject_cast<QSlider*>(widget))
            {
                slider->setInvertedAppearance(i % 2 == 0);
                slider->setTickPosition(i % 3 == 0 ? QSlider::TicksAbove : QSlider::TicksBelow);
                slider->setTickInterval(qMax(1, (slider->maximum() - slider->minimum()) / qMax(2, 3 + int(QRandomGenerator::global()->bounded(10)))));
                slider->setTracking(true);
                slider->setPageStep(qMax(1, slider->pageStep() + int(QRandomGenerator::global()->bounded(5))));
            }

            if (auto* scroll = qobject_cast<QAbstractScrollArea*>(widget))
            {
                scroll->viewport()->setContentsMargins(int(QRandomGenerator::global()->bounded(16)), int(QRandomGenerator::global()->bounded(16)), int(QRandomGenerator::global()->bounded(16)), int(QRandomGenerator::global()->bounded(16)));
                scroll->setFrameShape(i % 2 ? QFrame::NoFrame : QFrame::Box);
                scroll->setVerticalScrollBarPolicy(i % 3 == 0 ? Qt::ScrollBarAlwaysOn : Qt::ScrollBarAsNeeded);
                scroll->setHorizontalScrollBarPolicy(i % 4 == 0 ? Qt::ScrollBarAlwaysOn : Qt::ScrollBarAsNeeded);
            }

            if (auto* tabs = qobject_cast<QTabWidget*>(widget))
            {
                tabs->setTabPosition(i % 2 ? QTabWidget::South : QTabWidget::North);
                tabs->setTabShape(i % 3 ? QTabWidget::Triangular : QTabWidget::Rounded);
                tabs->setDocumentMode(i % 2 == 0);
            }

            if (auto* spin = qobject_cast<QAbstractSpinBox*>(widget))
            {
                spin->setButtonSymbols(i % 2 ? QAbstractSpinBox::PlusMinus : QAbstractSpinBox::UpDownArrows);
                spin->setAlignment(i % 2 ? Qt::AlignRight : Qt::AlignCenter);
            }

            if (auto* progress = qobject_cast<QProgressBar*>(widget))
            {
                progress->setTextVisible(true);
                progress->setInvertedAppearance(i % 2 == 0);
                progress->setFormat(QStringLiteral("%p% / dev / %v:%m"));
            }

            const QPoint pos = widget->pos();
            widget->move(pos.x() + int(QRandomGenerator::global()->bounded(17)) - 8, pos.y() + int(QRandomGenerator::global()->bounded(17)) - 8);
            widget->resize(qMax(8, widget->width() + int(QRandomGenerator::global()->bounded(31)) - 15), qMax(8, widget->height() + int(QRandomGenerator::global()->bounded(31)) - 15));
        }

        if (librarySplitter)
        {
            const int w = qMax(1, librarySplitter->width());
            librarySplitter->setSizes(QList<int>{ qMax(40, w / 9), qMax(40, w / 2 + int(QRandomGenerator::global()->bounded(qMax(1, w / 5)))), qMax(40, w / 4) });
        }

        if (trackToolsSplitter)
        {
            const int w = qMax(1, trackToolsSplitter->width());
            trackToolsSplitter->setSizes(QList<int>{ qMax(40, w / 6), qMax(40, w / 2 + int(QRandomGenerator::global()->bounded(qMax(1, w / 4)))) });
        }

        if (albums)
        {
            albums->setSpacing(int(QRandomGenerator::global()->bounded(18)));
            albums->setGridSize(QSize(qMax(40, albums->width() - int(QRandomGenerator::global()->bounded(80))), 24 + int(QRandomGenerator::global()->bounded(90))));
        }

        if (tracks)
        {
            tracks->setIndentation(2 + int(QRandomGenerator::global()->bounded(60)));
        }

        setWindowTitle(QStringLiteral("r audio player????????"));
    };

    distortWidgets();
    auto* timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, distortWidgets);
    timer->start(780);
    auto* strictTimer = new QTimer(this);
    connect(strictTimer, &QTimer::timeout, this, [this, developerOverlay]
    {
        if (developerOverlay)
        {
            developerOverlay->raise();
            developerOverlay->update();
        }
        const QList<QWidget*> widgets = findChildren<QWidget*>();
        for (int i = 0; i < widgets.size(); i += 3 + int(QRandomGenerator::global()->bounded(5)))
        {
            QWidget* widget = widgets.at(i);
            if (!widget || widget->property("secretIgnored").toBool())
            {
                continue;
            }
            widget->setProperty("secretDevPhase", QString::number(int(QRandomGenerator::global()->bounded(3))));
            widget->style()->unpolish(widget);
            widget->style()->polish(widget);
            widget->update();
        }
    });
    strictTimer->start(1130);
}

void MainWindow::buildUi()
{
    auto* root = new QWidget(this);
    root->setObjectName(QStringLiteral("root"));
    auto* rootLayout = new QVBoxLayout(root);
    rootLayout->setContentsMargins(8, 8, 8, 8);
    rootLayout->setSpacing(8);

    search = new QLineEdit(root);
    search->setObjectName(QStringLiteral("search"));
    search->setPlaceholderText(QStringLiteral("search"));
    search->setClearButtonEnabled(true);
    search->setMinimumHeight(28);

    librarySplitter = new QSplitter(Qt::Horizontal, root);
    librarySplitter->setObjectName(QStringLiteral("librarySplitter"));
    librarySplitter->setChildrenCollapsible(false);
    librarySplitter->setHandleWidth(8);

    albumHost = new QWidget(librarySplitter);
    albumHost->setObjectName(QStringLiteral("albumHost"));
    albumHost->setMinimumWidth(190);
    auto* albumLayout = new QVBoxLayout(albumHost);
    albumLayout->setContentsMargins(0, 0, 0, 0);
    albumLayout->setSpacing(6);
    auto* albumTopBar = new QWidget(albumHost);
    albumTopBar->setObjectName(QStringLiteral("albumTopBar"));
    auto* albumTopLayout = new QHBoxLayout(albumTopBar);
    albumTopLayout->setContentsMargins(0, 0, 0, 0);
    albumTopLayout->setSpacing(6);
    albumSort = new QComboBox(albumTopBar);
    albumSort->setObjectName(QStringLiteral("albumSort"));
    albumSort->addItems({
        QStringLiteral("alphabetical"),
        QStringLiteral("reverse alphabetical"),
        QStringLiteral("release date"),
        QStringLiteral("reverse release date"),
        QStringLiteral("cd"),
        QStringLiteral("absolute incomprehension")
    });
    albumSort->setCurrentText(settings->albumSortMode);
    albumSort->setProperty("heavyBlur", true);
    albumSort->view()->setObjectName(QStringLiteral("albumSortPopup"));
    albumSort->view()->viewport()->setObjectName(QStringLiteral("albumSortPopupViewport"));
    downloadAlbumButton = button(QStringLiteral("download"), albumTopBar);
    downloadAlbumButton->setObjectName(QStringLiteral("downloadAlbumButton"));
    downloadAlbumButton->hide();
    albumTopLayout->addWidget(albumSort, 1);
    albumTopLayout->addWidget(downloadAlbumButton);
    albums = new PlaylistAlbumListWidget(albumHost);
    albums->setObjectName(QStringLiteral("albums"));
    albums->setUniformItemSizes(true);
    albums->setVerticalScrollMode(QAbstractItemView::ScrollPerItem);
    albums->setSpacing(0);
    albums->setContentsMargins(0, 0, 0, 0);
    albumHost->installEventFilter(this);
    albums->installEventFilter(this);
    albums->viewport()->installEventFilter(this);
    QObject::connect(albums->verticalScrollBar(), &QScrollBar::valueChanged, this, [this] {
        if (!property("visibleAlbumIconRefreshQueued").toBool())
        {
            setProperty("visibleAlbumIconRefreshQueued", true);
            QTimer::singleShot(0, this, [this] {
                setProperty("visibleAlbumIconRefreshQueued", false);
                refreshVisibleAlbumIcons();
            });
        }
    });
    albums->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    albums->setTextElideMode(Qt::ElideRight);
    albums->setSelectionMode(QAbstractItemView::ExtendedSelection);
    albums->setDragEnabled(true);
    albums->setDragDropMode(QAbstractItemView::DragOnly);
    albums->setMinimumWidth(180);
    albums->setIconSize(QSize(qBound(16, settings->albumCoverSize, 96), qBound(16, settings->albumCoverSize, 96)));
    albums->setItemDelegate(new AbsoluteAlbumDelegate([this](int albumIndex) { toggleAbsoluteAlbumDownload(albumIndex); }, albums));
    albumLayout->addWidget(albumTopBar);
    albumLayout->addWidget(albums, 1);

    auto* trackHost = new QWidget(librarySplitter);
    trackHost->setMinimumWidth(360);
    trackHost->setObjectName(QStringLiteral("trackHost"));
    auto* trackHostLayout = new QVBoxLayout(trackHost);
    trackHostLayout->setContentsMargins(0, 0, 0, 0);
    trackHostLayout->setSpacing(6);

    trackToolsSplitter = new QSplitter(Qt::Vertical, trackHost);
    trackToolsSplitter->setObjectName(QStringLiteral("trackToolsSplitter"));
    trackToolsSplitter->setChildrenCollapsible(false);
    trackToolsSplitter->setHandleWidth(8);

    tracks = new PlaylistTrackTreeWidget(trackToolsSplitter);
    tracks->setObjectName(QStringLiteral("tracks"));
    tracks->setColumnCount(4);
    tracks->setHeaderLabels({ QStringLiteral("#"), QStringLiteral("title - artist(s)"), QStringLiteral("duration"), QStringLiteral("") });
    tracks->setHeaderHidden(!settings->showTrackHeader);
    tracks->header()->setStretchLastSection(false);
    tracks->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    tracks->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    tracks->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    tracks->header()->setSectionResizeMode(3, QHeaderView::Fixed);
    tracks->setRootIsDecorated(false);
    tracks->setIndentation(0);
    tracks->setAlternatingRowColors(false);
    tracks->setSelectionMode(QAbstractItemView::ExtendedSelection);
    tracks->setDragEnabled(true);
    tracks->setDragDropMode(QAbstractItemView::DragOnly);
    tracks->setUniformRowHeights(false);
    tracks->setVerticalScrollMode(QAbstractItemView::ScrollPerItem);
    tracks->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    tracks->setTextElideMode(Qt::ElideRight);
    tracks->setContextMenuPolicy(Qt::CustomContextMenu);
    tracks->viewport()->installEventFilter(this);
    tracks->header()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    tracks->header()->setHighlightSections(false);
    tracks->headerItem()->setTextAlignment(0, Qt::AlignLeft | Qt::AlignVCenter);
    tracks->headerItem()->setTextAlignment(1, Qt::AlignLeft | Qt::AlignVCenter);
    tracks->headerItem()->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
    tracks->headerItem()->setTextAlignment(3, Qt::AlignLeft | Qt::AlignVCenter);
    tracks->setItemDelegateForColumn(1, new AbsoluteTrackTitleDelegate(tracks));
    tracks->setItemDelegateForColumn(3, new AbsoluteTrackActionDelegate(tracks));

    toolsTabs = new QTabWidget(trackToolsSplitter);
    toolsTabs->setObjectName(QStringLiteral("toolsTabs"));
    toolsTabs->setDocumentMode(true);
    toolsTabs->setUsesScrollButtons(true);
    toolsTabs->setElideMode(Qt::ElideRight);
    toolsTabs->tabBar()->setExpanding(false);
    toolsTabs->tabBar()->setDrawBase(false);
    toolsTabs->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    auto* queuePage = new QWidget(toolsTabs);
    queuePage->setObjectName(QStringLiteral("toolPage"));
    auto* queueLayout = new QVBoxLayout(queuePage);
    queueLayout->setContentsMargins(0, 0, 0, 0);
    queueLayout->setSpacing(6);
    auto* queueButtons = new QHBoxLayout;
    queueButtons->setSpacing(6);
    queueSelectedButton = button(QStringLiteral("queue selected"), queuePage);
    queueRandomButton = button(QStringLiteral("random"), queuePage);
    queueRandomCount = new QSpinBox(queuePage);
    queueRandomCount->setObjectName(QStringLiteral("queueRandomCount"));
    queueRandomCount->setRange(1, 999);
    queueRandomCount->setValue(1);
    queueRandomCount->setButtonSymbols(QAbstractSpinBox::NoButtons);
    queueRandomCount->setMinimumWidth(34);
    queueRandomCount->setMaximumWidth(42);
    queueRandomCount->setFixedHeight(queueRandomButton->minimumHeight());
    queueRandomAlbumButton = button(QStringLiteral("random album"), queuePage);
    queueShuffleButton = button(QStringLiteral("shuffle"), queuePage);
    queueReverseButton = button(QStringLiteral("reverse"), queuePage);
    queueDedupeButton = button(QStringLiteral("dedupe"), queuePage);
    queueClearButton = button(QStringLiteral("clear"), queuePage);
    queueButtons->addWidget(queueSelectedButton);
    queueButtons->addWidget(queueRandomButton);
    queueButtons->addWidget(queueRandomCount);
    queueButtons->addWidget(queueRandomAlbumButton);
    queueButtons->addWidget(queueShuffleButton);
    queueButtons->addWidget(queueReverseButton);
    queueButtons->addWidget(queueDedupeButton);
    queueButtons->addWidget(queueClearButton);
    queueButtons->addStretch(1);
    queue = new QueueTreeWidget(queuePage);
    queue->setObjectName(QStringLiteral("queue"));
    queue->setColumnCount(4);
    queue->setHeaderLabels({ QStringLiteral("#"), QStringLiteral("title - artist(s)"), QStringLiteral("duration"), QStringLiteral("") });
    queue->setHeaderHidden(true);
    queue->header()->setStretchLastSection(false);
    queue->header()->setSectionResizeMode(0, QHeaderView::Fixed);
    queue->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    queue->header()->setSectionResizeMode(2, QHeaderView::Fixed);
    queue->header()->setSectionResizeMode(3, QHeaderView::Fixed);
    queue->setRootIsDecorated(false);
    queue->setIndentation(0);
    queue->setUniformRowHeights(true);
    queue->setVerticalScrollMode(QAbstractItemView::ScrollPerItem);
    queue->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    queue->setTextElideMode(Qt::ElideRight);
    queue->setDragEnabled(true);
    queue->setAcceptDrops(true);
    queue->setDragDropMode(QAbstractItemView::DragDrop);
    queue->setDefaultDropAction(Qt::CopyAction);
    queue->setDropIndicatorShown(true);
    queue->viewport()->setAcceptDrops(true);
    queue->viewport()->installEventFilter(this);
    queueLayout->addLayout(queueButtons);
    queueLayout->addWidget(queue, 1);

    auto* dspPage = new QWidget(toolsTabs);
    dspPage->setObjectName(QStringLiteral("toolPage"));
    auto* dspLayout = new QVBoxLayout(dspPage);
    dspLayout->setContentsMargins(0, 0, 0, 0);
    dspLayout->setSpacing(6);
    auto* dspScroll = new ExactScrollArea(dspPage);
    dspScroll->setObjectName(QStringLiteral("dspPanelScroll"));
    dspScroll->setWidgetResizable(true);
    dspScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    dspScroll->setProperty("exactScrollStep", qMax(36, dspScroll->fontMetrics().height() + 22));
    dspScroll->setMinimumHeight(dspScroll->property("exactScrollStep").toInt() + dspScroll->frameWidth() * 2 + 2);
    dsp = new DspPanel(dspScroll);
    dsp->setObjectName(QStringLiteral("dsp"));
    dsp->setSettings(settings->dsp);
    dspScroll->setWidget(dsp);
    dspLayout->addWidget(dspScroll);

    auto* playlistPage = new QWidget(toolsTabs);
    playlistPage->setObjectName(QStringLiteral("toolPage"));
    auto* playlistLayout = new QVBoxLayout(playlistPage);
    playlistLayout->setContentsMargins(0, 0, 0, 0);
    playlistLayout->setSpacing(6);
    auto* playlistButtons = new QHBoxLayout;
    playlistButtons->setSpacing(6);
    playlists = new QComboBox(playlistPage);
    playlists->setObjectName(QStringLiteral("playlists"));
    playlists->setProperty("heavyBlur", true);
    playlists->view()->setObjectName(QStringLiteral("playlistsPopup"));
    playlists->view()->viewport()->setObjectName(QStringLiteral("playlistsPopupViewport"));
    newPlaylistButton = button(QStringLiteral("new"), playlistPage);
    savePlaylistButton = button(QStringLiteral("save queue as"), playlistPage);
    loadPlaylistButton = button(QStringLiteral("play"), playlistPage);
    deletePlaylistButton = button(QStringLiteral("delete"), playlistPage);
    playlists->setMinimumHeight(newPlaylistButton->minimumHeight());
    playlistButtons->addWidget(playlists, 1);
    playlistButtons->addWidget(newPlaylistButton);
    playlistButtons->addWidget(savePlaylistButton);
    playlistButtons->addWidget(loadPlaylistButton);
    playlistButtons->addWidget(deletePlaylistButton);
    playlistTracks = new PlaylistTrackTreeWidget(playlistPage);
    playlistTracks->setObjectName(QStringLiteral("playlistTracks"));
    playlistTracks->setColumnCount(4);
    playlistTracks->setHeaderLabels({ QStringLiteral("#"), QStringLiteral("title - artist(s)"), QStringLiteral("duration"), QStringLiteral("") });
    playlistTracks->setHeaderHidden(true);
    playlistTracks->header()->setStretchLastSection(false);
    playlistTracks->header()->setSectionResizeMode(0, QHeaderView::Fixed);
    playlistTracks->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    playlistTracks->header()->setSectionResizeMode(2, QHeaderView::Fixed);
    playlistTracks->header()->setSectionResizeMode(3, QHeaderView::Fixed);
    playlistTracks->setRootIsDecorated(false);
    playlistTracks->setIndentation(0);
    playlistTracks->setUniformRowHeights(true);
    playlistTracks->setVerticalScrollMode(QAbstractItemView::ScrollPerItem);
    playlistTracks->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    playlistTracks->setDragEnabled(true);
    playlistTracks->setAcceptDrops(true);
    playlistTracks->setDragDropMode(QAbstractItemView::DragDrop);
    playlistTracks->setDefaultDropAction(Qt::MoveAction);
    playlistTracks->setDropIndicatorShown(true);
    playlistTracks->viewport()->setAcceptDrops(true);
    playlistTracks->viewport()->installEventFilter(this);
    static_cast<PlaylistTrackTreeWidget*>(playlistTracks)->setHintText(QStringLiteral("drag here"));
    playlistLayout->addLayout(playlistButtons);
    playlistLayout->addWidget(playlistTracks, 1);

    auto* historyPage = new QWidget(toolsTabs);
    historyPage->setObjectName(QStringLiteral("toolPage"));
    auto* historyLayout = new QVBoxLayout(historyPage);
    historyLayout->setContentsMargins(0, 0, 0, 0);
    historyLayout->setSpacing(6);
    history = new PlaylistTrackTreeWidget(historyPage);
    history->setObjectName(QStringLiteral("history"));
    history->setColumnCount(4);
    history->setHeaderLabels({ QStringLiteral("#"), QStringLiteral("title - artist(s)"), QStringLiteral("duration"), QStringLiteral("") });
    history->setHeaderHidden(true);
    history->header()->setStretchLastSection(false);
    history->header()->setSectionResizeMode(0, QHeaderView::Fixed);
    history->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    history->header()->setSectionResizeMode(2, QHeaderView::Fixed);
    history->header()->setSectionResizeMode(3, QHeaderView::Fixed);
    history->setRootIsDecorated(false);
    history->setIndentation(0);
    history->setUniformRowHeights(true);
    history->setVerticalScrollMode(QAbstractItemView::ScrollPerItem);
    history->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    historyLayout->addWidget(history, 1);

    miscPageWidget = new QWidget(toolsTabs);
    auto* miscPage = miscPageWidget;
    miscPage->setObjectName(QStringLiteral("toolPage"));
    auto* miscLayout = new QVBoxLayout(miscPage);
    miscLayout->setContentsMargins(0, 0, 0, 0);
    miscLayout->setSpacing(0);
    auto* miscTabs = new QTabWidget(miscPage);
    miscTabs->setObjectName(QStringLiteral("miscTabs"));
    miscTabs->setDocumentMode(true);
    miscTabs->setUsesScrollButtons(true);
    miscTabs->tabBar()->setExpanding(false);
    miscTabs->tabBar()->setDrawBase(false);
    miscTabs->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    auto makeMiscPanel = [this](QWidget* parent, const QString&, const QStringList& actions, const QString&, const QVector<std::function<void()>>& handlers) {
        auto* panel = new QWidget(parent);
        panel->setObjectName(QStringLiteral("toolSubPanel"));
        panel->setMinimumWidth(0);
        panel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        auto* layout = new QVBoxLayout(panel);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(6);
        auto* scroll = new QScrollArea(panel);
        scroll->setObjectName(QStringLiteral("miscToolsScroll"));
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        scroll->installEventFilter(this);
        scroll->viewport()->installEventFilter(this);
        auto* buttons = new QWidget(scroll);
        buttons->setObjectName(QStringLiteral("toolSubPanelButtons"));
        buttons->installEventFilter(this);
        buttons->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
        auto* buttonLayout = new QGridLayout(buttons);
        buttonLayout->setContentsMargins(0, 0, 0, 0);
        buttonLayout->setSpacing(8);

        for (int i = 0; i < actions.size(); ++i)
        {
            auto* item = button(actions[i], buttons);
            item->setObjectName(QStringLiteral("miscToolButton"));
            item->setMinimumHeight(40);
            item->setMinimumWidth(0);
            item->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            item->installEventFilter(this);
            if (i < handlers.size())
            {
                const std::function<void()> handler = handlers[i];
                QObject::connect(item, &QPushButton::clicked, this, [handler] { handler(); });
            }
            buttonLayout->addWidget(item, i, 0);
        }

        buttonLayout->setRowStretch(actions.size(), 1);
        scroll->setWidget(buttons);
        layout->addWidget(scroll, 1);
        return panel;
    };

    miscTabs->addTab(makeMiscPanel(miscTabs, QStringLiteral("tagging"), QStringList{ QStringLiteral("edit tags"), QStringLiteral("fill missing tags"), QStringLiteral("rename from tags") }, QStringLiteral("write and repair tags for selected local tracks"), QVector<std::function<void()>>{ [this] { editSelectedTags(); }, [this] { fillMissingSelectedTags(); }, [this] { renameSelectedFilesFromTags(); } }), QStringLiteral("tagging"));
    miscTabs->addTab(makeMiscPanel(miscTabs, QStringLiteral("cd"), QStringList{ QStringLiteral("rip cd"), QStringLiteral("lookup cd"), QStringLiteral("eject") }, QStringLiteral("rip with an installed cd tool, open disc lookup, or eject the first drive"), QVector<std::function<void()>>{ [this] { ripCd(); }, [this] { lookupCd(); }, [this] { ejectCd(); } }), QStringLiteral("cd"));
    miscTabs->addTab(makeMiscPanel(miscTabs, QStringLiteral("files"), QStringList{ QStringLiteral("convert"), QStringLiteral("verify"), QStringLiteral("dedupe") }, QStringLiteral("convert selected files, verify decodes, and find likely duplicates"), QVector<std::function<void()>>{ [this] { convertSelectedFiles(); }, [this] { verifySelectedFiles(); }, [this] { findDuplicateTracks(); } }), QStringLiteral("files"));
    QObject::connect(miscTabs, &QTabWidget::currentChanged, this, [this] {
        QTimer::singleShot(0, this, &MainWindow::refreshAuxiliaryPanelLayout);
    });
    QTimer::singleShot(0, this, &MainWindow::refreshAuxiliaryPanelLayout);
    QTimer::singleShot(50, this, &MainWindow::refreshAuxiliaryPanelLayout);
    repolishTree(miscTabs);
    miscLayout->addWidget(miscTabs, 1);

    infoPageWidget = new QWidget(toolsTabs);
    auto* infoPage = infoPageWidget;
    infoPage->setObjectName(QStringLiteral("toolPage"));
    auto* infoLayout = new QHBoxLayout(infoPage);
    infoLayout->setContentsMargins(0, 0, 0, 0);
    infoLayout->setSpacing(6);

    auto* filePanel = new QWidget(infoPage);
    filePanel->setObjectName(QStringLiteral("toolSubPanel"));
    auto* fileLayout = new QVBoxLayout(filePanel);
    fileLayout->setContentsMargins(0, 0, 0, 0);
    fileLayout->setSpacing(4);
    auto* fileTitle = new QLabel(QStringLiteral("file"), filePanel);
    fileTitle->setProperty("formSignifier", true);
    auto* infoScroll = new QScrollArea(filePanel);
    infoScroll->setObjectName(QStringLiteral("infoScroll"));
    infoScroll->setWidgetResizable(true);
    infoScroll->setFrameShape(QFrame::NoFrame);
    infoLabel = new QLabel(QStringLiteral("nothing playing"), infoScroll);
    infoLabel->setObjectName(QStringLiteral("infoLabel"));
    infoLabel->setProperty("readable", true);
    infoLabel->setWordWrap(true);
    infoLabel->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    infoLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    infoLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::MinimumExpanding);
    infoScroll->setWidget(infoLabel);
    fileLayout->addWidget(fileTitle, 0);
    fileLayout->addWidget(infoScroll, 1);

    lyricsPanelWidget = new QWidget(infoPage);
    auto* lyricsPanel = lyricsPanelWidget;
    lyricsPanel->setObjectName(QStringLiteral("toolSubPanel"));
    auto* lyricsLayout = new QVBoxLayout(lyricsPanel);
    lyricsLayout->setContentsMargins(0, 0, 0, 0);
    lyricsLayout->setSpacing(4);
    auto* lyricsTitle = new QLabel(QStringLiteral("lyrics"), lyricsPanel);
    lyricsTitle->setProperty("formSignifier", true);
    lyricsScroll = new QScrollArea(lyricsPanel);
    lyricsScroll->setObjectName(QStringLiteral("lyricsScroll"));
    lyricsScroll->setWidgetResizable(true);
    lyricsScroll->setFrameShape(QFrame::NoFrame);
    lyricsLabel = new QLabel(QStringLiteral("nothing playing"), lyricsScroll);
    lyricsLabel->setObjectName(QStringLiteral("lyricsLabel"));
    lyricsLabel->setProperty("readable", true);
    lyricsLabel->setWordWrap(true);
    lyricsLabel->setAlignment(Qt::AlignTop | Qt::AlignHCenter);
    lyricsLabel->setTextFormat(Qt::RichText);
    lyricsLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    lyricsLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::MinimumExpanding);
    lyricsScroll->setWidget(lyricsLabel);
    lyricsLayout->addWidget(lyricsTitle, 0);
    lyricsLayout->addWidget(lyricsScroll, 1);

    infoLayout->addWidget(lyricsPanel, 1);
    infoLayout->addWidget(filePanel, 1);

    toolsTabs->addTab(queuePage, QStringLiteral("queue"));
    toolsTabs->addTab(playlistPage, QStringLiteral("playlists"));
    toolsTabs->addTab(dspPage, QStringLiteral("dsp"));
    toolsTabs->addTab(infoPage, QStringLiteral("info"));
    toolsTabs->addTab(historyPage, QStringLiteral("history"));
    toolsTabs->addTab(miscPage, QStringLiteral("misc"));
    QObject::connect(toolsTabs, &QTabWidget::currentChanged, this, [this] {
        if (lyricsPanelActive())
        {
            startLyricsSyncForCurrentTrack();
        }
        else
        {
            cancelLyricsSync();
        }
    });
    trackToolsSplitter->addWidget(tracks);
    trackToolsSplitter->addWidget(toolsTabs);
    trackToolsSplitter->setStretchFactor(0, 3);
    trackToolsSplitter->setStretchFactor(1, 1);
    trackToolsSplitter->setSizes({ 420, 160 });
    trackHostLayout->addWidget(trackToolsSplitter);

    librarySplitter->addWidget(albumHost);
    librarySplitter->addWidget(trackHost);
    librarySplitter->setStretchFactor(0, 1);
    librarySplitter->setStretchFactor(1, 2);
    librarySplitter->setSizes({ 240, 420 });

    cover = new QLabel(root);
    cover->setObjectName(QStringLiteral("cover"));
    cover->setAlignment(Qt::AlignCenter);
    cover->setCursor(Qt::PointingHandCursor);
    cover->setFixedHeight(settings->coverSize);
    cover->setMinimumWidth(0);
    cover->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    cover->setScaledContents(false);
    cover->installEventFilter(this);
    cover->hide();

    nowPlaying = new TextChipLabel(QStringLiteral("nothing playing"), root);
    nowPlaying->setObjectName(QStringLiteral("nowPlaying"));
    nowPlaying->setAlignment(Qt::AlignCenter);
    nowPlaying->setWordWrap(true);
    nowPlaying->setMinimumWidth(0);
    nowPlaying->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    nowPlaying->setMinimumHeight(qMax(30, nowPlaying->fontMetrics().height() * 2 + 12));

    auto* nowPlayingLayout = new QHBoxLayout;
    nowPlayingLayout->setContentsMargins(0, 0, 0, 0);
    nowPlayingLayout->setSpacing(6);
    nowPlayingBalance = new QWidget(root);
    nowPlayingBalance->setObjectName(QStringLiteral("nowPlayingBalance"));
    nowPlayingBalance->setMinimumWidth(0);
    nowPlayingBalance->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    nowPlayingRightBalance = new QWidget(root);
    nowPlayingRightBalance->setObjectName(QStringLiteral("nowPlayingRightBalance"));
    nowPlayingRightBalance->setMinimumWidth(0);
    nowPlayingRightBalance->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto* visual = new VisualizerWidget(settings->visualizerRefreshMs, root);
    visual->setEngine(&player);
    visual->setSlope(settings->visualizerSlopeDbPerOctave);
    visual->setFactor(settings->visualizerFactor);
    visual->setWeighting(settings->visualizerWeighting);
    visualizer = visual;
    visualizer->setVisible(false);
    nowPlayingLayout->addWidget(nowPlayingBalance, 1);
    nowPlayingLayout->addWidget(cover, 0, Qt::AlignRight | Qt::AlignVCenter);
    nowPlayingLayout->addWidget(nowPlaying, 20);
    nowPlayingLayout->addWidget(visualizer, 0, Qt::AlignLeft | Qt::AlignVCenter);
    nowPlayingLayout->addWidget(nowPlayingRightBalance, 1);

    nowPlayingContainer = new QWidget(root);
    nowPlayingContainer->setObjectName(QStringLiteral("nowPlayingContainer"));
    nowPlayingContainer->setLayout(nowPlayingLayout);

    auto* controlsHost = new QWidget(root);
    controlsHost->setObjectName(QStringLiteral("controlsHost"));
    auto* controls = new QHBoxLayout(controlsHost);
    controls->setContentsMargins(0, 0, 0, 0);
    controls->setSpacing(6);
    auto* previous = button(QStringLiteral("backward"), controlsHost);
    playPause = button(QStringLiteral("play"), controlsHost);
    auto* next = button(QStringLiteral("forward"), controlsHost);
    auto* autoplayWrap = new QWidget(controlsHost);
    autoplayWrap->setObjectName(QStringLiteral("autoplayWrap"));
    auto* autoplayLayout = new QHBoxLayout(autoplayWrap);
    autoplayLayout->setContentsMargins(0, 0, 0, 0);
    autoplayLayout->setSpacing(2);
    autoplay = new QCheckBox(QString(), autoplayWrap);
    autoplay->setObjectName(QStringLiteral("autoplay"));
    autoplay->setChecked(settings->autoplay);
    autoplay->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
    autoplay->setFixedWidth(18);
    auto* autoplayText = new QLabel(QStringLiteral("autoplay"), autoplayWrap);
    autoplayText->setObjectName(QStringLiteral("autoplayText"));
    autoplayText->setProperty("readable", true);
    autoplayLayout->addWidget(autoplay);
    autoplayLayout->addWidget(autoplayText);
    position = new ClickSlider(Qt::Horizontal, controlsHost);
    position->setObjectName(QStringLiteral("position"));
    position->setRange(0, 1000);
    position->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    timeText = new QLabel(QStringLiteral("0:00 / 0:00"), controlsHost);
    timeText->setObjectName(QStringLiteral("timeText"));
    timeText->setProperty("readable", true);
    timeText->setAlignment(Qt::AlignVCenter | Qt::AlignRight);
    timeText->setMinimumWidth(timeText->fontMetrics().horizontalAdvance(QStringLiteral("00:00 / 00:00")) + 14);
    volume = new QSlider(Qt::Horizontal, controlsHost);
    volume->setObjectName(QStringLiteral("volume"));
    volume->setRange(0, 100);
    volume->setValue(static_cast<int>(settings->volume * 100.0));
    volume->setMinimumWidth(80);
    volume->setMaximumWidth(150);
    auto* settingsButton = button(QStringLiteral("settings"), controlsHost);
    previous->setObjectName(QStringLiteral("backwardButton"));
    playPause->setObjectName(QStringLiteral("playPauseButton"));
    next->setObjectName(QStringLiteral("forwardButton"));
    settingsButton->setObjectName(QStringLiteral("settingsButton"));
    controls->addWidget(previous);
    controls->addWidget(playPause);
    controls->addWidget(next);
    controls->addWidget(autoplayWrap);
    controls->addWidget(position, 1);
    controls->addWidget(timeText);
    controls->addWidget(volume);
    controls->addWidget(settingsButton);

    rootLayout->addWidget(search);
    rootLayout->addWidget(librarySplitter, 1);
    rootLayout->addWidget(nowPlayingContainer);
    rootLayout->addWidget(controlsHost);
    setCentralWidget(root);

    fetchingOverlay = new QWidget(root);
    fetchingOverlay->setObjectName(QStringLiteral("fetchingOverlay"));
    fetchingOverlay->hide();
    fetchingOverlay->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    auto* fetchingLayout = new QVBoxLayout(fetchingOverlay);
    fetchingLayout->setContentsMargins(0, 0, 0, 0);
    fetchingLayout->addStretch(1);
    fetchingOverlayLabel = new QLabel(QStringLiteral("fetching ."), fetchingOverlay);
    fetchingOverlayLabel->setObjectName(QStringLiteral("fetchingOverlayLabel"));
    fetchingOverlayLabel->setAlignment(Qt::AlignCenter);
    fetchingOverlayLabel->setProperty("readable", true);
    fetchingLayout->addWidget(fetchingOverlayLabel, 0, Qt::AlignCenter);
    fetchingLayout->addStretch(1);
    fetchingOverlayTimer.setInterval(360);
    QObject::connect(&fetchingOverlayTimer, &QTimer::timeout, this, [this] {
        fetchingOverlayDots = (fetchingOverlayDots % 3) + 1;
        if (fetchingOverlayLabel)
        {
            fetchingOverlayLabel->setText(QStringLiteral("fetching %1").arg(QString(fetchingOverlayDots, QLatin1Char('.'))));
        }
    });
    lyricsStatusTimer.setInterval(360);
    lyricsStatusTimer.setTimerType(Qt::CoarseTimer);
    QObject::connect(&lyricsStatusTimer, &QTimer::timeout, this, [this] {
        lyricsStatusDots = (lyricsStatusDots % 3) + 1;
        if (lyricsStatusElapsed.isValid())
        {
            const qint64 elapsed = qMax<qint64>(0, lyricsStatusElapsed.elapsed());
            const qint64 estimate = qMax<qint64>(5000, lyricsStatusEstimateMs);
            const double ratio = qMin(0.995, double(elapsed) / double(estimate));
            const int estimated = qBound(0, int(95.0 * (1.0 - std::pow(1.0 - ratio, 1.65))), 95);
            const int reported = lyricsSyncProgress ? lyricsSyncProgress->load(std::memory_order_relaxed) : 0;
            lyricsStatusPercent = qMin(95, qMax(estimated, reported));
        }
        else
        {
            lyricsStatusPercent = qMin(95, lyricsStatusPercent + qMax(1, 6 - lyricsStatusPercent / 20));
        }
        updateLyricsSyncStatusText();
    });
    lyricsBuildStatusTimer.setInterval(360);
    lyricsBuildStatusTimer.setTimerType(Qt::CoarseTimer);
    QObject::connect(&lyricsBuildStatusTimer, &QTimer::timeout, this, [this] {
        lyricsBuildStatusDots = (lyricsBuildStatusDots % 3) + 1;
        updateLyricsBuildStatusText();
    });

    updateOverlay = new QWidget(root);
    updateOverlay->setObjectName(QStringLiteral("updateOverlay"));
    updateOverlay->hide();
    auto* updateLayout = new QVBoxLayout(updateOverlay);
    updateLayout->setContentsMargins(18, 18, 18, 18);
    updateLayout->addStretch(1);
    updateCard = new QWidget(updateOverlay);
    updateCard->setObjectName(QStringLiteral("updateCard"));
    auto* updateCardLayout = new QVBoxLayout(updateCard);
    updateCardLayout->setContentsMargins(18, 18, 18, 18);
    updateCardLayout->setSpacing(10);
    updateOverlayLabel = new QLabel(updateCard);
    updateOverlayLabel->setObjectName(QStringLiteral("updateOverlayLabel"));
    updateOverlayLabel->setAlignment(Qt::AlignCenter);
    updateOverlayLabel->setWordWrap(true);
    updateOverlayLabel->setMinimumWidth(0);
    updateOverlayLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    updateCardLayout->addWidget(updateOverlayLabel);
    updateReleaseNotesScroll = new QScrollArea(updateCard);
    updateReleaseNotesScroll->setObjectName(QStringLiteral("updateReleaseNotesScroll"));
    updateReleaseNotesScroll->setWidgetResizable(true);
    updateReleaseNotesScroll->setFrameShape(QFrame::NoFrame);
    updateReleaseNotesScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    updateReleaseNotesLabel = new QLabel(updateReleaseNotesScroll);
    updateReleaseNotesLabel->setObjectName(QStringLiteral("updateReleaseNotesLabel"));
    updateReleaseNotesLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    updateReleaseNotesLabel->setWordWrap(true);
    updateReleaseNotesLabel->setTextFormat(Qt::PlainText);
    updateReleaseNotesLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    updateReleaseNotesScroll->setWidget(updateReleaseNotesLabel);
    updateReleaseNotesScroll->hide();
    updateCardLayout->addWidget(updateReleaseNotesScroll);
    updateDownloadProgress = new QProgressBar(updateCard);
    updateDownloadProgress->setRange(0, 100);
    updateDownloadProgress->setValue(0);
    updateDownloadProgress->setTextVisible(true);
    updateDownloadProgress->setFormat(QStringLiteral("downloading: %p%"));
    updateDownloadProgress->hide();
    updateCardLayout->addWidget(updateDownloadProgress);
    auto* updateButtonRow = new QWidget(updateCard);
    auto* updateButtonLayout = new QHBoxLayout(updateButtonRow);
    updateButtonLayout->setContentsMargins(0, 0, 0, 0);
    updateButtonLayout->setSpacing(8);
    updateButtonLayout->addStretch(1);
    updateYesButton = button(QStringLiteral("yes"), updateButtonRow);
    updateNoButton = button(QStringLiteral("no"), updateButtonRow);
    updateAskAgainButton = button(QStringLiteral("ask again next time"), updateButtonRow);
    updateModeButton = button(QStringLiteral("use heuristic"), updateButtonRow);
    updateModeButton->hide();
    updateButtonLayout->addWidget(updateYesButton);
    updateButtonLayout->addWidget(updateNoButton);
    updateButtonLayout->addWidget(updateAskAgainButton);
    updateButtonLayout->addWidget(updateModeButton);
    updateButtonLayout->addStretch(1);
    updateCardLayout->addWidget(updateButtonRow);
    updateLayout->addWidget(updateCard, 0, Qt::AlignCenter);
    updateLayout->addStretch(1);
    QObject::connect(updateYesButton, &QPushButton::clicked, this, [this] {
        if (updateOverlay && updateOverlay->property("lyricsBuildPrompt").toBool())
        {
            startPendingLyricsBuild();
            return;
        }

        if (updateOverlay && updateOverlay->property("variantPrompt").toBool())
        {
            pendingUpdateAssetName = pendingUpdateBaseAssetName;
            pendingUpdateAssetUrl = pendingUpdateBaseAssetUrl;
            installPendingUpdate();
        }
        else
        {
            showUpdateVariantOverlay();
        }
    });
    QObject::connect(updateNoButton, &QPushButton::clicked, this, [this] {
        if (updateOverlay && updateOverlay->property("lyricsBuildPrompt").toBool())
        {
            for (int id : pendingLyricsBuildTrackIds)
            {
                const Track* track = library.trackById(id);

                if (track)
                {
                    declinedLyricsBuildTrackKeys.insert(track->path);
                }
            }

            QStringList declinedLyrics = declinedLyricsBuildTrackKeys.values();
            declinedLyrics.removeAll(QString());
            declinedLyrics.sort(Qt::CaseInsensitive);
            QSettings().setValue(QStringLiteral("lyrics/declinedBuildTracks"), declinedLyrics);
            pendingLyricsBuildTrackIds.clear();
            hideUpdateOverlay();
            return;
        }

        if (updateOverlay && updateOverlay->property("variantPrompt").toBool())
        {
            pendingUpdateAssetName = pendingUpdateMlAssetName;
            pendingUpdateAssetUrl = pendingUpdateMlAssetUrl;
            installPendingUpdate();
            return;
        }

        if (!pendingUpdateTag.isEmpty())
        {
            QSettings().setValue(QStringLiteral("downloads/ignoredUpdateTag"), pendingUpdateTag);
        }
        hideUpdateOverlay();
    });
    QObject::connect(updateAskAgainButton, &QPushButton::clicked, this, [this] {
        if (updateOverlay && updateOverlay->property("lyricsBuildRunning").toBool())
        {
            if (lyricsBuildCancel)
            {
                lyricsBuildCancel->store(true);
            }

            updateAskAgainButton->setEnabled(false);
            updateAskAgainButton->setText(QStringLiteral("cancelling"));
            return;
        }

        hideUpdateOverlay();
    });
    QObject::connect(updateModeButton, &QPushButton::clicked, this, [this] {
        if (updateOverlay && updateOverlay->property("lyricsBuildPrompt").toBool())
        {
            togglePendingLyricsBuildMode();
        }
    });
    updateFetchingOverlayGeometry();
    updateUpdateOverlayGeometry();
    refreshCurrentTrackPresentation();
    QTimer::singleShot(0, this, [this] { refreshCurrentTrackPresentation(); updateFetchingOverlayGeometry(); });

    QObject::connect(settingsButton, &QPushButton::clicked, this, &MainWindow::openSettings);
    QObject::connect(previous, &QPushButton::clicked, this, [this] {
        if (currentTrackId < 0)
        {
            return;
        }

        const qint64 duration = player.durationMs();
        const qint64 positionMs = player.positionMs();

        if (duration > 0 && positionMs > duration / 10)
        {
            player.seek(0);
            refreshDiscordPresence(0, true);
            QTimer::singleShot(350, this, [this] { refreshDiscordPresence(player.positionMs(), true); });
            return;
        }

        if (!activePlaylistTrackIds.isEmpty())
        {
            if (playPreviousInActivePlaylist())
            {
                return;
            }

            if (!activePlaylistTrackIds.isEmpty())
            {
                return;
            }
        }

        for (const Album& album : library.albums())
        {
            const int pos = album.trackIds.indexOf(currentTrackId);

            if (pos >= 0)
            {
                playTrackId(album.trackIds[qMax(0, pos - 1)]);
                return;
            }
        }
    });
    QObject::connect(playPause, &QPushButton::clicked, this, &MainWindow::playSelectedOrToggle);
    QObject::connect(next, &QPushButton::clicked, this, [this] {
        if (settings->autoplay && !player.queue().isEmpty())
        {
            player.next();
            return;
        }

        const int id = nextTrackIdInCurrentAlbum();

        if (id >= 0)
        {
            playTrackId(id);
        }
    });
    QObject::connect(queueSelectedButton, &QPushButton::clicked, this, [this] {
        QVector<Track> items = selectedPlaylistSourceTracks();

        if (!items.isEmpty())
        {
            for (const Track& track : items)
            {
                enqueueTrackId(track.id, false);
            }

            return;
        }

        const int id = selectedTrackId();

        if (id >= 0)
        {
            enqueueTrackId(id, false);
            return;
        }

        for (int i = 0; i < tracks->topLevelItemCount(); ++i)
        {
            enqueueTrackId(tracks->topLevelItem(i)->data(0, Qt::UserRole).toInt(), false);
        }
    });
    QObject::connect(queueRandomButton, &QPushButton::clicked, this, [this] {
        QVector<int> ids;

        for (const Track& track : library.tracks())
        {
            if (!track.remoteSite)
            {
                ids << track.id;
            }
        }

        for (int i = ids.size() - 1; i > 0; --i)
        {
            ids.swapItemsAt(i, QRandomGenerator::global()->bounded(i + 1));
        }

        const int count = qMin(queueRandomCount ? queueRandomCount->value() : 1, ids.size());

        if (count <= 0)
        {
            return;
        }

        player.clearQueue();
        playTrackId(ids.first(), false);

        for (int i = 1; i < count; ++i)
        {
            enqueueTrackId(ids[i], false);
        }
    });
    QObject::connect(queueRandomAlbumButton, &QPushButton::clicked, this, [this] {
        QVector<int> indexes;

        for (int i = 0; i < library.albums().size(); ++i)
        {
            if (!library.albums()[i].remoteSite)
            {
                indexes << i;
            }
        }

        if (indexes.isEmpty())
        {
            return;
        }

        const Album& album = library.albums()[indexes[QRandomGenerator::global()->bounded(indexes.size())]];

        if (album.trackIds.isEmpty())
        {
            return;
        }

        player.clearQueue();
        playTrackId(album.trackIds.first(), false);

        for (int i = 1; i < album.trackIds.size(); ++i)
        {
            enqueueTrackId(album.trackIds[i], false);
        }
    });
    QObject::connect(queueShuffleButton, &QPushButton::clicked, &player, &PlaybackEngine::shuffleQueue);
    QObject::connect(queueReverseButton, &QPushButton::clicked, &player, &PlaybackEngine::reverseQueue);
    QObject::connect(queueDedupeButton, &QPushButton::clicked, &player, &PlaybackEngine::dedupeQueue);
    QObject::connect(queueClearButton, &QPushButton::clicked, &player, &PlaybackEngine::clearQueue);
    QObject::connect(tracks, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        QTreeWidgetItem* item = tracks->itemAt(pos);

        if (!item)
        {
            return;
        }

        const int id = item->data(0, Qt::UserRole).toInt();
        QMenu menu(this);
        QAction* play = menu.addAction(QStringLiteral("play"));
        QAction* enqueue = menu.addAction(QStringLiteral("queue"));
        QAction* next = menu.addAction(QStringLiteral("play next"));
        QAction* picked = menu.exec(tracks->viewport()->mapToGlobal(pos));

        if (picked == play)
        {
            playTrackId(id);
        }
        else if (picked == enqueue)
        {
            enqueueTrackId(id, false);
        }
        else if (picked == next)
        {
            enqueueTrackId(id, true);
        }
    });
    QObject::connect(queue, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item, int column) {
        if (item && column == 3)
        {
            player.removeQueueIndex(item->data(0, Qt::UserRole).toInt());
        }
    });
    QObject::connect(playlists, &QComboBox::currentTextChanged, this, &MainWindow::populatePlaylistTracks);
    QObject::connect(newPlaylistButton, &QPushButton::clicked, this, &MainWindow::createPlaylist);
    QObject::connect(savePlaylistButton, &QPushButton::clicked, this, &MainWindow::saveQueueAsPlaylist);
    QObject::connect(loadPlaylistButton, &QPushButton::clicked, this, &MainWindow::loadSelectedPlaylist);
    QObject::connect(deletePlaylistButton, &QPushButton::clicked, this, &MainWindow::deleteSelectedPlaylist);
    QObject::connect(playlistTracks, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item, int) {
        if (!item || !playlistTracks)
        {
            return;
        }

        const int start = playlistTracks->indexOfTopLevelItem(item);

        if (start < 0)
        {
            return;
        }

        QVector<Track> items;
        int playIndex = -1;

        for (int row = 0; row < playlistTracks->topLevelItemCount(); ++row)
        {
            QTreeWidgetItem* rowItem = playlistTracks->topLevelItem(row);
            const Track* track = rowItem ? library.trackById(rowItem->data(0, Qt::UserRole).toInt()) : nullptr;

            if (track)
            {
                if (row == start)
                {
                    playIndex = items.size();
                }

                items << *track;
            }
        }

        playTracks(items, qMax(0, playIndex));
    });
    QObject::connect(history, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item, int) {
        if (item)
        {
            playTrackId(item->data(0, Qt::UserRole).toInt());
        }
    });
    populatePlaylists();

    auto* playPauseShortcut = new QShortcut(QKeySequence(Qt::Key_Space), this);
    playPauseShortcut->setContext(Qt::ApplicationShortcut);
    QObject::connect(playPauseShortcut, &QShortcut::activated, this, &MainWindow::playSelectedOrToggle);

    updateResponsiveLayout();
}

void MainWindow::connectUi()
{
    QObject::connect(&library, &LibraryScanner::scanFinished, this, &MainWindow::populateAlbums);
    searchDebounceTimer.setSingleShot(true);
    searchDebounceTimer.setInterval(55);
    QObject::connect(&searchDebounceTimer, &QTimer::timeout, this, &MainWindow::populateAlbums);
    QObject::connect(search, &QLineEdit::textChanged, this, [this] { searchDebounceTimer.start(); });
    QObject::connect(albumSort, &QComboBox::currentTextChanged, this, [this](const QString& mode) {
        settings->albumSortMode = mode;

        if (mode == QStringLiteral("absolute incomprehension"))
        {
            ++cdFetchGeneration;
            library.setCdTracks({});
            fetchAbsoluteAudio();
        }
        else if (mode == QStringLiteral("cd"))
        {
            ++absoluteFetchGeneration;
            setAbsoluteFetching(false);
            library.setRemoteTracks({});
            fetchCdAudio();
        }
        else
        {
            ++absoluteFetchGeneration;
            ++cdFetchGeneration;
            setAbsoluteFetching(false);
            library.clearTransientTracks();
        }
    });
    QObject::connect(downloadAlbumButton, &QPushButton::clicked, this, [this] {
        if (selectedAlbumIndex >= 0)
        {
            toggleAbsoluteAlbumDownload(selectedAlbumIndex);
        }
    });
    QObject::connect(albums, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row < 0)
        {
            populateTracks(-1);
            return;
        }

        const int albumIndex = albums->item(row)->data(Qt::UserRole).toInt();
        selectAlbum(albumIndex);
    });
    QObject::connect(albums, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* item) {
        const int albumIndex = item->data(Qt::UserRole).toInt();
        const QVector<int> ids = library.searchTracksInAlbum(albumIndex, QString());

        if (!ids.isEmpty())
        {
            playTrackId(ids.first());
        }
    });
    QObject::connect(albums, &QListWidget::itemClicked, this, [this](QListWidgetItem*) {
        recentSelectionSource = SelectionSource::Albums;
    });
    QObject::connect(albums, &QListWidget::itemSelectionChanged, this, [this] {
        QSet<int> selected;

        for (QListWidgetItem* item : albums->selectedItems())
        {
            selected.insert(item->data(Qt::UserRole).toInt());
        }

        selectedAlbumOrder.erase(std::remove_if(selectedAlbumOrder.begin(), selectedAlbumOrder.end(), [&](int id) { return !selected.contains(id); }), selectedAlbumOrder.end());

        for (QListWidgetItem* item : albums->selectedItems())
        {
            const int id = item->data(Qt::UserRole).toInt();

            if (!selectedAlbumOrder.contains(id))
            {
                selectedAlbumOrder << id;
            }
        }

        if (albums->hasFocus() && !selected.isEmpty())
        {
            recentSelectionSource = SelectionSource::Albums;
        }
    });
    QObject::connect(tracks, &QTreeWidget::itemSelectionChanged, this, [this] {
        QSet<int> selected;

        for (QTreeWidgetItem* item : tracks->selectedItems())
        {
            selected.insert(item->data(0, Qt::UserRole).toInt());
        }

        selectedTrackOrder.erase(std::remove_if(selectedTrackOrder.begin(), selectedTrackOrder.end(), [&](int id) { return !selected.contains(id); }), selectedTrackOrder.end());

        for (QTreeWidgetItem* item : tracks->selectedItems())
        {
            const int id = item->data(0, Qt::UserRole).toInt();

            if (!selectedTrackOrder.contains(id))
            {
                selectedTrackOrder << id;
            }
        }

        if (tracks->hasFocus() && !selected.isEmpty())
        {
            recentSelectionSource = SelectionSource::Tracks;
        }
    });
    QObject::connect(tracks, &QTreeWidget::currentItemChanged, this, [this] { refreshPlayPauseButton(); });
    QObject::connect(tracks, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item, int column) {
        if (item)
        {
            recentSelectionSource = SelectionSource::Tracks;
        }

        if (!item || column != 3)
        {
            return;
        }

        const int id = item->data(0, Qt::UserRole).toInt();
        const Track* track = library.trackById(id);

        if (track && track->remoteSite)
        {
            toggleAbsoluteTrackDownload(id);
        }
    });
    QObject::connect(tracks, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item, int column) {
        if (item && column != 3)
        {
            playTrackId(item->data(0, Qt::UserRole).toInt());
        }
    });
    QObject::connect(queue, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item, int column) { if (item && column != 3) { player.playQueueIndex(item->data(0, Qt::UserRole).toInt()); } });
    QObject::connect(&player, &PlaybackEngine::stateChanged, this, &MainWindow::updatePlaybackState);
    QObject::connect(&player, &PlaybackEngine::trackStarted, this, &MainWindow::updateNowPlaying);
    QObject::connect(&player, &PlaybackEngine::trackStarted, this, &MainWindow::lastfmUpdateNowPlaying);
    QObject::connect(&player, &PlaybackEngine::trackStarted, this, &MainWindow::ensureAutoplayQueue);
    QObject::connect(&player, &PlaybackEngine::queueChanged, this, &MainWindow::populateQueue);
    QObject::connect(&player, &PlaybackEngine::positionChanged, this, &MainWindow::updatePosition);
    QObject::connect(&player, &PlaybackEngine::errorOccured, this, [this](const QString& message) { if (settings->showPlaybackErrors) { QMessageBox::warning(this, QStringLiteral("playback"), message); } });
    QObject::connect(position, &QSlider::sliderPressed, this, [this] { seeking = true; });
    QObject::connect(position, &QSlider::sliderReleased, this, [this] {
        seeking = false;
        player.seek(position->value());
        refreshDiscordPresence(position->value(), true);
        QTimer::singleShot(350, this, [this] { refreshDiscordPresence(player.positionMs(), true); });
    });
    QObject::connect(position, &QSlider::valueChanged, this, [this](int value) {
        if (seeking)
        {
            timeText->setText(QStringLiteral("%1 / %2").arg(formatDuration(value), formatDuration(player.durationMs())));
        }
        else if (position && position->isSliderDown())
        {
            refreshDiscordPresence(value, true);
            QTimer::singleShot(350, this, [this] { refreshDiscordPresence(player.positionMs(), true); });
        }
    });
    QObject::connect(volume, &QSlider::valueChanged, this, [this](int value) {
        settings->volume = std::clamp(value / 100.0, 0.0, 1.0);
        player.setVolume(settings->volume);
    });
    QObject::connect(autoplay, &QCheckBox::toggled, this, [this](bool enabled) {
        settings->autoplay = enabled;
        player.setQueuePlaybackEnabled(enabled);

        if (enabled)
        {
            ensureAutoplayQueue();
        }
    });
    QObject::connect(dsp, &DspPanel::settingsChanged, this, [this](const DspSettings& value) {
        settings->dsp = value;
        player.setDspSettings(value);
    });
}

void MainWindow::scanLibrary()
{
    const QString playingPath = player.currentTrack().path;
    const QStringList folders = settings->folders;
    const bool includeIncomplete = settings->includeIncompleteMetadata;
    refreshCurrentTrackPresentation();
    refreshNowPlayingBalance();

    if (nowPlayingContainer && nowPlayingContainer->layout())
    {
        nowPlayingContainer->layout()->activate();
    }

    setAbsoluteFetching(true);
    QTimer::singleShot(0, this, [this, playingPath, folders, includeIncomplete] {
        QApplication::setOverrideCursor(Qt::WaitCursor);
        library.setIncludeIncompleteMetadata(includeIncomplete);
        library.scan(folders);
        QApplication::restoreOverrideCursor();

        if (!playingPath.isEmpty())
        {
            const Track rebound = trackForPath(playingPath);

            if (rebound.id >= 0)
            {
                currentTrackId = rebound.id;
            }
        }

        populatePlaylists();

        if (settings->albumSortMode == QStringLiteral("absolute incomprehension"))
        {
            fetchAbsoluteAudio();
        }
        else if (settings->albumSortMode == QStringLiteral("cd"))
        {
            setAbsoluteFetching(false);
            fetchCdAudio();
        }
        else
        {
            setAbsoluteFetching(false);
            library.setCdTracks({});
        }

        promptBuildLyricsForUncachedTracks();
    });
}


QVector<int> MainWindow::sortedAlbumIndexes() const
{
    const QString mode = albumSort ? albumSort->currentText() : settings->albumSortMode;
    const bool absoluteMode = mode == QStringLiteral("absolute incomprehension");
    const bool cdMode = mode == QStringLiteral("cd");
    QVector<int> indexes = library.searchAlbums(search->text(), settings && settings->extendedSearch);

    indexes.erase(std::remove_if(indexes.begin(), indexes.end(), [this, absoluteMode, cdMode](int index) {
        if (index < 0 || index >= library.albums().size())
        {
            return true;
        }

        const Album& album = library.albums()[index];

        if (absoluteMode)
        {
            return !album.remoteSite;
        }

        if (cdMode)
        {
            return !album.cdTrack;
        }

        return album.remoteSite || album.cdTrack;
    }), indexes.end());

    if (mode == QStringLiteral("reverse alphabetical"))
    {
        QVector<QString> keys(library.albums().size());

        for (int index : indexes)
        {
            const Album& album = library.albums()[index];
            keys[index] = album.displayArtist().toCaseFolded() + QChar(0x1f) + album.title.toCaseFolded();
        }

        std::sort(indexes.begin(), indexes.end(), [&keys](int a, int b) { return keys[a] > keys[b]; });
    }
    else if (mode == QStringLiteral("release date"))
    {
        std::sort(indexes.begin(), indexes.end(), [&](int a, int b) {
            const Album& left = library.albums()[a];
            const Album& right = library.albums()[b];
            return std::tie(left.releaseDate, left.releaseOrder, left.title) < std::tie(right.releaseDate, right.releaseOrder, right.title);
        });
    }
    else if (mode == QStringLiteral("reverse release date") || absoluteMode || cdMode)
    {
        std::sort(indexes.begin(), indexes.end(), [&](int a, int b) {
            const Album& left = library.albums()[a];
            const Album& right = library.albums()[b];

            if (absoluteMode && left.releaseOrder != right.releaseOrder)
            {
                return left.releaseOrder < right.releaseOrder;
            }

            return std::tie(left.releaseDate, left.releaseOrder, left.title) > std::tie(right.releaseDate, right.releaseOrder, right.title);
        });
    }

    return indexes;
}

QPixmap MainWindow::noCoverPixmap(int size) const
{
    const Skin skin = SkinManager::load(settings->skinName);
    const int s = qMax(16, size);
    const QString cacheKey = QStringLiteral("r-audio-player:no-cover:%1:%2:%3:%4:%5")
        .arg(settings->skinName)
        .arg(s)
        .arg(skin.panelAlt)
        .arg(skin.border)
        .arg(skin.muted);
    QPixmap cached;

    if (QPixmapCache::find(cacheKey, &cached))
    {
        return cached;
    }

    QPixmap pixmap(s, s);
    pixmap.fill(QColor(skin.panelAlt));
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QColor(skin.border));
    painter.drawRect(pixmap.rect().adjusted(0, 0, -1, -1));
    painter.setPen(QColor(skin.muted));
    QFont font = painter.font();
    QString text = s < 34 ? QStringLiteral("[no\ncover]") : QStringLiteral("[no cover]");
    QRect textRect = pixmap.rect().adjusted(3, 3, -3, -3);

    for (int point = qMax(5, s / 7); point >= 4; --point)
    {
        font.setPointSize(point);
        painter.setFont(font);
        const QRect bounds = painter.fontMetrics().boundingRect(textRect, Qt::AlignCenter | Qt::TextWordWrap, text);

        if (bounds.width() <= textRect.width() && bounds.height() <= textRect.height())
        {
            break;
        }
    }

    painter.drawText(textRect, Qt::AlignCenter | Qt::TextWordWrap, text);
    QPixmapCache::insert(cacheKey, pixmap);
    return pixmap;
}

QPixmap MainWindow::albumIconForAlbum(const Album& album)
{
    const Skin skin = SkinManager::load(settings->skinName);
    const int size = qMax(16, settings->albumCoverSize > 0 ? settings->albumCoverSize : skin.albumCoverSize);
    QString sourceKey = album.coverPath;

    if (sourceKey.isEmpty() && !album.trackIds.isEmpty())
    {
        if (const Track* track = library.trackById(album.trackIds.first()))
        {
            sourceKey = track->path;
        }
    }

    const QFileInfo sourceInfo(sourceKey);
    const QString cacheKey = QStringLiteral("r-audio-player:album:%1:%2:%3:%4")
        .arg(sourceKey)
        .arg(size)
        .arg(sourceInfo.exists() ? sourceInfo.size() : 0)
        .arg(sourceInfo.exists() ? sourceInfo.lastModified().toMSecsSinceEpoch() : 0);
    QPixmap art;

    if (!sourceKey.isEmpty() && QPixmapCache::find(cacheKey, &art))
    {
        return art;
    }

    if (!album.coverPath.isEmpty())
    {
        if (album.coverPath.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive) || album.coverPath.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive))
        {
            const QString full = fullCoverPathForUrl(album.coverPath);
            const QString cached = cachedCoverPathForUrl(album.coverPath);

            if (settings->absoluteCoverCache && QFileInfo::exists(full))
            {
                QImageReader reader(full);
            reader.setAutoTransform(true);
            const QSize sourceSize = reader.size();
            if (sourceSize.isValid())
            {
                reader.setScaledSize(sourceSize.scaled(size, size, Qt::KeepAspectRatio));
            }
            art = QPixmap::fromImage(reader.read());
            }
            else if (settings->absoluteCoverCache && QFileInfo::exists(cached))
            {
                QImageReader reader(cached);
            reader.setAutoTransform(true);
            const QSize sourceSize = reader.size();
            if (sourceSize.isValid())
            {
                reader.setScaledSize(sourceSize.scaled(size, size, Qt::KeepAspectRatio));
            }
            art = QPixmap::fromImage(reader.read());
            }
            else if (settings->absoluteCoverCache)
            {
                requestCoverCache(album.coverPath);
            }
        }
        else if (QFileInfo::exists(album.coverPath))
        {
            QImageReader reader(album.coverPath);
            reader.setAutoTransform(true);
            const QSize sourceSize = reader.size();
            if (sourceSize.isValid())
            {
                reader.setScaledSize(sourceSize.scaled(size, size, Qt::KeepAspectRatio));
            }
            art = QPixmap::fromImage(reader.read());
        }
    }

    if (art.isNull() && !album.remoteSite && !album.trackIds.isEmpty())
    {
        const Track* track = library.trackById(album.trackIds.first());

        if (track)
        {
            const bool allowFolderCover = album.trackIds.size() > 1 && !trackIsLooseLibraryRootFile(*track);
            art = ArtworkReader::read(track->path, size, allowFolderCover);
        }
    }

    if (art.isNull())
    {
        return noCoverPixmap(size);
    }

    art = art.scaled(size, size, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation).copy(0, 0, size, size);

    if (!sourceKey.isEmpty())
    {
        QPixmapCache::insert(cacheKey, art);
    }

    return art;
}


QPixmap MainWindow::coverPixmapForTrack(const Track& track)
{
    QPixmap art;
    const int previewSize = qBound(96, settings ? settings->coverSize * 2 : 280, 640);

    if (track.remoteSite && !track.coverPath.isEmpty())
    {
        const QString full = fullCoverPathForUrl(track.coverPath);
        const QString cached = cachedCoverPathForUrl(track.coverPath);

        if (settings->absoluteCoverCache && QFileInfo::exists(full))
        {
            QImageReader reader(full);
            reader.setAutoTransform(true);
            const QSize sourceSize = reader.size();
            if (sourceSize.isValid())
            {
                reader.setScaledSize(sourceSize.scaled(previewSize, previewSize, Qt::KeepAspectRatio));
            }
            art = QPixmap::fromImage(reader.read());
        }
        else if (settings->absoluteCoverCache && QFileInfo::exists(cached))
        {
            QImageReader reader(cached);
            reader.setAutoTransform(true);
            const QSize sourceSize = reader.size();
            if (sourceSize.isValid())
            {
                reader.setScaledSize(sourceSize.scaled(previewSize, previewSize, Qt::KeepAspectRatio));
            }
            art = QPixmap::fromImage(reader.read());
        }
        else if (track.coverPath.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive) || track.coverPath.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive))
        {
            requestCoverCache(track.coverPath);
        }
        else if (QFileInfo::exists(track.coverPath))
        {
            QImageReader reader(track.coverPath);
            reader.setAutoTransform(true);
            const QSize sourceSize = reader.size();
            if (sourceSize.isValid())
            {
                reader.setScaledSize(sourceSize.scaled(previewSize, previewSize, Qt::KeepAspectRatio));
            }
            art = QPixmap::fromImage(reader.read());
        }
    }

    if (art.isNull() && !track.path.isEmpty() && !track.path.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive) && !track.path.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive))
    {
        bool allowFolderCover = !trackIsLooseLibraryRootFile(track);

        for (const Album& album : library.albums())
        {
            if (album.trackIds.contains(track.id))
            {
                allowFolderCover = allowFolderCover && album.trackIds.size() > 1;
                break;
            }
        }

        art = ArtworkReader::read(track.path, previewSize, allowFolderCover);
    }

    return art;
}

void MainWindow::setAbsoluteFetching(bool enabled)
{
    if (!fetchingOverlay || !fetchingOverlayLabel)
    {
        return;
    }

    if (enabled)
    {
        fetchingOverlayDots = 1;
        fetchingOverlayLabel->setText(QStringLiteral("fetching ."));
        updateFetchingOverlayGeometry();
        fetchingOverlay->show();
        fetchingOverlay->raise();
        updateUpdateOverlayGeometry();

        if (!fetchingOverlayTimer.isActive())
        {
            fetchingOverlayTimer.start();
        }
    }
    else
    {
        fetchingOverlayTimer.stop();
        fetchingOverlay->hide();
        updateUpdateOverlayGeometry();
    }
}

void MainWindow::updateFetchingOverlayGeometry()
{
    if (!fetchingOverlay || !centralWidget())
    {
        return;
    }

    fetchingOverlay->setGeometry(centralWidget()->rect());
    fetchingOverlay->raise();
}

void MainWindow::updateNowPlayingChipForSkin(const Skin& skin)
{
    if (!nowPlaying)
    {
        return;
    }

    const bool active = BackgroundImage::isActive(settings->backgroundImagePath);
    QColor chip(skin.panel);
    chip.setAlpha(qBound(0, skin.backgroundControlOpacity, 255));
    nowPlaying->setProperty("chipActive", active);
    nowPlaying->setProperty("chipColor", chip.name(QColor::HexArgb));
    nowPlaying->setProperty("chipPadding", qMax(10, skin.spacing + 10));
    nowPlaying->setProperty("chipRadius", qMax(0, skin.radius));
    refreshNowPlayingBalance();
    nowPlaying->update();
}

void MainWindow::populateAlbums()
{
    const int keepAlbum = selectedAlbumIndex;
    const int keepScroll = albums->verticalScrollBar()->value();
    QSet<int> keepSelectedAlbums;

    for (QListWidgetItem* selected : albums->selectedItems())
    {
        if (selected)
        {
            keepSelectedAlbums.insert(selected->data(Qt::UserRole).toInt());
        }
    }

    const bool albumUpdates = albums->updatesEnabled();
    const bool trackUpdates = tracks->updatesEnabled();
    const QSignalBlocker albumSignals(albums);
    albums->setUpdatesEnabled(false);
    tracks->setUpdatesEnabled(false);
    albums->clear();
    const QVector<int> indexes = sortedAlbumIndexes();
    int restoreRow = -1;

    QSet<QString> visibleAlbumKeys;
    const bool absoluteMode = (albumSort ? albumSort->currentText() : settings->albumSortMode) == QStringLiteral("absolute incomprehension");

    if (albums->property("absoluteMode").toBool() != absoluteMode)
    {
        albums->setProperty("absoluteMode", absoluteMode);
        repolishTree(albums);
    }

    const int placeholderAlbumCoverSize = qBound(16, settings->albumCoverSize, 96);
    const QIcon placeholderAlbumIcon = settings->showAlbumCovers && !absoluteMode ? QIcon(noCoverPixmap(placeholderAlbumCoverSize)) : QIcon();

    if (downloadAlbumButton)
    {
        downloadAlbumButton->hide();
    }

    for (int albumIndex : indexes)
    {
        if (albumIndex < 0 || albumIndex >= library.albums().size())
        {
            continue;
        }

        const Album& album = library.albums()[albumIndex];
        const QString visibleTitle = album.title.toCaseFolded().simplified();
        const QString visibleArtist = album.displayArtist().toCaseFolded().simplified();
        const QString visibleKey = absoluteMode
            ? QString::number(album.releaseOrder) + QChar(0x1f) + visibleTitle
            : album.key + QChar(0x1f) + visibleTitle + QChar(0x1f) + visibleArtist;

        if (visibleAlbumKeys.contains(visibleKey))
        {
            continue;
        }

        visibleAlbumKeys.insert(visibleKey);
        auto* item = new QListWidgetItem(albums);
        item->setData(Qt::UserRole, albumIndex);

        if (absoluteMode && album.remoteSite)
        {
            item->setText(albumTitleText(album));
            item->setData(absoluteAlbumRole, true);
            QPushButton metricButton(albums);
            const bool downloaded = remoteAlbumDownloaded(album);
            tuneAbsoluteDownloadButton(&metricButton, downloaded);
            item->setData(absoluteAlbumButtonTextRole, metricButton.text());
            item->setData(absoluteAlbumButtonWidthRole, metricButton.width());
            item->setData(absoluteAlbumButtonHeightRole, metricButton.height());
            item->setData(absoluteAlbumButtonFontRole, metricButton.font());
            item->setData(absoluteAlbumDownloadedRole, downloaded);
            item->setToolTip(metricButton.toolTip());
            int rowHeight = metricButton.height() + 6;

            if (settings->showAlbumCovers)
            {
                const int size = qBound(16, settings->albumCoverSize, 96);
                item->setIcon(QIcon(noCoverPixmap(size)));
                item->setData(Qt::UserRole + 1, false);
                rowHeight = qMax(rowHeight, size + 6);
            }

            item->setSizeHint(QSize(1, rowHeight));
        }
        else
        {
            item->setText(albumTitleText(album));

            if (settings->showAlbumCovers)
            {
                item->setIcon(placeholderAlbumIcon);
                item->setData(Qt::UserRole + 1, false);
            }
        }

        if (albumIndex == keepAlbum)
        {
            restoreRow = albums->count() - 1;
        }

        if (keepSelectedAlbums.contains(albumIndex))
        {
            item->setSelected(true);
        }
    }

    if (restoreRow >= 0)
    {
        albums->setCurrentRow(restoreRow);
        populateTracks(keepAlbum);
    }
    else
    {
        const QSignalBlocker trackSignals(tracks);
        tracks->clear();
        selectedAlbumIndex = -1;
    }

    albums->setUpdatesEnabled(albumUpdates);
    tracks->setUpdatesEnabled(trackUpdates);

    refreshVisibleAlbumIcons();

    if (absoluteMode)
    {
        albums->doItemsLayout();
        refreshAbsoluteAlbumDownloadButtons();
        QTimer::singleShot(0, this, [this] {
            if (albumSort && albumSort->currentText() == QStringLiteral("absolute incomprehension"))
            {
                refreshAbsoluteAlbumDownloadButtons();
            }
        });
        QTimer::singleShot(60, this, [this] {
            if (albumSort && albumSort->currentText() == QStringLiteral("absolute incomprehension"))
            {
                refreshAbsoluteAlbumDownloadButtons();
            }
        });
    }

    albums->verticalScrollBar()->setValue(qBound(albums->verticalScrollBar()->minimum(), keepScroll, albums->verticalScrollBar()->maximum()));
    QTimer::singleShot(0, this, [this, keepScroll] {
        if (albums && albums->verticalScrollBar())
        {
            albums->verticalScrollBar()->setValue(qBound(albums->verticalScrollBar()->minimum(), keepScroll, albums->verticalScrollBar()->maximum()));
        }
    });
}

void MainWindow::populateTracks(int albumIndex)
{
    const int previousAlbum = selectedAlbumIndex;
    const bool preserveView = previousAlbum == albumIndex;
    const int keepScroll = preserveView ? tracks->verticalScrollBar()->value() : 0;
    const int keepCurrentId = preserveView && tracks->currentItem() ? tracks->currentItem()->data(0, Qt::UserRole).toInt() : -1;
    QSet<int> keepSelectedTracks;

    if (preserveView)
    {
        for (QTreeWidgetItem* selected : tracks->selectedItems())
        {
            if (selected)
            {
                keepSelectedTracks.insert(selected->data(0, Qt::UserRole).toInt());
            }
        }
    }

    const bool updates = tracks->updatesEnabled();
    const QSignalBlocker trackSignals(tracks);
    tracks->setUpdatesEnabled(false);
    tracks->clear();
    selectedAlbumIndex = albumIndex;

    const QVector<int> ids = library.searchTracksInAlbum(albumIndex, search->text(), settings && settings->extendedSearch);
    const int numberWidth = trackNumberWidth(albumIndex);

    for (int id : ids)
    {
        const Track* track = library.trackById(id);

        if (!track)
        {
            continue;
        }

        auto* item = new QTreeWidgetItem(tracks);
        item->setText(0, settings->showTrackNumbers && track->trackNo > 0 ? QStringLiteral("%1").arg(track->trackNo, numberWidth, 10, QChar('0')) : QString());
        item->setText(1, settings->showTrackArtists ? QStringLiteral("%1 - %2").arg(track->title, track->displayArtist()) : track->title);
        item->setText(2, formatDuration(displayDurationMs(*track)));
        item->setTextAlignment(0, Qt::AlignLeft | Qt::AlignVCenter);
        item->setTextAlignment(1, Qt::AlignLeft | Qt::AlignVCenter);
        item->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
        item->setTextAlignment(3, Qt::AlignLeft | Qt::AlignVCenter);
        item->setData(0, Qt::UserRole, id);

        if (track->remoteSite)
        {
            item->setData(3, Qt::UserRole, true);
        }

        if (keepSelectedTracks.contains(id))
        {
            item->setSelected(true);
        }

        if (id == keepCurrentId)
        {
            tracks->setCurrentItem(item);
        }
    }

    refreshAbsoluteTrackDownloadButtons();

    refreshTrackHeader();
    tracks->setUpdatesEnabled(updates);

    if (!preserveView && currentTrackId >= 0)
    {
        syncCurrentTrackSelection(currentTrackId);
    }

    if (preserveView)
    {
        tracks->verticalScrollBar()->setValue(qBound(tracks->verticalScrollBar()->minimum(), keepScroll, tracks->verticalScrollBar()->maximum()));
        QTimer::singleShot(0, this, [this, keepScroll] {
            if (tracks && tracks->verticalScrollBar())
            {
                tracks->verticalScrollBar()->setValue(qBound(tracks->verticalScrollBar()->minimum(), keepScroll, tracks->verticalScrollBar()->maximum()));
            }
        });
    }
}

void MainWindow::syncCurrentTrackSelection(int trackId)
{
    if (trackId < 0)
    {
        return;
    }

    for (int row = 0; row < tracks->topLevelItemCount(); ++row)
    {
        QTreeWidgetItem* item = tracks->topLevelItem(row);

        if (item && item->data(0, Qt::UserRole).toInt() == trackId)
        {
            tracks->setCurrentItem(item);
            tracks->scrollToItem(item, QAbstractItemView::EnsureVisible);
            break;
        }
    }
}

void MainWindow::populateQueue(const QVector<Track>& items)
{
    queue->clear();

    const int numberWidth = qMax(1, QString::number(qMax(1, items.size())).size());

    for (int i = 0; i < items.size(); ++i)
    {
        const Track& track = items[i];
        auto* item = new QTreeWidgetItem(queue);
        item->setText(0, QStringLiteral("%1").arg(i + 1, numberWidth, 10, QChar('0')));
        item->setText(1, QStringLiteral("%1 - %2").arg(track.title, track.displayArtist()));
        item->setText(2, formatDuration(displayDurationMs(track)));
        item->setText(3, QStringLiteral("x"));
        item->setTextAlignment(0, Qt::AlignLeft | Qt::AlignVCenter);
        item->setTextAlignment(1, Qt::AlignLeft | Qt::AlignVCenter);
        item->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
        item->setTextAlignment(3, Qt::AlignCenter);
        item->setData(0, Qt::UserRole, i);
    }

    refreshAuxiliaryPanelLayout();
}

void MainWindow::selectAlbum(int albumIndex)
{
    populateTracks(albumIndex);
    refreshPlayPauseButton();
}

void MainWindow::playTrackId(int id, bool fillAutoplayQueue, bool startPlayback)
{
    const Track* track = library.trackById(id);

    if (!track)
    {
        return;
    }

    clearActivePlaylistPlayback();
    currentTrackId = id;
    player.clearQueue();
    if (startPlayback)
    {
        player.playNow(playableTrack(*track));
    }
    else
    {
        player.playNowPaused(playableTrack(*track));
    }
    if (fillAutoplayQueue && startPlayback)
    {
        ensureAutoplayQueue();
    }
}

void MainWindow::clearActivePlaylistPlayback()
{
    activePlaylistTrackIds.clear();
    activePlaylistTracks.clear();
    activePlaylistCurrentIndex = -1;
}

bool MainWindow::playPreviousInActivePlaylist()
{
    if (activePlaylistTrackIds.isEmpty() || currentTrackId < 0)
    {
        return false;
    }

    int currentIndex = activePlaylistCurrentIndex;

    if (currentIndex < 0 || currentIndex >= activePlaylistTrackIds.size() || activePlaylistTrackIds[currentIndex] != currentTrackId)
    {
        currentIndex = activePlaylistTrackIds.indexOf(currentTrackId);
    }

    if (currentIndex < 0)
    {
        clearActivePlaylistPlayback();
        return false;
    }

    activePlaylistCurrentIndex = currentIndex;

    if (currentIndex == 0)
    {
        return false;
    }

    const int previousIndex = currentIndex - 1;
    Track previousTrack;

    if (previousIndex >= 0 && previousIndex < activePlaylistTracks.size())
    {
        previousTrack = activePlaylistTracks[previousIndex];
    }

    if (previousTrack.id < 0)
    {
        const Track* track = library.trackById(activePlaylistTrackIds[previousIndex]);

        if (track)
        {
            previousTrack = *track;
        }
    }

    if (previousTrack.id < 0)
    {
        return false;
    }

    player.clearQueue();
    currentTrackId = previousTrack.id;
    activePlaylistCurrentIndex = previousIndex;
    player.playNow(playableTrack(previousTrack));

    for (int i = currentIndex; i < activePlaylistTracks.size(); ++i)
    {
        if (activePlaylistTracks[i].id >= 0)
        {
            player.enqueue(playableTrack(activePlaylistTracks[i]));
        }
    }

    if (activePlaylistTracks.isEmpty())
    {
        for (int i = currentIndex; i < activePlaylistTrackIds.size(); ++i)
        {
            enqueueTrackId(activePlaylistTrackIds[i], false);
        }
    }

    return true;
}

void MainWindow::enqueueTrackId(int id, bool next)
{
    const Track* track = library.trackById(id);

    if (!track)
    {
        return;
    }

    if (next)
    {
        player.enqueueNext(playableTrack(*track));
    }
    else
    {
        player.enqueue(playableTrack(*track));
    }
}

void MainWindow::playNextInAlbum()
{
    const int id = nextTrackIdInCurrentAlbum();

    if (id >= 0)
    {
        enqueueTrackId(id, false);
    }
}

bool MainWindow::playPreviousFromHistory()
{
    if (!history || history->topLevelItemCount() < 2)
    {
        return false;
    }

    int previousId = -1;
    for (int row = history->topLevelItemCount() - 2; row >= 0; --row)
    {
        QTreeWidgetItem* item = history->topLevelItem(row);

        if (!item)
        {
            continue;
        }

        bool ok = false;
        const int id = item->data(0, Qt::UserRole).toInt(&ok);

        if (ok && id >= 0 && id != currentTrackId)
        {
            previousId = id;
            break;
        }
    }

    if (previousId < 0)
    {
        return false;
    }

    const Track* previousTrack = library.trackById(previousId);

    if (!previousTrack)
    {
        return false;
    }

    const Track* currentTrack = currentTrackId >= 0 ? library.trackById(currentTrackId) : nullptr;
    currentTrackId = previousId;
    player.playNow(playableTrack(*previousTrack));

    if (currentTrack)
    {
        player.enqueueNext(playableTrack(*currentTrack));
    }

    return true;
}

void MainWindow::ensureAutoplayQueue()
{
    if (!settings->autoplay || !player.queue().isEmpty())
    {
        return;
    }

    playNextInAlbum();
}

void MainWindow::openSettings()
{
    const Skin activeSkin = SkinManager::load(settings->skinName);
    const bool activeBackground = BackgroundImage::isActive(settings->backgroundImagePath);
    setProperty("backgroundBlur", activeBackground && activeSkin.backgroundBlurRadius > 0);
    setProperty("backgroundBlurRadius", activeSkin.backgroundBlurRadius);
    refreshBackground(this);
    SettingsDialog dialog(*settings, this);
    dialog.setListenAlongState(listenAlong ? listenAlong->statusText() : QStringLiteral("unavailable"), listenAlong ? listenAlong->inviteUrl() : QString());
    dialog.setProperty("backgroundBlur", activeBackground && activeSkin.backgroundBlurRadius > 0);
    dialog.setProperty("backgroundBlurRadius", activeSkin.backgroundBlurRadius);
    struct AppearancePreviewState
    {
        QString skinName;
        QString backgroundPath;
        bool fillBackground = true;
        int coverSize = 133;
        int albumCoverSize = 30;
    };
    auto previewState = std::make_shared<AppearancePreviewState>();
    previewState->skinName = settings->skinName;
    previewState->backgroundPath = settings->backgroundImagePath;
    previewState->fillBackground = settings->fillBackground;
    previewState->coverSize = settings->coverSize;
    previewState->albumCoverSize = settings->albumCoverSize;
    const AppearancePreviewState savedAppearance = *previewState;
    const auto applyAppearancePreview = [this, previewState] {
        settings->skinName = previewState->skinName;
        settings->backgroundImagePath = previewState->backgroundPath;
        settings->fillBackground = previewState->fillBackground;
        settings->coverSize = previewState->coverSize;
        settings->albumCoverSize = previewState->albumCoverSize;

        if (albums)
        {
            albums->setIconSize(QSize(qBound(16, settings->albumCoverSize, 96), qBound(16, settings->albumCoverSize, 96)));
        }

        refreshCurrentTrackPresentation();
        applySkinAndBackground();
    };
    QObject::connect(&dialog, &SettingsDialog::skinPreviewRequested, this, [previewState, applyAppearancePreview](const QString& name) {
        previewState->skinName = name;
        applyAppearancePreview();
    });
    QObject::connect(&dialog, &SettingsDialog::rescanRequested, this, &MainWindow::scanLibrary);
    if (listenAlong)
    {
        QObject::connect(listenAlong, &ListenAlongService::statusChanged, &dialog, [&dialog](const QString& status) {
            dialog.setListenAlongState(status);
        });
        QObject::connect(&dialog, &SettingsDialog::listenAlongHostRequested, this, [this, &dialog] {
            const QString invite = listenAlong->startHosting();
            dialog.setListenAlongState(listenAlong->statusText(), invite);
        });
        QObject::connect(&dialog, &SettingsDialog::listenAlongStopHostRequested, this, [this, &dialog] {
            listenAlong->stopHosting();
            dialog.setListenAlongState(listenAlong->statusText());
        });
        QObject::connect(&dialog, &SettingsDialog::listenAlongJoinRequested, this, [this, &dialog](const QString& invite) {
            listenAlong->join(invite);
            dialog.setListenAlongState(listenAlong->statusText());
        });
        QObject::connect(&dialog, &SettingsDialog::listenAlongLeaveRequested, this, [this, &dialog] {
            listenAlong->leave();
            dialog.setListenAlongState(listenAlong->statusText());
        });
    }
    QObject::connect(&dialog, &SettingsDialog::lowEndRestartRequested, this, [this](bool saveMode) {
        settings->lowEndSaveMode = saveMode;
        settings->savedInterfaceMode = saveMode ? QStringLiteral("lowend") : QStringLiteral("gui");
        settings->save();
        qApp->setProperty("restartLowEndMode", true);
        qApp->quit();
    });
    QObject::connect(&dialog, &SettingsDialog::backgroundPreviewRequested, this, [this, previewState, applyAppearancePreview](const QString& path, bool fill) {
        if (!BackgroundImage::isValid(path))
        {
            showSlidingOverlay(this, QStringLiteral("invalid background ignored"));
            return;
        }

        previewState->backgroundPath = path.trimmed();
        previewState->fillBackground = fill;
        applyAppearancePreview();
    });
    QObject::connect(&dialog, &SettingsDialog::coverSizePreviewRequested, this, [previewState, applyAppearancePreview](int size) {
        previewState->coverSize = size;
        applyAppearancePreview();
    });
    QObject::connect(&dialog, &SettingsDialog::albumCoverSizePreviewRequested, this, [previewState, applyAppearancePreview](int size) {
        previewState->albumCoverSize = size;
        applyAppearancePreview();
    });

    refreshBackground(&dialog);

    QScreen* screen = QGuiApplication::screenAt(frameGeometry().center());

    if (!screen)
    {
        screen = QGuiApplication::primaryScreen();
    }

    if (screen)
    {
        const QRect available = screen->availableGeometry();
        dialog.resize(available.width() / 2.2, available.height() / 2.2);
        dialog.move(available.center() - dialog.rect().center());
    }

    const int dialogResult = dialog.exec();
    settings->skinName = savedAppearance.skinName;
    settings->backgroundImagePath = savedAppearance.backgroundPath;
    settings->fillBackground = savedAppearance.fillBackground;
    settings->coverSize = savedAppearance.coverSize;
    settings->albumCoverSize = savedAppearance.albumCoverSize;

    if (dialogResult == QDialog::Accepted)
    {
        applySettings(dialog.selectedSettings());
    }
    else
    {
        applySkinAndBackground();
    }

    applySkinAndBackground();
}

void MainWindow::applySettings(const AppSettings& value)
{
    const QString oldBackgroundPath = settings->backgroundImagePath;
    const bool oldBackgroundFill = settings->fillBackground;
    const bool invalidBackground = !BackgroundImage::isValid(value.backgroundImagePath);
    const bool foldersChanged = settings->folders != value.folders;
    const bool trackDisplayChanged = settings->showTrackNumbers != value.showTrackNumbers
        || settings->showTrackArtists != value.showTrackArtists
        || settings->showTrackHeader != value.showTrackHeader
        || settings->showAlbumCovers != value.showAlbumCovers
        || settings->albumCoverSize != value.albumCoverSize
        || settings->albumSortMode != value.albumSortMode;
    const bool metadataPolicyChanged = settings->includeIncompleteMetadata != value.includeIncompleteMetadata;
    const bool watcherChanged = settings->watchMountedVolumes != value.watchMountedVolumes
        || settings->drivePollIntervalMs != value.drivePollIntervalMs
        || settings->rescanDebounceMs != value.rescanDebounceMs;
    const bool outputChanged = settings->outputDeviceName != value.outputDeviceName
        || settings->outputSampleRate != value.outputSampleRate
        || settings->outputChannels != value.outputChannels;
    const bool downloadLocationChanged = settings->downloadLocation != value.downloadLocation;
    const bool checkUpdatesChanged = settings->checkForUpdates != value.checkForUpdates;
    const bool lyricsModeChanged = settings->lyricsUseMl != value.lyricsUseMl;
    const Track restoreTrack = player.currentTrack();
    const qint64 restorePosition = player.positionMs();
    const PlaybackEngine::State restoreState = player.state();
    const bool restoreActive = outputChanged && !restoreTrack.path.isEmpty() && (restoreState == PlaybackEngine::State::Playing || restoreState == PlaybackEngine::State::Paused);

    if (downloadLocationChanged)
    {
        migrateAbsoluteDownloads(*settings, value);
    }

    *settings = value;

    if (invalidBackground)
    {
        settings->backgroundImagePath = BackgroundImage::isValid(oldBackgroundPath) ? oldBackgroundPath : QString();
        settings->fillBackground = oldBackgroundFill;
    }

    settings->save();
    player.setDspSettings(settings->dsp);
    player.setVolume(settings->volume);
    player.setQueuePlaybackEnabled(settings->autoplay);
    player.setOutputConfig(settings->outputDeviceName, settings->outputSampleRate, settings->outputChannels);
    player.setPositionRefreshMs(settings->progressBarRefreshMs);

    if (discordPresence)
    {
        discordPresence->setEnabled(settings->discordRichPresence);
        const Track discordTrack = player.currentTrack();

        if (settings->discordRichPresence && !discordTrack.path.isEmpty())
        {
            discordPresence->setPlayback(discordTrack, player.state() == PlaybackEngine::State::Playing, displayDurationMs(discordTrack), player.positionMs());
        }
        else
        {
            discordPresence->clear();
        }
    }
    if (checkUpdatesChanged && settings->checkForUpdates)
    {
        QTimer::singleShot(0, this, &MainWindow::checkForUpdates);
    }

    if (lyricsModeChanged && lyricsPanelActive())
    {
        startLyricsSyncForCurrentTrack();
    }

    if (restoreActive)
    {
        currentTrackId = restoreTrack.id;
        player.playNow(restoreTrack);
        player.seek(restorePosition);

        if (restoreState == PlaybackEngine::State::Paused)
        {
            player.pause();
        }
    }

    autoplay->setChecked(settings->autoplay);
    dsp->setSettings(settings->dsp);
    volume->setValue(static_cast<int>(settings->volume * 100.0));

    if (visualizer)
    {
        auto* view = static_cast<VisualizerWidget*>(visualizer);
        view->setRefreshMs(settings->visualizerRefreshMs);
        view->setSlope(settings->visualizerSlopeDbPerOctave);
        view->setFactor(settings->visualizerFactor);
        view->setWeighting(settings->visualizerWeighting);
        visualizer->setVisible(settings->showVisualizer);
    }

    if (watcherChanged)
    {
        initDriveWatcher();
    }

    if (albums)
    {
        albums->setIconSize(QSize(qBound(16, settings->albumCoverSize, 96), qBound(16, settings->albumCoverSize, 96)));
    }

    refreshTrackHeader();

    if (foldersChanged || metadataPolicyChanged)
    {
        scanLibrary();
    }
    else if (trackDisplayChanged || downloadLocationChanged)
    {
        if (albumSort)
        {
            albumSort->setCurrentText(settings->albumSortMode);
        }

        populateAlbums();
        populateTracks(selectedAlbumIndex);
    }

    refreshCurrentTrackPresentation();
    applySkinAndBackground();

    if (invalidBackground)
    {
        showSlidingOverlay(this, QStringLiteral("invalid background ignored"));
    }

    updateResponsiveLayout();
}

void MainWindow::updatePlaybackState(PlaybackEngine::State state)
{
    if (visualizer)
    {
        const Track visualTrack = player.currentTrack();
        visualizer->setVisible(settings && settings->showVisualizer && !visualTrack.path.isEmpty() && state == PlaybackEngine::State::Playing);
        refreshNowPlayingBalance();
    }

    if (state == PlaybackEngine::State::Stopped)
    {
        currentTrackId = -1;
        currentCover = QPixmap();
        refreshInfoTab(Track{});
        startLyricsSync(Track{});
        refreshCurrentTrackPresentation();
    }

    if (discordPresence)
    {
        const Track discordTrack = player.currentTrack();

        if (state != PlaybackEngine::State::Playing || discordTrack.path.isEmpty())
        {
            discordPresence->clear();
        }
        else
        {
            discordPresence->setPlayback(discordTrack, state == PlaybackEngine::State::Playing, displayDurationMs(discordTrack), player.positionMs());
        }
    }

    refreshPlayPauseButton();
}

void MainWindow::refreshPlayPauseButton()
{
    if (!playPause)
    {
        return;
    }

    const int selected = selectedTrackId();
    const PlaybackEngine::State currentState = player.state();

    if (selected >= 0 && selected != currentTrackId)
    {
        if (settings && settings->preferPauseOverPlay && currentTrackId >= 0 && (currentState == PlaybackEngine::State::Playing || currentState == PlaybackEngine::State::Paused))
        {
            playPause->setText(currentState == PlaybackEngine::State::Playing ? QStringLiteral("pause") : QStringLiteral("play"));
        }
        else
        {
            playPause->setText(QStringLiteral("play"));
        }
        return;
    }

    if (selectedAlbumIndex >= 0 && selectedAlbumIndex < library.albums().size() && !library.albums()[selectedAlbumIndex].trackIds.contains(currentTrackId))
    {
        if (settings && settings->preferPauseOverPlay && currentTrackId >= 0 && (currentState == PlaybackEngine::State::Playing || currentState == PlaybackEngine::State::Paused))
        {
            playPause->setText(currentState == PlaybackEngine::State::Playing ? QStringLiteral("pause") : QStringLiteral("play"));
        }
        else
        {
            playPause->setText(QStringLiteral("play"));
        }
        return;
    }

    playPause->setText(currentState == PlaybackEngine::State::Playing ? QStringLiteral("pause") : QStringLiteral("play"));
}

void MainWindow::updateNowPlaying(const Track& track)
{
    currentTrackId = track.id;

    if (!activePlaylistTrackIds.isEmpty())
    {
        int index = -1;
        const auto matchesTrack = [&track](const Track& candidate) {
            return (candidate.id >= 0 && candidate.id == track.id) || (!candidate.path.isEmpty() && candidate.path == track.path);
        };

        if (!activePlaylistTracks.isEmpty())
        {
            const QVector<int> candidates = { activePlaylistCurrentIndex, activePlaylistCurrentIndex + 1, activePlaylistCurrentIndex - 1 };

            for (int candidate : candidates)
            {
                if (candidate >= 0 && candidate < activePlaylistTracks.size() && matchesTrack(activePlaylistTracks[candidate]))
                {
                    index = candidate;
                    break;
                }
            }

            if (index < 0)
            {
                for (int i = 0; i < activePlaylistTracks.size(); ++i)
                {
                    if (matchesTrack(activePlaylistTracks[i]))
                    {
                        index = i;
                        break;
                    }
                }
            }
        }

        if (index < 0)
        {
            int idIndex = activePlaylistCurrentIndex;

            if (idIndex < 0 || idIndex >= activePlaylistTrackIds.size() || activePlaylistTrackIds[idIndex] != track.id)
            {
                idIndex = activePlaylistTrackIds.indexOf(track.id);
            }

            index = idIndex;
        }

        if (index >= 0)
        {
            activePlaylistCurrentIndex = index;
        }
        else
        {
            clearActivePlaylistPlayback();
        }
    }

    scrobbledCurrentTrack = false;
    currentCover = settings && settings->trackFormat.contains(QStringLiteral("cover")) ? coverPixmapForTrack(track) : QPixmap();
    syncCurrentTrackSelection(track.id);

    if (history && track.id >= 0)
    {
        auto* item = new QTreeWidgetItem(history);
        const int historyCount = history->topLevelItemCount();
        const int historyWidth = qMax(1, QString::number(qMax(1, historyCount)).size());
        item->setText(0, QStringLiteral("%1").arg(historyCount, historyWidth, 10, QChar('0')));
        item->setText(1, QStringLiteral("%1 - %2").arg(track.title, track.displayArtist()));
        item->setText(2, formatDuration(displayDurationMs(track)));
        item->setTextAlignment(0, Qt::AlignLeft | Qt::AlignVCenter);
        item->setTextAlignment(1, Qt::AlignLeft | Qt::AlignVCenter);
        item->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
        item->setTextAlignment(3, Qt::AlignLeft | Qt::AlignVCenter);
        item->setData(0, Qt::UserRole, track.id);
        const int previousWidth = history->property("numberWidth").toInt();

        if (previousWidth != historyWidth)
        {
            history->setProperty("numberWidth", historyWidth);

            for (int row = 0; row < historyCount; ++row)
            {
                if (QTreeWidgetItem* numbered = history->topLevelItem(row))
                {
                    numbered->setText(0, QStringLiteral("%1").arg(row + 1, historyWidth, 10, QChar('0')));
                }
            }
        }

        refreshAuxiliaryPanelLayout();
        history->scrollToBottom();
    }

    refreshInfoTab(track);
    startLyricsSync(track);

    if (discordPresence)
    {
        discordPresence->setPlayback(track, player.state() == PlaybackEngine::State::Playing, displayDurationMs(track), player.positionMs());
    }

    refreshCurrentTrackPresentation();
    refreshPlayPauseButton();
}

void MainWindow::refreshCurrentTrackPresentation()
{
    const Track track = player.currentTrack();
    const bool showCover = settings->trackFormat.contains(QStringLiteral("cover"));
    const bool showText = settings->trackFormat.contains(QStringLiteral("artist"))
        || settings->trackFormat.contains(QStringLiteral("album"))
        || settings->trackFormat.contains(QStringLiteral("track"));

    if (!showCover && !showText)
    {
        cover->clear();
        cover->hide();
        nowPlaying->clear();
        if (visualizer)
        {
            visualizer->hide();
        }
        refreshNowPlayingBalance();
        nowPlayingContainer->hide();
        return;
    }

    nowPlayingContainer->show();
    nowPlayingContainer->setMinimumHeight(qMax(settings->coverSize, nowPlaying->fontMetrics().height() * 2 + 18));

    if (visualizer)
    {
        visualizer->setVisible(settings->showVisualizer && !track.path.isEmpty() && player.state() == PlaybackEngine::State::Playing);
    }

    refreshNowPlayingBalance();

    if (track.path.isEmpty() || (player.state() == PlaybackEngine::State::Stopped && player.durationMs() <= 0))
    {
        cover->clear();
        cover->hide();
        cover->setFixedSize(settings->coverSize, settings->coverSize);

        if (visualizer)
        {
            visualizer->hide();
        }

        nowPlaying->setVisible(showText);
        nowPlaying->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
        nowPlaying->setText(showText ? QStringLiteral("nothing playing") : QString());
        refreshNowPlayingBalance();
        nowPlaying->updateGeometry();
        nowPlaying->update();
        return;
    }

    if (showCover && currentCover.isNull())
    {
        currentCover = coverPixmapForTrack(track);
    }

    if (!showCover || currentCover.isNull())
    {
        cover->clear();
        cover->hide();
        cover->setFixedSize(settings->coverSize, settings->coverSize);
    }
    else
    {
        const int targetHeight = qMin(settings->coverSize, currentCover.height());
        QPixmap scaled = currentCover.scaledToHeight(qMax(1, targetHeight), Qt::SmoothTransformation);
        cover->setPixmap(scaled);
        cover->setFixedWidth(scaled.width());
        cover->setFixedHeight(scaled.height());
        cover->show();
    }

    if (visualizer)
    {
        visualizer->setVisible(settings->showVisualizer && !track.path.isEmpty() && player.state() == PlaybackEngine::State::Playing);
    }

    nowPlaying->setVisible(showText);
    nowPlaying->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    nowPlaying->setMinimumWidth(0);
    nowPlaying->setText(showText ? nowPlayingText(track) : QString());
    refreshNowPlayingBalance();
    nowPlaying->updateGeometry();
    nowPlaying->update();
}


void MainWindow::refreshDiscordPresence(qint64 positionMs, bool forceTimestamp)
{
    if (!discordPresence || !settings || !settings->discordRichPresence)
    {
        return;
    }

    const Track track = player.currentTrack();

    if (track.path.isEmpty() || player.state() != PlaybackEngine::State::Playing)
    {
        discordPresence->clear();
        return;
    }

    discordPresence->setPlayback(track, true, displayDurationMs(track), positionMs >= 0 ? positionMs : player.positionMs(), forceTimestamp);
}

void MainWindow::updatePosition(qint64 cursorMs, qint64 lengthMs)
{
    if (!seeking)
    {
        position->setRange(0, static_cast<int>(std::max<qint64>(1, lengthMs)));
        position->setValue(static_cast<int>(std::clamp<qint64>(cursorMs, 0, std::max<qint64>(1, lengthMs))));
    }

    const QString time = QStringLiteral("%1 / %2").arg(formatDuration(cursorMs), formatDuration(lengthMs));
    timeText->setText(time);
    timeText->setMinimumWidth(timeText->fontMetrics().horizontalAdvance(time) + 14);
    updateLyricsPosition(cursorMs);

    if (currentTrackId >= 0 && lengthMs > 0)
    {
        const Track* current = library.trackById(currentTrackId);

        if (current && current->remoteSite)
        {
            saveRemoteTrackDuration(current->path, lengthMs);
        }

        const QString formatted = formatDuration(lengthMs);

        for (int row = 0; row < tracks->topLevelItemCount(); ++row)
        {
            QTreeWidgetItem* item = tracks->topLevelItem(row);

            if (item && item->data(0, Qt::UserRole).toInt() == currentTrackId && item->text(2) == QStringLiteral("--:--"))
            {
                item->setText(2, formatted);
            }
        }
    }

    if (!scrobbledCurrentTrack && lengthMs > 0 && cursorMs >= qint64(lengthMs * 0.9))
    {
        const Track track = player.currentTrack();

        if (!track.path.isEmpty())
        {
            lastfmScrobble(track);
            scrobbledCurrentTrack = true;
        }
    }
}

void MainWindow::showCoverWindow()
{
    if (currentCover.isNull() || !settings->showCoverWindow)
    {
        return;
    }

    const Track track = player.currentTrack();

    if (!track.remoteSite && !track.path.isEmpty())
    {
        const QPixmap external = ArtworkReader::readFolder(track.path, 0);

        if (!external.isNull())
        {
            currentCover = external;
        }
    }

    if (track.remoteSite && !track.coverPath.isEmpty() && track.coverPath.startsWith(QStringLiteral("http"), Qt::CaseInsensitive))
    {
        const QString fullPath = fullCoverPathForUrl(track.coverPath);

        if (!QFileInfo::exists(fullPath))
        {
            requestFullCoverThenShow(track.coverPath);
            return;
        }

        QPixmap full(fullPath);

        if (!full.isNull())
        {
            currentCover = full;
        }
    }

    auto* dialog = new CoverPopupDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QStringLiteral("cover"));
    dialog->setWindowFlag(Qt::WindowMaximizeButtonHint, true);
    auto* layout = new QVBoxLayout(dialog);
    auto* label = new CoverPopupLabel(dialog);
    label->setObjectName(QStringLiteral("cover"));
    label->setSourcePixmap(currentCover);
    label->setProperty("popupCover", true);
    label->installEventFilter(this);
    label->setCursor(Qt::PointingHandCursor);
    label->setToolTip(QStringLiteral("click to copy cover"));
    layout->addWidget(label);
    const Skin activeSkin = SkinManager::load(settings->skinName);
    const bool animatedBackground = animatedBackgroundPath(settings->backgroundImagePath);
    const bool coverBlur = !animatedBackground && activeSkin.backgroundBlurRadius > 0;
    const int coverBlurRadius = coverBlur ? qMax(8, activeSkin.backgroundBlurRadius) : 0;
    setProperty("backgroundBlur", coverBlur);
    setProperty("backgroundBlurRadius", coverBlurRadius);
    refreshBackground(this);
    QObject::connect(dialog, &QObject::destroyed, this, [this] { applySkinAndBackground(); });
    dialog->setProperty("backgroundBlur", coverBlur);
    dialog->setProperty("backgroundBlurRadius", coverBlurRadius);
    dialog->resize(760, 760);
    refreshBackground(dialog);

    if (QScreen* screen = QGuiApplication::screenAt(frameGeometry().center()))
    {
        dialog->move(screen->availableGeometry().center() - dialog->rect().center());
    }

    dialog->show();
}

void MainWindow::applySkinAndBackground()
{
    const bool active = BackgroundImage::isActive(settings->backgroundImagePath);
    const Skin skin = SkinManager::load(settings->skinName);
    SkinManager::apply(skin, active);

    updateNowPlayingChipForSkin(skin);

    const bool animated = active && animatedBackgroundPath(settings->backgroundImagePath);
    const bool blur = active && !animated && skin.backgroundBlurRadius > 0;

    for (QWidget* widget : qApp->topLevelWidgets())
    {
        widget->setProperty("backgroundBlur", blur);
        widget->setProperty("backgroundBlurRadius", blur ? skin.backgroundBlurRadius : 0);
        widget->setProperty("gpuAnimatedBackground", settings->gpuAnimatedBackground);
        refreshBackground(widget);
    }

    if (albums)
    {
        albums->setProperty("visibleAlbumIconSignature", QString());
        refreshVisibleAlbumIcons();
    }

    refreshAuxiliaryPanelLayout();
}

void MainWindow::refreshBackground(QWidget* target) const
{
    if (!target)
    {
        return;
    }

    const QString path = settings->backgroundImagePath;
    const bool active = BackgroundImage::isActive(path);
    target->setProperty("gpuAnimatedBackground", settings->gpuAnimatedBackground);
    updateBackgroundFilter(target, active ? path : QString(), settings->fillBackground);
}


void MainWindow::applyTargetDialogLook(QWidget* dialog) const
{
    if (!dialog || !settings)
    {
        return;
    }

    const Skin skin = SkinManager::load(settings->skinName);
    const bool backgroundActive = BackgroundImage::isActive(settings->backgroundImagePath);
    QColor panel(skin.panel);
    QColor panelAlt(skin.panelAlt);
    panel.setAlpha(backgroundActive ? skin.backgroundPanelOpacity : skin.panelOpacity);
    panelAlt.setAlpha(backgroundActive ? skin.backgroundControlOpacity : skin.controlOpacity);
    const QString css = QStringLiteral(R"css(
QDialog#editTagsDialog, QDialog#ripCdDialog, QDialog#lookupCdDialog, QDialog#dedupeDialog, QProgressDialog#ripCdProgressDialog { background: %2; color: %1; border: 0px; }
QDialog#editTagsDialog QWidget, QDialog#ripCdDialog QWidget, QDialog#lookupCdDialog QWidget, QDialog#dedupeDialog QWidget, QProgressDialog#ripCdProgressDialog QWidget { color: %1; }
QDialog#ripCdDialog QWidget#ripCdBody, QDialog#ripCdDialog QWidget#ripCdSection, QDialog#ripCdDialog QScrollArea#ripCdScroll, QDialog#ripCdDialog QScrollArea#ripCdScroll > QWidget > QWidget { background: transparent; border: 0px; }
QDialog#editTagsDialog QPlainTextEdit, QDialog#lookupCdDialog QPlainTextEdit, QDialog#dedupeDialog QPlainTextEdit, QDialog#ripCdDialog QPlainTextEdit { background-color: %3; color: %1; border: 1px solid %4; }
)css")
        .arg(skin.text, panel.name(QColor::HexArgb), panelAlt.name(QColor::HexArgb), skin.border);
    dialog->setStyleSheet(qApp->styleSheet() + css);
    dialog->setPalette(qApp->palette());
    dialog->setAutoFillBackground(false);
    dialog->setAttribute(Qt::WA_StyledBackground, false);
    dialog->setAttribute(Qt::WA_NoSystemBackground, false);
    dialog->setAttribute(Qt::WA_OpaquePaintEvent, false);

    const QObjectList children = dialog->children();

    for (QObject* child : children)
    {
        if (child && child->objectName() == QStringLiteral("__r_target_dialog_background_filter"))
        {
            dialog->removeEventFilter(child);
            child->deleteLater();
        }
    }

    for (QAbstractItemView* view : dialog->findChildren<QAbstractItemView*>())
    {
        view->setAutoFillBackground(false);
        view->viewport()->setAutoFillBackground(false);
        QPalette palette = view->palette();
        palette.setColor(QPalette::Base, QColor(Qt::transparent));
        palette.setColor(QPalette::Window, QColor(Qt::transparent));
        palette.setColor(QPalette::Text, QColor(skin.text));
        palette.setColor(QPalette::WindowText, QColor(skin.text));
        palette.setColor(QPalette::Highlight, QColor(skin.accent));
        palette.setColor(QPalette::HighlightedText, QColor(skin.accentText));
        view->setPalette(palette);
        view->viewport()->setPalette(palette);
        view->viewport()->setStyleSheet(QStringLiteral("background: transparent; color: %1;").arg(skin.text));
    }

    if (!backgroundActive)
    {
        repolishTree(dialog);
        return;
    }

    dialog->setAttribute(Qt::WA_NoSystemBackground, true);
    auto* filter = new TargetDialogBackgroundFilter(dialog, *settings);
    filter->setObjectName(QStringLiteral("__r_target_dialog_background_filter"));
    dialog->installEventFilter(filter);
    repolishTree(dialog);
    dialog->update();
}

void MainWindow::populateMiscSuggestions()
{
    if (!miscSuggestions)
    {
        return;
    }

    miscSuggestions->clear();
    QVector<int> ids;

    for (const Track& track : library.tracks())
    {
        if (!track.remoteSite)
        {
            ids << track.id;
        }
    }

    for (int i = ids.size() - 1; i > 0; --i)
    {
        ids.swapItemsAt(i, QRandomGenerator::global()->bounded(i + 1));
    }

    const int requested = miscRerollCount ? miscRerollCount->value() : 12;
    const int count = qMin(requested, ids.size());

    for (int i = 0; i < count; ++i)
    {
        const Track* track = library.trackById(ids[i]);

        if (!track)
        {
            continue;
        }

        auto* item = new QTreeWidgetItem(miscSuggestions);
        item->setText(0, QStringLiteral("%1 - %2").arg(track->displayArtist(), track->title));
        item->setText(1, formatDuration(track->durationMs));
        item->setData(0, Qt::UserRole, track->id);
    }
}

void MainWindow::refreshInfoTab(const Track& track)
{
    if (!infoLabel)
    {
        return;
    }

    if (track.path.isEmpty())
    {
        infoLabel->setText(QStringLiteral("nothing playing"));
        return;
    }

    QStringList lines;
    lines << QStringLiteral("artist: %1").arg(track.displayArtist());
    lines << QStringLiteral("album artist: %1").arg(track.albumArtist);
    lines << QStringLiteral("album: %1").arg(track.album);
    lines << QStringLiteral("track: %1").arg(track.title);
    lines << QStringLiteral("track number: %1").arg(track.trackNo);
    lines << QStringLiteral("disc number: %1").arg(track.discNo);
    lines << QStringLiteral("length: %1").arg(formatDuration(track.durationMs));
    lines << QStringLiteral("metadata complete: %1").arg(track.metadataComplete ? QStringLiteral("yes") : QStringLiteral("no"));
    lines << QStringLiteral("path: %1").arg(QDir::toNativeSeparators(track.path));

    for (const QString& line : track.metadata)
    {
        if (!line.trimmed().isEmpty() && !lines.contains(line))
        {
            lines << line;
        }
    }

    infoLabel->setText(lines.join(QStringLiteral("\n")));
}

bool MainWindow::lyricsPanelActive() const
{
    return lyricsLabel
        && lyricsScroll
        && lyricsPanelWidget
        && toolsTabs
        && toolsTabs->currentWidget() == infoPageWidget
        && lyricsPanelWidget->isVisible()
        && lyricsScroll->isVisible()
        && isVisible();
}

void MainWindow::startLyricsSyncForCurrentTrack()
{
    const Track track = player.currentTrack();
    startLyricsSync(track);
}

void MainWindow::startLyricsSync(const Track& track)
{
    cancelLyricsSync();
    lyricsTrackId = track.id;
    activeLyricIndex = -1;
    currentLyrics = LyricsSyncResult{};

    if (!lyricsLabel)
    {
        return;
    }

    if (!lyricsPanelActive())
    {
        if (track.path.isEmpty())
        {
            lyricsLabel->setText(QStringLiteral("nothing playing"));
        }
        else if (track.unsyncedLyrics.trimmed().isEmpty())
        {
            lyricsLabel->setText(QStringLiteral("no tag.unsyncedlyrics content"));
        }
        else
        {
            lyricsLabel->setText(QStringLiteral("open info to sync lyrics"));
        }

        return;
    }

    if (track.path.isEmpty())
    {
        lyricsLabel->setText(QStringLiteral("nothing playing"));
        return;
    }

    if (track.unsyncedLyrics.trimmed().isEmpty())
    {
        lyricsLabel->setText(QStringLiteral("no tag.unsyncedlyrics content"));
        return;
    }

    const qint64 durationForEstimate = displayDurationMs(track);
    lyricsStatusEstimateMs = settings && settings->lyricsUseMl
        ? qBound<qint64>(qint64(45000), qint64(durationForEstimate * 1.15) + qint64(55000), qint64(540000))
        : qBound<qint64>(qint64(3500), qint64(durationForEstimate * 0.10) + qint64(2500), qint64(70000));
    setLyricsSyncStatusVisible(true);
    const int trackId = track.id;
    const QString lyrics = track.unsyncedLyrics;
    const Track playable = playableTrack(track);
    const QString audioPath = QFileInfo::exists(playable.path) ? playable.path : QString();
    const qint64 duration = displayDurationMs(track);
    auto* watcher = new QFutureWatcher<LyricsSyncResult>(this);
    auto cancel = std::make_shared<std::atomic_bool>(false);
    auto progress = std::make_shared<std::atomic_int>(0);
    lyricsSyncCancel = cancel;
    lyricsSyncProgress = progress;
    QObject::connect(watcher, &QFutureWatcher<LyricsSyncResult>::finished, this, [this, watcher, trackId, cancel, progress] {
        const LyricsSyncResult result = watcher->result();
        watcher->deleteLater();
        progress->store(100, std::memory_order_relaxed);
        setLyricsSyncStatusVisible(false);

        if (lyricsSyncCancel == cancel)
        {
            lyricsSyncCancel.reset();
            lyricsSyncProgress.reset();
        }

        if (cancel->load() || trackId != currentTrackId || trackId != lyricsTrackId || !lyricsPanelActive())
        {
            return;
        }

        currentLyrics = result;
        activeLyricIndex = -1;
        refreshLyricsTab(player.positionMs());
    });
    const bool useMl = settings ? settings->lyricsUseMl : true;
    watcher->setFuture(QtConcurrent::run([lyrics, audioPath, duration, useMl, cancel, progress] {
        return LyricsSync::sync(lyrics, audioPath, duration, useMl, cancel, progress);
    }));
}

void MainWindow::refreshLyricsTab(qint64 cursorMs)
{
    if (!lyricsPanelActive())
    {
        return;
    }

    if (!lyricsLabel)
    {
        return;
    }

    if (currentTrackId < 0)
    {
        lyricsLabel->setText(QStringLiteral("nothing playing"));
        return;
    }

    if (!currentLyrics.hasLyrics)
    {
        const Track* track = library.trackById(currentTrackId);

        if (track && !track->unsyncedLyrics.trimmed().isEmpty() && lyricsStatusTimer.isActive())
        {
            updateLyricsSyncStatusText();
        }
        else
        {
            lyricsLabel->setText(track && !track->unsyncedLyrics.trimmed().isEmpty() ? QStringLiteral("syncing lyrics . 0%") : QStringLiteral("no tag.unsyncedlyrics content"));
        }

        return;
    }

    if (currentLyrics.lines.isEmpty())
    {
        lyricsLabel->setText(currentLyrics.status.toHtmlEscaped());
        return;
    }

    int active = -1;

    if (cursorMs >= 0)
    {
        for (int i = 0; i < currentLyrics.lines.size(); ++i)
        {
            const SyncedLyricLine& line = currentLyrics.lines[i];

            if (cursorMs >= line.startMs && cursorMs < line.endMs)
            {
                active = i;
                break;
            }

            if (cursorMs >= line.startMs)
            {
                active = i;
            }
        }
    }

    QString html;
    html += QStringLiteral("<div align=\"center\" style=\"margin-bottom:4px\"><span style=\"opacity:.72\">%1</span></div>").arg(currentLyrics.status.toHtmlEscaped());

    for (int i = 0; i < currentLyrics.lines.size(); ++i)
    {
        const SyncedLyricLine& line = currentLyrics.lines[i];
        const QString text = line.text.toHtmlEscaped();

        if (i == active)
        {
            html += QStringLiteral("<div align=\"center\"><span style=\"font-weight:700; font-size:115%\">%1</span></div>").arg(text);
        }
        else
        {
            html += QStringLiteral("<div align=\"center\"><span style=\"opacity:.64\">%1</span></div>").arg(text);
        }
    }

    lyricsLabel->setText(html);
    activeLyricIndex = active;

    if (active >= 0 && lyricsScroll)
    {
        QTimer::singleShot(0, this, [this, active, html] {
            if (!lyricsScroll || !lyricsLabel)
            {
                return;
            }

            QTextDocument document;
            document.setDefaultFont(lyricsLabel->font());
            document.setDocumentMargin(lyricsLabel->margin());
            document.setHtml(html);
            document.setTextWidth(qMax(1, lyricsLabel->contentsRect().width()));
            QTextBlock block = document.begin();

            for (int index = 0; index <= active && block.isValid(); ++index)
            {
                block = block.next();
            }

            if (!block.isValid())
            {
                return;
            }

            const QRectF bounds = document.documentLayout()->blockBoundingRect(block);
            QRectF visualBounds;

            if (const QTextLayout* layout = block.layout())
            {
                for (int lineIndex = 0; lineIndex < layout->lineCount(); ++lineIndex)
                {
                    const QRectF lineBounds = layout->lineAt(lineIndex).naturalTextRect().translated(bounds.topLeft());
                    visualBounds = visualBounds.isValid() ? visualBounds.united(lineBounds) : lineBounds;
                }
            }

            const QRectF centeredBounds = visualBounds.isValid() ? visualBounds : bounds;
            const int center = lyricsLabel->contentsRect().top() + qRound(centeredBounds.center().y());
            QScrollBar* bar = lyricsScroll->verticalScrollBar();
            const int target = center - lyricsScroll->viewport()->height() / 2;
            bar->setValue(qBound(bar->minimum(), target, bar->maximum()));
        });
    }
}

void MainWindow::updateLyricsPosition(qint64 cursorMs)
{
    if (!lyricsPanelActive() || currentLyrics.lines.isEmpty())
    {
        return;
    }

    int active = -1;

    for (int i = 0; i < currentLyrics.lines.size(); ++i)
    {
        const SyncedLyricLine& line = currentLyrics.lines[i];

        if (cursorMs >= line.startMs && cursorMs < line.endMs)
        {
            active = i;
            break;
        }

        if (cursorMs >= line.startMs)
        {
            active = i;
        }
    }

    if (active != activeLyricIndex)
    {
        refreshLyricsTab(cursorMs);
    }
}

void MainWindow::updateLyricsSyncStatusText()
{
    if (!lyricsLabel)
    {
        return;
    }

    if (!lyricsPanelActive())
    {
        lyricsStatusTimer.stop();
        return;
    }

    const QString dots = QString(qMax(1, lyricsStatusDots), QLatin1Char('.'));
    const int shownPercent = qBound(0, lyricsStatusPercent, 95);
    lyricsLabel->setText(QStringLiteral("syncing lyrics %1 %2%").arg(dots).arg(shownPercent));
}

void MainWindow::setLyricsSyncStatusVisible(bool running)
{
    if (running)
    {
        lyricsStatusDots = 1;
        lyricsStatusPercent = 0;
        lyricsStatusElapsed.restart();
        updateLyricsSyncStatusText();

        if (!lyricsStatusTimer.isActive())
        {
            lyricsStatusTimer.start();
        }
    }
    else
    {
        lyricsStatusTimer.stop();
        lyricsStatusDots = 0;
        lyricsStatusPercent = 0;
        lyricsStatusEstimateMs = 60000;
    }
}

void MainWindow::updateLyricsBuildPromptText()
{
    if (!settings || !updateOverlayLabel)
    {
        return;
    }

    qint64 totalDuration = 0;

    for (int id : pendingLyricsBuildTrackIds)
    {
        const Track* track = library.trackById(id);

        if (track)
        {
            totalDuration += qMax<qint64>(displayDurationMs(*track), 180000);
        }
    }

    const int count = pendingLyricsBuildTrackIds.size();
    const qint64 estimateMs = settings->lyricsUseMl
        ? qBound<qint64>(count * qint64(90000), qint64(totalDuration * 1.25) + count * qint64(45000), count * qint64(720000))
        : qBound<qint64>(count * qint64(8000), qint64(totalDuration * 0.12) + count * qint64(3000), count * qint64(70000));
    lyricsBuildEstimateMs = estimateMs;
    const QString mode = settings->lyricsUseMl ? QStringLiteral("ml hybrid") : QStringLiteral("heuristic");
    updateOverlayLabel->setText(QStringLiteral("build lyrics for %1 uncached track%2?\nestimated time: %3\nmode: %4").arg(count).arg(count == 1 ? QString() : QStringLiteral("s")).arg(formatDuration(estimateMs)).arg(mode));

    if (updateAskAgainButton)
    {
        updateAskAgainButton->setText(QStringLiteral("ask again next time"));
        updateAskAgainButton->setToolTip(QString());
    }

    if (updateModeButton)
    {
        updateModeButton->setText(settings->lyricsUseMl ? QStringLiteral("use heuristic") : QStringLiteral("use ml hybrid"));
        updateModeButton->setToolTip(QStringLiteral("switch lyric cache build mode"));
    }
}

void MainWindow::updateLyricsBuildStatusText()
{
    if (!updateOverlayLabel || !updateOverlay || !updateOverlay->property("lyricsBuildRunning").toBool())
    {
        return;
    }

    QString etaText;
    if (lyricsBuildElapsed.isValid() && lyricsBuildProgressValue > 0 && lyricsBuildProgressMax > 0)
    {
        const qint64 elapsed = qMax<qint64>(1, lyricsBuildElapsed.elapsed());
        const qint64 projected = elapsed * lyricsBuildProgressMax / qMax(1, lyricsBuildProgressValue);
        etaText = QStringLiteral("\neta: %1").arg(formatDuration(qMax<qint64>(0, projected - elapsed)));
    }
    else if (lyricsBuildEstimateMs > 0)
    {
        etaText = QStringLiteral("\neta: %1").arg(formatDuration(lyricsBuildEstimateMs));
    }

    updateOverlayLabel->setText(QStringLiteral("building lyric cache %1%2").arg(QString(qMax(1, lyricsBuildStatusDots), QLatin1Char('.')), etaText));
}

void MainWindow::setLyricsBuildStatusVisible(bool running)
{
    if (running)
    {
        lyricsBuildStatusDots = 1;
        lyricsBuildElapsed.restart();
        updateLyricsBuildStatusText();

        if (!lyricsBuildStatusTimer.isActive())
        {
            lyricsBuildStatusTimer.start();
        }
    }
    else
    {
        lyricsBuildStatusTimer.stop();
        lyricsBuildStatusDots = 0;
        lyricsBuildEstimateMs = 0;
        lyricsBuildProgressValue = 0;
        lyricsBuildProgressMax = 0;
    }
}

void MainWindow::togglePendingLyricsBuildMode()
{
    if (!settings)
    {
        return;
    }

    settings->lyricsUseMl = !settings->lyricsUseMl;
    settings->save();
    promptBuildLyricsForUncachedTracks();
}

void MainWindow::cancelLyricsSync()
{
    setLyricsSyncStatusVisible(false);

    if (lyricsSyncCancel)
    {
        lyricsSyncCancel->store(true);
        lyricsSyncCancel.reset();
    }

    lyricsSyncProgress.reset();
}

void MainWindow::promptBuildLyricsForUncachedTracks()
{
    if (!settings || !updateOverlay || !updateOverlayLabel)
    {
        return;
    }

    QVector<int> ids;

    for (const Track& track : library.tracks())
    {
        if (track.remoteSite || track.unsyncedLyrics.trimmed().isEmpty() || declinedLyricsBuildTrackKeys.contains(track.path))
        {
            continue;
        }

        const Track playable = playableTrack(track);
        const QString audioPath = QFileInfo::exists(playable.path) ? playable.path : QString();

        if (audioPath.isEmpty())
        {
            continue;
        }

        const qint64 duration = displayDurationMs(track);

        if (LyricsSync::hasEmbeddedTiming(track.unsyncedLyrics, duration) || LyricsSync::hasCachedSync(track.unsyncedLyrics, audioPath, duration, settings->lyricsUseMl))
        {
            continue;
        }

        ids << track.id;
    }

    if (ids.isEmpty())
    {
        pendingLyricsBuildTrackIds.clear();

        if (updateOverlay->property("lyricsBuildPrompt").toBool())
        {
            hideUpdateOverlay();
        }

        return;
    }

    pendingLyricsBuildTrackIds = ids;
    updateOverlay->setProperty("lyricsBuildPrompt", true);
    updateOverlay->setProperty("lyricsBuildRunning", false);
    updateOverlay->setProperty("variantPrompt", false);
    updateLyricsBuildPromptText();

    if (updateReleaseNotesScroll)
    {
        updateReleaseNotesScroll->hide();
    }

    if (updateDownloadProgress)
    {
        updateDownloadProgress->hide();
        updateDownloadProgress->setRange(0, 100);
        updateDownloadProgress->setValue(0);
    }

    updateYesButton->show();
    updateNoButton->show();
    updateAskAgainButton->show();
    if (updateModeButton)
    {
        updateModeButton->show();
        updateModeButton->setEnabled(true);
    }
    updateYesButton->setText(QStringLiteral("yes"));
    updateNoButton->setText(QStringLiteral("no"));
    updateAskAgainButton->setText(QStringLiteral("ask again next time"));
    updateYesButton->setEnabled(true);
    updateNoButton->setEnabled(true);
    updateAskAgainButton->setEnabled(true);
    updateYesButton->setToolTip(QString());
    updateNoButton->setToolTip(QString());
    updateUpdateOverlayGeometry();
    setUpdateBackdropBlur(true);
    updateOverlay->show();
    updateOverlay->raise();
}

void MainWindow::startPendingLyricsBuild()
{
    if (pendingLyricsBuildTrackIds.isEmpty() || !updateOverlay || !updateOverlayLabel)
    {
        hideUpdateOverlay();
        return;
    }

    QVector<Track> tracks;

    for (int id : pendingLyricsBuildTrackIds)
    {
        const Track* track = library.trackById(id);

        if (track)
        {
            Track playable = playableTrack(*track);
            playable.unsyncedLyrics = track->unsyncedLyrics;
            playable.durationMs = displayDurationMs(*track);
            tracks << playable;
        }
    }

    pendingLyricsBuildTrackIds.clear();

    if (tracks.isEmpty())
    {
        hideUpdateOverlay();
        return;
    }

    updateOverlay->setProperty("lyricsBuildPrompt", false);
    updateOverlay->setProperty("lyricsBuildRunning", true);
    setLyricsBuildStatusVisible(true);

    if (updateReleaseNotesScroll)
    {
        updateReleaseNotesScroll->hide();
    }

    if (updateDownloadProgress)
    {
        updateDownloadProgress->setRange(0, tracks.size() * 2);
        updateDownloadProgress->setValue(0);
        updateDownloadProgress->setFormat(QStringLiteral("building lyric cache: %p%"));
        updateDownloadProgress->show();
    }

    updateYesButton->hide();
    updateNoButton->hide();
    updateAskAgainButton->show();
    if (updateModeButton)
    {
        updateModeButton->hide();
    }
    updateAskAgainButton->setText(QStringLiteral("cancel"));
    updateAskAgainButton->setToolTip(QString());
    updateAskAgainButton->setEnabled(true);
    updateUpdateOverlayGeometry();

    auto cancel = std::make_shared<std::atomic_bool>(false);
    auto progress = std::make_shared<std::atomic_int>(0);
    lyricsBuildCancel = cancel;
    lyricsBuildProgressMax = tracks.size() * 2;
    lyricsBuildProgressValue = 0;
    auto* progressTimer = new QTimer(this);
    progressTimer->setInterval(120);
    QObject::connect(progressTimer, &QTimer::timeout, this, [this, progress] {
        lyricsBuildProgressValue = progress->load();
        if (updateDownloadProgress)
        {
            updateDownloadProgress->setValue(lyricsBuildProgressValue);
        }
        updateLyricsBuildStatusText();
    });
    progressTimer->start();

    auto* watcher = new QFutureWatcher<void>(this);
    const bool useMl = settings ? settings->lyricsUseMl : true;
    QObject::connect(watcher, &QFutureWatcher<void>::finished, this, [this, watcher, progressTimer, progress, cancel, count = tracks.size()] {
        watcher->deleteLater();
        progressTimer->stop();
        progressTimer->deleteLater();
        setLyricsBuildStatusVisible(false);

        const bool cancelled = cancel->load();

        if (lyricsBuildCancel == cancel)
        {
            lyricsBuildCancel.reset();
        }

        if (updateOverlay)
        {
            updateOverlay->setProperty("lyricsBuildRunning", false);
        }

        lyricsBuildProgressValue = cancelled ? progress->load() : lyricsBuildProgressMax;

        if (updateDownloadProgress)
        {
            updateDownloadProgress->setValue(lyricsBuildProgressValue);
            updateDownloadProgress->hide();
            updateDownloadProgress->setRange(0, 100);
            updateDownloadProgress->setValue(0);
            updateDownloadProgress->setFormat(QStringLiteral("downloading: %p%"));
        }

        updateYesButton->show();
        updateNoButton->show();
        updateAskAgainButton->show();
        if (updateModeButton)
        {
            updateModeButton->hide();
        }
        updateYesButton->setEnabled(false);
        updateNoButton->setEnabled(false);
        updateAskAgainButton->setEnabled(false);

        if (updateOverlayLabel)
        {
            if (cancelled)
            {
                updateOverlayLabel->setText(QStringLiteral("cancelled lyric cache build after %1/%2 track%3").arg(qBound(0, progress->load() / 2, count)).arg(count).arg(count == 1 ? QString() : QStringLiteral("s")));
            }
            else
            {
                updateOverlayLabel->setText(count == 1 ? QStringLiteral("built lyric cache for 1 track") : QStringLiteral("built lyric cache for %1 tracks").arg(count));
            }
        }

        QTimer::singleShot(1400, this, [this] { hideUpdateOverlay(); });
    });
    watcher->setFuture(QtConcurrent::run([tracks, useMl, cancel, progress] {
        for (const Track& track : tracks)
        {
            if (cancel->load())
            {
                break;
            }

            progress->fetch_add(1);
            const QString audioPath = QFileInfo::exists(track.path) ? track.path : QString();

            if (!audioPath.isEmpty() && !track.unsyncedLyrics.trimmed().isEmpty())
            {
                LyricsSync::sync(track.unsyncedLyrics, audioPath, track.durationMs, useMl, cancel);
            }

            progress->fetch_add(1);
        }
    }));
}

Track MainWindow::selectedTrack() const
{
    const int id = selectedTrackId();
    const Track* track = library.trackById(id);
    return track ? *track : Track{};
}

int MainWindow::selectedTrackId() const
{
    QTreeWidgetItem* item = tracks->currentItem();

    if (!item)
    {
        return -1;
    }

    return item->data(0, Qt::UserRole).toInt();
}

int MainWindow::nextTrackIdInCurrentAlbum() const
{
    if (currentTrackId < 0)
    {
        return -1;
    }

    if (selectedAlbumIndex >= 0 && selectedAlbumIndex < library.albums().size())
    {
        const Album& viewed = library.albums()[selectedAlbumIndex];

        if (viewed.trackIds.contains(currentTrackId))
        {
            for (int row = 0; row < tracks->topLevelItemCount(); ++row)
            {
                QTreeWidgetItem* item = tracks->topLevelItem(row);

                if (item && item->data(0, Qt::UserRole).toInt() == currentTrackId)
                {
                    if (row + 1 < tracks->topLevelItemCount())
                    {
                        return tracks->topLevelItem(row + 1)->data(0, Qt::UserRole).toInt();
                    }

                    return -1;
                }
            }
        }
    }

    for (const Album& album : library.albums())
    {
        const int pos = album.trackIds.indexOf(currentTrackId);

        if (pos >= 0 && pos + 1 < album.trackIds.size())
        {
            return album.trackIds[pos + 1];
        }
    }

    return -1;
}

QString MainWindow::trackTitleText(const Track& track, int numberWidth) const
{
    const QString prefix = settings->showTrackNumbers && track.trackNo > 0 ? QStringLiteral("%1. ").arg(track.trackNo, numberWidth, 10, QChar('0')) : QString();
    return prefix + (settings->showTrackArtists ? QStringLiteral("%1 - %2").arg(track.title, track.displayArtist()) : track.title);
}

QString MainWindow::nowPlayingText(const Track& track) const
{
    QStringList parts;

    for (const QString& field : settings->trackFormat)
    {
        if (field == QStringLiteral("artist"))
        {
            parts << track.displayArtist();
        }
        else if (field == QStringLiteral("album"))
        {
            parts << track.album;
        }
        else if (field == QStringLiteral("track"))
        {
            parts << track.title;
        }
    }

    parts.removeAll(QString());
    return parts.join(QStringLiteral(" - "));
}

int MainWindow::trackNumberWidth(int albumIndex) const
{
    if (!settings->showTrackNumbers || albumIndex < 0 || albumIndex >= library.albums().size())
    {
        return 0;
    }

    const int count = library.albums()[albumIndex].trackIds.size();

    return count >= 10 ? QString::number(count).size() : 0;
}

QString MainWindow::albumTitleText(const Album& album) const
{
    return album.displayArtist() + QStringLiteral(" - ") + album.title;
}

void MainWindow::resizeEvent(QResizeEvent* event)
{
    QMainWindow::resizeEvent(event);
    updateResponsiveLayout();
    refreshToolButtonLabels();
    refreshNowPlayingBalance();
    updateFetchingOverlayGeometry();
    updateUpdateOverlayGeometry();
    refreshAuxiliaryPanelLayout();
    QTimer::singleShot(0, this, [this] {
        updateResponsiveLayout();
        refreshToolButtonLabels();
        refreshNowPlayingBalance();
        updateFetchingOverlayGeometry();
        updateUpdateOverlayGeometry();
        refreshAuxiliaryPanelLayout();
    });
}

void MainWindow::updateResponsiveLayout()
{
    if (!librarySplitter || !trackToolsSplitter)
    {
        return;
    }

    if (librarySplitter->orientation() != Qt::Horizontal)
    {
        librarySplitter->setOrientation(Qt::Horizontal);
    }

    if (trackToolsSplitter->orientation() != Qt::Vertical)
    {
        trackToolsSplitter->setOrientation(Qt::Vertical);
    }

    if (auto* b = findChild<QPushButton*>(QStringLiteral("backwardButton")))
    {
        b->setText(QStringLiteral("backward"));
    }

    if (auto* b = findChild<QPushButton*>(QStringLiteral("forwardButton")))
    {
        b->setText(QStringLiteral("forward"));
    }

    if (auto* b = findChild<QPushButton*>(QStringLiteral("settingsButton")))
    {
        b->setText(QStringLiteral("settings"));
    }

    if (volume)
    {
        volume->setMaximumWidth(150);
    }

    const bool compact = compactAlbumDownloadButtons();
    const QVariant storedValue = property("absoluteAlbumDownloadButtonsCompact");

    if (!storedValue.isValid() || storedValue.toBool() != compact)
    {
        setProperty("absoluteAlbumDownloadButtonsCompact", compact);
    }

    if (albumSort && albumSort->currentText() == QStringLiteral("absolute incomprehension"))
    {
        refreshAbsoluteAlbumDownloadButtons();
    }

    refreshAbsoluteTrackDownloadButtons();
    refreshNowPlayingBalance();
}

void MainWindow::refreshNowPlayingBalance()
{
    if (!nowPlayingBalance || !nowPlayingRightBalance)
    {
        return;
    }

    if (!nowPlaying || !nowPlaying->isVisible())
    {
        nowPlayingBalance->setMinimumWidth(0);
        nowPlayingRightBalance->setMinimumWidth(0);
        nowPlayingBalance->setMaximumWidth(QWIDGETSIZE_MAX);
        nowPlayingRightBalance->setMaximumWidth(QWIDGETSIZE_MAX);
        nowPlayingBalance->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        nowPlayingRightBalance->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        nowPlayingBalance->show();
        nowPlayingRightBalance->show();
        return;
    }

    int containerWidth = nowPlayingContainer ? nowPlayingContainer->contentsRect().width() : width();

    if (containerWidth <= 0 && nowPlayingContainer)
    {
        containerWidth = nowPlayingContainer->sizeHint().width();
    }

    const int spacing = nowPlayingContainer && nowPlayingContainer->layout() ? qMax(0, nowPlayingContainer->layout()->spacing()) : 0;
    int fixedWidth = 0;
    int activeWidgets = 1;

    auto addVisibleWidth = [&](QWidget* widget) {
        if (widget && widget->isVisible())
        {
            ++activeWidgets;
            fixedWidth += qMax(widget->width(), widget->sizeHint().width());
        }
    };

    addVisibleWidth(cover);
    addVisibleWidth(visualizer);

    const int centeredWidgets = activeWidgets + 2;
    const int centeredAvailableWidth = qMax(1, containerWidth - fixedWidth - qMax(0, centeredWidgets - 1) * spacing);
    const int fullAvailableWidth = qMax(1, containerWidth - fixedWidth - qMax(0, activeWidgets - 1) * spacing);
    const int padding = nowPlaying->property("chipActive").toBool() ? qMax(2, nowPlaying->property("chipPadding").toInt()) : 0;
    const int textWidth = nowPlaying->text().isEmpty() ? nowPlaying->fontMetrics().averageCharWidth() : nowPlaying->fontMetrics().horizontalAdvance(nowPlaying->text());
    const int desiredWidth = qMax(nowPlaying->fontMetrics().averageCharWidth() * 4, textWidth + padding * 2);
    const bool useFullWidth = desiredWidth >= centeredAvailableWidth;
    const int targetWidth = useFullWidth ? qMin(qMax(1, desiredWidth), fullAvailableWidth) : qMin(qMax(1, desiredWidth), centeredAvailableWidth);

    nowPlayingBalance->setMinimumWidth(0);
    nowPlayingRightBalance->setMinimumWidth(0);

    if (useFullWidth)
    {
        nowPlayingBalance->hide();
        nowPlayingRightBalance->hide();
    }
    else
    {
        nowPlayingBalance->setMaximumWidth(QWIDGETSIZE_MAX);
        nowPlayingRightBalance->setMaximumWidth(QWIDGETSIZE_MAX);
        nowPlayingBalance->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        nowPlayingRightBalance->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        nowPlayingBalance->show();
        nowPlayingRightBalance->show();
    }

    nowPlaying->setMinimumWidth(0);
    nowPlaying->setMaximumWidth(targetWidth);
    nowPlaying->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    nowPlaying->updateGeometry();
}

void MainWindow::syncAuxiliaryTreeColumns(QTreeWidget* tree, int numberColumn, int titleColumn, int durationColumn, int actionColumn)
{
    if (!tree || !tree->viewport())
    {
        return;
    }

    QFont baseFont = tracks ? tracks->font() : font();

    if (tree->font() != baseFont)
    {
        tree->setFont(baseFont);
    }

    QFontMetrics metrics(baseFont);
    const int numberWidth = tracks && numberColumn >= 0 ? qMax(24, tracks->columnWidth(0)) : 0;
    const int durationWidth = tracks && durationColumn >= 0 ? qMax(metrics.horizontalAdvance(QStringLiteral("88:88")) + 20, tracks->columnWidth(2)) : metrics.horizontalAdvance(QStringLiteral("88:88")) + 20;
    const int actionWidth = actionColumn >= 0 ? qMax(metrics.horizontalAdvance(QStringLiteral("x")) + 20, tracks ? tracks->columnWidth(3) : 0) : 0;

    auto setWidth = [tree](int column, int width) {
        if (column < 0)
        {
            return;
        }

        width = qMax(0, width);
        if (tree->columnWidth(column) != width)
        {
            tree->setColumnWidth(column, width);
        }

        if (tree->header())
        {
            tree->header()->resizeSection(column, width);
        }
    };

    setWidth(numberColumn, numberWidth);
    setWidth(durationColumn, durationWidth);
    setWidth(actionColumn, actionWidth);

    if (titleColumn >= 0)
    {
        const int used = numberWidth + (durationColumn >= 0 ? durationWidth : 0) + actionWidth + 8;
        setWidth(titleColumn, qMax(40, tree->viewport()->width() - used));
    }
}

void MainWindow::refreshAuxiliaryPanelLayout()
{
    syncAuxiliaryTreeColumns(queue, 0, 1, 2, 3);
    syncAuxiliaryTreeColumns(playlistTracks, 0, 1, 2, 3);
    syncAuxiliaryTreeColumns(history, 0, 1, 2, 3);
    syncAuxiliaryTreeColumns(miscSuggestions, -1, 0, 1, -1);

    const Skin skin = SkinManager::load(settings->skinName);
    const auto preserveFullRow = [&skin](QTreeWidget* tree) {
        if (!tree)
        {
            return;
        }

        const int rowHeight = tree->fontMetrics().height() + qMax(4, skin.spacing * 2);

        const int headerHeight = tree->isHeaderHidden() ? 0 : tree->header()->height();
        tree->setMinimumHeight(rowHeight + headerHeight + tree->frameWidth() * 2 + 2);
    };
    preserveFullRow(queue);
    preserveFullRow(playlistTracks);
    preserveFullRow(history);

    if (miscPageWidget && miscPageWidget->layout())
    {
        const QList<QWidget*> panels = miscPageWidget->findChildren<QWidget*>(QStringLiteral("toolSubPanel"), Qt::FindChildrenRecursively);

        for (QWidget* panel : panels)
        {
            panel->setMinimumHeight(0);
            panel->setMaximumHeight(QWIDGETSIZE_MAX);
            panel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

            if (auto* panelLayout = qobject_cast<QVBoxLayout*>(panel->layout()))
            {
                panelLayout->setSpacing(6);
                panelLayout->setContentsMargins(0, 0, 0, 0);
            }

            QWidget* buttons = panel->findChild<QWidget*>(QStringLiteral("toolSubPanelButtons"));
            if (!buttons)
            {
                continue;
            }

            auto* grid = qobject_cast<QGridLayout*>(buttons->layout());
            if (!grid)
            {
                continue;
            }

            const QList<QPushButton*> items = buttons->findChildren<QPushButton*>(QString(), Qt::FindDirectChildrenOnly);
            if (items.isEmpty())
            {
                continue;
            }

            int required = 0;
            for (QPushButton* item : items)
            {
                QFontMetrics metrics(item->font());
                required = qMax(required, metrics.horizontalAdvance(item->text()) + 34);
                item->setMinimumHeight(40);
                item->setMaximumHeight(40);
                item->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            }

            QScrollArea* scroll = panel->findChild<QScrollArea*>(QStringLiteral("miscToolsScroll"));
            const int scrollWidth = scroll && scroll->viewport() ? scroll->viewport()->width() : buttons->width();
            const int available = qMax(1, scrollWidth - grid->contentsMargins().left() - grid->contentsMargins().right());
            const int spacing = 8;
            int columns = qMax(1, (available + spacing) / qMax(1, required + spacing));
            columns = qBound(1, columns, qMin(3, items.size()));

            while (columns > 1 && ((available - (columns - 1) * spacing) / columns) < required)
            {
                --columns;
            }

            while (QLayoutItem* item = grid->takeAt(0))
            {
                delete item;
            }

            grid->setSpacing(spacing);
            for (int i = 0; i < items.size(); ++i)
            {
                grid->addWidget(items[i], i / columns, i % columns);
            }

            const int rows = (items.size() + columns - 1) / columns;
            for (int row = 0; row <= rows + 1; ++row)
            {
                grid->setRowStretch(row, row == rows ? 1 : 0);
                if (row < rows)
                {
                    grid->setRowMinimumHeight(row, 40);
                }
            }

            const int rowStep = 40 + spacing;
            const int bottomPad = scroll && scroll->viewport() ? qMax(0, scroll->viewport()->height() - 40) : 0;
            grid->setRowMinimumHeight(rows, bottomPad);
            grid->setRowStretch(rows, 0);
            const int height = rows * 40 + qMax(0, rows - 1) * spacing + bottomPad;
            buttons->setMinimumHeight(height);
            buttons->setMaximumHeight(height);
            if (scroll && scroll->verticalScrollBar())
            {
                scroll->setProperty("miscRowStep", rowStep);
                scroll->setProperty("miscWheelRemainder", 0);
                scroll->verticalScrollBar()->setSingleStep(rowStep);
                scroll->verticalScrollBar()->setPageStep(rowStep);
            }
            repolishTree(buttons);
        }
    }
}


bool MainWindow::compactAlbumDownloadButtons() const
{
    const int viewportWidth = albums && albums->viewport() ? albums->viewport()->width() : 0;
    const int hostWidth = albumHost ? albumHost->width() : 0;
    const int widthValue = viewportWidth > 0 ? viewportWidth : hostWidth;
    return widthValue > 0 && widthValue < 360;
}

void MainWindow::tuneAbsoluteDownloadButton(QPushButton* button, bool downloaded) const
{
    if (!button)
    {
        return;
    }

    QFont font = button->parentWidget() ? button->parentWidget()->font() : qApp->font();

    if (font.pointSize() > 8)
    {
        font.setPointSize(font.pointSize() - 2);
    }
    else if (font.pointSize() > 7)
    {
        font.setPointSize(font.pointSize() - 1);
    }
    else if (font.pixelSize() > 10)
    {
        font.setPixelSize(font.pixelSize() - 2);
    }
    else if (font.pixelSize() > 9)
    {
        font.setPixelSize(font.pixelSize() - 1);
    }

    const bool compact = compactAlbumDownloadButtons();
    const QString full = downloaded ? QStringLiteral("remove") : QStringLiteral("download");
    const QString small = downloaded ? QStringLiteral("r") : QStringLiteral("d");
    const QString text = compact ? small : full;
    const QFontMetrics metrics(font);
    const int targetWidth = compact ? qMax(34, metrics.horizontalAdvance(text) + 24) : qMax(downloaded ? 78 : 92, metrics.horizontalAdvance(text) + 42);
    const int targetHeight = qMax(30, metrics.height() + 14);

    if (button->font() != font)
    {
        button->setFont(font);
    }

    if (button->text() != text)
    {
        button->setText(text);
    }

    if (button->toolTip() != full)
    {
        button->setToolTip(full);
    }

    if (button->objectName() != QStringLiteral("absoluteDownloadButton"))
    {
        button->setObjectName(QStringLiteral("absoluteDownloadButton"));
    }

    if (button->minimumHeight() != targetHeight || button->maximumHeight() != targetHeight)
    {
        button->setFixedHeight(targetHeight);
    }

    if (button->minimumWidth() != targetWidth || button->maximumWidth() != targetWidth)
    {
        button->setFixedWidth(targetWidth);
    }

    if (button->sizePolicy().horizontalPolicy() != QSizePolicy::Fixed || button->sizePolicy().verticalPolicy() != QSizePolicy::Fixed)
    {
        button->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    }
}

void MainWindow::refreshVisibleAlbumIcons()
{
    if (!albums || !albums->viewport() || !settings || !settings->showAlbumCovers)
    {
        return;
    }

    const int count = albums->count();

    if (count <= 0)
    {
        return;
    }

    const int probeX = qMax(1, albums->viewport()->width() / 2);
    QModelIndex firstIndex = albums->indexAt(QPoint(probeX, 1));
    QModelIndex lastIndex = albums->indexAt(QPoint(probeX, qMax(1, albums->viewport()->height() - 2)));
    int first = firstIndex.isValid() ? firstIndex.row() : 0;
    int last = lastIndex.isValid() ? lastIndex.row() : qMin(count - 1, first + 32);
    first = qMax(0, first - 3);
    last = qMin(count - 1, last + 3);
    const int oldFirst = albums->property("visibleAlbumIconFirst").isValid() ? albums->property("visibleAlbumIconFirst").toInt() : first;
    const int oldLast = albums->property("visibleAlbumIconLast").isValid() ? albums->property("visibleAlbumIconLast").toInt() : last;
    const int size = qBound(16, settings->albumCoverSize, 96);
    const QIcon placeholder(noCoverPixmap(size));
    const QString signature = settings->skinName + QChar(0x1f) + QString::number(size);
    const bool appearanceChanged = albums->property("visibleAlbumIconSignature").toString() != signature;

    if (appearanceChanged)
    {
        for (int row = qMax(0, oldFirst); row <= qMin(count - 1, oldLast); ++row)
        {
            if (QListWidgetItem* item = albums->item(row))
            {
                item->setIcon(placeholder);
                item->setData(Qt::UserRole + 1, false);
            }
        }
    }

    for (int row = qMax(0, oldFirst); row <= qMin(count - 1, oldLast); ++row)
    {
        if (row >= first && row <= last)
        {
            continue;
        }

        if (QListWidgetItem* item = albums->item(row); item && item->data(Qt::UserRole + 1).toBool())
        {
            item->setIcon(placeholder);
            item->setData(Qt::UserRole + 1, false);
        }
    }

    for (int row = first; row <= last; ++row)
    {
        QListWidgetItem* item = albums->item(row);

        if (!item)
        {
            continue;
        }

        const int albumIndex = item->data(Qt::UserRole).toInt();

        if (albumIndex < 0 || albumIndex >= library.albums().size())
        {
            continue;
        }

        if (!item->data(Qt::UserRole + 1).toBool())
        {
            item->setIcon(QIcon(albumIconForAlbum(library.albums()[albumIndex])));
            item->setData(Qt::UserRole + 1, true);
        }
    }

    albums->setProperty("visibleAlbumIconFirst", first);
    albums->setProperty("visibleAlbumIconLast", last);
    albums->setProperty("visibleAlbumIconSignature", signature);
}

void MainWindow::refreshAbsoluteAlbumDownloadButtons(bool recheckDownloadState)
{
    if (!albums || !albumSort || albumSort->currentText() != QStringLiteral("absolute incomprehension"))
    {
        return;
    }

    const QString layoutSignature = QStringLiteral("%1|%2|%3|%4|%5")
        .arg(compactAlbumDownloadButtons())
        .arg(albums->font().toString())
        .arg(settings->showAlbumCovers)
        .arg(settings->albumCoverSize)
        .arg(settings->skinName);

    if (!recheckDownloadState && albums->property("absoluteButtonLayoutSignature").toString() == layoutSignature)
    {
        return;
    }

    bool layoutChanged = false;
    QPushButton metricButton(albums);
    metricButton.setObjectName(QStringLiteral("absoluteDownloadButton"));

    for (int rowIndex = 0; rowIndex < albums->count(); ++rowIndex)
    {
        QListWidgetItem* item = albums->item(rowIndex);

        if (!item || !item->data(absoluteAlbumRole).toBool())
        {
            continue;
        }

        const int albumIndex = item->data(Qt::UserRole).toInt();
        bool downloaded = item->data(absoluteAlbumDownloadedRole).toBool();

        if (recheckDownloadState)
        {
            downloaded = albumIndex >= 0
                && albumIndex < library.albums().size()
                && remoteAlbumDownloaded(library.albums()[albumIndex]);
            item->setData(absoluteAlbumDownloadedRole, downloaded);
        }
        tuneAbsoluteDownloadButton(&metricButton, downloaded);
        item->setData(absoluteAlbumButtonTextRole, metricButton.text());
        item->setData(absoluteAlbumButtonWidthRole, metricButton.width());
        item->setData(absoluteAlbumButtonHeightRole, metricButton.height());
        item->setData(absoluteAlbumButtonFontRole, metricButton.font());
        item->setToolTip(metricButton.toolTip());
        int rowHeight = qMax(albums->fontMetrics().height() + 12, metricButton.height() + 6);

        if (settings->showAlbumCovers)
        {
            rowHeight = qMax(rowHeight, qBound(16, settings->albumCoverSize, 96) + 6);
        }

        const QSize targetHint(1, rowHeight);

        if (item->sizeHint() != targetHint)
        {
            item->setSizeHint(targetHint);
            layoutChanged = true;
        }
    }

    if (layoutChanged && albums->updatesEnabled())
    {
        albums->doItemsLayout();
    }

    albums->setProperty("absoluteButtonLayoutSignature", layoutSignature);
    albums->viewport()->update();
}

void MainWindow::refreshAbsoluteTrackDownloadButtons()
{
    if (!tracks)
    {
        return;
    }

    int actionWidth = 0;
    QPushButton metricButton(tracks);
    metricButton.setObjectName(QStringLiteral("absoluteDownloadButton"));

    for (int row = 0; row < tracks->topLevelItemCount(); ++row)
    {
        QTreeWidgetItem* item = tracks->topLevelItem(row);

        if (!item || !item->data(3, Qt::UserRole).toBool())
        {
            if (item)
            {
                item->setData(3, Qt::UserRole + 3, QString());
            }
            continue;
        }

        const int id = item->data(0, Qt::UserRole).toInt();
        const Track* track = library.trackById(id);

        if (!track || !track->remoteSite)
        {
            item->setText(3, QString());
            continue;
        }

        tuneAbsoluteDownloadButton(&metricButton, remoteTrackDownloaded(*track));

        if (!item->text(3).isEmpty())
        {
            item->setText(3, QString());
        }

        item->setToolTip(3, metricButton.toolTip());
        item->setData(3, Qt::UserRole + 1, metricButton.width());
        item->setData(3, Qt::UserRole + 2, metricButton.height());
        item->setData(3, Qt::UserRole + 3, metricButton.text());
        item->setData(3, Qt::UserRole + 4, metricButton.font());
        const int rowHeight = qMax(tracks->fontMetrics().height() + 12, metricButton.height() + 6);
        const QSize textHint(1, rowHeight);
        const QSize actionHint(metricButton.width() + 20, rowHeight);

        if (item->sizeHint(0) != textHint)
        {
            item->setSizeHint(0, textHint);
        }

        if (item->sizeHint(1) != textHint)
        {
            item->setSizeHint(1, textHint);
        }

        if (item->sizeHint(2) != textHint)
        {
            item->setSizeHint(2, textHint);
        }

        if (item->sizeHint(3) != actionHint)
        {
            item->setSizeHint(3, actionHint);
        }

        actionWidth = qMax(actionWidth, metricButton.width() + 20);
    }

    if (tracks->columnWidth(3) != actionWidth)
    {
        tracks->setColumnWidth(3, actionWidth);
        tracks->header()->resizeSection(3, actionWidth);
    }

    tracks->viewport()->update();
}

void MainWindow::scheduleAbsoluteDownloadRefresh()
{
    absoluteDownloadRefreshTimer.start();
}

void MainWindow::refreshTrackHeader()
{
    if (!tracks)
    {
        return;
    }

    tracks->setHeaderHidden(!settings->showTrackHeader);
    tracks->setColumnHidden(0, !settings->showTrackNumbers);
    tracks->setHeaderLabels({ QStringLiteral("#"), settings->showTrackArtists ? QStringLiteral("title - artist(s)") : QStringLiteral("title"), QStringLiteral("duration"), QStringLiteral("") });
    tracks->header()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    tracks->headerItem()->setTextAlignment(0, Qt::AlignLeft | Qt::AlignVCenter);
    tracks->headerItem()->setTextAlignment(1, Qt::AlignLeft | Qt::AlignVCenter);
    tracks->headerItem()->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
    tracks->headerItem()->setTextAlignment(3, Qt::AlignLeft | Qt::AlignVCenter);
    refreshAbsoluteTrackDownloadButtons();

    const int minimumActionWidth = QFontMetrics(tracks->font()).horizontalAdvance(QStringLiteral("x")) + 20;

    if (tracks->columnWidth(3) < minimumActionWidth)
    {
        tracks->setColumnWidth(3, minimumActionWidth);
        tracks->header()->resizeSection(3, minimumActionWidth);
    }

    refreshAuxiliaryPanelLayout();
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == cover && event->type() == QEvent::MouseButtonRelease)
    {
        showCoverWindow();
        return true;
    }

    if (watched == albumHost || watched == albums || (albums && watched == albums->viewport()))
    {
        const QEvent::Type type = event->type();

        if (type == QEvent::Resize || type == QEvent::Show || type == QEvent::StyleChange || type == QEvent::Polish || type == QEvent::PolishRequest || type == QEvent::LayoutRequest)
        {
            if (!property("absoluteAlbumRefreshQueued").toBool())
            {
                setProperty("absoluteAlbumRefreshQueued", true);
                QTimer::singleShot(0, this, [this] {
                    setProperty("absoluteAlbumRefreshQueued", false);

                    if (albumSort && albumSort->currentText() == QStringLiteral("absolute incomprehension"))
                    {
                        refreshAbsoluteAlbumDownloadButtons();
                    }

                    refreshVisibleAlbumIcons();
                });
            }
        }
    }

    if (miscPageWidget && (watched == miscPageWidget || (qobject_cast<QWidget*>(watched) && miscPageWidget->isAncestorOf(qobject_cast<QWidget*>(watched)))))
    {
        const QEvent::Type type = event->type();
        if (type == QEvent::Resize || type == QEvent::Show)
        {
            QTimer::singleShot(0, this, &MainWindow::refreshAuxiliaryPanelLayout);
        }
        else if (type == QEvent::Wheel)
        {
            auto* widget = qobject_cast<QWidget*>(watched);
            QScrollArea* scroll = widget ? qobject_cast<QScrollArea*>(widget) : nullptr;
            QWidget* cursor = widget;
            while (!scroll && cursor)
            {
                scroll = qobject_cast<QScrollArea*>(cursor);
                cursor = cursor->parentWidget();
            }
            if (scroll && scroll->objectName() == QStringLiteral("miscToolsScroll") && scroll->verticalScrollBar())
            {
                auto* wheel = static_cast<QWheelEvent*>(event);
                const QPoint degrees = wheel->angleDelta();
                const QPoint pixels = wheel->pixelDelta();
                QScrollBar* bar = scroll->verticalScrollBar();
                const int step = qMax(1, scroll->property("miscRowStep").toInt() > 0 ? scroll->property("miscRowStep").toInt() : bar->singleStep());
                int delta = degrees.y();
                int threshold = 120;

                if (delta == 0 && !pixels.isNull())
                {
                    delta = pixels.y();
                    threshold = step;
                }

                if (delta != 0)
                {
                    int remainder = scroll->property("miscWheelRemainder").toInt() + delta;
                    if (qAbs(remainder) < threshold)
                    {
                        scroll->setProperty("miscWheelRemainder", remainder);
                        return true;
                    }

                    const int direction = remainder < 0 ? 1 : -1;
                    remainder += direction > 0 ? threshold : -threshold;
                    if ((direction > 0 && remainder > 0) || (direction < 0 && remainder < 0))
                    {
                        remainder = 0;
                    }
                    scroll->setProperty("miscWheelRemainder", remainder);
                    const int current = bar->value();
                    const int currentRow = direction > 0 ? current / step : (current + step - 1) / step;
                    const int maxRow = qMax(0, bar->maximum() / step);
                    const int nextRow = qBound(0, currentRow + direction, maxRow);
                    bar->setValue(qMin(bar->maximum(), nextRow * step));
                    return true;
                }
            }
        }
    }

    if (queue && watched == queue->viewport())
    {
        if (event->type() == QEvent::DragEnter || event->type() == QEvent::DragMove)
        {
            auto* dragEvent = static_cast<QDragMoveEvent*>(event);

            if (dragEvent->source() == queue || dragEvent->source() == albums || dragEvent->source() == tracks || dragEvent->source() == playlistTracks)
            {
                dragEvent->acceptProposedAction();
                return true;
            }
        }
        else if (event->type() == QEvent::Drop)
        {
            auto* dropEvent = static_cast<QDropEvent*>(event);

            if (dropEvent->source() == queue)
            {
                QVector<int> indexes = idsFromMimeData(dropEvent->mimeData(), "application/x-r-audio-player-queue-indexes");
                QVector<Track> currentQueue = player.queue();

                if (!indexes.isEmpty() && !currentQueue.isEmpty())
                {
                    std::sort(indexes.begin(), indexes.end());
                    QVector<Track> moving;

                    for (int i = indexes.size() - 1; i >= 0; --i)
                    {
                        const int index = indexes[i];

                        if (index >= 0 && index < currentQueue.size())
                        {
                            moving.prepend(currentQueue.takeAt(index));
                        }
                    }

                    int target = currentQueue.size();

                    if (QTreeWidgetItem* item = queue->itemAt(dropEvent->position().toPoint()))
                    {
                        target = qBound(0, item->data(0, Qt::UserRole).toInt(), currentQueue.size());
                    }

                    for (int index : indexes)
                    {
                        if (index >= 0 && index < target)
                        {
                            --target;
                        }
                    }

                    target = qBound(0, target, currentQueue.size());

                    for (int i = 0; i < moving.size(); ++i)
                    {
                        currentQueue.insert(target + i, moving[i]);
                    }

                    player.setQueue(currentQueue);
                }

                dropEvent->acceptProposedAction();
                return true;
            }

            if (dropEvent->source() == albums || dropEvent->source() == tracks || dropEvent->source() == playlistTracks)
            {
                for (const Track& track : tracksFromPlaylistDrop(dropEvent))
                {
                    player.enqueue(playableTrack(track));
                }

                dropEvent->acceptProposedAction();
                return true;
            }
        }
    }

    if (playlistTracks && watched == playlistTracks->viewport())
    {
        if (event->type() == QEvent::DragEnter || event->type() == QEvent::DragMove)
        {
            auto* dragEvent = static_cast<QDragMoveEvent*>(event);

            if (dragEvent->source() == albums || dragEvent->source() == tracks || dragEvent->source() == playlistTracks)
            {
                static_cast<PlaylistTrackTreeWidget*>(playlistTracks)->setHintText(QStringLiteral("drag here"));
                dragEvent->acceptProposedAction();
                return true;
            }
        }
        else if (event->type() == QEvent::DragLeave)
        {
            static_cast<PlaylistTrackTreeWidget*>(playlistTracks)->setHintText(selectedPlaylistPath().isEmpty() ? QStringLiteral("drag here") : QStringLiteral("[empty]"));
        }
        else if (event->type() == QEvent::Drop)
        {
            auto* dropEvent = static_cast<QDropEvent*>(event);

            if (dropEvent->source() == playlistTracks)
            {
                QVector<int> indexes = idsFromMimeData(dropEvent->mimeData(), "application/x-r-audio-player-playlist-indexes");
                QStringList lines;
                const QString path = selectedPlaylistPath();
                QFile readFile(path);

                if (!indexes.isEmpty() && readFile.open(QIODevice::ReadOnly | QIODevice::Text))
                {
                    while (!readFile.atEnd())
                    {
                        const QString line = QString::fromUtf8(readFile.readLine()).trimmed();

                        if (!line.isEmpty() && !line.startsWith(QLatin1Char('#')))
                        {
                            lines << line;
                        }
                    }

                    std::sort(indexes.begin(), indexes.end());
                    indexes.erase(std::unique(indexes.begin(), indexes.end()), indexes.end());
                    QStringList moving;

                    for (int i = indexes.size() - 1; i >= 0; --i)
                    {
                        const int index = indexes[i];

                        if (index >= 0 && index < lines.size())
                        {
                            moving.prepend(lines.takeAt(index));
                        }
                    }

                    int target = lines.size();

                    if (QTreeWidgetItem* item = playlistTracks->itemAt(dropEvent->position().toPoint()))
                    {
                        target = qBound(0, playlistTracks->indexOfTopLevelItem(item), lines.size());
                    }

                    for (int index : indexes)
                    {
                        if (index >= 0 && index < target)
                        {
                            --target;
                        }
                    }

                    target = qBound(0, target, lines.size());

                    for (int i = 0; i < moving.size(); ++i)
                    {
                        lines.insert(target + i, moving[i]);
                    }

                    QFile writeFile(path);

                    if (writeFile.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
                    {
                        writeFile.write("#EXTM3U\n");

                        for (const QString& line : lines)
                        {
                            writeFile.write(line.toUtf8());
                            writeFile.write("\n");
                        }
                    }

                    populatePlaylistTracks();
                }

                dropEvent->acceptProposedAction();
                return true;
            }

            if (dropEvent->source() == albums || dropEvent->source() == tracks)
            {
                appendTracksToSelectedPlaylist(tracksFromPlaylistDrop(dropEvent));
                static_cast<PlaylistTrackTreeWidget*>(playlistTracks)->setHintText(selectedPlaylistPath().isEmpty() ? QStringLiteral("drag here") : QStringLiteral("[empty]"));
                dropEvent->acceptProposedAction();
                return true;
            }
        }
    }

    if (event->type() == QEvent::MouseButtonRelease && watched && watched->property("popupCover").toBool())
    {
        if (!currentCover.isNull())
        {
            qApp->clipboard()->setPixmap(currentCover);
            QWidget* popupWidget = qobject_cast<QWidget*>(watched);
            showSlidingOverlay(popupWidget ? popupWidget->window() : this, QStringLiteral("cover copied"));
        }

        return true;
    }

    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::playSelectedOrToggle()
{
    const int id = selectedTrackId();

    if (id >= 0 && id != currentTrackId)
    {
        if (settings && settings->preferPauseOverPlay && currentTrackId >= 0)
        {
            if (player.state() == PlaybackEngine::State::Playing)
            {
                player.pause();
                refreshPlayPauseButton();
                return;
            }

            if (player.state() == PlaybackEngine::State::Paused)
            {
                player.resume();
                refreshPlayPauseButton();
                return;
            }
        }

        playTrackId(id, true, true);
        return;
    }

    if (id < 0 && selectedAlbumIndex >= 0)
    {
        const QVector<int> ids = library.searchTracksInAlbum(selectedAlbumIndex, QString(), settings && settings->extendedSearch);

        if (!ids.isEmpty() && ids.first() != currentTrackId)
        {
            if (settings && settings->preferPauseOverPlay && currentTrackId >= 0)
            {
                if (player.state() == PlaybackEngine::State::Playing)
                {
                    player.pause();
                    refreshPlayPauseButton();
                    return;
                }

                if (player.state() == PlaybackEngine::State::Paused)
                {
                    player.resume();
                    refreshPlayPauseButton();
                    return;
                }
            }

            playTrackId(ids.first(), true, true);
            return;
        }
    }

    const PlaybackEngine::State currentState = player.state();

    if (currentState == PlaybackEngine::State::Playing || currentState == PlaybackEngine::State::Paused)
    {
        player.toggle();
        refreshPlayPauseButton();
    }
}



void MainWindow::refreshToolButtonLabels()
{
    const bool narrow = toolsTabs && toolsTabs->width() < 640;

    if (queueSelectedButton)
    {
        queueSelectedButton->setText(narrow ? QStringLiteral("s") : QStringLiteral("queue selected"));
    }

    if (downloadAlbumButton)
    {
        QFont font = downloadAlbumButton->parentWidget() ? downloadAlbumButton->parentWidget()->font() : qApp->font();

        if (font.pointSize() > 8)
        {
            font.setPointSize(font.pointSize() - 2);
        }
        else if (font.pointSize() > 7)
        {
            font.setPointSize(font.pointSize() - 1);
        }
        else if (font.pixelSize() > 10)
        {
            font.setPixelSize(font.pixelSize() - 2);
        }
        else if (font.pixelSize() > 9)
        {
            font.setPixelSize(font.pixelSize() - 1);
        }

        const QString text = (narrow || compactAlbumDownloadButtons()) ? QStringLiteral("d") : QStringLiteral("download");
        const QFontMetrics metrics(font);
        const int targetWidth = text == QStringLiteral("d") ? qMax(34, metrics.horizontalAdvance(text) + 24) : qMax(92, metrics.horizontalAdvance(text) + 42);
        downloadAlbumButton->setFont(font);
        downloadAlbumButton->setText(text);
        downloadAlbumButton->setToolTip(QStringLiteral("download"));
        downloadAlbumButton->setFixedHeight(qMax(32, metrics.height() + 16));
        downloadAlbumButton->setFixedWidth(targetWidth);
        downloadAlbumButton->updateGeometry();
    }

    if (queueRandomButton)
    {
        queueRandomButton->setText(narrow ? QStringLiteral("?") : QStringLiteral("random"));
    }

    if (queueRandomAlbumButton)
    {
        queueRandomAlbumButton->setText(narrow ? QStringLiteral("ra") : QStringLiteral("random album"));
    }

    if (queueShuffleButton)
    {
        queueShuffleButton->setText(narrow ? QStringLiteral("~") : QStringLiteral("shuffle"));
    }

    if (queueReverseButton)
    {
        queueReverseButton->setText(narrow ? QStringLiteral("r") : QStringLiteral("reverse"));
    }

    if (queueDedupeButton)
    {
        queueDedupeButton->setText(narrow ? QStringLiteral("u") : QStringLiteral("dedupe"));
    }

    if (queueClearButton)
    {
        queueClearButton->setText(narrow ? QStringLiteral("c") : QStringLiteral("clear"));
    }

    if (newPlaylistButton)
    {
        newPlaylistButton->setText(narrow ? QStringLiteral("n") : QStringLiteral("new"));
    }

    if (playlists && newPlaylistButton)
    {
        playlists->setFixedHeight(qMax(newPlaylistButton->minimumHeight(), newPlaylistButton->sizeHint().height()));
    }

    if (savePlaylistButton)
    {
        savePlaylistButton->setText(narrow ? QStringLiteral("s") : QStringLiteral("save queue as"));
    }

    if (loadPlaylistButton)
    {
        loadPlaylistButton->setText(narrow ? QStringLiteral("p") : QStringLiteral("play"));
    }

    if (queuePlaylistButton)
    {
        queuePlaylistButton->setText(narrow ? QStringLiteral("q") : QStringLiteral("queue all"));
    }

    if (playPlaylistButton)
    {
        playPlaylistButton->setText(narrow ? QStringLiteral("p") : QStringLiteral("play first"));
    }

    if (deletePlaylistButton)
    {
        deletePlaylistButton->setText(narrow ? QStringLiteral("d") : QStringLiteral("delete"));
    }
}


void MainWindow::initDriveWatcher()
{
    rescanDebounceTimer.stop();
    drivePollTimer.stop();
    QObject::disconnect(&rescanDebounceTimer, nullptr, this, nullptr);
    QObject::disconnect(&drivePollTimer, nullptr, this, nullptr);

    if (!settings->watchMountedVolumes)
    {
        return;
    }

    rescanDebounceTimer.setSingleShot(true);
    rescanDebounceTimer.setInterval(settings->rescanDebounceMs);
    drivePollTimer.setInterval(settings->drivePollIntervalMs);
    lastMountedRoots = getLibraryMountRoots();
    QObject::connect(&rescanDebounceTimer, &QTimer::timeout, this, &MainWindow::scanLibrary);
    QObject::connect(&drivePollTimer, &QTimer::timeout, this, &MainWindow::checkMountedVolumes);
    drivePollTimer.start();
}

void MainWindow::checkMountedVolumes()
{
    const QSet<QString> current = getLibraryMountRoots();

    if (current != lastMountedRoots)
    {
        lastMountedRoots = current;
        rescanDebounceTimer.start();
    }
}

QSet<QString> MainWindow::getLibraryMountRoots() const
{
    QSet<QString> roots;
    const QList<QStorageInfo> volumes = QStorageInfo::mountedVolumes();

    for (const QString& folder : settings->folders)
    {
        QString path = QFileInfo(folder).absoluteFilePath();
        path = QDir::fromNativeSeparators(QDir::cleanPath(path));

#if defined(_WIN32) || defined(__APPLE__)
        path = path.toLower();
#endif

        for (const QStorageInfo& volume : volumes)
        {
            if (!volume.isValid() || !volume.isReady())
            {
                continue;
            }

            QString root = QDir::fromNativeSeparators(QDir::cleanPath(volume.rootPath()));

#if defined(_WIN32) || defined(__APPLE__)
            root = root.toLower();
#endif

            if (!root.endsWith(QLatin1Char('/')))
            {
                root += QLatin1Char('/');
            }

            if (path.startsWith(root) || root.startsWith(path))
            {
                roots.insert(root);
            }
        }
    }

    return roots;
}

void MainWindow::lastfmUpdateNowPlaying(const Track& track)
{
    if (settings->lastfmSessionKey.isEmpty() || !track.lastfmEligible())
    {
        return;
    }

    QMap<QString, QString> params;
    params.insert(QStringLiteral("method"), QStringLiteral("track.updateNowPlaying"));
    params.insert(QStringLiteral("artist"), track.displayArtist());
    params.insert(QStringLiteral("track"), track.title);
    params.insert(QStringLiteral("album"), track.album);
    params.insert(QStringLiteral("api_key"), QString::fromLatin1(lastfmKey));
    params.insert(QStringLiteral("sk"), settings->lastfmSessionKey);
    lastfmPost(params);
}

void MainWindow::lastfmScrobble(const Track& track)
{
    if (settings->lastfmSessionKey.isEmpty() || track.durationMs < 30000 || !track.lastfmEligible())
    {
        return;
    }

    QMap<QString, QString> params;
    params.insert(QStringLiteral("method"), QStringLiteral("track.scrobble"));
    params.insert(QStringLiteral("artist"), track.displayArtist());
    params.insert(QStringLiteral("track"), track.title);
    params.insert(QStringLiteral("album"), track.album);
    params.insert(QStringLiteral("timestamp"), QString::number(QDateTime::currentSecsSinceEpoch() - track.durationMs / 1000));
    params.insert(QStringLiteral("api_key"), QString::fromLatin1(lastfmKey));
    params.insert(QStringLiteral("sk"), settings->lastfmSessionKey);
    lastfmPost(params);
}

void MainWindow::lastfmPost(const QMap<QString, QString>& params)
{
    QMap<QString, QString> signedParams = params;
    signedParams.insert(QStringLiteral("api_sig"), signParams(params));
    signedParams.insert(QStringLiteral("format"), QStringLiteral("json"));

    QUrlQuery body;

    for (auto it = signedParams.cbegin(); it != signedParams.cend(); ++it)
    {
        body.addQueryItem(it.key(), it.value());
    }

    QNetworkRequest request{QUrl(QStringLiteral("https://ws.audioscrobbler.com/2.0/"))};
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/x-www-form-urlencoded"));
    QNetworkReply* reply = network.post(request, body.query(QUrl::FullyEncoded).toUtf8());
    QObject::connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
}
