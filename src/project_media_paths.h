#pragma once
#include <QDir>
#include <QFileInfo>
#include <QSet>
#include <QString>
#include <QStringList>

namespace ProjectMediaPaths {
inline bool isExistingRegularFile(const QString &path)
{
    const QFileInfo info(path);
    return info.exists() && info.isFile();
}


inline QStringList uniqueExistingRegularFiles(const QStringList &paths)
{
    QStringList uniquePaths;
    QSet<QString> seen;
    for (const QString &path : paths) {
        const QFileInfo info(path);
        if (!info.exists() || !info.isFile()) continue;
        const QString canonical = info.canonicalFilePath();
        if (canonical.isEmpty()) continue;
#ifdef Q_OS_WIN
        const QString key = canonical.toCaseFolded();
#else
        const QString key = canonical;
#endif
        if (seen.contains(key)) continue;
        seen.insert(key);
        uniquePaths.append(canonical);
    }
    return uniquePaths;
}

inline QString toStoredPath(const QString &projectFilePath, const QString &mediaPath)
{
    if (mediaPath.isEmpty()) return {};
    // Nested sequences carry an internal URI, not a filesystem media path.
    if (mediaPath.startsWith(QStringLiteral("nest://"), Qt::CaseInsensitive))
        return mediaPath;
    if (!QFileInfo(mediaPath).isAbsolute())
        return QDir::fromNativeSeparators(QDir::cleanPath(mediaPath));
    return QDir::fromNativeSeparators(
        QFileInfo(projectFilePath).absoluteDir().relativeFilePath(mediaPath));
}
inline QString resolveStoredPath(const QString &projectFilePath, const QString &storedPath)
{
    if (storedPath.isEmpty()) return {};
    // Preserve internal nested-sequence identifiers when opening a project.
    if (storedPath.startsWith(QStringLiteral("nest://"), Qt::CaseInsensitive))
        return storedPath;
    const QString resolved = QFileInfo(storedPath).isAbsolute()
        ? storedPath : QFileInfo(projectFilePath).absoluteDir().absoluteFilePath(storedPath);
    return QDir::cleanPath(resolved);
}
}
