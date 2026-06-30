#include "ui/MainWindow.h"

#include <QAction>
#include <QAbstractAnimation>
#include <QAbstractSpinBox>
#include <QApplication>
#include <algorithm>
#include <memory>
#include <tuple>
#include <QBoxLayout>
#include <QClipboard>
#include <QColor>
#include <QCryptographicHash>
#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QMap>
#include <QDialog>
#include <QDialogButtonBox>
#include <QSettings>
#include <QParallelAnimationGroup>
#include <QProcess>
#include <QPropertyAnimation>
#include <QProgressBar>
#include <QMimeData>
#include <QDropEvent>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QEvent>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QFontMetrics>
#include <QSignalBlocker>
#include <QTextStream>
#include <QTabBar>
#include <QStandardPaths>
#include <QInputDialog>
#include <QGraphicsBlurEffect>
#include <QGraphicsEffect>
#include <QGuiApplication>
#include <QHeaderView>
#include <QImageReader>
#include <QHash>
#include <QIcon>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QMenu>
#include <QMessageBox>
#include <QMovie>
#include <QNetworkReply>
#include <QPainter>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScreen>
#include <QScrollBar>
#include <QShortcut>
#include <QSizePolicy>
#include <QStyledItemDelegate>
#include <QSplitter>
#include <QStorageInfo>
#include <QUrlQuery>
#include <QUrl>
#include <QVariant>
#include <QVersionNumber>

#include "app/Skin.h"
#include "media/ArtworkReader.h"
#include "media/AudioDecoder.h"
#include "ui/SettingsDialog.h"

