#include "app/BackgroundImage.h"

#include <QFileInfo>
#include <QImageReader>

namespace BackgroundImage
{
bool isValid(const QString& path)
{
    if (path.trimmed().isEmpty())
    {
        return true;
    }

    const QFileInfo info(path);

    if (!info.isFile())
    {
        return false;
    }

    QImageReader reader(info.absoluteFilePath());
    return reader.canRead();
}

bool isActive(const QString& path)
{
    return !path.trimmed().isEmpty() && isValid(path);
}
}
