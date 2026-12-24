#pragma once
#include <QDir>
#include <QFileInfo>
#include <QString>

namespace ProjectMediaPaths {
inline bool isVirtualNestedSequencePath(const QString &path)
{
    return path.startsWith(QStringLiteral("nest://"), Qt::CaseSensitive);
}

inline QString toStoredPath(const QString &projectFilePath, const QString &mediaPath)
{
    if (mediaPath.isEmpty()) return {};
    if (isVirtualNestedSequencePath(mediaPath)) return mediaPath;
    if (!QFileInfo(mediaPath).isAbsolute())
        return QDir::fromNativeSeparators(QDir::cleanPath(mediaPath));
    return QDir::fromNativeSeparators(
        QFileInfo(projectFilePath).absoluteDir().relativeFilePath(mediaPath));
}
inline QString resolveStoredPath(const QString &projectFilePath, const QString &storedPath)
{
    if (storedPath.isEmpty()) return {};
    // Nested sequence container IDs are virtual timeline identifiers, not file paths.
    if (isVirtualNestedSequencePath(storedPath)) return storedPath;
    const QString resolved = QFileInfo(storedPath).isAbsolute()
        ? storedPath : QFileInfo(projectFilePath).absoluteDir().absoluteFilePath(storedPath);
    return QDir::cleanPath(resolved);
}
}
