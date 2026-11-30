#include "project_recovery.h"

#include <QDateTime>
#include <cassert>

int main()
{
    const QDateTime saved = QDateTime::fromString(
        "2026-11-30T10:00:00Z", Qt::ISODate);
    const QDateTime newer = saved.addSecs(60);
    const QDateTime older = saved.addSecs(-60);

    assert(KadrisProject::isRecoveryNewer(true, saved, newer));
    assert(!KadrisProject::isRecoveryNewer(false, saved, newer));
    assert(!KadrisProject::isRecoveryNewer(true, saved, saved));
    assert(!KadrisProject::isRecoveryNewer(true, saved, older));
    assert(!KadrisProject::isRecoveryNewer(true, QDateTime{}, newer));
    assert(!KadrisProject::isRecoveryNewer(true, saved, QDateTime{}));
    return 0;
}