#ifndef APP_VERSION
#define APP_VERSION "2.1"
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

            const QSize limit(qMax(1, width() - 22), qMax(1, height() - 22));
            setPixmap(source.scaled(limit, Qt::KeepAspectRatio, Qt::SmoothTransformation));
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

    class PlaylistAlbumListWidget : public QListWidget
    {
    public:
        explicit PlaylistAlbumListWidget(QWidget* parent = nullptr)
            : QListWidget(parent)
        {
        }

    protected:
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

    class PlaylistTrackTreeWidget : public QTreeWidget
    {
    public:
        explicit PlaylistTrackTreeWidget(QWidget* parent = nullptr)
            : QTreeWidget(parent)
        {
        }

    protected:
        void startDrag(Qt::DropActions supportedActions) override
        {
            QVector<int> ids;

            for (QTreeWidgetItem* item : selectedItems())
            {
                if (item)
                {
                    const int id = item->data(0, Qt::UserRole).toInt();

                    if (!ids.contains(id))
                    {
                        ids << id;
                    }
                }
            }

            if (ids.isEmpty() && currentItem())
            {
                ids << currentItem()->data(0, Qt::UserRole).toInt();
            }

            if (ids.isEmpty())
            {
                QTreeWidget::startDrag(supportedActions);
                return;
            }

            auto* mime = new QMimeData;
            mime->setData("application/x-r-audio-player-tracks", mimeDataForIds(ids));
            auto* drag = new QDrag(this);
            drag->setMimeData(mime);
            drag->exec(Qt::CopyAction);
        }
    };

    class AbsoluteTrackActionDelegate : public QStyledItemDelegate
    {
    public:
        explicit AbsoluteTrackActionDelegate(QObject* parent = nullptr)
            : QStyledItemDelegate(parent)
        {
        }

        QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override
        {
            QSize size = QStyledItemDelegate::sizeHint(option, index);

            if (index.column() == 3 && !index.data(Qt::UserRole + 3).toString().isEmpty())
            {
                const int width = index.data(Qt::UserRole + 1).toInt();
                const int height = index.data(Qt::UserRole + 2).toInt();

                if (width > 0 && height > 0)
                {
                    size = QSize(qMax(size.width(), width + 12), qMax(size.height(), height + 6));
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

            if (text.isEmpty())
            {
                return;
            }

            const int width = qMax(index.data(Qt::UserRole + 1).toInt(), 1);
            const int height = qMax(index.data(Qt::UserRole + 2).toInt(), 1);
            QRect rect(0, 0, width, height);
            rect.moveCenter(option.rect.center());

            QPushButton button(text);
            button.setObjectName(QStringLiteral("absoluteDownloadButton"));
            button.setFont(itemOption.font);
            button.setPalette(itemOption.palette);
            button.resize(rect.size());
            button.ensurePolished();

            painter->save();
            painter->translate(rect.topLeft());
            button.render(painter);
            painter->restore();
        }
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
        qint64 lastMovieFrameMs = 0;
        qint64 lastSourceKey = 0;
        qint64 lastRebuildMs = 0;
        int lastBlurRadius = -1;
        bool lastBlur = false;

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
                        rebuild();

                        if (host)
                        {
                            host->update();
                        }
                    });

                    movie->start();
                    updateMovieRunning();
                    QImage frameImage = movie->currentImage();

                    if (!frameImage.isNull())
                    {
                        source = QPixmap::fromImage(frameImage.convertToFormat(QImage::Format_ARGB32_Premultiplied));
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
        }

        if (path.isEmpty() || !QFileInfo::exists(path))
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
            timer.start();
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

        void setWeighting(const QString& value)
        {
            weighting = value.trimmed().toLower();
        }

    protected:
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
        QString weighting = QStringLiteral("none");

        void tick()
        {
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

                    const float target = qBound(0.0f, float(double(spectrum.value(i)) * std::pow(10.0, db / 20.0)), 1.0f);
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
    player.setQueuePlaybackEnabled(settings->autoplay);
    buildUi();
    connectUi();
    applySkinAndBackground();

    if (settings->folders.isEmpty())
    {
        QTimer::singleShot(0, this, &MainWindow::openSettings);
    }
    else if (settings->scanOnStart)
    {
        QTimer::singleShot(0, this, &MainWindow::scanLibrary);
    }

    initDriveWatcher();
#if defined(Q_OS_WIN)
    QTimer::singleShot(1600, this, &MainWindow::checkForUpdates);
#endif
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
    albums->setUniformItemSizes(false);
    albumHost->installEventFilter(this);
    albums->installEventFilter(this);
    albums->viewport()->installEventFilter(this);
    QObject::connect(albums->verticalScrollBar(), &QScrollBar::valueChanged, this, [this] {
        if (albumSort && albumSort->currentText() == QStringLiteral("absolute incomprehension"))
        {
            QTimer::singleShot(0, this, [this] { refreshAbsoluteAlbumDownloadButtons(); });
        }
    });
    albums->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    albums->setTextElideMode(Qt::ElideRight);
    albums->setSelectionMode(QAbstractItemView::ExtendedSelection);
    albums->setDragEnabled(true);
    albums->setDragDropMode(QAbstractItemView::DragOnly);
    albums->setMinimumWidth(180);
    albums->setIconSize(QSize(qBound(16, settings->albumCoverSize, 96), qBound(16, settings->albumCoverSize, 96)));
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
    tracks->setAlternatingRowColors(false);
    tracks->setSelectionMode(QAbstractItemView::ExtendedSelection);
    tracks->setDragEnabled(true);
    tracks->setDragDropMode(QAbstractItemView::DragOnly);
    tracks->setUniformRowHeights(false);
    tracks->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    tracks->setTextElideMode(Qt::ElideRight);
    tracks->setContextMenuPolicy(Qt::CustomContextMenu);
    tracks->viewport()->installEventFilter(this);
    tracks->header()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    tracks->header()->setHighlightSections(false);
    tracks->headerItem()->setTextAlignment(0, Qt::AlignLeft | Qt::AlignVCenter);
    tracks->headerItem()->setTextAlignment(1, Qt::AlignLeft | Qt::AlignVCenter);
    tracks->headerItem()->setTextAlignment(2, Qt::AlignLeft | Qt::AlignVCenter);
    tracks->headerItem()->setTextAlignment(3, Qt::AlignLeft | Qt::AlignVCenter);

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
    queue = new QTreeWidget(queuePage);
    queue->setObjectName(QStringLiteral("queue"));
    queue->setColumnCount(3);
    queue->setHeaderLabels({ QStringLiteral("queue"), QStringLiteral("length"), QStringLiteral("") });
    queue->setHeaderHidden(true);
    queue->header()->setStretchLastSection(false);
    queue->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    queue->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    queue->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    queue->setRootIsDecorated(false);
    queue->setUniformRowHeights(false);
    queue->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    queue->setTextElideMode(Qt::ElideRight);
    queueLayout->addLayout(queueButtons);
    queueLayout->addWidget(queue, 1);

    auto* dspPage = new QWidget(toolsTabs);
    dspPage->setObjectName(QStringLiteral("toolPage"));
    auto* dspLayout = new QVBoxLayout(dspPage);
    dspLayout->setContentsMargins(0, 0, 0, 0);
    dspLayout->setSpacing(6);
    auto* dspScroll = new QScrollArea(dspPage);
    dspScroll->setObjectName(QStringLiteral("dspScroll"));
    dspScroll->setWidgetResizable(true);
    dspScroll->setFrameShape(QFrame::NoFrame);
    dspScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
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
    playlistTracks = new QTreeWidget(playlistPage);
    playlistTracks->setObjectName(QStringLiteral("playlistTracks"));
    playlistTracks->setColumnCount(2);
    playlistTracks->setHeaderLabels({ QStringLiteral("track"), QStringLiteral("length") });
    playlistTracks->setHeaderHidden(true);
    playlistTracks->header()->setStretchLastSection(false);
    playlistTracks->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    playlistTracks->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    playlistTracks->setRootIsDecorated(false);
    playlistTracks->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    playlistTracks->setAcceptDrops(true);
    playlistTracks->setDefaultDropAction(Qt::CopyAction);
    playlistTracks->setDropIndicatorShown(true);
    playlistTracks->viewport()->setAcceptDrops(true);
    playlistTracks->viewport()->installEventFilter(this);
    playlistLayout->addLayout(playlistButtons);
    playlistLayout->addWidget(playlistTracks, 1);

    auto* historyPage = new QWidget(toolsTabs);
    historyPage->setObjectName(QStringLiteral("toolPage"));
    auto* historyLayout = new QVBoxLayout(historyPage);
    historyLayout->setContentsMargins(0, 0, 0, 0);
    historyLayout->setSpacing(6);
    history = new QTreeWidget(historyPage);
    history->setObjectName(QStringLiteral("history"));
    history->setColumnCount(2);
    history->setHeaderLabels({ QStringLiteral("track"), QStringLiteral("length") });
    history->setHeaderHidden(true);
    history->header()->setStretchLastSection(false);
    history->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    history->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    history->setRootIsDecorated(false);
    history->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    historyLayout->addWidget(history, 1);

    auto* vibePage = new QWidget(toolsTabs);
    vibePage->setObjectName(QStringLiteral("toolPage"));
    auto* vibeLayout = new QVBoxLayout(vibePage);
    vibeLayout->setContentsMargins(0, 0, 0, 0);
    vibeLayout->setSpacing(6);
    auto* vibeButtons = new QHBoxLayout;
    vibeButtons->setSpacing(6);
    vibeRerollButton = button(QStringLiteral("reroll"), vibePage);
    vibeRerollCount = new QSpinBox(vibePage);
    vibeRerollCount->setObjectName(QStringLiteral("vibeRerollCount"));
    vibeRerollCount->setRange(1, 999);
    vibeRerollCount->setValue(12);
    vibeRerollCount->setButtonSymbols(QAbstractSpinBox::NoButtons);
    vibeRerollCount->setMinimumWidth(34);
    vibeRerollCount->setMaximumWidth(46);
    vibeRerollCount->setFixedHeight(vibeRerollButton->minimumHeight());
    vibeButtons->addWidget(vibeRerollButton);
    vibeButtons->addWidget(vibeRerollCount);
    vibeButtons->addStretch(1);
    vibe = new QTreeWidget(vibePage);
    vibe->setObjectName(QStringLiteral("vibe"));
    vibe->setColumnCount(2);
    vibe->setHeaderLabels({ QStringLiteral("track"), QStringLiteral("length") });
    vibe->setHeaderHidden(true);
    vibe->header()->setStretchLastSection(false);
    vibe->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    vibe->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    vibe->setRootIsDecorated(false);
    vibe->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    vibeLayout->addLayout(vibeButtons);
    vibeLayout->addWidget(vibe, 1);

    auto* infoPage = new QWidget(toolsTabs);
    infoPage->setObjectName(QStringLiteral("toolPage"));
    auto* infoLayout = new QVBoxLayout(infoPage);
    infoLayout->setContentsMargins(0, 0, 0, 0);
    infoLayout->setSpacing(6);
    auto* infoScroll = new QScrollArea(infoPage);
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
    infoLayout->addWidget(infoScroll, 1);

    toolsTabs->addTab(queuePage, QStringLiteral("queue"));
    toolsTabs->addTab(playlistPage, QStringLiteral("playlists"));
    toolsTabs->addTab(dspPage, QStringLiteral("dsp"));
    toolsTabs->addTab(infoPage, QStringLiteral("info"));
    toolsTabs->addTab(historyPage, QStringLiteral("history"));
    toolsTabs->addTab(vibePage, QStringLiteral("?"));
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
    visual->setWeighting(settings->visualizerWeighting);
    visualizer = visual;
    visualizer->setVisible(settings->showVisualizer);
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
    updateButtonLayout->addWidget(updateYesButton);
    updateButtonLayout->addWidget(updateNoButton);
    updateButtonLayout->addWidget(updateAskAgainButton);
    updateButtonLayout->addStretch(1);
    updateCardLayout->addWidget(updateButtonRow);
    updateLayout->addWidget(updateCard, 0, Qt::AlignCenter);
    updateLayout->addStretch(1);
    QObject::connect(updateYesButton, &QPushButton::clicked, this, &MainWindow::installPendingUpdate);
    QObject::connect(updateNoButton, &QPushButton::clicked, this, [this] {
        if (!pendingUpdateTag.isEmpty())
        {
            QSettings().setValue(QStringLiteral("downloads/ignoredUpdateTag"), pendingUpdateTag);
        }
        hideUpdateOverlay();
    });
    QObject::connect(updateAskAgainButton, &QPushButton::clicked, this, [this] {
        hideUpdateOverlay();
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

        if (duration <= 0 || positionMs < duration / 10)
        {
            player.seek(0);
            return;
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
        if (item && column == 2)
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
        if (item)
        {
            enqueueTrackId(item->data(0, Qt::UserRole).toInt(), false);
        }
    });
    QObject::connect(history, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item, int) {
        if (item)
        {
            playTrackId(item->data(0, Qt::UserRole).toInt());
        }
    });
    QObject::connect(vibeRerollButton, &QPushButton::clicked, this, &MainWindow::populateVibe);
    QObject::connect(vibe, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item, int) {
        if (item)
        {
            playTrackId(item->data(0, Qt::UserRole).toInt());
        }
    });
    populatePlaylists();
    populateVibe();

    auto* playPauseShortcut = new QShortcut(QKeySequence(Qt::Key_Space), this);
    playPauseShortcut->setContext(Qt::ApplicationShortcut);
    QObject::connect(playPauseShortcut, &QShortcut::activated, this, &MainWindow::playSelectedOrToggle);

    updateResponsiveLayout();
}

void MainWindow::connectUi()
{
    QObject::connect(&library, &LibraryScanner::scanFinished, this, &MainWindow::populateAlbums);
    QObject::connect(&library, &LibraryScanner::scanFinished, this, &MainWindow::populateVibe);
    QObject::connect(search, &QLineEdit::textChanged, this, [this] { populateAlbums(); });
    QObject::connect(albumSort, &QComboBox::currentTextChanged, this, [this](const QString& mode) {
        settings->albumSortMode = mode;

        if (mode == QStringLiteral("absolute incomprehension"))
        {
            fetchAbsoluteAudio();
        }
        else
        {
            ++absoluteFetchGeneration;
            setAbsoluteFetching(false);
            library.setRemoteTracks({});
            populateAlbums();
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
    });
    QObject::connect(tracks->verticalScrollBar(), &QScrollBar::valueChanged, this, [this] { refreshAbsoluteTrackDownloadButtons(); });
    QObject::connect(tracks->horizontalScrollBar(), &QScrollBar::valueChanged, this, [this] { refreshAbsoluteTrackDownloadButtons(); });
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
    });
    QObject::connect(tracks, &QTreeWidget::currentItemChanged, this, [this] { refreshPlayPauseButton(); });
    QObject::connect(tracks, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item, int column) {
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
    QObject::connect(queue, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item, int column) { if (column != 2) { player.playQueueIndex(item->data(0, Qt::UserRole).toInt()); } });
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
    });
    QObject::connect(position, &QSlider::valueChanged, this, [this](int value) {
        if (seeking)
        {
            timeText->setText(QStringLiteral("%1 / %2").arg(formatDuration(value), formatDuration(player.durationMs())));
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
        else
        {
            setAbsoluteFetching(false);
        }
    });
}


