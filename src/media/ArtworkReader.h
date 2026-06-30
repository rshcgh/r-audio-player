#pragma once

#include <QPixmap>
#include <QString>

class ArtworkReader
{
public:
    static QPixmap read(const QString& path, int size, bool allowFolderFallback = true);
    static QPixmap readFolder(const QString& path, int size);
};
