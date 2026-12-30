#pragma once

#include "project_format.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QJsonObject>
#include <QSaveFile>
#include <QStringList>

namespace KadrisProject {

inline bool copyFileAtomically(const QString &sourcePath,
                               const QString &destinationPath,
                               QString *error = nullptr)
{
    QFile source(sourcePath);
    if (!source.open(QIODevice::ReadOnly)) {
        if (error) *error = source.errorString();
        return false;
    }

    QSaveFile destination(destinationPath);
    if (!destination.open(QIODevice::WriteOnly)) {
        if (error) *error = destination.errorString();
        return false;
    }

    QByteArray buffer;
    while (!(buffer = source.read(1024 * 1024)).isEmpty()) {
        qint64 written = 0;
        while (written < buffer.size()) {
            const qint64 count = destination.write(
                buffer.constData() + written, buffer.size() - written);
            if (count <= 0) {
                if (error) *error = destination.errorString();
                destination.cancelWriting();
                return false;
            }
            written += count;
        }
    }

    if (source.error() != QFileDevice::NoError) {
        if (error) *error = source.errorString();
        destination.cancelWriting();
        return false;
    }
    if (!destination.commit()) {
        if (error) *error = destination.errorString();
        return false;
    }
    if (error) error->clear();
    return true;
}


// Validate an autosave before offering it as a recovery candidate.
// A newer but corrupt file must not trigger a misleading recovery prompt.
inline bool isValidProjectDocumentFile(const QString &path,
                                       QString *error = nullptr)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error) *error = file.errorString();
        return false;
    }
    const QByteArray data = file.readAll();
    if (file.error() != QFileDevice::NoError) {
        if (error) *error = file.errorString();
        return false;
    }
    QJsonObject document;
    if (!parseDocument(data, &document, error))
        return false;
    if (error) error->clear();
    return true;
}

// A recovery snapshot is eligible only when it exists and is strictly newer
// than the saved project. Equal timestamps must not trigger a recovery prompt.
inline bool isRecoveryNewer(bool recoveryExists,
                            const QDateTime &projectModified,
                            const QDateTime &recoveryModified)
{
    return recoveryExists && recoveryModified.isValid()
        && (!projectModified.isValid() || recoveryModified > projectModified);
}

// A project autosave is offered only when it is a valid Kadris document and
// newer than the saved project. This prevents stale snapshots from appearing
// in the Recovery Center after a successful manual save.
inline bool isRecoverableProjectAutosave(const QString &projectPath)
{
    if (projectPath.isEmpty())
        return false;

    const QString autosavePath = projectPath + QStringLiteral(".autosave");
    const QFileInfo projectInfo(projectPath);
    const QFileInfo autosaveInfo(autosavePath);
    if (!autosaveInfo.exists() || !autosaveInfo.isFile()
        || !isValidProjectDocumentFile(autosavePath))
        return false;

    return isRecoveryNewer(true, projectInfo.lastModified(),
                           autosaveInfo.lastModified());
}


// Produce deterministic backup names; a positive collision index keeps rapid saves unique.
inline QString backupFileName(const QString &projectBaseName,
                              const QString &timestamp,
                              int collisionIndex = 0)
{
    QString name = projectBaseName + ".backup-" + timestamp;
    if (collisionIndex > 0)
        name += "-" + QString::number(collisionIndex).rightJustified(2, QLatin1Char('0'));
    return name + ".kadris";
}

// Input paths must be ordered oldest-first (the backup filenames are timestamped).
// Return only the oldest entries that exceed the retention limit.
inline QStringList backupPathsToPrune(const QStringList &sortedBackupPaths,
                                      int maximumBackups = 10)
{
    const int excess = qMax(0, sortedBackupPaths.size() - qMax(0, maximumBackups));
    return sortedBackupPaths.mid(0, excess);
}

} // namespace KadrisProject
