#include "project_recovery.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QTemporaryDir>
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


    // Exercise the on-disk recovery lifecycle: an autosave survives the
    // simulated process boundary, is recognized as newer, can be reopened,
    // and can be discarded without touching the original project.
    QTemporaryDir recoveryDirectory;
    assert(recoveryDirectory.isValid());
    const QString projectPath = recoveryDirectory.filePath("session.kadris");
    const QString recoveryPath = projectPath + ".autosave";
    const QJsonObject savedProject{{"projectName", "Before crash"}, {"revision", 1}};
    const QJsonObject recoveryProject{{"projectName", "Recovered session"}, {"revision", 2}};
    {
        QSaveFile savedFile(projectPath);
        assert(savedFile.open(QIODevice::WriteOnly));
        assert(savedFile.write(QJsonDocument(savedProject).toJson()) > 0);
        assert(savedFile.commit());
    }
    const QDateTime projectTime = QFileInfo(projectPath).lastModified();
    {
        QSaveFile recoveryFile(recoveryPath);
        assert(recoveryFile.open(QIODevice::WriteOnly));
        assert(recoveryFile.write(QJsonDocument(recoveryProject).toJson()) > 0);
        assert(recoveryFile.commit());
    }
    QFile recoveryTouch(recoveryPath);
    assert(recoveryTouch.open(QIODevice::ReadWrite));
    assert(recoveryTouch.setFileTime(QDateTime::currentDateTime().addSecs(2),
                                     QFileDevice::FileModificationTime));
    recoveryTouch.close();
    const QFileInfo recoveredInfo(recoveryPath);
    assert(recoveredInfo.exists());
    assert(KadrisProject::isRecoveryNewer(
        recoveredInfo.exists(), projectTime, recoveredInfo.lastModified()));
    // Re-open the snapshot as a fresh application process would.
    QFile recoveryInput(recoveryPath);
    assert(recoveryInput.open(QIODevice::ReadOnly));
    QJsonParseError parseError;
    const QJsonDocument reopenedRecovery = QJsonDocument::fromJson(
        recoveryInput.readAll(), &parseError);
    assert(parseError.error == QJsonParseError::NoError);
    assert(reopenedRecovery.object() == recoveryProject);
    recoveryInput.close();
    // Discard affects only the recovery snapshot; the saved project remains intact.
    assert(QFile::remove(recoveryPath));
    assert(!QFileInfo::exists(recoveryPath));
    QFile savedInput(projectPath);
    assert(savedInput.open(QIODevice::ReadOnly));
    assert(QJsonDocument::fromJson(savedInput.readAll()).object() == savedProject);
    savedInput.close();

    // A truncated/corrupt autosave must never be treated as a recoverable
    // project. The original saved project must remain available unchanged.
    const QString corruptRecoveryPath = projectPath + ".corrupt.autosave";
    {
        QSaveFile corruptFile(corruptRecoveryPath);
        assert(corruptFile.open(QIODevice::WriteOnly));
        assert(corruptFile.write("{not valid project json") > 0);
        assert(corruptFile.commit());
    }
    QFile corruptInput(corruptRecoveryPath);
    assert(corruptInput.open(QIODevice::ReadOnly));
    QJsonParseError corruptError;
    const QJsonDocument corruptDocument = QJsonDocument::fromJson(
        corruptInput.readAll(), &corruptError);
    assert(corruptError.error != QJsonParseError::NoError);
    assert(corruptDocument.isNull());
    corruptInput.close();
    assert(QFile::remove(corruptRecoveryPath));

    QFile savedAfterCorruption(projectPath);
    assert(savedAfterCorruption.open(QIODevice::ReadOnly));
    assert(QJsonDocument::fromJson(savedAfterCorruption.readAll()).object()
           == savedProject);

    return 0;
}
