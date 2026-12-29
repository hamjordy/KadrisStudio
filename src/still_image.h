#pragma once

#include <QFileInfo>
#include <QString>
#include <QStringList>

namespace KadrisMedia {
// Single-frame formats. GIF and WebP are left out because they can be animated.
inline bool isStillImage(const QString &path)
{
    static const QStringList suffixes = {"png", "jpg", "jpeg", "bmp", "tif", "tiff"};
    return suffixes.contains(QFileInfo(path).suffix().toLower());
}
}
