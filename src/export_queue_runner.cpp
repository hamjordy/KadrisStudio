#include "export_queue_runner.h"
#include "ffmpeg_export.h"
#include "ffmpeg_tool_paths.h"
#include "export_progress.h"

#include <QCoreApplication>

#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QProcess>
#include <QUuid>
#include <QThread>
#include <limits>
#include <QtMath>

ExportQueueRunner::ExportQueueRunner(QObject *parent) : QObject(parent) {}

bool ExportQueueRunner::isRunning() const
{
    return m_process && m_process->state() != QProcess::NotRunning;
}

qint64 ExportQueueRunner::durationToMicroseconds(qint64 durationMs)
{
    if (durationMs <= 0) return 0;
    constexpr qint64 maximumDurationMs = std::numeric_limits<qint64>::max() / 1000;
    return durationMs > maximumDurationMs
        ? std::numeric_limits<qint64>::max()
        : durationMs * 1000;
}

int ExportQueueRunner::cleanupInterruptedTemporaryFiles(const QString &outputPath)
{
    if (outputPath.trimmed().isEmpty()) return 0;
    const QFileInfo outputInfo(outputPath);
    const QDir outputDirectory(outputInfo.absolutePath());
    if (!outputDirectory.exists() || outputInfo.fileName().isEmpty()) return 0;

    const QString prefix = outputInfo.fileName() + QStringLiteral(".kadris-queue-");
    int removed = 0;
    const QFileInfoList candidates = outputDirectory.entryInfoList(
        QDir::Files | QDir::NoDotAndDotDot, QDir::Name);
    for (const QFileInfo &candidate : candidates) {
        const QString name = candidate.fileName();
        if (!name.startsWith(prefix, Qt::CaseSensitive)
            || !name.endsWith(QStringLiteral(".mp4"), Qt::CaseInsensitive))
            continue;
        // Only remove this application's UUID-named render intermediates.
        const QString uuidText = name.mid(prefix.size(),
            name.size() - prefix.size() - QStringLiteral(".mp4").size());
        const QUuid uuid(uuidText);
        if (uuid.isNull()
            || uuid.toString(QUuid::WithoutBraces) != uuidText.toLower())
            continue;
        if (QFile::remove(candidate.absoluteFilePath())) ++removed;
    }
    return removed;
}

