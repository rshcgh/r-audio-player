#pragma once

#include <QString>

namespace PortablePaths
{
    QString rootDir();
    QString configDir();
    QString dataDir();
    QString cacheDir();
    QString settingsFile();
    QString playlistsDir();
    QString updatesDir();
    QString lockDir();
    QString customSkinsDir();
    QString pathInData(const QString& child);
    QString pathInCache(const QString& child);
    void configureSettings();
}