QVector<int> MainWindow::sortedAlbumIndexes() const
{
    const QString mode = albumSort ? albumSort->currentText() : settings->albumSortMode;
    const bool absoluteMode = mode == QStringLiteral("absolute incomprehension");
    QVector<int> indexes = library.searchAlbums(absoluteMode ? search->text() : search->text());

    indexes.erase(std::remove_if(indexes.begin(), indexes.end(), [this, absoluteMode](int index) {
        if (index < 0 || index >= library.albums().size())
        {
            return true;
        }

        const bool remote = library.albums()[index].remoteSite;
        return absoluteMode ? !remote : remote;
    }), indexes.end());

    const auto key = [this](int index) {
        const Album& album = library.albums()[index];
        return album.displayArtist().toCaseFolded() + QChar(0x1f) + album.title.toCaseFolded();
    };

    if (mode == QStringLiteral("reverse alphabetical"))
    {
        std::sort(indexes.begin(), indexes.end(), [&](int a, int b) { return key(a) > key(b); });
    }
    else if (mode == QStringLiteral("release date"))
    {
        std::sort(indexes.begin(), indexes.end(), [&](int a, int b) {
            const Album& left = library.albums()[a];
            const Album& right = library.albums()[b];
            return std::tie(left.releaseDate, left.releaseOrder, left.title) < std::tie(right.releaseDate, right.releaseOrder, right.title);
        });
    }
    else if (mode == QStringLiteral("reverse release date") || absoluteMode)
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
    return pixmap;
}

QPixmap MainWindow::albumIconForAlbum(const Album& album)
{
    const Skin skin = SkinManager::load(settings->skinName);
    const int size = qMax(16, settings->albumCoverSize > 0 ? settings->albumCoverSize : skin.albumCoverSize);
    QPixmap art;

    if (!album.coverPath.isEmpty())
    {
        if (album.coverPath.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive) || album.coverPath.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive))
        {
            const QString full = fullCoverPathForUrl(album.coverPath);
            const QString cached = cachedCoverPathForUrl(album.coverPath);

            if (settings->absoluteCoverCache && QFileInfo::exists(full))
            {
                art.load(full);
            }
            else if (settings->absoluteCoverCache && QFileInfo::exists(cached))
            {
                art.load(cached);
            }
            else if (settings->absoluteCoverCache)
            {
                requestCoverCache(album.coverPath);
            }
        }
        else if (QFileInfo::exists(album.coverPath))
        {
            art.load(album.coverPath);
        }
    }

    if (art.isNull() && !album.remoteSite && !album.trackIds.isEmpty())
    {
        const Track* track = library.trackById(album.trackIds.first());

        if (track)
        {
            const bool allowFolderCover = album.trackIds.size() > 1 && !trackIsLooseLibraryRootFile(*track);
            art = ArtworkReader::read(track->path, 0, allowFolderCover);
        }
    }

    if (art.isNull())
    {
        return noCoverPixmap(size);
    }

    return art.scaled(size, size, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation).copy(0, 0, size, size);
}


QPixmap MainWindow::coverPixmapForTrack(const Track& track)
{
    QPixmap art;

    if (track.remoteSite && !track.coverPath.isEmpty())
    {
        const QString full = fullCoverPathForUrl(track.coverPath);
        const QString cached = cachedCoverPathForUrl(track.coverPath);

        if (settings->absoluteCoverCache && QFileInfo::exists(full))
        {
            art.load(full);
        }
        else if (settings->absoluteCoverCache && QFileInfo::exists(cached))
        {
            art.load(cached);
        }
        else if (track.coverPath.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive) || track.coverPath.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive))
        {
            requestCoverCache(track.coverPath);
        }
        else if (QFileInfo::exists(track.coverPath))
        {
            art.load(track.coverPath);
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

        art = ArtworkReader::read(track.path, 0, allowFolderCover);
    }

    return art;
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

        populateAlbums();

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
        populateTracks(selectedAlbumIndex);
        populateAlbums();
        return;
    }

    pendingAudioDownloads.insert(track->path);

    if (showOverlay)
    {
        setAbsoluteFetching(true);
    }

    QNetworkRequest request{QUrl(track->path)};
    request.setRawHeader("User-Agent", "r audio player");
    QNetworkReply* reply = network.get(request);
    QObject::connect(reply, &QNetworkReply::finished, this, [this, reply, url = track->path, target] {
        pendingAudioDownloads.remove(url);
        const QByteArray bytes = reply->readAll();
        reply->deleteLater();

        if (!bytes.isEmpty())
        {
            QFile file(target);

            if (file.open(QIODevice::WriteOnly))
            {
                file.write(bytes);
                file.close();
                const DecodedAudio decoded = AudioDecoder::decode(target);
                saveRemoteTrackDuration(url, decoded.durationMs());
            }
        }

        populateTracks(selectedAlbumIndex);
        populateAlbums();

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

    populateTracks(selectedAlbumIndex);
    populateAlbums();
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

            populateAlbums();

            if (pendingAudioDownloads.isEmpty() && pendingCoverDownloads.isEmpty())
            {
                setAbsoluteFetching(false);
            }
        });
    }

    populateTracks(selectedAlbumIndex);
    populateAlbums();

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

    populateTracks(selectedAlbumIndex);
    populateAlbums();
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

