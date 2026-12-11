#include <QFileInfo>
#include "ffmpeg_tool_paths.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include <cassert>

static QString createFakeFfmpeg(const QString &root, const QString &relativePath)
{
    const QString path = QDir(root).filePath(relativePath);
    if (!QDir().mkpath(QFileInfo(path).absolutePath()))
        return {};
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return {};
    file.write("portable-ffmpeg-test");
    file.close();
    return QFileInfo(path).absoluteFilePath();
}

int main()
{
    assert(KadrisTools::outputListsEncoder(
        QStringLiteral(" V..... libx264 H.264 / AVC / MPEG-4 AVC"), QStringLiteral("libx264")));
    assert(KadrisTools::outputListsEncoder(
        QStringLiteral("A..... aac\r\n V.....\tlibx264\tH.264 encoder"),
        QStringLiteral("libx264")));
    assert(!KadrisTools::outputListsEncoder(
        QStringLiteral(" V..... h264_mf Media Foundation H.264"), QStringLiteral("libx264")));
    assert(!KadrisTools::outputListsEncoder(
        QStringLiteral(" V..... libx264rgb H.264 RGB encoder"), QStringLiteral("libx264")));
    assert(!KadrisTools::outputListsEncoder(
        QStringLiteral(" V..... notlibx264 H.264 encoder"), QStringLiteral("libx264")));
    // A name mentioned in an encoder description is not an encoder row.
    assert(!KadrisTools::outputListsEncoder(
        QStringLiteral(" V..... othercodec description mentions libx264 support"),
        QStringLiteral("libx264")));
    assert(!KadrisTools::outputListsEncoder(
        QStringLiteral("encoder list"), QString()));
    assert(!KadrisTools::outputListsEncoder(
        QStringLiteral("libx264 H.264 encoder"), QStringLiteral("libx264")));

    QTemporaryDir temporary;
    assert(temporary.isValid());

#ifdef Q_OS_WIN
    const QString executable = QStringLiteral("ffmpeg.exe");
#else
    const QString executable = QStringLiteral("ffmpeg");
#endif

    const QString rootBinary = createFakeFfmpeg(temporary.path(), executable);
    assert(!rootBinary.isEmpty());
    assert(KadrisTools::findFfmpegExecutable(temporary.path()) == rootBinary);

    QFile::remove(rootBinary);
    const QString nestedBinary = createFakeFfmpeg(
        temporary.path(), QStringLiteral("ffmpeg/bin/") + executable);
    assert(!nestedBinary.isEmpty());
    assert(KadrisTools::findFfmpegExecutable(temporary.path()) == nestedBinary);

    QFile::remove(nestedBinary);
    const QString ffmpegBin = createFakeFfmpeg(
        temporary.path(), QStringLiteral("ffmpeg/bin/") + executable);
    assert(!ffmpegBin.isEmpty());
    assert(KadrisTools::findFfmpegExecutable(temporary.path()) == ffmpegBin);

    QFile::remove(ffmpegBin);
    const QString binBinary = createFakeFfmpeg(
        temporary.path(), QStringLiteral("bin/") + executable);
    assert(!binBinary.isEmpty());
    assert(KadrisTools::findFfmpegExecutable(temporary.path()) == binBinary);

    QFile::remove(binBinary);
    const QString toolsBinary = createFakeFfmpeg(
        temporary.path(), QStringLiteral("tools/ffmpeg/bin/") + executable);
    assert(!toolsBinary.isEmpty());
    assert(KadrisTools::findFfmpegExecutable(temporary.path()) == toolsBinary);

    const QString ffprobeName =
#ifdef Q_OS_WIN
        QStringLiteral("ffprobe.exe");
#else
        QStringLiteral("ffprobe");
#endif
    const QString siblingProbe = createFakeFfmpeg(
        QFileInfo(toolsBinary).absolutePath(), ffprobeName);
    assert(!siblingProbe.isEmpty());
    assert(KadrisTools::findFfprobeExecutable(toolsBinary) == siblingProbe);

    // If FFprobe is not beside FFmpeg, the executable search path is used.
    QFile::remove(siblingProbe);
    const QString fallbackDirectory = QDir(temporary.path()).filePath("fallback");
    const QString fallbackProbe = createFakeFfmpeg(fallbackDirectory, ffprobeName);
    assert(!fallbackProbe.isEmpty());
    const QByteArray previousPath = qgetenv("PATH");
    qputenv("PATH", QFile::encodeName(fallbackDirectory)
#ifdef Q_OS_WIN
        + ";" + previousPath
#else
        + ":" + previousPath
#endif
    );
    assert(KadrisTools::findFfprobeExecutable(toolsBinary) == fallbackProbe);
    qputenv("PATH", previousPath);

    return 0;
}
