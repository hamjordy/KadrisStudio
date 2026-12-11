#pragma once

#include <QDateTime>
#include <QStringList>

namespace KadrisProject {

// A recovery snapshot is eligible only when it exists and is strictly newer
// than the saved project. Equal timestamps must not trigger a recovery prompt.
inline bool isRecoveryNewer(bool recoveryExists,
                            const QDateTime &projectModified,
                            const QDateTime &recoveryModified)
{
    return recoveryExists && recoveryModified.isValid()
        && (!projectModified.isValid() || recoveryModified > projectModified);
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
