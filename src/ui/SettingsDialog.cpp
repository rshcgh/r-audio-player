#include "ui/SettingsDialog.h"
#include "app/BackgroundImage.h"
#include "app/PortablePaths.h"

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAbstractSpinBox>
#include <QDoubleSpinBox>
#include <QApplication>
#include <QBrush>
#include <QCryptographicHash>
#include <QCoreApplication>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFileDevice>
#include <QFormLayout>
#include <QFrame>
#include <QFont>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPalette>
#include <QLabel>
#include <QMap>
#include <QMessageBox>
#include <QMovie>
#include <QEvent>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QProcess>
#include <QScreen>
#include <QScrollArea>
#include <QSettings>
#include <QGuiApplication>
#include <QSizePolicy>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QTextBrowser>
#include <QTextEdit>
#include <QTextStream>
#include <QTimer>
#include <QUrlQuery>
#include <QVBoxLayout>

#include <algorithm>

#include "app/ReleaseNotes.h"
#include "app/Skin.h"
#include "audio/LyricsSync.h"
#include "audio/PlaybackEngine.h"

namespace
{
    constexpr const char* lastfmKey = "73141291e72e8cd841e0fbe8937b5b85";
    constexpr const char* lastfmSecret = "4859b947234fcddff386febc1f73b579";

    QString portableChildPath(const QString& name)
    {
        return QDir(PortablePaths::rootDir()).filePath(name);
    }

    QString powerShellLiteral(QString value)
    {
        value.replace(QLatin1Char('\''), QStringLiteral("''"));
        return QStringLiteral("'%1'").arg(value);
    }

    QString shellLiteral(QString value)
    {
        value.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
        return QStringLiteral("'%1'").arg(value);
    }

    bool removePortablePath(const QString& path)
    {
        const QFileInfo info(path);

        if (!info.exists())
        {
            return false;
        }

        if (info.isDir())
        {
            return QDir(path).removeRecursively();
        }

        return QFile::remove(path);
    }

    bool schedulePortablePathDeletion(const QStringList& paths, bool restartApp = false)
    {
        const QString root = PortablePaths::rootDir();
        const QString exe = QCoreApplication::applicationFilePath();
        const qint64 pid = QCoreApplication::applicationPid();
#ifdef Q_OS_WIN
        const QString scriptPath = QDir(root).filePath(QStringLiteral("delete-app-data.ps1"));
        QFile script(scriptPath);

        if (!script.open(QIODevice::WriteOnly | QIODevice::Text))
        {
            return false;
        }

        QTextStream out(&script);
        out << QStringLiteral("$ErrorActionPreference='SilentlyContinue'\n");
        out << QStringLiteral("Wait-Process -Id %1\n").arg(pid);
        out << QStringLiteral("Start-Sleep -Milliseconds 250\n");

        for (const QString& path : paths)
        {
            out << QStringLiteral("Remove-Item -LiteralPath %1 -Recurse -Force\n").arg(powerShellLiteral(QDir::toNativeSeparators(path)));
        }

        if (restartApp)
        {
            out << QStringLiteral("Start-Process -FilePath %1\n").arg(powerShellLiteral(QDir::toNativeSeparators(exe)));
        }

        out << QStringLiteral("Remove-Item -LiteralPath $MyInvocation.MyCommand.Path -Force\n");
        script.close();
        return QProcess::startDetached(QStringLiteral("powershell.exe"), QStringList{ QStringLiteral("-NoProfile"), QStringLiteral("-ExecutionPolicy"), QStringLiteral("Bypass"), QStringLiteral("-WindowStyle"), QStringLiteral("Hidden"), QStringLiteral("-File"), scriptPath });
#else
        const QString scriptPath = QDir(root).filePath(QStringLiteral("delete-app-data.sh"));
        QFile script(scriptPath);

        if (!script.open(QIODevice::WriteOnly | QIODevice::Text))
        {
            return false;
        }

        QTextStream out(&script);
        out << QStringLiteral("#!/bin/sh\n");
        out << QStringLiteral("while kill -0 %1 2>/dev/null; do sleep 0.25; done\n").arg(pid);
        out << QStringLiteral("sleep 0.25\n");

        for (const QString& path : paths)
        {
            out << QStringLiteral("rm -rf -- %1\n").arg(shellLiteral(path));
        }

        if (restartApp)
        {
            out << QStringLiteral("nohup %1 >/dev/null 2>&1 &\n").arg(shellLiteral(exe));
        }

        out << QStringLiteral("rm -f -- \"$0\"\n");
        script.close();
        QFile::setPermissions(scriptPath, QFile::permissions(scriptPath) | QFileDevice::ExeOwner | QFileDevice::ExeGroup | QFileDevice::ExeOther);
        return QProcess::startDetached(QStringLiteral("/bin/sh"), QStringList{ scriptPath });
#endif
    }

    QLabel* heading(const QString& text, QWidget* parent)
    {
        auto* label = new QLabel(text, parent);
        QFont f = label->font();
        f.setBold(true);
        label->setFont(f);
        return label;
    }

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

    QLineEdit* colorField(const QString& value, QWidget* parent)
    {
        auto* field = new QLineEdit(value, parent);
        field->setMaxLength(16);
        return field;
    }

    void fitListHeight(QListWidget* list, int maxHeight)
    {
        if (!list)
        {
            return;
        }

        int rowHeight = list->count() > 0 ? list->sizeHintForRow(0) : -1;

        if (rowHeight <= 0)
        {
            rowHeight = list->fontMetrics().height() + 12;
        }

        const int rows = qMax(1, list->count());
        const int frame = list->frameWidth() * 2 + 2;
        const int height = qMin(maxHeight, rows * rowHeight + frame);
        list->setFixedHeight(qMax(rowHeight + frame, height));
        list->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        list->updateGeometry();
    }

    QSpinBox* spinField(int value, int min, int max, QWidget* parent)
    {
        auto* spin = new QSpinBox(parent);
        spin->setRange(min, max);
        spin->setValue(value);
        spin->setButtonSymbols(QAbstractSpinBox::NoButtons);
        return spin;
    }


    QString normalizeFolderPath(const QString& path)
    {
        QFileInfo info(path);
        QString base = info.exists() ? info.canonicalFilePath() : path;
        QString normalized = QDir::fromNativeSeparators(QDir::cleanPath(base));

#if defined(_WIN32) || defined(__APPLE__)
        normalized = normalized.toLower();
#endif

        if (!normalized.endsWith(QLatin1Char('/')))
        {
            normalized += QLatin1Char('/');
        }

        return normalized;
    }


    QImage dialogBlurred(QImage image, int radius)
    {
        radius = qBound(0, radius, 32);

        if (radius <= 0 || image.isNull())
        {
            return image;
        }

        image = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        QImage temp(image.size(), image.format());
        QImage out(image.size(), image.format());
        const int w = image.width();
        const int h = image.height();

        for (int y = 0; y < h; ++y)
        {
            const QRgb* src = reinterpret_cast<const QRgb*>(image.constScanLine(y));
            QRgb* dst = reinterpret_cast<QRgb*>(temp.scanLine(y));

            for (int x = 0; x < w; ++x)
            {
                int a = 0;
                int r = 0;
                int g = 0;
                int b = 0;
                int count = 0;

                for (int k = -radius; k <= radius; ++k)
                {
                    const int sx = x + k;

                    if (sx >= 0 && sx < w)
                    {
                        const QRgb px = src[sx];
                        a += qAlpha(px);
                        r += qRed(px);
                        g += qGreen(px);
                        b += qBlue(px);
                        ++count;
                    }
                }

                dst[x] = qRgba(r / count, g / count, b / count, a / count);
            }
        }

        for (int y = 0; y < h; ++y)
        {
            QRgb* dst = reinterpret_cast<QRgb*>(out.scanLine(y));

            for (int x = 0; x < w; ++x)
            {
                int a = 0;
                int r = 0;
                int g = 0;
                int b = 0;
                int count = 0;

                for (int k = -radius; k <= radius; ++k)
                {
                    const int sy = y + k;

                    if (sy >= 0 && sy < h)
                    {
                        const QRgb px = reinterpret_cast<const QRgb*>(temp.constScanLine(sy))[x];
                        a += qAlpha(px);
                        r += qRed(px);
                        g += qGreen(px);
                        b += qBlue(px);
                        ++count;
                    }
                }

                dst[x] = qRgba(r / count, g / count, b / count, a / count);
            }
        }

        return out;
    }

    struct DialogBackgroundFilter final : QObject
    {
        QWidget* host = nullptr;
        AppSettings settings;
        QPixmap source;
        QPixmap cached;
        QSize lastSize;
        QMovie* movie = nullptr;
        qint64 lastMovieFrameMs = 0;
        qint64 lastSourceKey = 0;
        qint64 lastRebuildMs = 0;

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

            movie->setPaused(!activeHost());
        }

