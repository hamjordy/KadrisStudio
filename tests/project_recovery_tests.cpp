#include "project_recovery.h"
#include "project_format.h"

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
    assert(KadrisProject::isRecoveryNewer(true, QDateTime{}, newer));
    assert(!KadrisProject::isRecoveryNewer(true, QDateTime{}, QDateTime{}));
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

    // Retention must keep the ten newest backups when a long editing session
    // has accumulated more than the configured maximum.
    QStringList longBackupHistory;
    for (int hour = 0; hour < 12; ++hour) {
        longBackupHistory.append(QString("project.backup-20261130-%1-000.kadris")
            .arg(90000 + hour * 10000, 6, 10, QLatin1Char('0')));
    }
    const QStringList expiredBackups =
        KadrisProject::backupPathsToPrune(longBackupHistory, 10);
    assert(expiredBackups.size() == 2);
    assert(expiredBackups.at(0) == longBackupHistory.at(0));
    assert(expiredBackups.at(1) == longBackupHistory.at(1));
    assert(KadrisProject::backupPathsToPrune(longBackupHistory, 12).isEmpty());
    assert(KadrisProject::backupPathsToPrune(longBackupHistory, -1)
           == longBackupHistory);

    const QString backupTimestamp = "20261212-073300-123";
    assert(KadrisProject::backupFileName("project", backupTimestamp)
           == "project.backup-20261212-073300-123.kadris");
    assert(KadrisProject::backupFileName("project", backupTimestamp, 1)
           == "project.backup-20261212-073300-123-01.kadris");
    assert(KadrisProject::backupFileName("project", backupTimestamp, 12)
           == "project.backup-20261212-073300-123-12.kadris");

    // Atomic backup copies must reproduce the complete project and must not
    // disturb an existing destination when the source cannot be opened.
    QTemporaryDir backupCopyDirectory;
    assert(backupCopyDirectory.isValid());
    const QString backupSourcePath = backupCopyDirectory.filePath("source.kadris");
    const QString backupDestinationPath = backupCopyDirectory.filePath("backup.kadris");
    QByteArray backupPayload(2 * 1024 * 1024 + 37, 'K');
    {
        QFile sourceFile(backupSourcePath);
        assert(sourceFile.open(QIODevice::WriteOnly));
        assert(sourceFile.write(backupPayload) == backupPayload.size());
    }
    {
        QFile destinationFile(backupDestinationPath);
        assert(destinationFile.open(QIODevice::WriteOnly));
        assert(destinationFile.write("old backup") == 10);
    }
    QString backupCopyError;
    assert(KadrisProject::copyFileAtomically(
        backupSourcePath, backupDestinationPath, &backupCopyError));
    assert(backupCopyError.isEmpty());
    {
        QFile copiedFile(backupDestinationPath);
        assert(copiedFile.open(QIODevice::ReadOnly));
        assert(copiedFile.readAll() == backupPayload);
    }
    assert(!KadrisProject::copyFileAtomically(
        backupCopyDirectory.filePath("missing.kadris"),
        backupDestinationPath, &backupCopyError));
    {
        QFile preservedFile(backupDestinationPath);
        assert(preservedFile.open(QIODevice::ReadOnly));
        assert(preservedFile.readAll() == backupPayload);
    }

    // An empty source is still a valid project snapshot: it must atomically
    // replace stale destination bytes with a zero-length file.
    const QString emptySourcePath = backupCopyDirectory.filePath("empty.kadris");
    {
        QFile emptySource(emptySourcePath);
        assert(emptySource.open(QIODevice::WriteOnly));
    }
    backupCopyError = "stale error";
    assert(KadrisProject::copyFileAtomically(
        emptySourcePath, backupDestinationPath, &backupCopyError));
    assert(backupCopyError.isEmpty());
    {
        QFile emptyCopy(backupDestinationPath);
        assert(emptyCopy.open(QIODevice::ReadOnly));
        assert(emptyCopy.size() == 0);
        assert(emptyCopy.readAll().isEmpty());
    }
    assert(!KadrisProject::copyFileAtomically(
        backupCopyDirectory.filePath("missing.kadris"),
        backupDestinationPath, &backupCopyError));
    assert(!backupCopyError.isEmpty());
    {
        QFile stillEmpty(backupDestinationPath);
        assert(stillEmpty.open(QIODevice::ReadOnly));
        assert(stillEmpty.size() == 0);
    }


    // Exercise the on-disk recovery lifecycle: an autosave survives the
    // simulated process boundary, is recognized as newer, can be reopened,
    // and can be discarded without touching the original project.
    QTemporaryDir recoveryDirectory;
    assert(recoveryDirectory.isValid());
    const QString projectPath = recoveryDirectory.filePath("session.kadris");
    const QString recoveryPath = projectPath + ".autosave";
    const QJsonObject savedProject{
        {"format", "kadris-project"}, {"formatVersion", 6},
        {"projectName", "Before crash"}, {"revision", 1},
        {"mediaFiles", QJsonArray{}}, {"timelineClips", QJsonArray{}},
        {"timelineMarkers", QJsonArray{}}, {"timelineTrackStates", QJsonArray{}}
    };
    const QJsonObject recoveryProject{
        {"format", "kadris-project"}, {"formatVersion", 6},
        {"projectName", "Recovered session"}, {"revision", 2},
        {"mediaFiles", QJsonArray{}}, {"timelineClips", QJsonArray{}},
        {"timelineMarkers", QJsonArray{}}, {"timelineTrackStates", QJsonArray{}}
    };
    {
        QSaveFile savedFile(projectPath);
        assert(savedFile.open(QIODevice::WriteOnly));
        assert(savedFile.write(QJsonDocument(savedProject).toJson()) > 0);
        assert(savedFile.commit());
    }
    // A real project backup must remain a parseable Kadris document,
    // not merely a byte-for-byte copy of arbitrary file contents.
    const QString validBackupPath = recoveryDirectory.filePath("session.backup.kadris");
    QString validBackupError;
    assert(KadrisProject::copyFileAtomically(
        projectPath, validBackupPath, &validBackupError));
    assert(validBackupError.isEmpty());
    QFile validBackupInput(validBackupPath);
    assert(validBackupInput.open(QIODevice::ReadOnly));
    QJsonObject reopenedBackup;
    QString backupParseError;
    assert(KadrisProject::parseDocument(
        validBackupInput.readAll(), &reopenedBackup, &backupParseError));
    assert(backupParseError.isEmpty());
    assert(reopenedBackup == savedProject);
    validBackupInput.close();

    assert(KadrisProject::isValidProjectDocumentFile(projectPath));

    // The Recovery Center must hide stale autosaves after a successful save,
    // offer only valid newer snapshots, and ignore corrupt recovery files.
    const QString eligibilityPath = recoveryDirectory.filePath("eligibility.kadris");
    const QString eligibilityAutosave = eligibilityPath + ".autosave";
    {
        QSaveFile eligibilityProject(eligibilityPath);
        assert(eligibilityProject.open(QIODevice::WriteOnly));
        assert(eligibilityProject.write(QJsonDocument(savedProject).toJson()) > 0);
        assert(eligibilityProject.commit());
    }
    {
        QSaveFile staleAutosave(eligibilityAutosave);
        assert(staleAutosave.open(QIODevice::WriteOnly));
        assert(staleAutosave.write(QJsonDocument(savedProject).toJson()) > 0);
        assert(staleAutosave.commit());
    }
    QFile staleTouch(eligibilityAutosave);
    assert(staleTouch.open(QIODevice::ReadWrite));
    assert(staleTouch.setFileTime(
        QFileInfo(eligibilityPath).lastModified().addSecs(-2),
        QFileDevice::FileModificationTime));
    staleTouch.close();
    assert(!KadrisProject::isRecoverableProjectAutosave(eligibilityPath));

    QFile newerTouch(eligibilityAutosave);
    assert(newerTouch.open(QIODevice::ReadWrite));
    assert(newerTouch.setFileTime(
        QFileInfo(eligibilityPath).lastModified().addSecs(2),
        QFileDevice::FileModificationTime));
    newerTouch.close();
    assert(KadrisProject::isRecoverableProjectAutosave(eligibilityPath));

    {
        QSaveFile corruptAutosave(eligibilityAutosave);
        assert(corruptAutosave.open(QIODevice::WriteOnly));
        assert(corruptAutosave.write("{broken autosave") > 0);
        assert(corruptAutosave.commit());
    }
    QFile corruptTouch(eligibilityAutosave);
    assert(corruptTouch.open(QIODevice::ReadWrite));
    assert(corruptTouch.setFileTime(
        QFileInfo(eligibilityPath).lastModified().addSecs(3),
        QFileDevice::FileModificationTime));
    corruptTouch.close();
    assert(!KadrisProject::isRecoverableProjectAutosave(eligibilityPath));
    assert(!KadrisProject::isRecoverableProjectAutosave(QString()));

    // A malformed in-memory document must never replace a valid project on disk.
    QJsonObject malformedProject = savedProject;
    malformedProject.insert("format", "not-a-kadris-project");
    QString atomicSaveError;
    assert(!KadrisProject::writeDocumentAtomically(
        projectPath, malformedProject, &atomicSaveError));
    assert(!atomicSaveError.isEmpty());
    QFile preservedProjectInput(projectPath);
    assert(preservedProjectInput.open(QIODevice::ReadOnly));
    QJsonObject preservedProject;
    QString preservedProjectError;
    assert(KadrisProject::parseDocument(
        preservedProjectInput.readAll(), &preservedProject, &preservedProjectError));
    assert(preservedProjectError.isEmpty());
    assert(preservedProject == savedProject);
    preservedProjectInput.close();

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
    QJsonObject reopenedRecovery;
    QString recoveryParseError;
    assert(KadrisProject::parseDocument(
        recoveryInput.readAll(), &reopenedRecovery, &recoveryParseError));
    assert(recoveryParseError.isEmpty());
    assert(reopenedRecovery == recoveryProject);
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
    QJsonObject rejectedRecovery = savedProject;
    QString corruptError;
    assert(!KadrisProject::parseDocument(
        corruptInput.readAll(), &rejectedRecovery, &corruptError));
    assert(!KadrisProject::isValidProjectDocumentFile(corruptRecoveryPath));
    assert(!corruptError.isEmpty());
    // Failed recovery parsing must not replace the in-memory project state.
    assert(rejectedRecovery == savedProject);
    corruptInput.close();
    assert(QFile::remove(corruptRecoveryPath));

    QFile savedAfterCorruption(projectPath);
    assert(savedAfterCorruption.open(QIODevice::ReadOnly));
    QJsonObject originalAfterCorruption;
    QString originalParseError;
    assert(KadrisProject::parseDocument(savedAfterCorruption.readAll(),
                                        &originalAfterCorruption, &originalParseError));
    assert(originalParseError.isEmpty());
    assert(originalAfterCorruption == savedProject);

    return 0;
}
