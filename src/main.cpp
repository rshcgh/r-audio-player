#include <QApplication>
#include <QCoreApplication>
#include <QCursor>
#include <QDir>
#include <QGuiApplication>
#include <QIcon>
#include <QLockFile>
#include <QScreen>
#include <QStandardPaths>

#include "app/AppSettings.h"
#include "app/Skin.h"
#include "ui/MainWindow.h"

#ifndef APP_NAME
#define APP_NAME "r audio player"
#endif

int main(int argc, char** argv)
{
    QApplication::setAttribute(Qt::AA_UseDesktopOpenGL);
    QApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral(APP_NAME));
    QCoreApplication::setOrganizationName(QStringLiteral("rshc"));
    QCoreApplication::setOrganizationDomain(QStringLiteral("github.com/rshc/r-audio-player"));
    app.setWindowIcon(QIcon(QStringLiteral(":/icons/app.png")));

    const QString lockDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(lockDir);
    QLockFile lock(QDir(lockDir).filePath(QStringLiteral("instance.lock")));
#ifdef _WIN32
    lock.setStaleLockTime(0);
#else
    lock.setStaleLockTime(1);
#endif

    if (!lock.tryLock(0))
    {
        return 0;
    }

    AppSettings settings;
    settings.load();
    SkinManager::apply(SkinManager::load(settings.skinName));

    MainWindow window(&settings);
    QScreen* screen = QGuiApplication::screenAt(QCursor::pos());

    if (!screen)
    {
        screen = QGuiApplication::primaryScreen();
    }

    if (screen)
    {
        const QRect available = screen->availableGeometry();
        window.resize(available.width() * 0.62, available.height() * 0.62);
        window.move(available.center() - window.rect().center());
    }

    window.show();
    const int result = app.exec();
    settings.save();
    return result;
}