        DialogBackgroundFilter(QWidget* target, const AppSettings& value) : QObject(target), host(target), settings(value)
        {
            setObjectName(QStringLiteral("__r_dialog_background_filter"));
            const QString path = settings.backgroundImagePath;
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
                source.load(path);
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
                QPixmap scaled = source.scaled(targetPx, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
                const QRect crop((scaled.width() - targetPx.width()) / 2, (scaled.height() - targetPx.height()) / 2, targetPx.width(), targetPx.height());
                cached = scaled.copy(crop);
            }
            else
            {
                cached = source.scaled(targetPx, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            }

            const int blur = movie ? 0 : qMax(12, SkinManager::load(settings.skinName).backgroundBlurRadius);

            if (blur > 0 && !cached.isNull())
            {
                cached = QPixmap::fromImage(dialogBlurred(cached.toImage(), blur));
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

    void applyDialogLook(QWidget* dialog, const AppSettings& settings)
    {
        if (!dialog)
        {
            return;
        }

        const Skin skin = SkinManager::load(settings.skinName);
        const bool backgroundActive = BackgroundImage::isActive(settings.backgroundImagePath);
        QColor panel(skin.panel);
        QColor panelAlt(skin.panelAlt);
        QColor textBg(skin.panelAlt);
        panel.setAlpha(backgroundActive ? skin.backgroundPanelOpacity : skin.panelOpacity);
        panelAlt.setAlpha(backgroundActive ? skin.backgroundControlOpacity : skin.controlOpacity);
        textBg.setAlpha(backgroundActive ? skin.backgroundControlOpacity : skin.controlOpacity);
        const QString css = QStringLiteral(R"css(
QDialog, QFileDialog { background: %2; color: %1; border: 0px; }
QFileDialog QWidget, QFileDialog QSplitter, QFileDialog QFrame, QFileDialog QLabel, QFileDialog QCheckBox, QFileDialog QRadioButton, QFileDialog QStackedWidget { background: transparent; color: %1; border: 0px; }
QFileDialog QAbstractScrollArea { background: transparent; color: %1; border: 0px; }
QFileDialog QListView, QFileDialog QTreeView, QFileDialog QTableView, QFileDialog QAbstractItemView { background: transparent; color: %1; border: 0px; alternate-background-color: transparent; }
QFileDialog QListView::item, QFileDialog QTreeView::item, QFileDialog QTableView::item { background: transparent; color: %1; padding: 3px 5px; }
QFileDialog QListView::item:selected, QFileDialog QTreeView::item:selected, QFileDialog QTableView::item:selected { background-color: %4; color: %5; }
QFileDialog QHeaderView, QFileDialog QHeaderView::section { background: transparent; color: %1; border: 0px; }
QFileDialog QLineEdit, QFileDialog QComboBox, QFileDialog QSpinBox { background-color: %3; color: %1; border: 1px solid %6; padding: 3px 5px; }
QFileDialog QPushButton { background-color: %3; color: %1; border: 1px solid %6; padding: 5px 10px; }
QFileDialog QPushButton:hover { background-color: %4; color: %5; }
)css")
            .arg(skin.text, panel.name(QColor::HexArgb), panelAlt.name(QColor::HexArgb), skin.accent, skin.accentText, skin.border, textBg.name(QColor::HexArgb));
        dialog->setStyleSheet(qApp->styleSheet() + css);
        QPalette dialogPalette = qApp->palette();
        dialogPalette.setColor(QPalette::Window, QColor(skin.base));
        dialogPalette.setColor(QPalette::Base, QColor(skin.panelAlt));
        dialogPalette.setColor(QPalette::Text, QColor(skin.text));
        dialogPalette.setColor(QPalette::WindowText, QColor(skin.text));
        dialog->setPalette(dialogPalette);
        dialog->setAutoFillBackground(!backgroundActive);
        dialog->setAttribute(Qt::WA_StyledBackground, !backgroundActive);
        dialog->setAttribute(Qt::WA_NoSystemBackground, false);
        dialog->setAttribute(Qt::WA_OpaquePaintEvent, false);

        const QObjectList children = dialog->children();

        for (QObject* child : children)
        {
            if (child && child->objectName() == QStringLiteral("__r_dialog_background_filter"))
            {
                dialog->removeEventFilter(child);
                child->deleteLater();
            }
        }

        for (QAbstractItemView* view : dialog->findChildren<QAbstractItemView*>())
        {
            const bool skinnedPopup = view->objectName() == QStringLiteral("skinComboPopup") || view->objectName() == QStringLiteral("outputDevicePopup");
            const QColor baseColor = skinnedPopup ? panel : QColor(Qt::transparent);
            view->setAutoFillBackground(false);
            view->viewport()->setAutoFillBackground(false);
            QPalette palette = view->palette();
            palette.setColor(QPalette::Base, baseColor);
            palette.setColor(QPalette::Window, baseColor);
            palette.setColor(QPalette::Text, QColor(skin.text));
            palette.setColor(QPalette::WindowText, QColor(skin.text));
            palette.setColor(QPalette::Highlight, QColor(skin.accent));
            palette.setColor(QPalette::HighlightedText, QColor(skin.accentText));
            view->setPalette(palette);
            view->viewport()->setPalette(palette);

            if (skinnedPopup)
            {
                view->setStyleSheet(QStringLiteral("QAbstractItemView#%1 { background: %2; color: %3; border: 1px solid %4; selection-background-color: %5; } QAbstractItemView#%1::item:selected { background: %5; color: %6; }")
                    .arg(view->objectName(), panel.name(QColor::HexArgb), skin.text, skin.border, skin.selection, skin.accentText));
                view->viewport()->setStyleSheet(QStringLiteral("background: %1; color: %2;").arg(panel.name(QColor::HexArgb), skin.text));
            }
            else
            {
                view->viewport()->setStyleSheet(QStringLiteral("background: %1; color: %2;").arg(baseColor.name(QColor::HexArgb), skin.text));
            }
        }

        if (!backgroundActive)
        {
            return;
        }

        dialog->setAttribute(Qt::WA_NoSystemBackground, true);
        auto* filter = new DialogBackgroundFilter(dialog, settings);
        dialog->installEventFilter(filter);
        dialog->update();
    }

    void prepareFileDialog(QFileDialog* dialog, const AppSettings& settings)
    {
        if (!dialog)
        {
            return;
        }

        dialog->setLabelText(QFileDialog::LookIn, QStringLiteral("look in"));
        dialog->setLabelText(QFileDialog::FileName, QStringLiteral("name"));
        dialog->setLabelText(QFileDialog::FileType, QStringLiteral("files of type"));
        dialog->setLabelText(QFileDialog::Accept, QStringLiteral("open"));
        dialog->setLabelText(QFileDialog::Reject, QStringLiteral("cancel"));

#if defined(Q_OS_WIN)
        dialog->setOption(QFileDialog::DontUseNativeDialog, true);
        applyDialogLook(dialog, settings);
#else
        dialog->setOption(QFileDialog::DontUseNativeDialog, false);
#endif
    }


    void markFormSignifiers(QFormLayout* layout)
    {
        for (int i = 0; i < layout->rowCount(); ++i)
        {
            QWidget* widget = layout->itemAt(i, QFormLayout::LabelRole) ? layout->itemAt(i, QFormLayout::LabelRole)->widget() : nullptr;

            if (widget)
            {
                widget->setProperty("formSignifier", true);
            }
        }
    }

    QWidget* checkboxRow(QCheckBox* box, const QString& text, QWidget* parent)
    {
        box->setText(QString());
        auto* row = new QWidget(parent);
        row->setObjectName(QStringLiteral("checkboxRow"));
        auto* layout = new QHBoxLayout(row);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(6);
        auto* label = new QLabel(text, row);
        label->setProperty("formSignifier", true);
        label->setWordWrap(true);
        layout->addWidget(box, 0, Qt::AlignVCenter);
        layout->addWidget(label, 0, Qt::AlignVCenter);
        layout->addStretch(1);
        return row;
    }
}

SettingsDialog::SettingsDialog(const AppSettings& settings, QWidget* parent) : QDialog(parent), base(settings)
{
    setWindowTitle(QStringLiteral("settings"));
    setMinimumSize(582, 436);

    categories = new QListWidget(this);
    categories->setObjectName(QStringLiteral("settingsCategories"));
    categories->setFixedWidth(160);
    categories->addItems({
        QStringLiteral("library"),
        QStringLiteral("appearance"),
        QStringLiteral("playback"),
        QStringLiteral("dsp ↗"),
        QStringLiteral("integration"),
        QStringLiteral("skin creator ↗"),
        QStringLiteral("downloads"),
        QStringLiteral("advanced"),
        QStringLiteral("release notes")
    });

    pages = new QStackedWidget(this);
    pages->setObjectName(QStringLiteral("settingsPages"));
    pages->addWidget(libraryPage());
    pages->addWidget(appearancePage());
    pages->addWidget(playbackPage());
    pages->addWidget(dspPage());
    pages->addWidget(integrationPage());
    pages->addWidget(new QWidget(this));
    pages->addWidget(downloadsPage());
    pages->addWidget(advancedPage());
    pages->addWidget(releaseNotesPage());

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("save"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("cancel"));
    auto* rescan = buttons->addButton(QStringLiteral("rescan"), QDialogButtonBox::ActionRole);

    auto* body = new QHBoxLayout;
    body->addWidget(categories);
    body->addWidget(pages, 1);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(10, 10, 10, 10);
    layout->setSpacing(10);
    layout->addLayout(body, 1);
    layout->addWidget(buttons);

    QObject::connect(categories, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row == 3)
        {
            const QSignalBlocker block(categories);
            openDspDialog();
            categories->setCurrentRow(pages->currentIndex());
            return;
        }

        if (row == 5)
        {
            const QSignalBlocker block(categories);
            openSkinCreatorDialog();
            categories->setCurrentRow(pages->currentIndex());
            return;
        }

        pages->setCurrentIndex(row);
    });
    QObject::connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    QObject::connect(rescan, &QAbstractButton::clicked, this, &SettingsDialog::rescanRequested);
    for (QAbstractSpinBox* spin : findChildren<QAbstractSpinBox*>())
    {
        spin->setButtonSymbols(QAbstractSpinBox::NoButtons);
    }

    QObject::connect(skin, &QComboBox::currentTextChanged, this, &SettingsDialog::skinPreviewRequested);
    QObject::connect(skin, &QComboBox::currentTextChanged, this, &SettingsDialog::loadSkinCreator);
    const auto refreshListHeights = [this] {
        QTimer::singleShot(0, this, [this] {
            fitListHeight(folders, 170);

            if (skinLocations)
            {
                fitListHeight(skinLocations, 120);
            }
        });
    };
    QObject::connect(skin, &QComboBox::currentTextChanged, this, [refreshListHeights] { refreshListHeights(); });
    refreshListHeights();
    categories->setCurrentRow(0);
}

QWidget* SettingsDialog::libraryPage()
{
    auto* page = new QWidget(this);
    page->setObjectName(QStringLiteral("settingsPage"));
    auto* layout = new QVBoxLayout(page);
    auto* foldersHeading = heading(QStringLiteral("folders"), page);
    foldersHeading->setProperty("formSignifier", true);
    layout->addWidget(foldersHeading);

    folders = new QListWidget(page);
    folders->setObjectName(QStringLiteral("foldersList"));
    folders->addItems(base.folders);
    auto* add = new QPushButton(QStringLiteral("add"), page);
    auto* remove = new QPushButton(QStringLiteral("remove"), page);
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(add);
    buttons->addWidget(remove);
    buttons->addStretch(1);

    showTrackNumbers = new QCheckBox(QStringLiteral("show track numbers"), page);
    showTrackArtists = new QCheckBox(QStringLiteral("show track artists"), page);
    scanOnStart = new QCheckBox(QStringLiteral("scan on start"), page);
    extendedSearch = new QCheckBox(QStringLiteral("extended search"), page);
    showTrackNumbers->setChecked(base.showTrackNumbers);
    showTrackArtists->setChecked(base.showTrackArtists);
    scanOnStart->setChecked(base.scanOnStart);
    extendedSearch->setChecked(base.extendedSearch);

    fitListHeight(folders, 170);
    layout->addLayout(buttons);
    layout->addWidget(folders);
    layout->addWidget(checkboxRow(showTrackNumbers, QStringLiteral("show track numbers"), page));
    layout->addWidget(checkboxRow(showTrackArtists, QStringLiteral("show track artists"), page));
    layout->addWidget(checkboxRow(scanOnStart, QStringLiteral("scan on start"), page));
    layout->addWidget(checkboxRow(extendedSearch, QStringLiteral("extended search"), page));
    layout->addStretch(1);
    QObject::connect(add, &QPushButton::clicked, this, &SettingsDialog::addFolder);
    QObject::connect(remove, &QPushButton::clicked, this, &SettingsDialog::removeFolder);
    return page;
}

QWidget* SettingsDialog::appearancePage()
{
    auto* page = new QWidget(this);
    page->setObjectName(QStringLiteral("settingsPage"));
    auto* layout = new QFormLayout(page);
    skin = new QComboBox(page);
    skin->setObjectName(QStringLiteral("skinCombo"));
    skin->setProperty("heavyBlur", true);
    skin->view()->setObjectName(QStringLiteral("skinComboPopup"));
    skin->view()->viewport()->setObjectName(QStringLiteral("skinComboPopupViewport"));
    skin->view()->viewport()->setAutoFillBackground(false);
    skin->addItems(SkinManager::availableSkins());
    const int skinIndex = skin->findText(base.skinName);
    skin->setCurrentIndex(skinIndex >= 0 ? skinIndex : 0);
    background = new QLineEdit(base.backgroundImagePath, page);
    auto* previewBackgroundButton = new QPushButton(QStringLiteral("preview"), page);
    auto* backgroundButton = new QPushButton(QStringLiteral("browse"), page);
    coverSize = new QSpinBox(page);
    coverSize->setButtonSymbols(QAbstractSpinBox::NoButtons);
    coverSize->setRange(48, 320);
    coverSize->setValue(base.coverSize);
    auto* previewCoverSizeButton = new QPushButton(QStringLiteral("preview"), page);
    albumCoverSize = new QSpinBox(page);
    albumCoverSize->setButtonSymbols(QAbstractSpinBox::NoButtons);
    albumCoverSize->setRange(16, 96);
    albumCoverSize->setValue(base.albumCoverSize);
    auto* previewAlbumCoverSizeButton = new QPushButton(QStringLiteral("preview"), page);
    fillBackground = new QCheckBox(QStringLiteral("fill background image"), page);
    showCoverWindow = new QCheckBox(QStringLiteral("open cover in separate window on click"), page);
    showVisualizer = new QCheckBox(QStringLiteral("show visualizer"), page);
    showAlbumCovers = new QCheckBox(QStringLiteral("show album covers"), page);
    showTrackHeader = new QCheckBox(QStringLiteral("show track header"), page);
    nowPlayingCover = new QCheckBox(QStringLiteral("cover"), page);
    nowPlayingArtist = new QCheckBox(QStringLiteral("artist"), page);
    nowPlayingAlbum = new QCheckBox(QStringLiteral("album"), page);
    nowPlayingTrack = new QCheckBox(QStringLiteral("track"), page);
    fillBackground->setChecked(base.fillBackground);
    showCoverWindow->setChecked(base.showCoverWindow);
    showVisualizer->setChecked(base.showVisualizer);
    showAlbumCovers->setChecked(base.showAlbumCovers);
    showTrackHeader->setChecked(base.showTrackHeader);
    nowPlayingCover->setChecked(base.trackFormat.contains(QStringLiteral("cover")));
    nowPlayingArtist->setChecked(base.trackFormat.contains(QStringLiteral("artist")));
    nowPlayingAlbum->setChecked(base.trackFormat.contains(QStringLiteral("album")));
    nowPlayingTrack->setChecked(base.trackFormat.contains(QStringLiteral("track")));

    auto* nowPlayingRow = new QWidget(page);
    auto* nowPlayingLayout = new QHBoxLayout(nowPlayingRow);
    nowPlayingLayout->setContentsMargins(0, 0, 0, 0);
    nowPlayingLayout->setSpacing(6);
    nowPlayingLayout->addWidget(checkboxRow(nowPlayingCover, QStringLiteral("cover"), nowPlayingRow));
    nowPlayingLayout->addWidget(checkboxRow(nowPlayingArtist, QStringLiteral("artist"), nowPlayingRow));
    nowPlayingLayout->addWidget(checkboxRow(nowPlayingAlbum, QStringLiteral("album"), nowPlayingRow));
    nowPlayingLayout->addWidget(checkboxRow(nowPlayingTrack, QStringLiteral("track"), nowPlayingRow));
    nowPlayingLayout->addWidget(checkboxRow(showVisualizer, QStringLiteral("visualizer"), nowPlayingRow));
    nowPlayingLayout->addStretch(1);

    auto* backgroundRow = new QWidget(page);
    auto* backgroundLayout = new QHBoxLayout(backgroundRow);
    backgroundLayout->setContentsMargins(0, 0, 0, 0);
    backgroundLayout->addWidget(background, 1);
    backgroundLayout->addWidget(previewBackgroundButton);
    backgroundLayout->addWidget(backgroundButton);

    auto* coverSizeRow = new QWidget(page);
    auto* coverSizeLayout = new QHBoxLayout(coverSizeRow);
    coverSizeLayout->setContentsMargins(0, 0, 0, 0);
    coverSizeLayout->setSpacing(6);
    coverSizeLayout->addWidget(coverSize, 1);
    coverSizeLayout->addWidget(previewCoverSizeButton);

    auto* albumCoverSizeRow = new QWidget(page);
    auto* albumCoverSizeLayout = new QHBoxLayout(albumCoverSizeRow);
    albumCoverSizeLayout->setContentsMargins(0, 0, 0, 0);
    albumCoverSizeLayout->setSpacing(6);
    albumCoverSizeLayout->addWidget(albumCoverSize, 1);
    albumCoverSizeLayout->addWidget(previewAlbumCoverSizeButton);

    layout->addRow(QStringLiteral("skin"), skin);
    layout->addRow(QStringLiteral("background"), backgroundRow);
    layout->addRow(QStringLiteral("cover size"), coverSizeRow);
    layout->addRow(QStringLiteral("album cover size"), albumCoverSizeRow);
    layout->addRow(QString(), checkboxRow(showTrackHeader, QStringLiteral("show track header"), page));
    layout->addRow(QStringLiteral("now playing"), nowPlayingRow);
    layout->addRow(QString(), checkboxRow(showAlbumCovers, QStringLiteral("show album covers"), page));
    layout->addRow(QString(), checkboxRow(fillBackground, QStringLiteral("fill background image"), page));
    layout->addRow(QString(), checkboxRow(showCoverWindow, QStringLiteral("open cover in separate window on click"), page));
    QObject::connect(previewBackgroundButton, &QPushButton::clicked, this, [this] { Q_EMIT backgroundPreviewRequested(background->text().trimmed(), fillBackground->isChecked()); });
    QObject::connect(previewCoverSizeButton, &QPushButton::clicked, this, [this] { Q_EMIT coverSizePreviewRequested(coverSize->value()); });
    QObject::connect(previewAlbumCoverSizeButton, &QPushButton::clicked, this, [this] { Q_EMIT albumCoverSizePreviewRequested(albumCoverSize->value()); });
    QObject::connect(backgroundButton, &QPushButton::clicked, this, &SettingsDialog::chooseBackground);
    markFormSignifiers(layout);
    return page;
}

QWidget* SettingsDialog::playbackPage()
{
    auto* page = new QWidget(this);
    page->setObjectName(QStringLiteral("settingsPage"));
    auto* layout = new QVBoxLayout(page);
    autoplay = new QCheckBox(QStringLiteral("autoplay"), page);
    useGaplessQueue = new QCheckBox(QStringLiteral("preload queued track for gapless transitions"), page);
    restoreQueue = new QCheckBox(QStringLiteral("restore queue between sessions"), page);
    preferPauseOverPlay = new QCheckBox(QStringLiteral("prefer pause over play when possible"), page);
    outputDevice = new QComboBox(page);
    outputDevice->setObjectName(QStringLiteral("outputDevice"));
    outputDevice->setProperty("heavyBlur", true);
    outputDevice->view()->setObjectName(QStringLiteral("outputDevicePopup"));
    outputDevice->view()->viewport()->setObjectName(QStringLiteral("outputDevicePopupViewport"));
    outputDevice->view()->viewport()->setAutoFillBackground(false);
    outputDevice->addItem(QStringLiteral("default"));
    outputDevice->addItems(PlaybackEngine::outputDeviceNames());
    const QString selectedDevice = base.outputDeviceName.isEmpty() ? QStringLiteral("default") : base.outputDeviceName;
    int outputIndex = outputDevice->findText(selectedDevice, Qt::MatchFixedString);

    if (outputIndex < 0 && !base.outputDeviceName.isEmpty())
    {
        outputDevice->addItem(base.outputDeviceName);
        outputIndex = outputDevice->count() - 1;
    }

    outputDevice->setCurrentIndex(qMax(0, outputIndex));
    outputSampleRate = new QSpinBox(page);
    outputSampleRate->setButtonSymbols(QAbstractSpinBox::NoButtons);
    outputSampleRate->setRange(8000, 384000);
    outputSampleRate->setValue(base.outputSampleRate);
    outputSampleRate->setSuffix(QStringLiteral(" hz"));
    outputChannels = new QSpinBox(page);
    outputChannels->setButtonSymbols(QAbstractSpinBox::NoButtons);
    outputChannels->setRange(1, 8);
    outputChannels->setValue(base.outputChannels);
    autoplay->setChecked(base.autoplay);
    useGaplessQueue->setChecked(base.useGaplessQueue);
    restoreQueue->setChecked(base.restoreQueue);
    preferPauseOverPlay->setChecked(base.preferPauseOverPlay);
    layout->addWidget(checkboxRow(autoplay, QStringLiteral("autoplay"), page));
    layout->addWidget(checkboxRow(useGaplessQueue, QStringLiteral("preload queued track for gapless transitions"), page));
    layout->addWidget(checkboxRow(restoreQueue, QStringLiteral("restore queue between sessions"), page));
    layout->addWidget(checkboxRow(preferPauseOverPlay, QStringLiteral("prefer pause over play when possible"), page));
    auto* outputForm = new QFormLayout;
    outputForm->addRow(QStringLiteral("output device"), outputDevice);
    outputForm->addRow(QStringLiteral("sample rate"), outputSampleRate);
    outputForm->addRow(QStringLiteral("channels"), outputChannels);
    markFormSignifiers(outputForm);
    layout->addLayout(outputForm);
    layout->addStretch(1);
    return page;
}

QWidget* SettingsDialog::dspPage()
{
    auto* page = new QWidget(this);
    page->setObjectName(QStringLiteral("settingsPage"));
    auto* layout = new QVBoxLayout(page);
    dsp = new DspPanel(page);
    dsp->setSettings(base.dsp);
    layout->addWidget(dsp);
    return page;
}

QWidget* SettingsDialog::integrationPage()
{
    auto* page = new QWidget(this);
    page->setObjectName(QStringLiteral("settingsPage"));
    auto* layout = new QFormLayout(page);
    lastfmUsername = new QLineEdit(base.lastfmUsername, page);
    lastfmPassword = new QLineEdit(page);
    lastfmPassword->setEchoMode(QLineEdit::Password);
    lastfmSessionKey = new QLineEdit(base.lastfmSessionKey, page);
    lastfmSessionKey->setEchoMode(QLineEdit::PasswordEchoOnEdit);
    lastfmStatus = new QLabel(page);
    lastfmStatus->setProperty("formSignifier", true);
    lastfmStatus->setText(base.lastfmSessionKey.isEmpty() ? QStringLiteral("logged out") : QStringLiteral("logged in"));
    auto* integrationHint = new QLabel(QStringLiteral("you can log in to last.fm with your password to fetch a session key, or provide it directly"), page);
    integrationHint->setWordWrap(true);
    integrationHint->setProperty("formSignifier", true);
    discordRichPresence = new QCheckBox(QStringLiteral("enable discord rich presence"), page);
    discordRichPresence->setChecked(base.discordRichPresence);
    listenAlongInvite = new QLineEdit(page);
    listenAlongInvite->setPlaceholderText(QStringLiteral("listen-along invite"));
    listenAlongStatus = new QLabel(QStringLiteral("inactive"), page);
    listenAlongStatus->setProperty("formSignifier", true);
    auto* listenHost = new QPushButton(QStringLiteral("host"), page);
    auto* listenStop = new QPushButton(QStringLiteral("stop"), page);
    auto* listenJoin = new QPushButton(QStringLiteral("join"), page);
    auto* listenLeave = new QPushButton(QStringLiteral("leave"), page);
    auto* listenButtons = new QWidget(page);
    auto* listenButtonsLayout = new QHBoxLayout(listenButtons);
    listenButtonsLayout->setContentsMargins(0, 0, 0, 0);
    listenButtonsLayout->setSpacing(6);
    listenButtonsLayout->addWidget(listenHost);
    listenButtonsLayout->addWidget(listenStop);
    listenButtonsLayout->addWidget(listenJoin);
    listenButtonsLayout->addWidget(listenLeave);
    listenButtonsLayout->addStretch(1);
    auto* login = new QPushButton(QStringLiteral("log in"), page);
    auto* logout = new QPushButton(QStringLiteral("log out"), page);
    auto* row = new QWidget(page);
    auto* rowLayout = new QHBoxLayout(row);
    rowLayout->setContentsMargins(0, 0, 0, 0);
    rowLayout->addWidget(login);
    rowLayout->addWidget(logout);
    rowLayout->addStretch(1);

    layout->addRow(QStringLiteral("username"), lastfmUsername);
    layout->addRow(QStringLiteral("password"), lastfmPassword);
    layout->addRow(QStringLiteral("session key"), lastfmSessionKey);
    layout->addRow(QString(), row);
    layout->addRow(QStringLiteral("status"), lastfmStatus);
    layout->addRow(QString(), integrationHint);
    layout->addRow(QStringLiteral("discord"), checkboxRow(discordRichPresence, QStringLiteral("enable discord rich presence"), page));
    layout->addRow(QStringLiteral("listen along"), listenAlongInvite);
    layout->addRow(QString(), listenButtons);
    layout->addRow(QStringLiteral("listen status"), listenAlongStatus);
    QObject::connect(login, &QPushButton::clicked, this, &SettingsDialog::lastfmLogin);
    QObject::connect(logout, &QPushButton::clicked, this, &SettingsDialog::lastfmLogout);
    QObject::connect(listenHost, &QPushButton::clicked, this, &SettingsDialog::listenAlongHostRequested);
    QObject::connect(listenStop, &QPushButton::clicked, this, &SettingsDialog::listenAlongStopHostRequested);
    QObject::connect(listenJoin, &QPushButton::clicked, this, [this] { Q_EMIT listenAlongJoinRequested(listenAlongInvite->text().trimmed()); });
    QObject::connect(listenLeave, &QPushButton::clicked, this, &SettingsDialog::listenAlongLeaveRequested);
    markFormSignifiers(layout);
    return page;
}

void SettingsDialog::setListenAlongState(const QString& status, const QString& invite)
{
    if (listenAlongStatus)
    {
        listenAlongStatus->setText(status);
    }

    if (listenAlongInvite && !invite.isEmpty())
    {
        listenAlongInvite->setText(invite);
        listenAlongInvite->selectAll();
    }
}

QWidget* SettingsDialog::skinCreatorPage()
{
    auto* page = new QWidget(this);
    page->setObjectName(QStringLiteral("settingsPage"));
    auto* layout = new QFormLayout(page);
    const Skin loaded = SkinManager::load(base.skinName);
    const QStringList textKeys = {
        QStringLiteral("name"),
        QStringLiteral("base"),
        QStringLiteral("panel"),
        QStringLiteral("panelAlt"),
        QStringLiteral("text"),
        QStringLiteral("muted"),
        QStringLiteral("accent"),
        QStringLiteral("accentText"),
        QStringLiteral("border"),
        QStringLiteral("selection"),
        QStringLiteral("danger"),
        QStringLiteral("fontFamily")
    };

    const QHash<QString, QString> values = {
        { QStringLiteral("name"), loaded.name },
        { QStringLiteral("base"), loaded.base },
        { QStringLiteral("panel"), loaded.panel },
        { QStringLiteral("panelAlt"), loaded.panelAlt },
        { QStringLiteral("text"), loaded.text },
        { QStringLiteral("muted"), loaded.muted },
        { QStringLiteral("accent"), loaded.accent },
        { QStringLiteral("accentText"), loaded.accentText },
        { QStringLiteral("border"), loaded.border },
        { QStringLiteral("selection"), loaded.selection },
        { QStringLiteral("danger"), loaded.danger },
        { QStringLiteral("fontFamily"), loaded.fontFamily }
    };

    for (const QString& key : textKeys)
    {
        auto* field = key == QStringLiteral("fontFamily") ? new QLineEdit(values.value(key), page) : colorField(values.value(key), page);
        skinTextFields.insert(key, field);
        layout->addRow(key, field);
    }

    const QHash<QString, int> ints = {
        { QStringLiteral("radius"), loaded.radius },
        { QStringLiteral("fontSize"), loaded.fontSize },
        { QStringLiteral("spacing"), loaded.spacing },
        { QStringLiteral("windowOpacity"), loaded.windowOpacity },
        { QStringLiteral("panelOpacity"), loaded.panelOpacity },
        { QStringLiteral("controlOpacity"), loaded.controlOpacity },
        { QStringLiteral("backgroundPanelOpacity"), loaded.backgroundPanelOpacity },
        { QStringLiteral("backgroundControlOpacity"), loaded.backgroundControlOpacity },
        { QStringLiteral("backgroundBlurRadius"), loaded.backgroundBlurRadius },
        { QStringLiteral("albumCoverSize"), loaded.albumCoverSize }
    };

    for (auto it = ints.cbegin(); it != ints.cend(); ++it)
    {
        const bool opacity = it.key().contains(QStringLiteral("Opacity"));
        const bool blur = it.key() == QStringLiteral("backgroundBlurRadius");
        const bool cover = it.key() == QStringLiteral("albumCoverSize");
        auto* field = spinField(it.value(), cover ? 16 : 0, cover ? 96 : (opacity ? 255 : (blur ? 64 : 32)), page);
        skinIntFields.insert(it.key(), field);
        layout->addRow(it.key(), field);
    }

    auto* save = new QPushButton(QStringLiteral("save skin"), page);
    layout->addRow(QString(), save);
    QObject::connect(save, &QPushButton::clicked, this, &SettingsDialog::saveSkinCreator);
    markFormSignifiers(layout);
    return page;
}


QWidget* SettingsDialog::downloadsPage()
{
    auto* page = new QWidget(this);
    page->setObjectName(QStringLiteral("settingsPage"));
    auto* layout = new QFormLayout(page);
    downloadLocation = new QLineEdit(base.downloadLocation, page);
    downloadLocation->setPlaceholderText(QCoreApplication::applicationDirPath() + QStringLiteral("/cache/downloads/absolute"));
    auto* browse = new QPushButton(QStringLiteral("browse"), page);
    auto* clear = new QPushButton(QStringLiteral("default"), page);
    auto* row = new QWidget(page);
    auto* rowLayout = new QHBoxLayout(row);
    rowLayout->setContentsMargins(0, 0, 0, 0);
    rowLayout->setSpacing(6);
    rowLayout->addWidget(downloadLocation, 1);
    rowLayout->addWidget(browse);
    rowLayout->addWidget(clear);
    layout->addRow(QStringLiteral("location"), row);
    auto* note = new QLabel(QStringLiteral("absolute incomprehension downloads go here; playback prefers local files"), page);
    note->setWordWrap(true);
    note->setProperty("formSignifier", true);
    layout->addRow(QString(), note);
    checkForUpdates = new QCheckBox(page);
    checkForUpdates->setChecked(base.checkForUpdates);
    layout->addRow(QString(), checkboxRow(checkForUpdates, QStringLiteral("check for newer versions"), page));
    QObject::connect(browse, &QPushButton::clicked, this, &SettingsDialog::chooseDownloadLocation);
    QObject::connect(clear, &QPushButton::clicked, this, [this] { downloadLocation->clear(); });
    markFormSignifiers(layout);
    return page;
}


QWidget* SettingsDialog::releaseNotesPage()
{
    auto* page = new QWidget(this);
    page->setObjectName(QStringLiteral("settingsPage"));
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(8);
    auto* title = new QLabel(QStringLiteral("release notes"), page);
    title->setProperty("formSignifier", true);
    auto* notes = new QTextBrowser(page);
    notes->setObjectName(QStringLiteral("releaseNotesList"));
    notes->viewport()->setObjectName(QStringLiteral("releaseNotesViewport"));
    notes->setOpenExternalLinks(true);
    notes->setReadOnly(true);
    notes->setLineWrapMode(QTextEdit::WidgetWidth);
    notes->setPlainText(QStringLiteral("fetching release notes ..."));
    layout->addWidget(title, 0);
    layout->addWidget(notes, 1);
    QNetworkRequest request{QUrl(QStringLiteral("https://api.github.com/repos/rshcgh/r-audio-player/releases?per_page=100"))};
    request.setRawHeader("User-Agent", "r-audio-player-settings");
    QNetworkReply* reply = network.get(request);
    QObject::connect(reply, &QNetworkReply::finished, this, [reply, notes] {
        reply->deleteLater();

        if (reply->error() != QNetworkReply::NoError)
        {
            notes->setPlainText(QStringLiteral("could not fetch release notes: %1").arg(reply->errorString()));
            return;
        }

        const QJsonDocument document = QJsonDocument::fromJson(reply->readAll());
        const QVector<ReleaseNoteItem> items = parseReleaseNotes(document.array());
        const QString text = releaseNotesPlainText(items);
        notes->setPlainText(text.isEmpty() ? QStringLiteral("no release notes found") : text);
    });
    return page;
}

QWidget* SettingsDialog::advancedPage()
{
    auto* scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("settingsPageScroll"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto* page = new QWidget(scroll);
    page->setObjectName(QStringLiteral("settingsPage"));
    auto* layout = new QFormLayout(page);
    layout->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
    watchMountedVolumes = new QCheckBox(QStringLiteral("watch mounted library drives"), page);
    showPlaybackErrors = new QCheckBox(QStringLiteral("show playback errors"), page);
    includeIncompleteMetadata = new QCheckBox(QStringLiteral("include tracks with insufficient metadata"), page);
    absoluteCoverCache = new QCheckBox(QStringLiteral("cache absolute incomprehension covers"), page);
    gpuAnimatedBackground = new QCheckBox(QStringLiteral("use gpu for animated backgrounds"), page);
    lyricsUseMl = new QCheckBox(QStringLiteral("use ml instead of heuristic"), page);
    visualizerRefresh = new QSpinBox(page);
    visualizerRefresh->setButtonSymbols(QAbstractSpinBox::NoButtons);
    visualizerSlope = new QDoubleSpinBox(page);
    visualizerSlope->setButtonSymbols(QAbstractSpinBox::NoButtons);
    visualizerFactor = new QDoubleSpinBox(page);
    visualizerFactor->setButtonSymbols(QAbstractSpinBox::NoButtons);
    visualizerWeighting = new QComboBox(page);
    progressBarRefresh = new QSpinBox(page);
    progressBarRefresh->setButtonSymbols(QAbstractSpinBox::NoButtons);
    drivePollInterval = new QSpinBox(page);
    drivePollInterval->setButtonSymbols(QAbstractSpinBox::NoButtons);
    rescanDebounce = new QSpinBox(page);
    rescanDebounce->setButtonSymbols(QAbstractSpinBox::NoButtons);
    visualizerRefresh->setRange(1, 1000);
    visualizerRefresh->setSingleStep(10);
    visualizerRefresh->setSuffix(QStringLiteral(" ms"));
    visualizerSlope->setRange(-24.0, 24.0);
    visualizerSlope->setSingleStep(0.5);
    visualizerSlope->setDecimals(1);
    visualizerSlope->setSuffix(QStringLiteral(" db/oct"));
    visualizerFactor->setRange(0.05, 16.0);
    visualizerFactor->setSingleStep(0.05);
    visualizerFactor->setDecimals(2);
    visualizerFactor->setSuffix(QStringLiteral(" x"));
    visualizerWeighting->addItems({ QStringLiteral("none"), QStringLiteral("a"), QStringLiteral("bass") });
    visualizerWeighting->setCurrentText(base.visualizerWeighting);
    progressBarRefresh->setRange(8, 1000);
    progressBarRefresh->setSingleStep(1);
    progressBarRefresh->setSuffix(QStringLiteral(" ms"));
    drivePollInterval->setRange(1, 30000);
    drivePollInterval->setSingleStep(250);
    drivePollInterval->setSuffix(QStringLiteral(" ms"));
    rescanDebounce->setRange(1, 30000);
    rescanDebounce->setSingleStep(250);
    rescanDebounce->setSuffix(QStringLiteral(" ms"));
    watchMountedVolumes->setChecked(base.watchMountedVolumes);
    showPlaybackErrors->setChecked(base.showPlaybackErrors);
    includeIncompleteMetadata->setChecked(base.includeIncompleteMetadata);
    absoluteCoverCache->setChecked(base.absoluteCoverCache);
    gpuAnimatedBackground->setChecked(base.gpuAnimatedBackground);
    lyricsUseMl->setChecked(base.lyricsUseMl);
    visualizerRefresh->setValue(base.visualizerRefreshMs);
    visualizerSlope->setValue(base.visualizerSlopeDbPerOctave);
    visualizerFactor->setValue(base.visualizerFactor);
    progressBarRefresh->setValue(base.progressBarRefreshMs);
    drivePollInterval->setValue(base.drivePollIntervalMs);
    rescanDebounce->setValue(base.rescanDebounceMs);
    skinLocations = new QListWidget(page);
    skinLocations->setObjectName(QStringLiteral("skinLocationsList"));
    skinLocations->addItems(base.extraSkinDirs);
    fitListHeight(skinLocations, 120);
    auto* addSkinDir = new QPushButton(QStringLiteral("add"), page);
    auto* removeSkinDir = new QPushButton(QStringLiteral("remove"), page);
    auto* skinLocationButtons = new QWidget(page);
    auto* skinLocationButtonsLayout = new QHBoxLayout(skinLocationButtons);
    skinLocationButtonsLayout->setContentsMargins(0, 0, 0, 0);
    skinLocationButtonsLayout->addWidget(addSkinDir);
    skinLocationButtonsLayout->addWidget(removeSkinDir);
    skinLocationButtonsLayout->addStretch(1);
    auto* skinLocationsBox = new QWidget(page);
    auto* skinLocationsLayout = new QVBoxLayout(skinLocationsBox);
    skinLocationsLayout->setContentsMargins(0, 0, 0, 0);
    skinLocationsLayout->setSpacing(6);
    auto* skinText = new QLabel(QStringLiteral("stock skins always load from the executable skins folder; custom skin folders are listed below"), page);
    skinText->setWordWrap(true);
    skinText->setProperty("formSignifier", true);
    skinLocationsLayout->addWidget(skinText);
    skinLocationsLayout->addWidget(skinLocationButtons);
    skinLocationsLayout->addWidget(skinLocations);

    auto* cleanup = new QPushButton(QStringLiteral("delete safe app data"), page);
    QObject::connect(cleanup, &QPushButton::clicked, this, [this] {
        if (QMessageBox::question(this, QStringLiteral("app data"), QStringLiteral("delete safe generated app data from the executable folder")) != QMessageBox::Yes)
        {
            return;
        }

        const QString cachePath = portableChildPath(QStringLiteral("cache"));
        const bool cacheExists = QFileInfo::exists(cachePath);
        QStringList removed;

        if (removePortablePath(cachePath))
        {
            removed << QStringLiteral("cache");
        }

        if (!removed.isEmpty())
        {
            QMessageBox::information(this, QStringLiteral("app data"), QStringLiteral("deleted: %1").arg(removed.join(QStringLiteral(", "))));
        }
        else if (cacheExists && schedulePortablePathDeletion(QStringList{ cachePath }))
        {
            QMessageBox::information(this, QStringLiteral("app data"), QStringLiteral("cache is in use and will be deleted after the app closes"));
        }
        else
        {
            QMessageBox::information(this, QStringLiteral("app data"), cacheExists ? QStringLiteral("could not delete safe app data") : QStringLiteral("nothing safe to delete was found"));
        }
    });

    auto* deleteLyricsCache = new QPushButton(QStringLiteral("delete cached lyrics"), page);
    QObject::connect(deleteLyricsCache, &QPushButton::clicked, this, [this] {
        if (QMessageBox::question(this, QStringLiteral("lyric cache"), QStringLiteral("delete all cached lyrics")) != QMessageBox::Yes)
        {
            return;
        }

        const int removed = LyricsSync::deleteAllCachedLyrics();
        QMessageBox::information(this, QStringLiteral("lyric cache"), removed == 1 ? QStringLiteral("deleted 1 cached lyric file") : QStringLiteral("deleted %1 cached lyric files").arg(removed));
    });

    auto* resetSettings = new QPushButton(QStringLiteral("reset settings"), page);
    QObject::connect(resetSettings, &QPushButton::clicked, this, [this] {
        if (QMessageBox::question(this, QStringLiteral("settings"), QStringLiteral("reset all settings and restart the app")) != QMessageBox::Yes)
        {
            return;
        }

        QSettings settings;
        settings.clear();
        settings.sync();
        AppSettings defaults;
        defaults.save();
        qApp->setProperty("settingsResetRequested", true);
        qApp->setProperty("restartAppRequested", true);
        QMessageBox::information(this, QStringLiteral("settings"), QStringLiteral("settings were reset, restarting now"));
        QApplication::quit();
    });

    auto* deleteAll = new QPushButton(QStringLiteral("delete all app data"), page);
    auto* lowEndMode = new QPushButton(QStringLiteral("restart in low-end mode"), page);
    lowEndSaveMode = new QCheckBox(QStringLiteral("save mode"), page);
    lowEndSaveMode->setChecked(base.lowEndSaveMode);
    QObject::connect(lowEndMode, &QPushButton::clicked, this, [this] {
        Q_EMIT lowEndRestartRequested(lowEndSaveMode->isChecked());
    });
    QObject::connect(deleteAll, &QPushButton::clicked, this, [this] {
        if (QMessageBox::question(this, QStringLiteral("app data"), QStringLiteral("delete all app data in the executable folder, reset settings, and restart the app")) != QMessageBox::Yes)
        {
            return;
        }

        QSettings settings;
        settings.clear();
        settings.sync();
        qApp->setProperty("settingsResetRequested", true);

        const QStringList paths = { portableChildPath(QStringLiteral("cache")), portableChildPath(QStringLiteral("data")), portableChildPath(QStringLiteral("config")) };

        if (!schedulePortablePathDeletion(paths, true))
        {
            for (const QString& path : paths)
            {
                removePortablePath(path);
            }

            qApp->setProperty("restartAppRequested", true);
        }

        QMessageBox::information(this, QStringLiteral("app data"), QStringLiteral("app data will be deleted as the app closes, then the app will restart"));
        QApplication::quit();
    });

    auto* lyricSyncButtons = new QWidget(page);
    auto* lyricSyncButtonsLayout = new QVBoxLayout(lyricSyncButtons);
    lyricSyncButtonsLayout->setContentsMargins(0, 0, 0, 0);
    lyricSyncButtonsLayout->setSpacing(4);
    lyricSyncButtonsLayout->addWidget(checkboxRow(lyricsUseMl, QStringLiteral("use ml instead of heuristic"), lyricSyncButtons));
    layout->addRow(QStringLiteral("animated backgrounds"), checkboxRow(gpuAnimatedBackground, QStringLiteral("use gpu with automatic cpu fallback"), page));
    layout->addRow(QStringLiteral("lyric sync"), lyricSyncButtons);
    layout->addRow(QStringLiteral("drive watcher"), checkboxRow(watchMountedVolumes, QStringLiteral("watch mounted library drives"), page));
    layout->addRow(QStringLiteral("incomplete metadata"), checkboxRow(includeIncompleteMetadata, QStringLiteral("include tracks with insufficient metadata"), page));
    layout->addRow(QStringLiteral("playback errors"), checkboxRow(showPlaybackErrors, QStringLiteral("show playback errors"), page));
    layout->addRow(QStringLiteral("absolute covers"), checkboxRow(absoluteCoverCache, QStringLiteral("cache absolute incomprehension covers"), page));
    layout->addRow(QStringLiteral("visualizer refresh"), visualizerRefresh);
    layout->addRow(QStringLiteral("visualizer slope"), visualizerSlope);
    layout->addRow(QStringLiteral("visualizer factor"), visualizerFactor);
    layout->addRow(QStringLiteral("visualizer weighting"), visualizerWeighting);
    layout->addRow(QStringLiteral("progress bar refresh"), progressBarRefresh);
    layout->addRow(QStringLiteral("drive poll interval"), drivePollInterval);
    layout->addRow(QStringLiteral("rescan debounce"), rescanDebounce);
    auto* settingsButtons = new QWidget(page);
    auto* settingsButtonsLayout = new QHBoxLayout(settingsButtons);
    settingsButtonsLayout->setContentsMargins(0, 0, 0, 0);
    settingsButtonsLayout->setSpacing(6);
    settingsButtonsLayout->addWidget(resetSettings);
    settingsButtonsLayout->addStretch(1);

    auto* lyricCacheButtons = new QWidget(page);
    auto* lyricCacheButtonsLayout = new QHBoxLayout(lyricCacheButtons);
    lyricCacheButtonsLayout->setContentsMargins(0, 0, 0, 0);
    lyricCacheButtonsLayout->setSpacing(6);
    lyricCacheButtonsLayout->addWidget(deleteLyricsCache);
    lyricCacheButtonsLayout->addStretch(1);

    auto* appDataButtons = new QWidget(page);
    auto* appDataButtonsLayout = new QHBoxLayout(appDataButtons);
    appDataButtonsLayout->setContentsMargins(0, 0, 0, 0);
    appDataButtonsLayout->setSpacing(6);
    appDataButtonsLayout->addWidget(cleanup);
    appDataButtonsLayout->addWidget(deleteAll);
    appDataButtonsLayout->addStretch(1);

    layout->addRow(QStringLiteral("skin locations"), skinLocationsBox);
    layout->addRow(QStringLiteral("settings"), settingsButtons);
    layout->addRow(QStringLiteral("lyric cache"), lyricCacheButtons);
    auto* lowEndRow = new QWidget(page);
    auto* lowEndRowLayout = new QHBoxLayout(lowEndRow);
    lowEndRowLayout->setContentsMargins(0, 0, 0, 0);
    lowEndRowLayout->setSpacing(6);
    lowEndRowLayout->addWidget(lowEndMode);
    lowEndRowLayout->addWidget(checkboxRow(lowEndSaveMode, QStringLiteral("save mode"), lowEndRow));
    lowEndRowLayout->addStretch(1);

    layout->addRow(QStringLiteral("app data"), appDataButtons);
    layout->addRow(QStringLiteral("low-end mode"), lowEndRow);
    QObject::connect(addSkinDir, &QPushButton::clicked, this, &SettingsDialog::addSkinLocation);
    QObject::connect(removeSkinDir, &QPushButton::clicked, this, &SettingsDialog::removeSkinLocation);
    markFormSignifiers(layout);
    scroll->setWidget(page);
    return scroll;
}

AppSettings SettingsDialog::selectedSettings() const
{
    AppSettings result = base;
    result.folders.clear();

    for (int i = 0; i < folders->count(); ++i)
    {
        result.folders << folders->item(i)->text();
    }

    result.skinName = skin->currentText();
    result.backgroundImagePath = background->text().trimmed();
    result.coverSize = coverSize->value();
    result.albumCoverSize = albumCoverSize->value();
    result.fillBackground = fillBackground->isChecked();
    result.showCoverWindow = showCoverWindow->isChecked();
    result.showVisualizer = showVisualizer->isChecked();
    result.showAlbumCovers = showAlbumCovers->isChecked();
    result.showTrackHeader = showTrackHeader->isChecked();
    result.autoplay = autoplay->isChecked();
    result.useGaplessQueue = useGaplessQueue->isChecked();
    result.outputDeviceName = outputDevice->currentText() == QStringLiteral("default") ? QString() : outputDevice->currentText().trimmed();
    result.outputSampleRate = outputSampleRate->value();
    result.outputChannels = outputChannels->value();
    result.restoreQueue = restoreQueue->isChecked();
    result.preferPauseOverPlay = preferPauseOverPlay ? preferPauseOverPlay->isChecked() : result.preferPauseOverPlay;
    result.scanOnStart = scanOnStart->isChecked();
    result.extendedSearch = extendedSearch->isChecked();
    result.showTrackNumbers = showTrackNumbers->isChecked();
    result.showTrackArtists = showTrackArtists->isChecked();
    result.watchMountedVolumes = watchMountedVolumes->isChecked();
    result.showPlaybackErrors = showPlaybackErrors->isChecked();
    result.includeIncompleteMetadata = includeIncompleteMetadata->isChecked();
    result.absoluteCoverCache = absoluteCoverCache->isChecked();
    result.lyricsUseMl = lyricsUseMl ? lyricsUseMl->isChecked() : result.lyricsUseMl;
    result.gpuAnimatedBackground = gpuAnimatedBackground ? gpuAnimatedBackground->isChecked() : result.gpuAnimatedBackground;
    result.lowEndSaveMode = lowEndSaveMode ? lowEndSaveMode->isChecked() : result.lowEndSaveMode;
    result.downloadLocation = downloadLocation ? downloadLocation->text().trimmed() : QString();
    result.checkForUpdates = checkForUpdates ? checkForUpdates->isChecked() : result.checkForUpdates;
    result.discordRichPresence = discordRichPresence ? discordRichPresence->isChecked() : result.discordRichPresence;
    result.visualizerRefreshMs = visualizerRefresh->value();
    result.visualizerSlopeDbPerOctave = visualizerSlope->value();
    result.visualizerFactor = visualizerFactor->value();
    result.visualizerWeighting = visualizerWeighting->currentText();
    result.progressBarRefreshMs = progressBarRefresh->value();
    result.extraSkinDirs.clear();

    if (skinLocations)
    {
        for (int i = 0; i < skinLocations->count(); ++i)
        {
            result.extraSkinDirs << skinLocations->item(i)->text();
        }
    }

    result.drivePollIntervalMs = drivePollInterval->value();
    result.rescanDebounceMs = rescanDebounce->value();
    result.trackFormat.clear();

    if (nowPlayingCover->isChecked())
    {
        result.trackFormat << QStringLiteral("cover");
    }

    if (nowPlayingArtist->isChecked())
    {
        result.trackFormat << QStringLiteral("artist");
    }

    if (nowPlayingAlbum->isChecked())
    {
        result.trackFormat << QStringLiteral("album");
    }

    if (nowPlayingTrack->isChecked())
    {
        result.trackFormat << QStringLiteral("track");
    }

    result.lastfmUsername = lastfmUsername->text().trimmed();
    result.lastfmSessionKey = lastfmSessionKey->text().trimmed();
    result.dsp = dsp->settings();
    return result;
}

void SettingsDialog::addFolder()
{
    QFileDialog dialog(this, QStringLiteral("add music folder"));
    dialog.setFileMode(QFileDialog::Directory);
    dialog.setOption(QFileDialog::ShowDirsOnly, true);
    const QString musicPath = QStandardPaths::writableLocation(QStandardPaths::MusicLocation);

    if (QFileInfo(musicPath).isDir())
    {
        dialog.setDirectory(musicPath);
    }

    prepareFileDialog(&dialog, selectedSettings());

    if (dialog.exec() != QDialog::Accepted || dialog.selectedFiles().isEmpty())
    {
        return;
    }

    const QString folder = dialog.selectedFiles().first();

    const QString normalized = normalizeFolderPath(folder);

    for (int i = 0; i < folders->count(); ++i)
    {
        const QString existing = normalizeFolderPath(folders->item(i)->text());

        if (normalized == existing || normalized.startsWith(existing) || existing.startsWith(normalized))
        {
            QMessageBox::information(this, QStringLiteral("folders"), QStringLiteral("that folder overlaps an existing folder"));
            return;
        }
    }

    folders->addItem(QDir::toNativeSeparators(folder));
    fitListHeight(folders, 170);
}

void SettingsDialog::removeFolder()
{
    qDeleteAll(folders->selectedItems());
    fitListHeight(folders, 170);
}

void SettingsDialog::chooseBackground()
{
    QFileDialog dialog(this, QStringLiteral("choose background image"));
    dialog.setNameFilter(QStringLiteral("images (*.png *.jpg *.jpeg *.bmp *.webp *.gif)"));
    dialog.setFileMode(QFileDialog::ExistingFile);
    prepareFileDialog(&dialog, selectedSettings());

    if (dialog.exec() == QDialog::Accepted && !dialog.selectedFiles().isEmpty())
    {
        background->setText(dialog.selectedFiles().first());
    }
}


void SettingsDialog::chooseDownloadLocation()
{
    QFileDialog dialog(this, QStringLiteral("download location"));
    dialog.setFileMode(QFileDialog::Directory);
    dialog.setOption(QFileDialog::ShowDirsOnly, true);
    prepareFileDialog(&dialog, selectedSettings());

    if (dialog.exec() == QDialog::Accepted && !dialog.selectedFiles().isEmpty() && downloadLocation)
    {
        downloadLocation->setText(QDir::toNativeSeparators(dialog.selectedFiles().first()));
    }
}

void SettingsDialog::addSkinLocation()
{
    QFileDialog dialog(this, QStringLiteral("add skin location"));
    dialog.setFileMode(QFileDialog::Directory);
    dialog.setOption(QFileDialog::ShowDirsOnly, true);
    prepareFileDialog(&dialog, selectedSettings());

    if (dialog.exec() == QDialog::Accepted && !dialog.selectedFiles().isEmpty() && skinLocations)
    {
        const QString clean = QDir::fromNativeSeparators(QDir::cleanPath(dialog.selectedFiles().first()));

        for (int i = 0; i < skinLocations->count(); ++i)
        {
            if (QDir::fromNativeSeparators(QDir::cleanPath(skinLocations->item(i)->text())) == clean)
            {
                return;
            }
        }

        skinLocations->addItem(clean);
        fitListHeight(skinLocations, 120);

        if (skin)
        {
            QDir dir(clean);
            const QFileInfoList files = dir.entryInfoList({ QStringLiteral("*.json") }, QDir::Files, QDir::Name);

            for (const QFileInfo& file : files)
            {
                const QString name = file.completeBaseName();

                if (skin->findText(name) < 0)
                {
                    skin->addItem(name);
                }
            }
        }
    }
}

void SettingsDialog::removeSkinLocation()
{
    if (skinLocations)
    {
        delete skinLocations->takeItem(skinLocations->currentRow());
        fitListHeight(skinLocations, 120);
    }
}

void SettingsDialog::lastfmLogin()
{
    const QString username = lastfmUsername->text().trimmed();
    const QString password = lastfmPassword->text();

    if (username.isEmpty() || password.isEmpty())
    {
        lastfmStatus->setText(QStringLiteral("enter username and password"));
        return;
    }

    QMap<QString, QString> params;
    params.insert(QStringLiteral("method"), QStringLiteral("auth.getMobileSession"));
    params.insert(QStringLiteral("username"), username);
    params.insert(QStringLiteral("password"), password);
    params.insert(QStringLiteral("api_key"), QString::fromLatin1(lastfmKey));
    params.insert(QStringLiteral("api_sig"), signParams(params));
    params.insert(QStringLiteral("format"), QStringLiteral("json"));

    QUrlQuery body;

    for (auto it = params.cbegin(); it != params.cend(); ++it)
    {
        body.addQueryItem(it.key(), it.value());
    }

    QNetworkRequest request{QUrl(QStringLiteral("https://ws.audioscrobbler.com/2.0/"))};
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/x-www-form-urlencoded"));
    lastfmStatus->setText(QStringLiteral("logging in"));
    QNetworkReply* reply = network.post(request, body.query(QUrl::FullyEncoded).toUtf8());
    QObject::connect(reply, &QNetworkReply::finished, this, [this, reply] {
        const QJsonDocument doc = QJsonDocument::fromJson(reply->readAll());
        const QJsonObject root = doc.object();
        const QJsonObject session = root.value(QStringLiteral("session")).toObject();
        const QString key = session.value(QStringLiteral("key")).toString();
        const QString name = session.value(QStringLiteral("name")).toString();

        if (!key.isEmpty())
        {
            lastfmSessionKey->setText(key);
            lastfmUsername->setText(name.isEmpty() ? lastfmUsername->text().trimmed() : name);
            lastfmPassword->clear();
            lastfmStatus->setText(QStringLiteral("logged in"));
        }
        else
        {
            const QString message = root.value(QStringLiteral("message")).toString(QStringLiteral("login failed"));
            lastfmStatus->setText(message.toLower());
        }

        reply->deleteLater();
    });
}

void SettingsDialog::lastfmLogout()
{
    lastfmSessionKey->clear();
    lastfmPassword->clear();
    lastfmStatus->setText(QStringLiteral("logged out"));
}

void SettingsDialog::loadSkinCreator(const QString& name)
{
    if (skinTextFields.isEmpty())
    {
        return;
    }

    const Skin loaded = SkinManager::load(name);
    skinTextFields[QStringLiteral("name")]->setText(loaded.name);
    skinTextFields[QStringLiteral("base")]->setText(loaded.base);
    skinTextFields[QStringLiteral("panel")]->setText(loaded.panel);
    skinTextFields[QStringLiteral("panelAlt")]->setText(loaded.panelAlt);
    skinTextFields[QStringLiteral("text")]->setText(loaded.text);
    skinTextFields[QStringLiteral("muted")]->setText(loaded.muted);
    skinTextFields[QStringLiteral("accent")]->setText(loaded.accent);
    skinTextFields[QStringLiteral("accentText")]->setText(loaded.accentText);
    skinTextFields[QStringLiteral("border")]->setText(loaded.border);
    skinTextFields[QStringLiteral("selection")]->setText(loaded.selection);
    skinTextFields[QStringLiteral("danger")]->setText(loaded.danger);
    skinTextFields[QStringLiteral("fontFamily")]->setText(loaded.fontFamily);
    skinIntFields[QStringLiteral("radius")]->setValue(loaded.radius);
    skinIntFields[QStringLiteral("fontSize")]->setValue(loaded.fontSize);
    skinIntFields[QStringLiteral("spacing")]->setValue(loaded.spacing);
    skinIntFields[QStringLiteral("windowOpacity")]->setValue(loaded.windowOpacity);
    skinIntFields[QStringLiteral("panelOpacity")]->setValue(loaded.panelOpacity);
    skinIntFields[QStringLiteral("controlOpacity")]->setValue(loaded.controlOpacity);
    skinIntFields[QStringLiteral("backgroundPanelOpacity")]->setValue(loaded.backgroundPanelOpacity);
    skinIntFields[QStringLiteral("backgroundControlOpacity")]->setValue(loaded.backgroundControlOpacity);
    skinIntFields[QStringLiteral("backgroundBlurRadius")]->setValue(loaded.backgroundBlurRadius);
    skinIntFields[QStringLiteral("albumCoverSize")]->setValue(loaded.albumCoverSize);
}

void SettingsDialog::saveSkinCreator()
{
    Skin value;
    value.name = skinTextFields.value(QStringLiteral("name"))->text().trimmed();
    value.base = skinTextFields.value(QStringLiteral("base"))->text().trimmed();
    value.panel = skinTextFields.value(QStringLiteral("panel"))->text().trimmed();
    value.panelAlt = skinTextFields.value(QStringLiteral("panelAlt"))->text().trimmed();
    value.text = skinTextFields.value(QStringLiteral("text"))->text().trimmed();
    value.muted = skinTextFields.value(QStringLiteral("muted"))->text().trimmed();
    value.accent = skinTextFields.value(QStringLiteral("accent"))->text().trimmed();
    value.accentText = skinTextFields.value(QStringLiteral("accentText"))->text().trimmed();
    value.border = skinTextFields.value(QStringLiteral("border"))->text().trimmed();
    value.selection = skinTextFields.value(QStringLiteral("selection"))->text().trimmed();
    value.danger = skinTextFields.value(QStringLiteral("danger"))->text().trimmed();
    value.fontFamily = skinTextFields.value(QStringLiteral("fontFamily"))->text().trimmed();
    value.radius = skinIntFields.value(QStringLiteral("radius"))->value();
    value.fontSize = skinIntFields.value(QStringLiteral("fontSize"))->value();
    value.spacing = skinIntFields.value(QStringLiteral("spacing"))->value();
    value.windowOpacity = skinIntFields.value(QStringLiteral("windowOpacity"))->value();
    value.panelOpacity = skinIntFields.value(QStringLiteral("panelOpacity"))->value();
    value.controlOpacity = skinIntFields.value(QStringLiteral("controlOpacity"))->value();
    value.backgroundPanelOpacity = skinIntFields.value(QStringLiteral("backgroundPanelOpacity"))->value();
    value.backgroundControlOpacity = skinIntFields.value(QStringLiteral("backgroundControlOpacity"))->value();
    value.backgroundBlurRadius = skinIntFields.value(QStringLiteral("backgroundBlurRadius"))->value();
    value.albumCoverSize = skinIntFields.value(QStringLiteral("albumCoverSize"))->value();

    if (!SkinManager::save(value))
    {
        QMessageBox::warning(this, QStringLiteral("skin creator"), QStringLiteral("could not save skin"));
        return;
    }

    skin->clear();
    skin->addItems(SkinManager::availableSkins());
    const int index = skin->findText(value.name);
    skin->setCurrentIndex(index >= 0 ? index : 0);
    Q_EMIT skinPreviewRequested(skin->currentText());
}


void SettingsDialog::openDspDialog()
{
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("dsp"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* panel = new DspPanel(&dialog);
    panel->setSettings(dsp ? dsp->settings() : base.dsp);
    layout->addWidget(panel, 1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("save"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("cancel"));
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    if (QScreen* screen = QGuiApplication::screenAt(frameGeometry().center()))
    {
        const QRect available = screen->availableGeometry().adjusted(56, 56, -56, -56);
        dialog.resize(available.size());
        dialog.move(available.center() - dialog.rect().center());
    }

    applyDialogLook(&dialog, selectedSettings());

    if (dialog.exec() == QDialog::Accepted && dsp)
    {
        dsp->setSettings(panel->settings());
    }
}

void SettingsDialog::openSkinCreatorDialog()
{
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("skin creator"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* scroll = new QScrollArea(&dialog);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* page = skinCreatorPage();
    page->setParent(scroll);
    scroll->setWidget(page);
    layout->addWidget(scroll, 1);
    auto* close = new QPushButton(QStringLiteral("close"), &dialog);
    layout->addWidget(close, 0, Qt::AlignRight);
    QObject::connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);

    if (QScreen* screen = QGuiApplication::screenAt(frameGeometry().center()))
    {
        const QRect available = screen->availableGeometry().adjusted(56, 56, -56, -56);
        dialog.resize(available.size());
        dialog.move(available.center() - dialog.rect().center());
    }

    applyDialogLook(&dialog, selectedSettings());
    dialog.exec();
    skinTextFields.clear();
    skinIntFields.clear();
}