void MainWindow::updateUpdateOverlayGeometry()
{
    if (!updateOverlay || !centralWidget())
    {
        return;
    }

    updateOverlay->setGeometry(centralWidget()->rect());

    if (updateCard)
    {
        const int width = qBound(320, int(updateOverlay->width() * 0.88), 940);
        updateCard->setMaximumWidth(width);
        updateCard->setMinimumWidth(qMin(width, 320));

        if (updateOverlayLabel)
        {
            const int textWidth = qMax(140, width - 48);
            updateOverlayLabel->setMaximumWidth(textWidth);
            QFont font = updateCard->font();
            const int basePoint = font.pointSize() > 0 ? font.pointSize() : 11;
            const int maxHeight = qMax(48, qMin(132, int(updateOverlay->height() * 0.22)));

            for (int point = basePoint; point >= 8; --point)
            {
                font.setPointSize(point);
                QFontMetrics metrics(font);
                const QRect textRect = metrics.boundingRect(QRect(0, 0, textWidth, 1000), Qt::TextWordWrap | Qt::AlignCenter, updateOverlayLabel->text());

                if (textRect.width() <= textWidth && textRect.height() <= maxHeight)
                {
                    break;
                }
            }

            updateOverlayLabel->setFont(font);
        }

        if (updateReleaseNotesScroll && updateReleaseNotesLabel)
        {
            const int notesWidth = qMax(140, width - 48);
            const int notesHeight = qBound(80, int(updateOverlay->height() * 0.28), 260);
            updateReleaseNotesScroll->setMaximumWidth(notesWidth);
            updateReleaseNotesScroll->setMinimumWidth(qMin(notesWidth, 280));
            updateReleaseNotesScroll->setMaximumHeight(notesHeight);
            updateReleaseNotesLabel->setMaximumWidth(qMax(120, notesWidth - 18));
            QFont notesFont = updateCard->font();
            const int notesPoint = notesFont.pointSize() > 0 ? notesFont.pointSize() : 10;
            notesFont.setPointSize(qMax(8, notesPoint - 1));
            updateReleaseNotesLabel->setFont(notesFont);
        }
    }

    if (updateOverlay->isVisible())
    {
        updateOverlay->raise();
    }
}

void MainWindow::setUpdateBackdropBlur(bool enabled)
{
    QWidget* root = centralWidget();

    if (!root)
    {
        return;
    }

    const QList<QWidget*> widgets = root->findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly);

    for (QWidget* widget : widgets)
    {
        if (!widget || widget == updateOverlay || widget == fetchingOverlay)
        {
            continue;
        }

        if (enabled)
        {
            if (widget->property("updateBlurEffect").toBool() || widget->graphicsEffect())
            {
                continue;
            }

            auto* blur = new QGraphicsBlurEffect(widget);
            blur->setBlurRadius(12);
            widget->setGraphicsEffect(blur);
            widget->setProperty("updateBlurEffect", true);
        }
        else if (widget->property("updateBlurEffect").toBool())
        {
            widget->setGraphicsEffect(nullptr);
            widget->setProperty("updateBlurEffect", false);
        }
    }
}

void MainWindow::hideUpdateOverlay()
{
    if (updateOverlay)
    {
        updateOverlay->hide();
    }

    if (updateDownloadProgress)
    {
        updateDownloadProgress->hide();
        updateDownloadProgress->setRange(0, 100);
        updateDownloadProgress->setValue(0);
    }

    if (updateReleaseNotesScroll)
    {
        updateReleaseNotesScroll->hide();
    }

    setUpdateBackdropBlur(false);
}

void MainWindow::showUpdateOverlay(const QString& tag, const QString& name, const QString& url, const QString& notes)
{
#if defined(Q_OS_WIN)
    if (!updateOverlay || !updateOverlayLabel)
    {
        return;
    }

    pendingUpdateTag = tag;
    pendingUpdateAssetName = name;
    pendingUpdateAssetUrl = url;
    pendingUpdateNotes = notes.trimmed();
    const QString versionText = tag.trimmed().isEmpty() ? QStringLiteral("a newer version") : QStringLiteral("version %1").arg(tag.trimmed());
    updateOverlayLabel->setText(QStringLiteral("%1 is available; install it now?").arg(versionText));
    if (updateReleaseNotesLabel && updateReleaseNotesScroll)
    {
        QString noteText = pendingUpdateNotes;
        noteText.replace(QChar(0x2014), QLatin1Char('-'));
        noteText.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
        noteText.replace(QLatin1Char('\r'), QLatin1Char('\n'));
        updateReleaseNotesLabel->setText(noteText.isEmpty() ? QString() : QStringLiteral("release notes:\n\n%1").arg(noteText));
        updateReleaseNotesScroll->setVisible(!noteText.isEmpty());
    }
    if (updateDownloadProgress)
    {
        updateDownloadProgress->hide();
        updateDownloadProgress->setRange(0, 100);
        updateDownloadProgress->setValue(0);
    }
    updateYesButton->setEnabled(!pendingUpdateAssetUrl.isEmpty());
    updateNoButton->setEnabled(true);
    updateAskAgainButton->setEnabled(true);
    updateYesButton->setToolTip(pendingUpdateAssetUrl.isEmpty() ? QStringLiteral("no release zip was found") : QString());
    updateUpdateOverlayGeometry();
    setUpdateBackdropBlur(true);
    updateOverlay->show();
    updateOverlay->raise();
#else
    Q_UNUSED(tag)
    Q_UNUSED(name)
    Q_UNUSED(url)
    Q_UNUSED(notes)
#endif
}

