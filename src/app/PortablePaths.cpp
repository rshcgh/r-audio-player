#include "app/PortablePaths.h"

#include <QCoreApplication>
#include <QDir>
#include <QSettings>

namespace
{
    QString cleanChild(QString child)
    {
        child.replace(QLatin1Char('\\'), QLatin1Char('/'));
        while (child.startsWith(QLatin1Char('/')))
        {
            child.remove(0, 1);
        }
        return child;
    }

    QString ensureDir(const QString& path)
    {
        QDir().mkpath(path);
        return QDir::cleanPath(path);
    }
}

QString PortablePaths::rootDir()
{
    return QDir::cleanPath(QCoreApplication::applicationDirPath());
}

QString PortablePaths::configDir()
{
    return ensureDir(QDir(rootDir()).filePath(QStringLiteral("config")));
}

QString PortablePaths::dataDir()
{
    return ensureDir(QDir(rootDir()).filePath(QStringLiteral("data")));
}

QString PortablePaths::cacheDir()
{
    return ensureDir(QDir(rootDir()).filePath(QStringLiteral("cache")));
}

QString PortablePaths::settingsFile()
{
    return QDir(configDir()).filePath(QStringLiteral("settings.ini"));
}

QString PortablePaths::playlistsDir()
{
    return ensureDir(QDir(dataDir()).filePath(QStringLiteral("playlists")));
}

QString PortablePaths::updatesDir()
{
    return ensureDir(QDir(cacheDir()).filePath(QStringLiteral("updates")));
}

QString PortablePaths::lockDir()
{
    return dataDir();
}

QString PortablePaths::customSkinsDir()
{
    return ensureDir(QDir(dataDir()).filePath(QStringLiteral("skins")));
}

QString PortablePaths::pathInData(const QString& child)
{
    return QDir(dataDir()).filePath(cleanChild(child));
}

QString PortablePaths::pathInCache(const QString& child)
{
    return QDir(cacheDir()).filePath(cleanChild(child));
}

void PortablePaths::configureSettings()
{
    const QString dir = configDir();
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir);
    QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, dir);
}
