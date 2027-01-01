#pragma once
#include <QDir>
#include <QFileInfo>
#include <QSet>
#include <QString>
#include <QStringList>

namespace ProjectMediaPaths {
inline const QStringList &supportedMediaExtensions()
{
    static const QStringList extensions{
        "mp4", "mov", "mkv", "avi", "webm", "m4v",
        "mp3", "wav", "aac", "flac", "ogg", "m4a", "aiff", "aif", "wma", "opus",
        "png", "jpg", "jpeg", "tif", "tiff", "bmp", "webp", "gif"
    };
    return extensions;
}

inline bool isSupportedMediaFile(const QString &path)
{
    return supportedMediaExtensions().contains(QFileInfo(path).suffix().toLower());
}

inline bool isExistingRegularFile(const QString &path)
{
    const QFileInfo info(path);
    return info.exists() && info.isFile();
}

inline QString normalizedPathKey(const QString &path)
{
    const QFileInfo info(path);
    const QString canonical = info.canonicalFilePath();
    const QString normalized = QDir::cleanPath(
        canonical.isEmpty() ? info.absoluteFilePath() : canonical);
#ifdef Q_OS_WIN
    return normalized.toCaseFolded();
#else
    return normalized;
#endif
}

inline bool refersToSamePath(const QString &left, const QString &right)
{
    if (left.trimmed().isEmpty() || right.trimmed().isEmpty()) return false;
    return normalizedPathKey(left) == normalizedPathKey(right);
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