void MainWindow::checkForUpdates()
{
#if defined(Q_OS_WIN)
    if (!settings || !settings->checkForUpdates)
    {
        return;
    }

    QNetworkRequest request{QUrl(QStringLiteral("https://api.github.com/repos/rshcgh/r-audio-player/releases/latest"))};
    request.setRawHeader("User-Agent", "r-audio-player");
    QNetworkReply* reply = network.get(request);
    QObject::connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();

        if (reply->error() != QNetworkReply::NoError)
        {
            return;
        }

        const QJsonDocument doc = QJsonDocument::fromJson(reply->readAll());
        const QJsonObject root = doc.object();
        const QString tag = root.value(QStringLiteral("tag_name")).toString();
        const QString notes = root.value(QStringLiteral("body")).toString();
        const QString local = appVersionText();

        if (!remoteVersionIsNewer(tag, local))
        {
            return;
        }

        if (normalizedUpdateTag(QSettings().value(QStringLiteral("downloads/ignoredUpdateTag")).toString()) == normalizedUpdateTag(tag))
        {
            return;
        }

        QString assetName;
        QString assetUrl;
        const QJsonArray assets = root.value(QStringLiteral("assets")).toArray();

        for (const QJsonValue& value : assets)
        {
            const QJsonObject asset = value.toObject();
            const QString name = asset.value(QStringLiteral("name")).toString();
            const QString url = asset.value(QStringLiteral("browser_download_url")).toString();
            const QString lower = name.toLower();

            if (url.isEmpty() || !lower.endsWith(QStringLiteral(".zip")))
            {
                continue;
            }

            if (assetUrl.isEmpty() || lower.contains(QStringLiteral("windows")) || lower.contains(QStringLiteral("win")))
            {
                assetName = name;
                assetUrl = url;
            }

            if (lower.contains(QStringLiteral("windows")) || lower.contains(QStringLiteral("win")))
            {
                break;
            }
        }

        showUpdateOverlay(tag, assetName, assetUrl, notes);
    });
#endif
}

void MainWindow::installPendingUpdate()
{
#if defined(Q_OS_WIN)
    if (pendingUpdateAssetUrl.isEmpty())
    {
        hideUpdateOverlay();
        QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/rshcgh/r-audio-player/releases/latest")));
        return;
    }

    if (updateYesButton)
    {
        updateYesButton->setEnabled(false);
    }

    if (updateNoButton)
    {
        updateNoButton->setEnabled(false);
    }

    if (updateAskAgainButton)
    {
        updateAskAgainButton->setEnabled(false);
    }

    if (updateDownloadProgress)
    {
        updateDownloadProgress->setRange(0, 100);
        updateDownloadProgress->setValue(0);
        updateDownloadProgress->show();
    }

    const QString updateDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/updates");
    QDir().mkpath(updateDir);
    const QString safeName = pendingUpdateAssetName.isEmpty() ? QStringLiteral("r_audio_player_update.zip") : QFileInfo(pendingUpdateAssetName).fileName();
    const QString zipPath = QDir(updateDir).filePath(safeName);
    QFile::remove(zipPath);
    QNetworkRequest request{QUrl(pendingUpdateAssetUrl)};
    request.setRawHeader("User-Agent", "r-audio-player");
    QNetworkReply* reply = network.get(request);
    QObject::connect(reply, &QNetworkReply::downloadProgress, this, [this](qint64 received, qint64 total) {
        if (!updateDownloadProgress)
        {
            return;
        }

        if (total <= 0)
        {
            updateDownloadProgress->setRange(0, 0);
            return;
        }

        updateDownloadProgress->setRange(0, 100);
        updateDownloadProgress->setValue(int((received * 100) / total));
    });
    QObject::connect(reply, &QNetworkReply::finished, this, [this, reply, zipPath, updateDir] {
        reply->deleteLater();

        if (reply->error() != QNetworkReply::NoError)
        {
            if (updateOverlayLabel)
            {
                updateOverlayLabel->setText(QStringLiteral("update download failed: %1").arg(reply->errorString()));
            }

            if (updateDownloadProgress)
            {
                updateDownloadProgress->hide();
            }

            if (updateNoButton)
            {
                updateNoButton->setEnabled(true);
            }

            if (updateAskAgainButton)
            {
                updateAskAgainButton->setEnabled(true);
            }

            return;
        }

        QFile file(zipPath);

        if (!file.open(QIODevice::WriteOnly))
        {
            if (updateOverlayLabel)
            {
                updateOverlayLabel->setText(QStringLiteral("could not save update zip"));
            }

            if (updateDownloadProgress)
            {
                updateDownloadProgress->hide();
            }

            if (updateNoButton)
            {
                updateNoButton->setEnabled(true);
            }

            if (updateAskAgainButton)
            {
                updateAskAgainButton->setEnabled(true);
            }

            return;
        }

        file.write(reply->readAll());
        file.close();
        const QString targetDir = QCoreApplication::applicationDirPath();
        const QString exePath = QCoreApplication::applicationFilePath();
        const QString extractDir = QDir(updateDir).filePath(QStringLiteral("extracted"));
        const QString scriptPath = QDir(updateDir).filePath(QStringLiteral("apply-update.ps1"));
        QFile script(scriptPath);

        if (!script.open(QIODevice::WriteOnly | QIODevice::Text))
        {
            if (updateOverlayLabel)
            {
                updateOverlayLabel->setText(QStringLiteral("could not write update script"));
            }

            if (updateDownloadProgress)
            {
                updateDownloadProgress->hide();
            }

            if (updateNoButton)
            {
                updateNoButton->setEnabled(true);
            }

            if (updateAskAgainButton)
            {
                updateAskAgainButton->setEnabled(true);
            }

            return;
        }

        QTextStream out(&script);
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
        script.close();

        if (updateOverlayLabel)
        {
            updateOverlayLabel->setText(QStringLiteral("installing update ..."));
        }

        if (updateDownloadProgress)
        {
            updateDownloadProgress->setRange(0, 100);
            updateDownloadProgress->setValue(100);
        }

        QProcess::startDetached(QStringLiteral("powershell.exe"), QStringList{ QStringLiteral("-NoProfile"), QStringLiteral("-ExecutionPolicy"), QStringLiteral("Bypass"), QStringLiteral("-File"), QDir::toNativeSeparators(scriptPath) });
        QCoreApplication::quit();
    });
#endif
}