bool ExportQueueRunner::start(const QJsonObject &settings, const QString &outputPath, QString *error)
{
    if (isRunning()) {
        if (error) *error = QStringLiteral("An export is already running.");
        return false;
    }
    m_ffmpegPath = KadrisTools::findFfmpegExecutable(
        QCoreApplication::applicationDirPath());
    if (m_ffmpegPath.isEmpty()) {
        if (error) *error = QStringLiteral("FFmpeg was not found on PATH.");
        return false;
    }
    if (outputPath.trimmed().isEmpty()) {
        if (error) *error = QStringLiteral("The export destination is empty.");
        return false;
    }
    const QFileInfo outputInfo(outputPath);
    const QDir outputDirectory(outputInfo.absolutePath());
    const QFileInfo outputDirectoryInfo(outputDirectory.absolutePath());
    if (outputInfo.fileName().isEmpty() || (outputInfo.exists() && outputInfo.isDir())) {
        if (error) *error = QStringLiteral("The export destination must be a file path.");
        return false;
    }
    if (!outputDirectoryInfo.exists() || !outputDirectoryInfo.isDir()
        || !outputDirectoryInfo.isReadable() || !outputDirectoryInfo.isWritable()) {
        if (error) *error = QStringLiteral("The export destination folder does not exist or is not accessible.");
        return false;
    }

    // FFmpeg writes its encoder listing to stderr on some builds; capture both streams.
    QProcess encoderCheck;
    encoderCheck.start(m_ffmpegPath, {QStringLiteral("-hide_banner"), QStringLiteral("-encoders")});
    if (!encoderCheck.waitForStarted(5000) || !encoderCheck.waitForFinished(15000)) {
        encoderCheck.kill();
        encoderCheck.waitForFinished(1000);
        if (error) *error = QStringLiteral("FFmpeg could not list its available encoders.");
        return false;
    }
    const QByteArray encoderOutput = encoderCheck.readAllStandardOutput()
        + encoderCheck.readAllStandardError();
    const QString encoderList = QString::fromLocal8Bit(encoderOutput);
    if (encoderCheck.exitStatus() != QProcess::NormalExit || encoderCheck.exitCode() != 0
        || !KadrisTools::outputListsEncoder(encoderList, QStringLiteral("libx264"))) {
        if (error) *error = QStringLiteral(
            "The selected FFmpeg installation does not provide the required libx264 H.264 encoder. Install an FFmpeg build with libx264 enabled.");
        return false;
    }

    const QString ffprobePath = KadrisTools::findFfprobeExecutable(m_ffmpegPath);
    if (ffprobePath.isEmpty()) {
        if (error) *error = QStringLiteral("FFprobe was not found; install FFmpeg with FFprobe to verify exports.");
        return false;
    }
    QProcess probeCheck;
    probeCheck.start(ffprobePath, {QStringLiteral("-version")});
    if (!probeCheck.waitForStarted(5000) || !probeCheck.waitForFinished(10000)) {
        probeCheck.kill();
        probeCheck.waitForFinished(1000);
        if (error) *error = QStringLiteral("FFprobe could not be started to verify the export toolchain.");
        return false;
    }
    if (probeCheck.exitStatus() != QProcess::NormalExit || probeCheck.exitCode() != 0) {
        if (error) *error = QStringLiteral("The FFprobe installation is not working correctly.");
        return false;
    }

    m_outputPath = outputPath;
    const qint64 durationMs = FfmpegExport::durationMsFromJob(settings);
    m_totalDurationUs = durationToMicroseconds(durationMs);
    m_lastProgressPermille = -1;
    m_progressBuffer.clear();
    m_tempPath = outputPath + QStringLiteral(".kadris-queue-")
        + QUuid::createUuid().toString(QUuid::WithoutBraces) + QStringLiteral(".mp4");
    QStringList arguments;
    if (!FfmpegExport::buildArgumentsFromJob(settings, m_tempPath, &arguments, error)) {
        m_tempPath.clear();
        return false;
    }
    arguments.insert(0, QStringLiteral("-progress"));
    arguments.insert(1, QStringLiteral("pipe:1"));
    arguments.insert(2, QStringLiteral("-nostats"));

    m_completed = false;
    m_cancelRequested = false;
    m_process = new QProcess(this);
    connect(m_process, &QProcess::readyReadStandardOutput, this, [this]() {
        const QByteArray chunk = m_process->readAllStandardOutput();
        std::vector<std::int64_t> timestamps;
        KadrisExportProgress::appendProgressChunk(
            m_progressBuffer, std::string_view(chunk.constData(),
                                               static_cast<std::size_t>(chunk.size())),
            timestamps);
        for (const qint64 renderedUs : timestamps) {
            if (m_totalDurationUs <= 0) continue;
            const int permille =
                KadrisExportProgress::toPermilleForMicroseconds(
                    renderedUs, m_totalDurationUs);
            if (permille <= m_lastProgressPermille) continue;
            m_lastProgressPermille = permille;
            emit progressChanged(permille);
        }
    });
    connect(m_process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
        this, [this](int exitCode, QProcess::ExitStatus status) {
            const QString diagnostics = QString::fromLocal8Bit(
                m_process->readAllStandardError()).trimmed();
            if (m_cancelRequested) {
                complete(false, QString(), true);
                return;
            }
            if (status != QProcess::NormalExit || exitCode != 0
                || !QFileInfo::exists(m_tempPath) || QFileInfo(m_tempPath).size() <= 0) {
                complete(false, diagnostics.isEmpty()
                    ? QStringLiteral("FFmpeg failed with exit code %1.").arg(exitCode)
                    : diagnostics.right(3000));
                return;
            }
            QString installError;
            if (!verifyAndInstall(&installError))
                complete(false, installError);
            else
                complete(true);
        });
    connect(m_process, &QProcess::errorOccurred, this,
        [this](QProcess::ProcessError processError) {
            if (processError != QProcess::FailedToStart) return;
            if (m_cancelRequested) {
                complete(false, QString(), true);
                return;
            }
            complete(false, QStringLiteral("FFmpeg could not start: %1")
                .arg(m_process->errorString()));
        });
    m_process->setProgram(m_ffmpegPath);
    m_process->setArguments(arguments);
    m_process->start();
    return true;
}

