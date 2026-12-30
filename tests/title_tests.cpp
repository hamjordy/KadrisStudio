#include "ffmpeg_export.h"
#include "still_image.h"
#include "subtitles.h"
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

    const auto cues = KadrisSubtitles::parseSrt(QString::fromUtf8(
        "\xEF\xBB\xBF" "1\r\n00:00:00,500 --> 00:00:01,000\r\n<i>Eerste</i>\r\n\r\n"
        "2\r\n00:00:01,500 --> 00:00:02,000\r\nTWEEDE REGEL\r\n"));
    assert(cues.size() == 2 && cues.at(0).text == "Eerste" && cues.at(0).startMs == 500);
    assert(KadrisSubtitles::cueIndexAt(cues, 700) == 0);
    assert(KadrisSubtitles::cueIndexAt(cues, 1200) == -1);
    assert(KadrisSubtitles::parseSrt("geen ondertitels").isEmpty());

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

    // The subtitle video is transparent between cues and opaque where text is.
    const QString list = KadrisSubtitles::writeConcatList(cues, directory.path());
    assert(!list.isEmpty());
    const QString movie = directory.filePath("x-subs.mov");
    QProcess encode;
    encode.start(ffmpeg, KadrisSubtitles::encodeArguments(list, 25, 1, 2000, movie));
    assert(encode.waitForFinished(60000) && encode.exitCode() == 0);
    const auto opaquePixels = [&](const QString &time) {
        const QString still = directory.filePath("sub-" + time + ".png");
        QProcess grab;
        grab.start(ffmpeg, {"-v", "error", "-ss", time, "-i", movie, "-frames:v", "1", still});
        assert(grab.waitForFinished(60000));
        const QImage picture(still);
        assert(!picture.isNull());
        int count = 0;
        for (int y = 0; y < picture.height(); y += 4)
            for (int x = 0; x < picture.width(); x += 4)
                if (qAlpha(picture.pixel(x, y)) > 200) ++count;
        return count;
    };
    assert(opaquePixels("0.2") == 0);
    assert(opaquePixels("0.7") > 20);
    assert(opaquePixels("1.2") == 0);
    assert(opaquePixels("1.7") > 20);

    // Full export: footage stays visible between cues and under the text.
    const QString footage = directory.filePath("footage.mp4");
    QProcess generate;
    generate.start(ffmpeg, {"-v", "error", "-f", "lavfi", "-i", "color=c=blue:s=1920x1080:r=25:d=2",
        "-pix_fmt", "yuv420p", footage});
    assert(generate.waitForFinished(60000) && generate.exitCode() == 0);
    const auto clip = [](int id, const QString &path, int track) {
        return QJsonObject{{"id", id}, {"path", path}, {"track", track}, {"timelineStartMs", 0},
            {"sourceInMs", 0}, {"durationMs", 2000}, {"playbackRate", 1}};
    };
    QJsonObject subtitled = job;
    subtitled.insert("timeline", QJsonArray{clip(1, footage, 0), clip(2, movie, 2)});
    const QString result = directory.filePath("subtitled.mp4");
    assert(FfmpegExport::buildArgumentsFromJob(subtitled, result, &arguments, &error));
    QProcess full;
    full.start(ffmpeg, arguments);
    assert(full.waitForFinished(60000) && full.exitCode() == 0);
    const auto check = [&](const QString &time, bool textExpected) {
        const QString still = directory.filePath("full-" + time + ".png");
        QProcess grab;
        grab.start(ffmpeg, {"-v", "error", "-ss", time, "-i", result, "-frames:v", "1", still});
        assert(grab.waitForFinished(60000));
        const QImage picture(still);
        assert(!picture.isNull());
        const QColor corner = picture.pixelColor(20, 20);
        assert(corner.blue() > 200 && corner.red() < 60);
        int white = 0;
        for (int y = 0; y < picture.height(); y += 4)
            for (int x = 0; x < picture.width(); x += 4)
                if (qGray(picture.pixel(x, y)) > 200) ++white;
        assert(textExpected ? white > 20 : white == 0);
    };
    check("0.2", false);
    check("0.7", true);
    check("1.2", false);
    check("1.7", true);
    return 0;
}
