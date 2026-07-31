#include "ui/MainWindow.h"
#include "app/PortablePaths.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileDevice>
#include <QFontMetrics>
#include <QGraphicsBlurEffect>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QProgressBar>
#include <QSaveFile>
#include <QScrollArea>
#include <QSettings>
#include <QStandardPaths>
#include <QTextStream>
#include <QUrl>
#include <QVersionNumber>

#include <memory>

namespace
{
    QString normalizedUpdateTag(QString tag)
    {
        tag = tag.trimmed();

        if (tag.startsWith(QLatin1Char('v'), Qt::CaseInsensitive))
        {
            tag.remove(0, 1);
        }

        return tag;
    }

    QString appVersionText()
    {
        return QString::fromLatin1(APP_VERSION).trimmed();
    }

    bool remoteVersionIsNewer(const QString& tag, const QString& localText = appVersionText())
    {
        const QString remoteText = normalizedUpdateTag(tag);
        const QString local = normalizedUpdateTag(localText);
        const QVersionNumber remote = QVersionNumber::fromString(remoteText);
        const QVersionNumber current = QVersionNumber::fromString(local);

        if (!remote.isNull() && !current.isNull())
        {
            return QVersionNumber::compare(remote, current) > 0;
        }

        return !remoteText.isEmpty() && remoteText != local;
    }

    QString escapedPowerShellSingleQuoted(QString value)
    {
        value.replace(QLatin1Char('\''), QStringLiteral("''"));
        return value;
    }

    QString escapedShellSingleQuoted(QString value)
    {
        value.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
        return QStringLiteral("'%1'").arg(value);
    }

    QString platformUpdateAssetName(bool ml)
    {
#if defined(Q_OS_WIN)
        return ml ? QStringLiteral("r-audio-player-windows-ml.zip") : QStringLiteral("r-audio-player-windows.zip");
#elif defined(Q_OS_MACOS)
        return ml ? QStringLiteral("r-audio-player-macos-ml.zip") : QStringLiteral("r-audio-player-macos.zip");
#else
        return ml ? QStringLiteral("r-audio-player-linux-ml.zip") : QStringLiteral("r-audio-player-linux.zip");
#endif
    }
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
    setLyricsBuildStatusVisible(false);

    if (updateOverlay)
    {
        updateOverlay->hide();
        updateOverlay->setProperty("lyricsBuildPrompt", false);
        updateOverlay->setProperty("lyricsBuildRunning", false);
        updateOverlay->setProperty("variantPrompt", false);
    }

    if (lyricsBuildCancel)
    {
        lyricsBuildCancel->store(true);
        lyricsBuildCancel.reset();
    }

    if (updateYesButton)
    {
        updateYesButton->show();
        updateYesButton->setEnabled(true);
    }

    if (updateNoButton)
    {
        updateNoButton->show();
        updateNoButton->setEnabled(true);
    }

    if (updateAskAgainButton)
    {
        updateAskAgainButton->show();
        updateAskAgainButton->setEnabled(true);
    }

