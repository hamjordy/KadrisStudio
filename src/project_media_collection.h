#pragma once

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QSet>
#include <QStringList>
#include <QJsonArray>
#include <QJsonObject>

namespace ProjectMediaCollection {
inline void appendTimelineClipPaths(const QJsonArray &clips, QStringList *paths)
{
    if (!paths) return;
    for (const QJsonValue &value : clips) {
        if (!value.isObject()) continue;
        const QJsonObject clip = value.toObject();
        // Nested-sequence containers use virtual nest:// paths, not source media.
        // Their real media dependencies live in nestedClips and are collected below.
        if (!clip.value("nestedSequence").toBool()) {
            const QString path = clip.value("path").toString();
            if (!path.trimmed().isEmpty()) paths->append(path);
        }
        appendTimelineClipPaths(clip.value("nestedClips").toArray(), paths);
    }
}
}
namespace ProjectMediaCollection {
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
    QStringList uniqueSources;
    for (const QString &path : mediaPaths) {
        if (path.trimmed().isEmpty()) continue;
        const QString source = QFileInfo(path).canonicalFilePath();
        if (source.isEmpty() || !QFileInfo(source).isFile()) {
            missingFiles->append(QDir::cleanPath(path));
            continue;
        }
        const QString normalizedSource = QDir::cleanPath(source);
        if (!seenSources.contains(normalizedSource)) {
            seenSources.insert(normalizedSource);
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
        if (QDir::cleanPath(source) == QDir::cleanPath(QFileInfo(target).absoluteFilePath())) {
            pathMap->insert(source, source);
            reservedTargets.insert(target);
            continue;
        }

        while (QFileInfo::exists(target) || reservedTargets.contains(target)) {
            candidateName = suffix.isEmpty()
                ? QStringLiteral("%1 (%2)").arg(baseName).arg(duplicate++)
                : QStringLiteral("%1 (%2).%3").arg(baseName).arg(duplicate++).arg(suffix);
            target = QDir(projectFolder).filePath(candidateName);
        }

        if (QDir::cleanPath(source) == QDir::cleanPath(target)) {
            pathMap->insert(source, source);
            reservedTargets.insert(target);
            continue;
        }
        if (!QFile::copy(source, target)) {
            for (const QString &copied : copiedFiles) QFile::remove(copied);
            pathMap->clear();
            *errorMessage = QStringLiteral("Could not copy media file: %1").arg(sourceInfo.fileName());
            return false;
        }
        copiedFiles.append(target);
        reservedTargets.insert(target);
        pathMap->insert(source, QFileInfo(target).absoluteFilePath());
    }
    return true;
}
}
