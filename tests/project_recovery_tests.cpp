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

    const QStringList backups{
        "project.backup-20261130-090000-000.kadris",
        "project.backup-20261130-100000-000.kadris",
        "project.backup-20261130-110000-000.kadris",
        "project.backup-20261130-120000-000.kadris"
    };
    assert(KadrisProject::backupPathsToPrune(backups, 3)
           == QStringList{backups.at(0)});
    assert(KadrisProject::backupPathsToPrune(backups, 4).isEmpty());
    assert(KadrisProject::backupPathsToPrune(backups, 10).isEmpty());
    assert(KadrisProject::backupPathsToPrune(backups, 0) == backups);
    assert(KadrisProject::backupPathsToPrune({}, 10).isEmpty());

    return 0;
}
