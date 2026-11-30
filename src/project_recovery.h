#pragma once

#include <QDateTime>

namespace KadrisProject {

// A recovery snapshot is eligible only when it exists and is strictly newer
// than the saved project. Equal timestamps must not trigger a recovery prompt.
inline bool isRecoveryNewer(bool recoveryExists,
                            const QDateTime &projectModified,
                            const QDateTime &recoveryModified)
{
    return recoveryExists && recoveryModified.isValid()
        && projectModified.isValid() && recoveryModified > projectModified;
}

} // namespace KadrisProject
