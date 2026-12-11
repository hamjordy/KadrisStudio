#pragma once

#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QString>
#include <QStringList>

namespace KadrisTools {

inline QString findFfmpegExecutable(const QString &applicationDirectory)
{
#ifdef Q_OS_WIN
    const QString executableName = QStringLiteral("ffmpeg.exe");
#else
    const QString executableName = QStringLiteral("ffmpeg");
#endif

    const QDir appDir(applicationDirectory);
    const QStringList relativeCandidates = {
        executableName,
        QStringLiteral("ffmpeg/bin/") + executableName,
        QStringLiteral("bin/") + executableName,
        QStringLiteral("tools/ffmpeg/bin/") + executableName
    };

    for (const QString &relativePath : relativeCandidates) {
        const QFileInfo candidate(appDir.filePath(relativePath));
        if (candidate.exists() && candidate.isFile())
            return candidate.absoluteFilePath();
    }

    return QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
}

inline QString findFfprobeExecutable(const QString &ffmpegPath)
{
#ifdef Q_OS_WIN
    const QString executableName = QStringLiteral("ffprobe.exe");
#else
    const QString executableName = QStringLiteral("ffprobe");
#endif
    const QFileInfo ffmpegInfo(ffmpegPath);
    if (ffmpegInfo.exists() && ffmpegInfo.isFile()) {
        const QFileInfo sibling(ffmpegInfo.dir().filePath(executableName));
        if (sibling.exists() && sibling.isFile())
            return sibling.absoluteFilePath();
    }
    return QStandardPaths::findExecutable(QStringLiteral("ffprobe"));
}

} // namespace KadrisTools