void MainWindow::fetchAbsoluteAudio()
{
    const int token = ++absoluteFetchGeneration;
    setAbsoluteFetching(true);
    library.setRemoteTracks({});
    populateAlbums();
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

void MainWindow::updateNowPlayingChipForSkin(const Skin& skin)
{
    if (!nowPlaying)
    {
        return;
    }

    const bool active = !settings->backgroundImagePath.isEmpty() && QFileInfo::exists(settings->backgroundImagePath);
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
    const bool albumUpdates = albums->updatesEnabled();
    const bool trackUpdates = tracks->updatesEnabled();
    albums->setUpdatesEnabled(false);
    tracks->setUpdatesEnabled(false);
    albums->clear();
    tracks->clear();
    const QVector<int> indexes = sortedAlbumIndexes();
    int restoreRow = -1;

    QSet<QString> visibleAlbumKeys;
    const bool absoluteMode = (albumSort ? albumSort->currentText() : settings->albumSortMode) == QStringLiteral("absolute incomprehension");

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
        QString visibleTitle = album.title.toCaseFolded().simplified();
        visibleTitle.replace(QRegularExpression(QStringLiteral("\\s+")), QStringLiteral(" "));
        QString visibleArtist = album.displayArtist().toCaseFolded().simplified();
        visibleArtist.replace(QRegularExpression(QStringLiteral("\\s+")), QStringLiteral(" "));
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
            auto* row = new QWidget(albums->viewport());
            row->setObjectName(QStringLiteral("absoluteAlbumRow"));
            auto* layout = new QHBoxLayout(row);
            layout->setContentsMargins(4, 3, 4, 3);
            layout->setSpacing(6);

            if (settings->showAlbumCovers)
            {
                auto* icon = new QLabel(row);
                icon->setObjectName(QStringLiteral("absoluteAlbumIcon"));
                const int size = qBound(16, settings->albumCoverSize, 96);
                icon->setFixedSize(size, size);
                icon->setPixmap(albumIconForAlbum(album).scaled(size, size, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation));
                icon->setAlignment(Qt::AlignCenter);
                layout->addWidget(icon);
            }

            auto* label = new ElidedLabel(albumTitleText(album), row);
            label->setObjectName(QStringLiteral("absoluteAlbumLabel"));
            label->setTextInteractionFlags(Qt::NoTextInteraction);
            label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
            label->setMinimumWidth(0);
            label->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
            layout->addWidget(label, 1);
            const bool downloaded = remoteAlbumDownloaded(album);
            auto* download = new QPushButton(row);
            tuneAbsoluteDownloadButton(download, downloaded);
            layout->addWidget(download, 0, Qt::AlignRight | Qt::AlignVCenter);
            const int rowHeight = qMax(settings->showAlbumCovers ? qBound(16, settings->albumCoverSize, 96) : 0, download->height()) + 6;
            row->setFixedHeight(rowHeight);
            item->setSizeHint(QSize(1, rowHeight));
            albums->setItemWidget(item, row);
            QObject::connect(download, &QPushButton::clicked, this, [this, albumIndex] { toggleAbsoluteAlbumDownload(albumIndex); });
        }
        else
        {
            item->setText(albumTitleText(album));

            if (settings->showAlbumCovers)
            {
                item->setIcon(QIcon(albumIconForAlbum(album)));
            }
        }

        if (albumIndex == keepAlbum)
        {
            restoreRow = albums->count() - 1;
        }
    }

    if (restoreRow >= 0)
    {
        const QSignalBlocker block(albums);
        albums->setCurrentRow(restoreRow);
        populateTracks(keepAlbum);
    }
    else
    {
        selectedAlbumIndex = -1;
    }

    albums->setUpdatesEnabled(albumUpdates);
    tracks->setUpdatesEnabled(trackUpdates);

    if (absoluteMode)
    {
        albums->doItemsLayout();
        refreshAbsoluteAlbumDownloadButtons();
        auto refreshRows = [this] {
            if (albumSort && albumSort->currentText() == QStringLiteral("absolute incomprehension"))
            {
                refreshAbsoluteAlbumDownloadButtons();
            }
        };
        QTimer::singleShot(0, this, refreshRows);
        QTimer::singleShot(25, this, refreshRows);
        QTimer::singleShot(100, this, refreshRows);
    }
}

void MainWindow::populateTracks(int albumIndex)
{
    const bool updates = tracks->updatesEnabled();
    tracks->setUpdatesEnabled(false);
    tracks->clear();
    selectedAlbumIndex = albumIndex;

    const QVector<int> ids = library.searchTracksInAlbum(albumIndex, search->text());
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
        item->setTextAlignment(2, Qt::AlignLeft | Qt::AlignVCenter);
        item->setTextAlignment(3, Qt::AlignLeft | Qt::AlignVCenter);
        item->setData(0, Qt::UserRole, id);

        if (track->remoteSite)
        {
            item->setData(3, Qt::UserRole, true);
        }
    }

    refreshAbsoluteTrackDownloadButtons();

    refreshTrackHeader();
    tracks->setUpdatesEnabled(updates);

    if (currentTrackId >= 0)
    {
        syncCurrentTrackSelection(currentTrackId);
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

    for (int i = 0; i < items.size(); ++i)
    {
        const Track& track = items[i];
        auto* item = new QTreeWidgetItem(queue);
        item->setText(0, QStringLiteral("%1. %2 - %3").arg(i + 1).arg(track.displayArtist(), track.title));
        item->setText(1, formatDuration(track.durationMs));
        item->setText(2, QStringLiteral("x"));
        item->setTextAlignment(2, Qt::AlignCenter);
        item->setData(0, Qt::UserRole, i);
    }
}

void MainWindow::selectAlbum(int albumIndex)
{
    populateTracks(albumIndex);
    refreshPlayPauseButton();
}

