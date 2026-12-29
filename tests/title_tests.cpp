#include "ffmpeg_export.h"
#include "still_image.h"
#include "title_renderer.h"

#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <cassert>

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);

    KadrisTitles::Title title;
    title.text = "HELLO";
    title.pixelSize = 200;
    const QImage image = KadrisTitles::render(title);
    assert(image.size() == QSize(1920, 1080));
    assert(qAlpha(image.pixel(0, 0)) == 0); // Background stays transparent.

    assert(KadrisMedia::isStillImage("a.PNG"));
    assert(!KadrisMedia::isStillImage("a.gif"));
    assert(!KadrisMedia::isStillImage("a.mp4"));

    QTemporaryDir directory;
    const QString png = directory.filePath("title.png");
    assert(image.save(png));
    const QJsonObject job{
        {"schemaVersion", 1},
        {"timeline", QJsonArray{QJsonObject{{"id", 1}, {"path", png}, {"track", 1},
            {"timelineStartMs", 0}, {"sourceInMs", 0}, {"durationMs", 2000},
            {"playbackRate", 1}}}},
        {"width", 1920}, {"height", 1080}, {"fpsNumerator", 25}, {"fpsDenominator", 1},
        {"qualityCrf", 23}, {"encodingPreset", "ultrafast"},
        {"audioBitrateKbps", 192}, {"audioSampleRateHz", 48000}
    };
    QStringList arguments;
    QString error;
    const QString output = directory.filePath("out.mp4");
    assert(FfmpegExport::buildArgumentsFromJob(job, output, &arguments, &error));
    assert(arguments.contains("-loop"));

    // With FFmpeg available, prove the title is still there near the end.
    const QString ffmpeg = QStandardPaths::findExecutable("ffmpeg");
    if (ffmpeg.isEmpty()) return 0;
    QProcess render;
    render.start(ffmpeg, arguments);
    assert(render.waitForFinished(60000));
    if (render.exitCode() != 0 && render.readAllStandardError().contains("Unknown encoder"))
        return 0;
    assert(render.exitCode() == 0);
    const QString frame = directory.filePath("frame.png");
    QProcess extract;
    extract.start(ffmpeg, {"-v", "error", "-ss", "1.8", "-i", output, "-frames:v", "1", frame});
    assert(extract.waitForFinished(60000));
    const QImage last(frame);
    int bright = 0;
    for (int y = 0; y < last.height(); y += 4)
        for (int x = 0; x < last.width(); x += 4)
            if (qGray(last.pixel(x, y)) > 200) ++bright;
    assert(bright > 50);
    return 0;
}
