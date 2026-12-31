#pragma once

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QSet>
#include <QStringList>

namespace ProjectMediaCollection {
inline QString pathDeduplicationKey(const QString &path)
{
    const QString normalized = QDir::cleanPath(path);
#ifdef Q_OS_WIN
    return normalized.toCaseFolded();
#else
    return normalized;
#endif
}

inline bool pathsReferToSameLocation(const QString &left, const QString &right)
{
    if (left.isEmpty() || right.isEmpty()) return false;
    const QString leftAbsolute = QFileInfo(left).absoluteFilePath();
    const QString rightAbsolute = QFileInfo(right).absoluteFilePath();
    return pathDeduplicationKey(leftAbsolute) == pathDeduplicationKey(rightAbsolute);
}

inline void appendNestedClipMediaPaths(const QJsonArray &clips, QStringList *paths)
{
    if (!paths) return;
    for (const QJsonValue &value : clips) {
        if (!value.isObject()) continue;
        const QJsonObject clip = value.toObject();
        const QString path = clip.value("path").toString();
        const bool isSequenceContainer = clip.value("nestedSequence").toBool()
            || path.startsWith(QStringLiteral("nest://"), Qt::CaseInsensitive);
        if (!path.isEmpty() && !isSequenceContainer) paths->append(path);
        appendNestedClipMediaPaths(clip.value("nestedClips").toArray(), paths);
    }
}

inline QStringList collectReferencedMediaPaths(const QJsonArray &clips)
{
    QStringList paths;
    appendNestedClipMediaPaths(clips, &paths);
    return paths;
}

inline bool copyReferencedMedia(const QStringList &mediaPaths,
                                const QString &projectFolder,
                                QHash<QString, QString> *pathMap,
                                QStringList *missingFiles,
                                QString *errorMessage)
{
    if (!pathMap || !missingFiles || !errorMessage) return false;
    pathMap->clear();
    missingFiles->clear();
    errorMessage->clear();

    QSet<QString> seenSources;
    QSet<QString> seenMissing;
    QStringList uniqueSources;
    for (const QString &path : mediaPaths) {
        if (path.trimmed().isEmpty()) continue;
        const QString source = QFileInfo(path).canonicalFilePath();
        if (source.isEmpty() || !QFileInfo(source).isFile()) {
            const QString missingPath = QDir::cleanPath(path);
            const QString missingKey = pathDeduplicationKey(missingPath);
            if (!seenMissing.contains(missingKey)) {
                seenMissing.insert(missingKey);
                missingFiles->append(missingPath);
            }
            continue;
        }
        const QString normalizedSource = QDir::cleanPath(source);
        const QString sourceKey = pathDeduplicationKey(normalizedSource);
        if (!seenSources.contains(sourceKey)) {
            seenSources.insert(sourceKey);
            uniqueSources.append(normalizedSource);
        }
    }
    if (!missingFiles->isEmpty()) {
        *errorMessage = QStringLiteral("Some referenced media files are missing.");
        return false;
    }
    if (!QDir().mkpath(projectFolder)) {
        *errorMessage = QStringLiteral("Could not create the project media folder.");
        return false;
    }

    uniqueSources.sort(Qt::CaseInsensitive);
    QStringList copiedFiles;
    QSet<QString> reservedTargets;
    for (const QString &source : uniqueSources) {
        const QFileInfo sourceInfo(source);
        const QString baseName = sourceInfo.completeBaseName();
        const QString suffix = sourceInfo.completeSuffix();
        QString candidateName = sourceInfo.fileName();
        int duplicate = 2;
        QString target = QDir(projectFolder).filePath(candidateName);
        if (pathsReferToSameLocation(source, target)) {
            pathMap->insert(source, source);
            reservedTargets.insert(pathDeduplicationKey(QFileInfo(target).absoluteFilePath()));
            continue;
        }

        while (QFileInfo::exists(target)
               || reservedTargets.contains(pathDeduplicationKey(QFileInfo(target).absoluteFilePath()))) {
            candidateName = suffix.isEmpty()
                ? QStringLiteral("%1 (%2)").arg(baseName).arg(duplicate++)
                : QStringLiteral("%1 (%2).%3").arg(baseName).arg(duplicate++).arg(suffix);
            target = QDir(projectFolder).filePath(candidateName);
        }

        if (pathsReferToSameLocation(source, target)) {
            pathMap->insert(source, source);
            reservedTargets.insert(pathDeduplicationKey(QFileInfo(target).absoluteFilePath()));
            continue;
        }
        if (!QFile::copy(source, target)) {
            for (const QString &copied : copiedFiles) QFile::remove(copied);
            pathMap->clear();
            *errorMessage = QStringLiteral("Could not copy media file: %1").arg(sourceInfo.fileName());
            return false;
        }
        copiedFiles.append(target);
        reservedTargets.insert(pathDeduplicationKey(QFileInfo(target).absoluteFilePath()));
        pathMap->insert(source, QFileInfo(target).absoluteFilePath());
    }
    return true;
}
}