    if (updateModeButton)
    {
        updateModeButton->hide();
        updateModeButton->setEnabled(true);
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

void MainWindow::showUpdateOverlay(const QString& tag, const QString& baseName, const QString& baseUrl, const QString& mlName, const QString& mlUrl, const QString& notes)
{
    if (!updateOverlay || !updateOverlayLabel)
    {
        return;
    }

    pendingUpdateTag = tag;
    pendingUpdateBaseAssetName = baseName;
    pendingUpdateBaseAssetUrl = baseUrl;
    pendingUpdateMlAssetName = mlName;
    pendingUpdateMlAssetUrl = mlUrl;
    pendingUpdateAssetName.clear();
    pendingUpdateAssetUrl.clear();
    pendingUpdateNotes = notes.trimmed();
    updateOverlay->setProperty("variantPrompt", false);
    updateOverlay->setProperty("lyricsBuildPrompt", false);
    updateOverlay->setProperty("lyricsBuildRunning", false);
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
    updateYesButton->show();
    updateNoButton->show();
    updateAskAgainButton->show();
    updateYesButton->setText(QStringLiteral("yes"));
    updateNoButton->setText(QStringLiteral("no"));
    updateAskAgainButton->setText(QStringLiteral("ask again next time"));
    if (updateModeButton)
    {
        updateModeButton->hide();
    }
    updateYesButton->setEnabled(!pendingUpdateBaseAssetUrl.isEmpty() || !pendingUpdateMlAssetUrl.isEmpty());
    updateNoButton->setEnabled(true);
    updateAskAgainButton->setEnabled(true);
    updateYesButton->setToolTip((pendingUpdateBaseAssetUrl.isEmpty() && pendingUpdateMlAssetUrl.isEmpty()) ? QStringLiteral("no release zip was found") : QString());
    updateUpdateOverlayGeometry();
    setUpdateBackdropBlur(true);
    updateOverlay->show();
    updateOverlay->raise();
}

void MainWindow::showUpdateVariantOverlay()
{
    if (!updateOverlay || !updateOverlayLabel)
    {
        return;
    }

    if (pendingUpdateBaseAssetUrl.isEmpty() && pendingUpdateMlAssetUrl.isEmpty())
    {
        hideUpdateOverlay();
        QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/rshcgh/r-audio-player/releases/latest")));
        return;
    }

    updateOverlay->setProperty("variantPrompt", true);
    updateOverlay->setProperty("lyricsBuildPrompt", false);
    updateOverlay->setProperty("lyricsBuildRunning", false);
    updateOverlayLabel->setText(QStringLiteral("which version do you want to install?"));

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

    updateYesButton->setText(QStringLiteral("base"));
    updateNoButton->setText(QStringLiteral("base + ml"));
    updateAskAgainButton->setText(QStringLiteral("cancel"));
    if (updateModeButton)
    {
        updateModeButton->hide();
    }
    updateYesButton->setEnabled(!pendingUpdateBaseAssetUrl.isEmpty());
    updateNoButton->setEnabled(!pendingUpdateMlAssetUrl.isEmpty());
    updateAskAgainButton->setEnabled(true);
    updateYesButton->setToolTip(pendingUpdateBaseAssetUrl.isEmpty() ? QStringLiteral("%1 was not found").arg(platformUpdateAssetName(false)) : QString());
    updateNoButton->setToolTip(pendingUpdateMlAssetUrl.isEmpty() ? QStringLiteral("%1 was not found").arg(platformUpdateAssetName(true)) : QString());
    updateUpdateOverlayGeometry();
}

void MainWindow::checkForUpdates()
{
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

        QString baseName;
        QString baseUrl;
        QString mlName;
        QString mlUrl;
        const QJsonArray assets = root.value(QStringLiteral("assets")).toArray();

        for (const QJsonValue& value : assets)
        {
            const QJsonObject asset = value.toObject();
            const QString name = asset.value(QStringLiteral("name")).toString();
            const QString url = asset.value(QStringLiteral("browser_download_url")).toString();

            if (url.isEmpty())
            {
                continue;
            }

            if (name.compare(platformUpdateAssetName(false), Qt::CaseInsensitive) == 0)
            {
                baseName = name;
                baseUrl = url;
            }
            else if (name.compare(platformUpdateAssetName(true), Qt::CaseInsensitive) == 0)
            {
                mlName = name;
                mlUrl = url;
            }
        }

        showUpdateOverlay(tag, baseName, baseUrl, mlName, mlUrl, notes);
    });
}

