#include "project_recovery.h"
#include "project_format.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QProcess>
#include <QTemporaryDir>
#include <cassert>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    // Child mode: start a separate process and validate the on-disk recovery
    // snapshot exactly as a fresh KadrisStudio launch would after a crash.
    if (argc == 3 && QString::fromLocal8Bit(argv[1]) == QStringLiteral("--verify-recovery")) {
        QFile snapshot(QString::fromLocal8Bit(argv[2]));
        if (!snapshot.open(QIODevice::ReadOnly)) return 2;
        QJsonObject reopened;
        QString error;
        if (!KadrisProject::parseDocument(snapshot.readAll(), &reopened, &error)) return 3;
        return reopened.value("projectName").toString() == "Recovered session"
            && reopened.value("revision").toInt() == 2 ? 0 : 4;
    }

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
    assert(!backupCopyError.isEmpty());
    // Directories and self-copies are never valid backup sources.
    const QString directoryBackupPath = backupCopyDirectory.filePath("backup-directory");
    assert(QDir().mkpath(directoryBackupPath));
    assert(!KadrisProject::copyFileAtomically(
        directoryBackupPath, backupDestinationPath, &backupCopyError));
    assert(!backupCopyError.isEmpty());
    backupCopyError.clear();
    assert(!KadrisProject::copyFileAtomically(
        backupSourcePath, backupSourcePath, &backupCopyError));
    assert(!backupCopyError.isEmpty());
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

    // A directory is not a project document, even if its path exists.
    const QString directoryAsProject = recoveryDirectory.filePath("not-a-project");
    assert(QDir().mkpath(directoryAsProject));
    QString directoryProjectError;
    assert(!KadrisProject::isValidProjectDocumentFile(
        directoryAsProject, &directoryProjectError));
    assert(!directoryProjectError.isEmpty());

    // The same on-disk eligibility rule used by project-open flows must
    // accept only valid autosaves newer than the saved project.
    const QString eligibilityPath = projectPath + ".eligibility.autosave";
    {
        QSaveFile eligibilityFile(eligibilityPath);
        assert(eligibilityFile.open(QIODevice::WriteOnly));
        assert(eligibilityFile.write(QJsonDocument(recoveryProject).toJson()) > 0);
        assert(eligibilityFile.commit());
    }
    QFile eligibilityTouch(eligibilityPath);
    assert(eligibilityTouch.open(QIODevice::ReadWrite));
    assert(eligibilityTouch.setFileTime(
        QFileInfo(projectPath).lastModified().addSecs(2),
        QFileDevice::FileModificationTime));
    eligibilityTouch.close();
    QString eligibilityError;
    assert(KadrisProject::isNewerValidProjectRecovery(
        projectPath, eligibilityPath, &eligibilityError));
    assert(eligibilityError.isEmpty());

    assert(eligibilityTouch.open(QIODevice::ReadWrite));
    assert(eligibilityTouch.setFileTime(
        QFileInfo(projectPath).lastModified().addSecs(-2),
        QFileDevice::FileModificationTime));
    eligibilityTouch.close();
    assert(!KadrisProject::isNewerValidProjectRecovery(
        projectPath, eligibilityPath, &eligibilityError));

    {
        QSaveFile invalidEligibilityFile(eligibilityPath);
        assert(invalidEligibilityFile.open(QIODevice::WriteOnly));
        assert(invalidEligibilityFile.write("{broken recovery data") > 0);
        assert(invalidEligibilityFile.commit());
    }
    assert(!KadrisProject::isNewerValidProjectRecovery(
        projectPath, eligibilityPath, &eligibilityError));
    assert(!eligibilityError.isEmpty());
    assert(QFileInfo::exists(eligibilityPath));
    assert(QFile::remove(eligibilityPath));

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

    // Verify the autosave from a genuinely fresh process. This catches
    // accidental reliance on in-memory state surviving the crash boundary.
    QProcess restartedProcess;
    restartedProcess.start(QCoreApplication::applicationFilePath(),
        {QStringLiteral("--verify-recovery"), recoveryPath});
    assert(restartedProcess.waitForStarted(5000));
    assert(restartedProcess.waitForFinished(15000));
    assert(restartedProcess.exitStatus() == QProcess::NormalExit);
    assert(restartedProcess.exitCode() == 0);

    // Re-open the snapshot in-process as an additional parser assertion.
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
    // A failed recovery attempt must leave the original project and the
    // damaged snapshot on disk for diagnosis or a later recovery attempt.
    assert(QFileInfo::exists(corruptRecoveryPath));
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