void ExportQueueRunner::cancel()
{
    if (!isRunning() || m_cancelRequested) return;
    m_cancelRequested = true;
    m_process->kill();
}

bool ExportQueueRunner::verifyAndInstall(QString *error)
{
    const QString ffprobe = KadrisTools::findFfprobeExecutable(m_ffmpegPath);
    if (ffprobe.isEmpty()) {
        if (error) *error = QStringLiteral("FFprobe was not found; the MP4 cannot be verified.");
        return false;
    }

    QProcess verifier;
    verifier.start(ffprobe, {QStringLiteral("-v"), QStringLiteral("error"),
        QStringLiteral("-show_entries"), QStringLiteral("format=duration:stream=codec_type,width,height"),
        QStringLiteral("-of"), QStringLiteral("json"), m_tempPath});
    if (!verifier.waitForStarted(5000) || !verifier.waitForFinished(30000)) {
        verifier.kill();
        verifier.waitForFinished(1000);
        if (error) *error = QStringLiteral("FFprobe could not finish verifying the MP4.");
        return false;
    }
    if (verifier.exitStatus() != QProcess::NormalExit || verifier.exitCode() != 0) {
        if (error) *error = QString::fromLocal8Bit(verifier.readAllStandardError()).trimmed();
        if (error && error->isEmpty()) *error = QStringLiteral("FFprobe rejected the MP4.");
        return false;
    }
    QString validationError;
    const double expectedDurationSeconds = static_cast<double>(m_totalDurationUs) / 1000000.0;
    if (!FfmpegExport::validateProbeOutput(verifier.readAllStandardOutput(),
            &validationError, expectedDurationSeconds)) {
        if (error) *error = validationError;
        return false;
    }

    const QString backupPath = m_outputPath + QStringLiteral(".kadris-backup-")
        + QUuid::createUuid().toString(QUuid::WithoutBraces);
    const bool hadPrevious = QFileInfo::exists(m_outputPath);
    const bool previousMoved = hadPrevious && QFile::rename(m_outputPath, backupPath);
    if (hadPrevious && !previousMoved) {
        if (error) *error = QStringLiteral("The previous export could not be protected; the new file was not installed.");
        return false;
    }
    if (!QFile::rename(m_tempPath, m_outputPath)) {
        const bool previousRestored = !previousMoved
            || QFile::rename(backupPath, m_outputPath);
        if (error) {
            if (previousMoved && !previousRestored) {
                *error = QStringLiteral(
                    "The verified MP4 could not be moved into place, and the previous export could not be restored automatically. Your previous export is preserved at: %1")
                    .arg(QDir::toNativeSeparators(backupPath));
            } else if (previousMoved) {
                *error = QStringLiteral(
                    "The verified MP4 could not be moved into place; the previous export was restored.");
            } else {
                *error = QStringLiteral(
                    "The verified MP4 could not be moved into place.");
            }
        }
        return false;
    }
    if (previousMoved) {
        // Windows scanners and media indexers can briefly hold a renamed file
        // after FFprobe exits. Allow a longer bounded cleanup window so a
        // successful export does not leave its previous-version backup behind.
        constexpr int cleanupAttempts = 40;
        constexpr unsigned long cleanupDelayMs = 50;
        for (int attempt = 0;
             attempt < cleanupAttempts && QFileInfo::exists(backupPath);
             ++attempt) {
            if (QFile::remove(backupPath)) break;
            QThread::msleep(cleanupDelayMs);
        }
        if (QFileInfo::exists(backupPath)) {
            if (error) {
                *error = QStringLiteral(
                    "The new export was installed, but the previous export backup could not be removed: %1")
                    .arg(QDir::toNativeSeparators(backupPath));
            }
            return false;
        }
    }
    return true;
}

void ExportQueueRunner::complete(bool succeeded, const QString &error, bool cancelled)
{
    if (m_completed) return;
    m_completed = true;
    if (!m_tempPath.isEmpty() && QFileInfo::exists(m_tempPath))
        QFile::remove(m_tempPath);
    if (m_process) {
        m_process->deleteLater();
        m_process = nullptr;
    }
    m_tempPath.clear();
    m_progressBuffer.clear();
    m_totalDurationUs = 0;
    m_lastProgressPermille = -1;
    emit progressChanged(succeeded ? 1000 : 0);
    emit finished(succeeded, cancelled, error);
}