void MainWindow::installPendingUpdate()
{
    if (pendingUpdateAssetUrl.isEmpty())
    {
        hideUpdateOverlay();
        QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/rshcgh/r-audio-player/releases/latest")));
        return;
    }

    if (updateOverlay)
    {
        updateOverlay->setProperty("variantPrompt", false);
    }

    if (updateOverlayLabel)
    {
        updateOverlayLabel->setText(QStringLiteral("downloading %1 ...").arg(pendingUpdateAssetName.isEmpty() ? QStringLiteral("update") : pendingUpdateAssetName));
    }

    if (updateYesButton)
    {
        updateYesButton->setText(QStringLiteral("yes"));
        updateYesButton->setEnabled(false);
    }

    if (updateNoButton)
    {
        updateNoButton->setText(QStringLiteral("no"));
        updateNoButton->setEnabled(false);
    }

    if (updateAskAgainButton)
    {
        updateAskAgainButton->setText(QStringLiteral("ask again next time"));
        updateAskAgainButton->setEnabled(false);
    }

    if (updateModeButton)
    {
        updateModeButton->hide();
    }

    if (updateDownloadProgress)
    {
        updateDownloadProgress->setRange(0, 100);
        updateDownloadProgress->setValue(0);
        updateDownloadProgress->show();
    }

    const QString updateDir = PortablePaths::updatesDir();
    QDir().mkpath(updateDir);
    const QString safeName = pendingUpdateAssetName.isEmpty() ? QStringLiteral("r_audio_player_update.zip") : QFileInfo(pendingUpdateAssetName).fileName();
    const QString zipPath = QDir(updateDir).filePath(safeName);
    QFile::remove(zipPath);
    QNetworkRequest request{QUrl(pendingUpdateAssetUrl)};
    request.setRawHeader("User-Agent", "r-audio-player");
    auto output = std::make_shared<QSaveFile>(zipPath);

    if (!output->open(QIODevice::WriteOnly))
    {
        updateOverlayLabel->setText(QStringLiteral("could not save update zip"));
        updateDownloadProgress->hide();
        updateNoButton->setEnabled(true);
        updateAskAgainButton->setEnabled(true);
        return;
    }

    auto writeFailed = std::make_shared<bool>(false);
    QNetworkReply* reply = network.get(request);
    QObject::connect(reply, &QIODevice::readyRead, this, [reply, output, writeFailed] {
        const QByteArray chunk = reply->readAll();

        if (!chunk.isEmpty() && output->write(chunk) != chunk.size())
        {
            *writeFailed = true;
        }
    });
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
    QObject::connect(reply, &QNetworkReply::finished, this, [this, reply, output, writeFailed, zipPath, updateDir] {
        const QByteArray tail = reply->readAll();

        if (!tail.isEmpty() && output->write(tail) != tail.size())
        {
            *writeFailed = true;
        }

        const bool downloaded = reply->error() == QNetworkReply::NoError && !*writeFailed && output->commit();

        if (!downloaded)
        {
            output->cancelWriting();
        }

        reply->deleteLater();

        if (!downloaded)
        {
            if (updateOverlayLabel)
            {
                const QString reason = reply->error() == QNetworkReply::NoError ? QStringLiteral("could not save update zip") : reply->errorString();
                updateOverlayLabel->setText(QStringLiteral("update download failed: %1").arg(reason));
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

        const QString targetDir = QCoreApplication::applicationDirPath();
        const QString exePath = QCoreApplication::applicationFilePath();
        const QString extractDir = QDir(updateDir).filePath(QStringLiteral("extracted"));
#if defined(Q_OS_WIN)
        const QString scriptPath = QDir(updateDir).filePath(QStringLiteral("apply-update.ps1"));
#else
        const QString scriptPath = QDir(updateDir).filePath(QStringLiteral("apply-update.sh"));
#endif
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
#if defined(Q_OS_WIN)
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
#else
        out << QStringLiteral("pid_to_wait=%1\n").arg(QCoreApplication::applicationPid());
        out << QStringLiteral("zip=%1\n").arg(escapedShellSingleQuoted(zipPath));
        out << QStringLiteral("target=%1\n").arg(escapedShellSingleQuoted(targetDir));
        out << QStringLiteral("exe=%1\n").arg(escapedShellSingleQuoted(exePath));
        out << QStringLiteral("extract=%1\n").arg(escapedShellSingleQuoted(extractDir));
        out << QStringLiteral("while kill -0 \"$pid_to_wait\" 2>/dev/null; do sleep 0.25; done\n");
        out << QStringLiteral("rm -rf \"$extract\"\n");
        out << QStringLiteral("mkdir -p \"$extract\"\n");
        out << QStringLiteral("if command -v unzip >/dev/null 2>&1; then unzip -oq \"$zip\" -d \"$extract\"; else open \"$zip\" 2>/dev/null || xdg-open \"$zip\" 2>/dev/null || true; exit 0; fi\n");
        out << QStringLiteral("set -- \"$extract\"/*\n");
        out << QStringLiteral("if [ \"$#\" -eq 1 ] && [ -d \"$1\" ]; then source=\"$1\"; else source=\"$extract\"; fi\n");
        out << QStringLiteral("find \"$source\" -mindepth 1 -maxdepth 1 ! -name '.github' ! -name '.vscode' -exec cp -Rf {} \"$target\" \\;\n");
        out << QStringLiteral("chmod +x \"$exe\" 2>/dev/null || true\n");
        out << QStringLiteral("\"$exe\" >/dev/null 2>&1 &\n");
#endif
        script.close();
#if !defined(Q_OS_WIN)
        QFile::setPermissions(scriptPath, QFile::permissions(scriptPath) | QFileDevice::ExeOwner | QFileDevice::ExeGroup | QFileDevice::ExeOther);
#endif

        if (updateOverlayLabel)
        {
            updateOverlayLabel->setText(QStringLiteral("installing update ..."));
        }

        if (updateDownloadProgress)
        {
            updateDownloadProgress->setRange(0, 100);
            updateDownloadProgress->setValue(100);
        }

#if defined(Q_OS_WIN)
        QProcess::startDetached(QStringLiteral("powershell.exe"), QStringList{ QStringLiteral("-NoProfile"), QStringLiteral("-ExecutionPolicy"), QStringLiteral("Bypass"), QStringLiteral("-File"), QDir::toNativeSeparators(scriptPath) });
#else
        QProcess::startDetached(QStringLiteral("/bin/sh"), QStringList{ scriptPath });
#endif
        QCoreApplication::quit();
    });
}
