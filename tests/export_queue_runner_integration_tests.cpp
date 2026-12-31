#include "export_queue_runner.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QVector>

#include <cassert>
#include <limits>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    assert(ExportQueueRunner::durationToMicroseconds(-1) == 0);
    assert(ExportQueueRunner::durationToMicroseconds(0) == 0);
    assert(ExportQueueRunner::durationToMicroseconds(1500) == 1500000);
    assert(ExportQueueRunner::durationToMicroseconds(
        std::numeric_limits<qint64>::max()) == std::numeric_limits<qint64>::max());
    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    const QString ffprobe = QStandardPaths::findExecutable(QStringLiteral("ffprobe"));
    assert(!ffmpeg.isEmpty());
    assert(!ffprobe.isEmpty());

    QTemporaryDir directory;
    assert(directory.isValid());
    const QString source = directory.filePath(QStringLiteral("source.mp4"));
    const QString destination = directory.filePath(QStringLiteral("rendered.mp4"));

    // A crash can leave an uncommitted FFmpeg intermediate beside the target.
    // Startup cleanup must remove only matching queue intermediates, never the
    // previous export or unrelated files in the same folder.
    const QString orphanedRender = destination
        + QStringLiteral(".kadris-queue-123e4567-e89b-12d3-a456-426614174000.mp4");
    const QString lookalikeFile = destination
        + QStringLiteral(".kadris-queue-interrupted.mp4");
    const QString unrelatedFile = directory.filePath(QStringLiteral("notes.mp4"));
    const QString backupLikeFile = destination
        + QStringLiteral(".kadris-backup-keep");
    for (const QString &path : {orphanedRender, lookalikeFile, unrelatedFile, backupLikeFile}) {
        QFile file(path);
        assert(file.open(QIODevice::WriteOnly));
        assert(file.write("preserve-or-remove") > 0);
    }
    assert(ExportQueueRunner::cleanupInterruptedTemporaryFiles(destination) == 1);
    assert(!QFileInfo::exists(orphanedRender));
    assert(QFileInfo::exists(lookalikeFile));
    assert(QFileInfo::exists(unrelatedFile));
    assert(QFileInfo::exists(backupLikeFile));
    // The lookalike is deliberately preserved by cleanup; remove this test fixture
    // before checking that FFmpeg leaves no real render intermediates behind.
    assert(QFile::remove(lookalikeFile));
    // The later successful-export assertion verifies that no backup artifacts remain.
    assert(QFile::remove(backupLikeFile));

    QProcess fixture;
    fixture.start(ffmpeg, {QStringLiteral("-hide_banner"), QStringLiteral("-loglevel"),
        QStringLiteral("error"), QStringLiteral("-f"), QStringLiteral("lavfi"),
        QStringLiteral("-i"), QStringLiteral("color=c=purple:s=160x90:r=25:d=15"),
        QStringLiteral("-an"), QStringLiteral("-c:v"), QStringLiteral("mpeg4"),
        QStringLiteral("-y"), source});
    assert(fixture.waitForStarted(5000));
    assert(fixture.waitForFinished(30000));
    assert(fixture.exitStatus() == QProcess::NormalExit && fixture.exitCode() == 0);
    assert(QFileInfo(source).size() > 0);

    const QJsonObject clip{
        {"id", 1}, {"path", source}, {"track", 0},
        {"timelineStartMs", 0}, {"sourceInMs", 0}, {"durationMs", 15000},
        {"playbackRate", 1.0}
    };
    const QJsonObject settings{
        {"schemaVersion", 1}, {"timeline", QJsonArray{clip}},
        {"width", 160}, {"height", 90},
        {"fpsNumerator", 25}, {"fpsDenominator", 1},
        {"qualityCrf", 23}, {"encodingPreset", "ultrafast"},
        {"audioBitrateKbps", 128}, {"audioSampleRateHz", 44100}
    };

    ExportQueueRunner runner;
    QVector<int> progressValues;
    QObject::connect(&runner, &ExportQueueRunner::progressChanged, &app,
        [&](int permille) { progressValues.append(permille); });
    QEventLoop loop;
    QTimer timeout;
    timeout.setSingleShot(true);
    bool completed = false;
    bool succeeded = false;
    bool cancelled = false;
    QString exportError;
    QObject::connect(&runner, &ExportQueueRunner::finished, &loop,
        [&](bool ok, bool wasCancelled, const QString &error) {
            completed = true;
            succeeded = ok;
            cancelled = wasCancelled;
            exportError = error;
            loop.quit();
        });
    QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);

    // A corrupt but present media file makes FFmpeg fail after the process starts.
    // The existing destination must remain untouched on that failed render.
    const QString corruptSource = directory.filePath(QStringLiteral("corrupt.mp4"));
    QFile corrupt(corruptSource);
    assert(corrupt.open(QIODevice::WriteOnly));
    corrupt.write("not a real video stream");
    corrupt.close();
    QFile previous(destination);
    assert(previous.open(QIODevice::WriteOnly));
    const QByteArray previousContents("keep-the-previous-export");
    previous.write(previousContents);
    previous.close();

    QJsonObject failedClip = clip;
    failedClip.insert("path", corruptSource);
    QJsonObject failedSettings = settings;
    failedSettings.insert("timeline", QJsonArray{failedClip});
    QString startError;
    progressValues.clear();
    const QString missingFolderDestination = directory.filePath(
        QStringLiteral("missing-folder/output.mp4"));
    assert(!runner.start(settings, missingFolderDestination, &startError));
    assert(startError.contains("folder"));
    assert(!runner.isRunning());
    assert(!runner.start(settings, QString(), &startError));
    assert(startError.contains("empty"));
    assert(!runner.isRunning());
    assert(!runner.start(settings, directory.path(), &startError));
    assert(startError.contains("file path"));
    assert(!runner.isRunning());
    assert(runner.start(failedSettings, destination, &startError));
    timeout.start(60000);
    loop.exec();
    assert(completed);
    assert(!succeeded);
    assert(!cancelled);
    assert(!exportError.isEmpty());
    assert(!progressValues.isEmpty() && progressValues.last() == 0);
    QFile preserved(destination);
    assert(preserved.open(QIODevice::ReadOnly));
    assert(preserved.readAll() == previousContents);
    preserved.close();
    assert(QDir(directory.path()).entryList(
        {QStringLiteral("rendered.mp4.kadris-queue-*.mp4")}, QDir::Files).isEmpty());

    // Cancelling a live render must report cancellation and preserve the previous export.
    completed = false;
    succeeded = false;
    cancelled = false;
    exportError.clear();
    progressValues.clear();
    QJsonObject cancelSettings = settings;
    cancelSettings.insert("width", 3840);
    cancelSettings.insert("height", 2160);
    cancelSettings.insert("encodingPreset", "veryslow");
    assert(runner.start(cancelSettings, destination, &startError));
    QString concurrentStartError;
    const QString secondDestination = directory.filePath(QStringLiteral("second-export.mp4"));
    assert(!runner.start(settings, secondDestination, &concurrentStartError));
    assert(concurrentStartError.contains("already running"));
    assert(runner.isRunning());
    assert(!QFileInfo::exists(secondDestination));
    QTimer cancelTimer;
    cancelTimer.setInterval(5);
    QObject::connect(&cancelTimer, &QTimer::timeout, &loop, [&]() {
        if (runner.isRunning()) {
            cancelTimer.stop();
            runner.cancel();
        }
    });
    cancelTimer.start();
    timeout.start(60000);
    loop.exec();
    cancelTimer.stop();
    assert(completed);
    assert(!succeeded);
    assert(cancelled);
    assert(!progressValues.isEmpty() && progressValues.last() == 0);
    QFile preservedAfterCancel(destination);
    assert(preservedAfterCancel.open(QIODevice::ReadOnly));
    assert(preservedAfterCancel.readAll() == previousContents);
    preservedAfterCancel.close();
    assert(QDir(directory.path()).entryList(
        {QStringLiteral("rendered.mp4.kadris-queue-*.mp4")}, QDir::Files).isEmpty());

    // A subsequent valid render must replace the old export only after probing succeeds.
    completed = false;
    succeeded = false;
    cancelled = false;
    exportError.clear();
    progressValues.clear();
    assert(runner.start(settings, destination, &startError));
    timeout.start(60000);
    loop.exec();
    assert(completed);
    assert(succeeded);
    assert(!cancelled);
    assert(exportError.isEmpty());
    assert(!progressValues.isEmpty() && progressValues.last() == 1000);
    for (qsizetype i = 1; i < progressValues.size(); ++i)
        assert(progressValues.at(i) >= progressValues.at(i - 1));
    assert(QFileInfo(destination).size() > 0);
    // A committed export must not leave temporary render or backup files behind.
    assert(QDir(directory.path()).entryList(
        {QStringLiteral("rendered.mp4.kadris-queue-*.mp4"),
         QStringLiteral("rendered.mp4.kadris-backup-*")}, QDir::Files).isEmpty());

    QProcess probe;
    probe.start(ffprobe, {QStringLiteral("-v"), QStringLiteral("error"),
        QStringLiteral("-show_entries"), QStringLiteral("format=duration:stream=codec_type"),
        QStringLiteral("-of"), QStringLiteral("json"), destination});
    assert(probe.waitForStarted(5000));
    assert(probe.waitForFinished(15000));
    assert(probe.exitStatus() == QProcess::NormalExit && probe.exitCode() == 0);
    const QByteArray metadata = probe.readAllStandardOutput();
    assert(metadata.contains("\"video\""));
    assert(metadata.contains("\"duration\""));
    return 0;
}