void MainWindow::playTrackId(int id, bool fillAutoplayQueue)
{
    const Track* track = library.trackById(id);

    if (!track)
    {
        return;
    }

    currentTrackId = id;
    player.clearQueue();
    player.playNow(playableTrack(*track));
    if (fillAutoplayQueue)
    {
        ensureAutoplayQueue();
    }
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
    const bool activeBackground = !settings->backgroundImagePath.isEmpty() && QFileInfo::exists(settings->backgroundImagePath);
    setProperty("backgroundBlur", activeBackground && activeSkin.backgroundBlurRadius > 0);
    setProperty("backgroundBlurRadius", activeSkin.backgroundBlurRadius);
    refreshBackground(this);
    SettingsDialog dialog(*settings, this);
    dialog.setProperty("backgroundBlur", activeBackground && activeSkin.backgroundBlurRadius > 0);
    dialog.setProperty("backgroundBlurRadius", activeSkin.backgroundBlurRadius);
    QObject::connect(&dialog, &SettingsDialog::skinPreviewRequested, this, [this](const QString& name) {
        const Skin preview = SkinManager::load(name);
        const bool active = !settings->backgroundImagePath.isEmpty() && QFileInfo::exists(settings->backgroundImagePath);
        setProperty("backgroundBlur", active && preview.backgroundBlurRadius > 0);
        setProperty("backgroundBlurRadius", preview.backgroundBlurRadius);
        SkinManager::apply(preview, active);
        updateNowPlayingChipForSkin(preview);
        refreshCurrentTrackPresentation();
        refreshBackground(this);
    });
    QObject::connect(&dialog, &SettingsDialog::rescanRequested, this, &MainWindow::scanLibrary);
    QObject::connect(&dialog, &SettingsDialog::lowEndRestartRequested, this, [this](bool saveMode) {
        settings->lowEndSaveMode = saveMode;
        settings->savedInterfaceMode = saveMode ? QStringLiteral("lowend") : QStringLiteral("gui");
        settings->save();
        qApp->setProperty("restartLowEndMode", true);
        qApp->quit();
    });
    QObject::connect(&dialog, &SettingsDialog::backgroundPreviewRequested, this, [this](const QString& path, bool fill) {
        const QString oldPath = settings->backgroundImagePath;
        const bool oldFill = settings->fillBackground;
        settings->backgroundImagePath = path;
        settings->fillBackground = fill;
        applySkinAndBackground();
        settings->backgroundImagePath = oldPath;
        settings->fillBackground = oldFill;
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

    if (dialog.exec() == QDialog::Accepted)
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
    const Track restoreTrack = player.currentTrack();
    const qint64 restorePosition = player.positionMs();
    const PlaybackEngine::State restoreState = player.state();
    const bool restoreActive = outputChanged && !restoreTrack.path.isEmpty() && (restoreState == PlaybackEngine::State::Playing || restoreState == PlaybackEngine::State::Paused);

    if (downloadLocationChanged)
    {
        migrateAbsoluteDownloads(*settings, value);
    }

    *settings = value;
    settings->save();
    player.setDspSettings(settings->dsp);
    player.setVolume(settings->volume);
    player.setQueuePlaybackEnabled(settings->autoplay);
    player.setOutputConfig(settings->outputDeviceName, settings->outputSampleRate, settings->outputChannels);
#if defined(Q_OS_WIN)
    if (checkUpdatesChanged && settings->checkForUpdates)
    {
        QTimer::singleShot(0, this, &MainWindow::checkForUpdates);
    }
#endif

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
    updateResponsiveLayout();
}

void MainWindow::updatePlaybackState(PlaybackEngine::State state)
{
    if (state == PlaybackEngine::State::Stopped)
    {
        currentTrackId = -1;
        currentCover = QPixmap();
        refreshInfoTab(Track{});
        refreshCurrentTrackPresentation();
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
        playPause->setText(QStringLiteral("play"));
        return;
    }

    if (selectedAlbumIndex >= 0 && selectedAlbumIndex < library.albums().size() && !library.albums()[selectedAlbumIndex].trackIds.contains(currentTrackId))
    {
        playPause->setText(QStringLiteral("play"));
        return;
    }

    playPause->setText(currentState == PlaybackEngine::State::Playing ? QStringLiteral("pause") : QStringLiteral("play"));
}

void MainWindow::updateNowPlaying(const Track& track)
{
    currentTrackId = track.id;
    scrobbledCurrentTrack = false;
    currentCover = coverPixmapForTrack(track);
    syncCurrentTrackSelection(track.id);

    if (history && track.id >= 0)
    {
        auto* item = new QTreeWidgetItem(history);
        item->setText(0, QStringLiteral("%1 - %2").arg(track.displayArtist(), track.title));
        item->setText(1, formatDuration(displayDurationMs(track)));
        item->setData(0, Qt::UserRole, track.id);
        history->scrollToBottom();
    }

    refreshInfoTab(track);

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
        visualizer->setVisible(settings->showVisualizer && !track.path.isEmpty() && player.state() != PlaybackEngine::State::Stopped);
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

    if (currentCover.isNull())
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
        visualizer->setVisible(settings->showVisualizer);
    }

    nowPlaying->setVisible(showText);
    nowPlaying->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    nowPlaying->setMinimumWidth(0);
    nowPlaying->setText(showText ? nowPlayingText(track) : QString());
    refreshNowPlayingBalance();
    nowPlaying->updateGeometry();
    nowPlaying->update();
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

    auto* dialog = new QDialog(this);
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
    const bool active = !settings->backgroundImagePath.isEmpty() && QFileInfo::exists(settings->backgroundImagePath);
    const Skin skin = SkinManager::load(settings->skinName);
    SkinManager::apply(skin, active);

    updateNowPlayingChipForSkin(skin);

    const bool animated = active && animatedBackgroundPath(settings->backgroundImagePath);
    const bool blur = active && !animated && skin.backgroundBlurRadius > 0;

    for (QWidget* widget : qApp->topLevelWidgets())
    {
        widget->setProperty("backgroundBlur", blur);
        widget->setProperty("backgroundBlurRadius", blur ? skin.backgroundBlurRadius : 0);
        refreshBackground(widget);
    }
}

void MainWindow::refreshBackground(QWidget* target) const
{
    const QString path = settings->backgroundImagePath;
    const bool active = !path.isEmpty() && QFileInfo::exists(path);
    updateBackgroundFilter(target, active ? path : QString(), settings->fillBackground);
}

void MainWindow::populateVibe()
{
    if (!vibe)
    {
        return;
    }

    vibe->clear();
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

    const int requested = vibeRerollCount ? vibeRerollCount->value() : 12;
    const int count = qMin(requested, ids.size());

    for (int i = 0; i < count; ++i)
    {
        const Track* track = library.trackById(ids[i]);

        if (!track)
        {
            continue;
        }

        auto* item = new QTreeWidgetItem(vibe);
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
    QTimer::singleShot(0, this, [this] {
        updateResponsiveLayout();
        refreshToolButtonLabels();
        refreshNowPlayingBalance();
        updateFetchingOverlayGeometry();
        updateUpdateOverlayGeometry();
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
    button->setFont(font);
    button->setText(text);
    button->setToolTip(full);
    button->setObjectName(QStringLiteral("absoluteDownloadButton"));
    button->setFixedHeight(qMax(30, metrics.height() + 14));
    button->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    button->setFixedWidth(targetWidth);
    button->updateGeometry();
}

void MainWindow::refreshAbsoluteAlbumDownloadButtons()
{
    if (!albums)
    {
        return;
    }

    const bool absoluteMode = albumSort && albumSort->currentText() == QStringLiteral("absolute incomprehension");
    const int viewportWidth = albums->viewport() ? albums->viewport()->width() : albums->width();

    for (int rowIndex = 0; rowIndex < albums->count(); ++rowIndex)
    {
        QListWidgetItem* item = albums->item(rowIndex);
        QWidget* row = item ? albums->itemWidget(item) : nullptr;

        if (!row)
        {
            continue;
        }

        for (QPushButton* button : row->findChildren<QPushButton*>(QStringLiteral("absoluteDownloadButton")))
        {
            tuneAbsoluteDownloadButton(button, button->toolTip() == QStringLiteral("remove"));
        }

        int rowHeight = qMax(row->fontMetrics().height() + 12, 30);

        for (QLabel* icon : row->findChildren<QLabel*>(QStringLiteral("absoluteAlbumIcon")))
        {
            rowHeight = qMax(rowHeight, icon->height() + 6);
        }

        for (QPushButton* button : row->findChildren<QPushButton*>(QStringLiteral("absoluteDownloadButton")))
        {
            rowHeight = qMax(rowHeight, button->height() + 6);
        }

        row->setFixedHeight(rowHeight);
        item->setSizeHint(QSize(qMax(1, viewportWidth), rowHeight));
        row->updateGeometry();
    }

    albums->doItemsLayout();

    for (int rowIndex = 0; rowIndex < albums->count(); ++rowIndex)
    {
        QListWidgetItem* item = albums->item(rowIndex);
        QWidget* row = item ? albums->itemWidget(item) : nullptr;

        if (!row)
        {
            continue;
        }

        const QRect rect = albums->visualItemRect(item);

        if (rect.isValid())
        {
            row->setGeometry(rect);
            row->raise();
        }
    }

    if (absoluteMode && albums->viewport())
    {
        albums->viewport()->update();
    }
}

void MainWindow::refreshAbsoluteTrackDownloadButtons()
{
    if (!tracks || !tracks->viewport())
    {
        return;
    }

    QWidget* viewport = tracks->viewport();
    QHash<int, QPushButton*> buttons;

    for (QPushButton* button : viewport->findChildren<QPushButton*>(QStringLiteral("absoluteDownloadButton")))
    {
        const int id = button->property("trackId").toInt();

        if (button->property("trackActionButton").toBool() && id >= 0)
        {
            buttons.insert(id, button);
        }
    }

    QSet<int> used;
    int actionWidth = 0;

    for (int row = 0; row < tracks->topLevelItemCount(); ++row)
    {
        QTreeWidgetItem* item = tracks->topLevelItem(row);

        if (!item || !item->data(3, Qt::UserRole).toBool())
        {
            continue;
        }

        const int id = item->data(0, Qt::UserRole).toInt();
        const Track* track = library.trackById(id);

        if (!track || !track->remoteSite)
        {
            item->setText(3, QString());
            continue;
        }

        QPushButton* button = buttons.value(id, nullptr);

        if (!button)
        {
            button = new QPushButton(viewport);
            button->setObjectName(QStringLiteral("absoluteDownloadButton"));
            button->setProperty("trackActionButton", true);
            button->setProperty("trackId", id);
            button->setCursor(Qt::PointingHandCursor);
            QObject::connect(button, &QPushButton::clicked, this, [this, button] {
                toggleAbsoluteTrackDownload(button->property("trackId").toInt());
            });
        }

        tuneAbsoluteDownloadButton(button, remoteTrackDownloaded(*track));
        button->setProperty("trackId", id);
        item->setText(3, QString());
        item->setToolTip(3, button->toolTip());

        const int rowHeight = qMax(tracks->fontMetrics().height() + 12, button->height() + 6);
        item->setSizeHint(0, QSize(1, rowHeight));
        item->setSizeHint(1, QSize(1, rowHeight));
        item->setSizeHint(2, QSize(1, rowHeight));
        item->setSizeHint(3, QSize(button->width() + 12, rowHeight));
        actionWidth = qMax(actionWidth, button->width() + 12);
        used.insert(id);
    }

    for (auto it = buttons.cbegin(); it != buttons.cend(); ++it)
    {
        if (!used.contains(it.key()))
        {
            it.value()->deleteLater();
        }
    }

    if (actionWidth > 0)
    {
        tracks->setColumnWidth(3, actionWidth);
        tracks->header()->resizeSection(3, actionWidth);
    }
    else
    {
        tracks->setColumnWidth(3, 0);
        tracks->header()->resizeSection(3, 0);
    }

    const int actionLeft = tracks->columnViewportPosition(3);
    const QRect viewportRect = viewport->rect();

    for (QPushButton* button : viewport->findChildren<QPushButton*>(QStringLiteral("absoluteDownloadButton")))
    {
        if (!button->property("trackActionButton").toBool())
        {
            continue;
        }

        const int id = button->property("trackId").toInt();
        QTreeWidgetItem* match = nullptr;

        for (int row = 0; row < tracks->topLevelItemCount(); ++row)
        {
            QTreeWidgetItem* item = tracks->topLevelItem(row);

            if (item && item->data(0, Qt::UserRole).toInt() == id)
            {
                match = item;
                break;
            }
        }

        if (!match || actionWidth <= 0)
        {
            button->hide();
            continue;
        }

        const QRect rowRect = tracks->visualItemRect(match);

        if (!rowRect.isValid() || rowRect.bottom() < 0 || rowRect.top() > viewportRect.bottom())
        {
            button->hide();
            continue;
        }

        const int x = actionLeft + (actionWidth - button->width()) / 2;
        const int y = rowRect.top() + (rowRect.height() - button->height()) / 2;
        button->setGeometry(x, y, button->width(), button->height());
        button->show();
        button->raise();
    }

    viewport->update();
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
    tracks->headerItem()->setTextAlignment(2, Qt::AlignLeft | Qt::AlignVCenter);
    tracks->headerItem()->setTextAlignment(3, Qt::AlignLeft | Qt::AlignVCenter);
    refreshAbsoluteTrackDownloadButtons();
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

        if (type == QEvent::Resize || type == QEvent::Show || type == QEvent::LayoutRequest || type == QEvent::Move || type == QEvent::Polish)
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

                    refreshToolButtonLabels();
                    refreshAbsoluteTrackDownloadButtons();
                });
            }
        }
    }

    if (tracks && watched == tracks->viewport())
    {
        const QEvent::Type type = event->type();

        if (type == QEvent::Resize || type == QEvent::Show || type == QEvent::LayoutRequest || type == QEvent::Paint || type == QEvent::Wheel)
        {
            if (!property("absoluteTrackRefreshQueued").toBool())
            {
                setProperty("absoluteTrackRefreshQueued", true);
                QTimer::singleShot(0, this, [this] {
                    setProperty("absoluteTrackRefreshQueued", false);
                    refreshAbsoluteTrackDownloadButtons();
                });
            }
        }
    }

    if (playlistTracks && watched == playlistTracks->viewport())
    {
        if (event->type() == QEvent::DragEnter || event->type() == QEvent::DragMove)
        {
            auto* dragEvent = static_cast<QDragMoveEvent*>(event);

            if (dragEvent->source() == albums || dragEvent->source() == tracks)
            {
                dragEvent->acceptProposedAction();
                return true;
            }
        }
        else if (event->type() == QEvent::Drop)
        {
            auto* dropEvent = static_cast<QDropEvent*>(event);

            if (dropEvent->source() == albums || dropEvent->source() == tracks)
            {
                appendTracksToSelectedPlaylist(tracksFromPlaylistDrop(dropEvent));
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
        playTrackId(id);
        return;
    }

    if (id < 0 && selectedAlbumIndex >= 0)
    {
        const QVector<int> ids = library.searchTracksInAlbum(selectedAlbumIndex, QString());

        if (!ids.isEmpty() && ids.first() != currentTrackId)
        {
            playTrackId(ids.first());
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

    for (int id : orderedSelectedTrackIds())
    {
        const Track* track = library.trackById(id);

        if (track && !seen.contains(id))
        {
            result << *track;
            seen.insert(id);
        }
    }

    return result;
}

void MainWindow::appendTracksToSelectedPlaylist(const QVector<Track>& tracksToAdd)
{
    if (tracksToAdd.isEmpty())
    {
        return;
    }

    const QString path = selectedPlaylistPath();

    if (path.isEmpty())
    {
        return;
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

void MainWindow::playTracks(const QVector<Track>& items)
{
    if (items.isEmpty())
    {
        return;
    }

    player.clearQueue();
    playTrackId(items.first().id, false);

    for (int i = 1; i < items.size(); ++i)
    {
        enqueueTrackId(items[i].id, false);
    }
}

QString MainWindow::playlistDir() const
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/playlists");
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
    QFile file(selectedPlaylistPath());

    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        playlistTracks->setUpdatesEnabled(true);
        playlistTracks->viewport()->update();
        return;
    }

    while (!file.atEnd())
    {
        const QString line = QString::fromUtf8(file.readLine()).trimmed();

        if (line.isEmpty() || line.startsWith(QLatin1Char('#')))
        {
            continue;
        }

        const Track track = trackForPath(line);

        if (track.id < 0)
        {
            continue;
        }

        auto* item = new QTreeWidgetItem(playlistTracks);
        item->setText(0, QStringLiteral("%1 - %2").arg(track.displayArtist(), track.title));
        item->setText(1, formatDuration(displayDurationMs(track)));
        item->setData(0, Qt::UserRole, track.id);
    }

    playlistTracks->setUpdatesEnabled(true);
    playlistTracks->viewport()->update();
    playlistTracks->updateGeometry();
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
