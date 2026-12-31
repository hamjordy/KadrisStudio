#include "ffmpeg_export.h"
#include "still_image.h"
#include "audio_crossfade.h"

#include <QFileInfo>
#include <QDir>
#include <QPointF>
#include <QVector>
#include <QRegularExpression>
#include <QJsonObject>
#include <QJsonDocument>
#include <QtMath>

#include <algorithm>
#include <cmath>
#include <limits>

namespace {
QString number(double value)
{
    return QString::number(value, 'f', 6).remove(QRegularExpression("0+$")).remove(QRegularExpression("\\.$"));
}

QString atempoFilters(double rate)
{
    QStringList filters;
    while (rate > 2.0) { filters << "atempo=2.0"; rate /= 2.0; }
    while (rate < 0.5) { filters << "atempo=0.5"; rate /= 0.5; }

    filters << "atempo=" + number(rate);
    return filters.join(',');
}

QString animatedValueExpression(const QVector<QPointF> &keyframes,
                                double baseValue, double clipStartSeconds)
{
    if (keyframes.isEmpty()) return number(baseValue);
    QString expression = number(keyframes.last().y());
    for (int i = keyframes.size() - 2; i >= 0; --i) {
        const QPointF left = keyframes.at(i);
        const QPointF right = keyframes.at(i + 1);
        const double span = qMax(0.000001, right.x() - left.x());
        const QString interpolated = QString("%1+(%2)*((t-%3)/%4)")
            .arg(number(left.y()))
            .arg(number(right.y() - left.y()))
            .arg(number(clipStartSeconds + left.x()))
            .arg(number(span));
        expression = QString("if(lt(t\\,%1)\\,%2\\,%3)")
            .arg(number(clipStartSeconds + right.x()), interpolated, expression);
    }
    const QPointF first = keyframes.first();
    return QString("if(lt(t\\,%1)\\,%2\\,%3)")
        .arg(number(clipStartSeconds + first.x()), number(first.y()), expression);
}


QString normalizedFilePath(const QString &path)
{
    const QFileInfo info(path);
    const QString canonical = info.canonicalFilePath();
    if (!canonical.isEmpty()) return QDir::cleanPath(canonical);
    const QFileInfo parentInfo(info.absolutePath());
    const QString canonicalParent = parentInfo.canonicalFilePath();
    const QString parent = canonicalParent.isEmpty()
        ? QDir::cleanPath(parentInfo.absoluteFilePath())
        : QDir::cleanPath(canonicalParent);
    return QDir::cleanPath(QDir(parent).filePath(info.fileName()));
}

bool sameFilePath(const QString &left, const QString &right)
{
    const Qt::CaseSensitivity sensitivity =
#ifdef Q_OS_WIN
        Qt::CaseInsensitive;
#else
        Qt::CaseSensitive;
#endif
    return normalizedFilePath(left).compare(normalizedFilePath(right), sensitivity) == 0;
}

bool containsSourcePath(const QJsonArray &clips, const QString &outputPath)
{
    for (const QJsonValue &value : clips) {
        if (!value.isObject()) continue;
        const QJsonObject clip = value.toObject();
        if (clip.value("nestedSequence").toBool(false)) {
            if (containsSourcePath(clip.value("nestedClips").toArray(), outputPath))
                return true;
            continue;
        }
        const QString sourcePath = clip.value("path").toString();
        if (!sourcePath.isEmpty() && sameFilePath(sourcePath, outputPath))
            return true;
    }
    return false;
}

bool expandNestedClips(const QJsonArray &source, double offsetMs,
                       QJsonArray *expanded, QString *error, int depth = 0)
{
    if (depth > 8) {
        if (error) *error = "Nested sequences exceed the maximum supported depth (8).";
        return false;
    }
    for (const QJsonValue &value : source) {
        if (!value.isObject()) continue;
        QJsonObject clip = value.toObject();
        const double start = clip.value("timelineStartMs").toDouble(0.0);
        const double absoluteStart = offsetMs + start;
        if (!qIsFinite(start) || !qIsFinite(offsetMs) || !qIsFinite(absoluteStart)) {
            if (error) *error = "A clip or nested sequence has invalid timeline timing.";
            return false;
        }
        if (clip.value("nestedSequence").toBool(false)) {
            if (clip.value("sourceInMs").toDouble(0.0) != 0.0
                || clip.value("playbackRate").toDouble(1.0) != 1.0) {
                if (error) *error = QString("Nested sequence %1 uses source trimming or speed changes that the export renderer does not support yet.")
                    .arg(clip.value("nestedName").toString("Untitled"));
                return false;
            }
            const QJsonArray children = clip.value("nestedClips").toArray();
            if (children.isEmpty()) {
                if (error) *error = QString("Nested sequence %1 is empty.")
                    .arg(clip.value("nestedName").toString("Untitled"));
                return false;
            }
            if (!expandNestedClips(children, absoluteStart, expanded, error, depth + 1))
                return false;
            continue;
        }
        const double duration = clip.value("durationMs").toDouble(0.0);
        if (!qIsFinite(duration) || duration <= 0.0 || !qIsFinite(absoluteStart + duration)) {
            if (error) *error = QString("Clip %1 has invalid timeline timing.")
                .arg(clip.value("id").toInt());
            return false;
        }
        clip.insert("timelineStartMs", absoluteStart);
        expanded->append(clip);
    }
    return true;
}
}


bool FfmpegExport::validateProbeOutput(const QByteArray &data, QString *error,
                                        double expectedDurationSeconds)
{
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(data, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        if (error) *error = QStringLiteral("FFprobe returned invalid media metadata.");
        return false;
    }

    const QJsonObject root = document.object();
    const QJsonObject format = root.value("format").toObject();
    const QJsonValue durationValue = format.value("duration");
    bool durationOk = false;
    double duration = 0.0;
    if (durationValue.isString())
        duration = durationValue.toString().toDouble(&durationOk);
    else if (durationValue.isDouble()) {
        duration = durationValue.toDouble();
        durationOk = true;
    }
    if (!durationOk || !qIsFinite(duration) || duration <= 0.0) {
        if (error) *error = QStringLiteral("The rendered file has no valid duration.");
        return false;
    }

    if (expectedDurationSeconds > 0.0
        && (!qIsFinite(expectedDurationSeconds)
            || qAbs(duration - expectedDurationSeconds) > 0.25)) {
        if (error) *error = QStringLiteral(
            "The rendered file duration does not match the timeline (expected %1 s, got %2 s).")
            .arg(expectedDurationSeconds, 0, 'f', 3).arg(duration, 0, 'f', 3);
        return false;
    }

    bool hasVideo = false;
    for (const QJsonValue &value : root.value("streams").toArray()) {
        const QJsonObject stream = value.toObject();
        if (stream.value("codec_type").toString() != QStringLiteral("video"))
            continue;
        const int width = stream.value("width").toInt(0);
        const int height = stream.value("height").toInt(0);
        if (width <= 0 || height <= 0) {
            if (error) *error = QStringLiteral("The rendered video stream has invalid dimensions.");
            return false;
        }
        hasVideo = true;
        break;
    }
    if (!hasVideo) {
        if (error) *error = QStringLiteral("The rendered file contains no video stream.");
        return false;
    }
    if (error) error->clear();
    return true;
}


qint64 FfmpegExport::durationMsFromJob(const QJsonObject &jobSettings)
{
    if (jobSettings.value("schemaVersion").toInt(0) != 1
        || !jobSettings.value("timeline").isArray())
        return 0;
    QJsonArray expanded;
    if (!expandNestedClips(jobSettings.value("timeline").toArray(), 0.0,
                           &expanded, nullptr))
        return 0;
    double durationMs = 0.0;
    for (const QJsonValue &value : expanded) {
        if (!value.isObject()) continue;
        const QJsonObject clip = value.toObject();
        const int track = clip.value("track").toInt(-1);
        const double startMs = clip.value("timelineStartMs").toDouble(-1.0);
        const double clipDurationMs = clip.value("durationMs").toDouble(0.0);
        if (track < 0 || track > 4 || startMs < 0.0
            || clipDurationMs <= 0.0 || !qIsFinite(startMs)
            || !qIsFinite(clipDurationMs))
            return 0;
        durationMs = qMax(durationMs, startMs + clipDurationMs);
    }
    if (durationMs <= 0.0
        || durationMs > static_cast<double>(std::numeric_limits<qint64>::max() / 1000))
        return 0;
    return qRound64(durationMs);
}


bool FfmpegExport::validateOutputPath(const QJsonArray &clips,
                                      const QString &outputPath, QString *error)
{
    if (error) error->clear();
    if (outputPath.trimmed().isEmpty()) {
        if (error) *error = "Choose an output file.";
        return false;
    }
    if (containsSourcePath(clips, outputPath)) {
        if (error) *error =
            "The export destination is also used as source media in this timeline. Choose a different file to protect your original media.";
        return false;
    }
    return true;
}

bool FfmpegExport::buildArgumentsFromJob(const QJsonObject &jobSettings,
                                         const QString &outputPath,
                                         QStringList *arguments,
                                         QString *error)
{
    if (error) error->clear();
    auto fail = [error](const QString &message) {
        if (error) *error = message;
        return false;
    };
    if (jobSettings.value("schemaVersion").toInt(0) != 1)
        return fail("The queued export uses an unsupported settings version.");
    const QJsonValue timelineValue = jobSettings.value("timeline");
    if (!timelineValue.isArray() || timelineValue.toArray().isEmpty())
        return fail("The queued export has no saved timeline snapshot.");

    const int width = jobSettings.value("width").toInt(0);
    const int height = jobSettings.value("height").toInt(0);
    const int fpsNumerator = jobSettings.value("fpsNumerator").toInt(0);
    const int fpsDenominator = jobSettings.value("fpsDenominator").toInt(0);
    const int qualityCrf = jobSettings.value("qualityCrf").toInt(-1);
    const QString preset = jobSettings.value("encodingPreset").toString();
    const int audioBitrate = jobSettings.value("audioBitrateKbps").toInt(0);
    const int audioSampleRate = jobSettings.value("audioSampleRateHz").toInt(0);
    if (width <= 0 || height <= 0 || fpsNumerator <= 0 || fpsDenominator <= 0
        || qualityCrf < 0 || preset.isEmpty() || audioBitrate <= 0 || audioSampleRate <= 0)
        return fail("The queued export profile is incomplete or invalid.");

    if (!validateOutputPath(timelineValue.toArray(), outputPath, error)) return false;

    return buildArguments(timelineValue.toArray(), width, height,
        fpsNumerator, fpsDenominator, outputPath, arguments, error,
        qualityCrf, preset, audioBitrate, audioSampleRate);
}

bool FfmpegExport::buildArguments(const QJsonArray &clips, int width, int height,
                                  int fpsNumerator, int fpsDenominator,
                                  const QString &outputPath, QStringList *arguments,
                                  QString *error, int qualityCrf,
                                  const QString &encodingPreset, int audioBitrateKbps,
                                  int audioSampleRate)
{
    if (error) error->clear();
    auto fail = [error](const QString &message) {
        if (error) *error = message;
        return false;
    };
    if (!arguments) return fail("No FFmpeg argument list was provided.");
    arguments->clear();
    if (outputPath.trimmed().isEmpty()) return fail("Choose an output file.");
    if (width < 16 || height < 16 || fpsNumerator <= 0 || fpsDenominator <= 0)
        return fail("The export resolution or frame rate is invalid.");
    const QStringList allowedPresets = {
        "ultrafast", "superfast", "veryfast", "faster", "fast",
        "medium", "slow", "slower", "veryslow"
    };
    if (qualityCrf < 0 || qualityCrf > 51 || !allowedPresets.contains(encodingPreset))
        return fail("The video quality or encoding preset is invalid.");
    const QList<int> allowedAudioBitrates = {96, 128, 160, 192, 256, 320};
    const QList<int> allowedAudioSampleRates = {44100, 48000};
    if (!allowedAudioBitrates.contains(audioBitrateKbps)
        || !allowedAudioSampleRates.contains(audioSampleRate))
        return fail("The audio bitrate or sample rate is invalid.");

    QJsonArray renderClips;
    if (!expandNestedClips(clips, 0.0, &renderClips, error)) return false;

    struct Segment {
        int input = -1;
        int track = 0;
        int blendMode = 0;
        double start = 0.0;
        double duration = 0.0;
        double sourceIn = 0.0;
        double rate = 1.0;
        double videoTransitionIn = 0.0;
        double videoTransitionOut = 0.0;
        double scale = 1.0;
        double positionX = 0.0;
        double positionY = 0.0;
        double opacity = 1.0;
        double brightness = 0.0;
        double contrast = 1.0;
        double saturation = 1.0;
        double shadows = 0.0;
        double midtones = 0.0;
        double highlights = 0.0;
        double redGamma = 1.0;
        double greenGamma = 1.0;
        double blueGamma = 1.0;
        double blur = 0.0;
        double sharpen = 0.0;
        double vignette = 0.0;
        qint64 timelineStartMs = 0;
        qint64 durationMs = 0;
        int volume = 100;
        int fadeInMs = 0;
        int fadeOutMs = 0;
        double audioTransitionIn = 0.0;
        double audioTransitionOut = 0.0;
        QVector<QPointF> audioVolumeKeyframes;
        QVector<QPointF> opacityKeyframes;
        QVector<QPointF> brightnessKeyframes;
        QVector<QPointF> contrastKeyframes;
        QVector<QPointF> scaleKeyframes;
        QVector<QPointF> positionXKeyframes;
        QVector<QPointF> positionYKeyframes;
        bool muted = false;
    };
    QVector<Segment> video;
    QVector<Segment> audio;
    double totalDuration = 0.0;
    int inputIndex = 0;

    for (const QJsonValue &value : renderClips) {
        if (!value.isObject()) continue;
        const QJsonObject clip = value.toObject();
        const QString path = clip.value("path").toString();
        const int track = clip.value("track").toInt(-1);
        const double startMs = clip.value("timelineStartMs").toDouble(-1.0);
        const double durationMs = clip.value("durationMs").toDouble(0.0);
        const double sourceInMs = clip.value("sourceInMs").toDouble(0.0);
        const double rate = clip.value("playbackRate").toDouble(1.0);
        const QFileInfo mediaInfo(path);
        if (path.isEmpty() || !mediaInfo.exists() || !mediaInfo.isFile())
            return fail(QString("Media path is missing or is not a file: %1").arg(path));
        if (track < 0 || track > 4 || startMs < 0.0 || durationMs <= 0.0
            || !qIsFinite(startMs) || !qIsFinite(durationMs)
            || !qIsFinite(sourceInMs) || !qIsFinite(startMs + durationMs)
            || rate <= 0.0 || !qIsFinite(rate))
            return fail(QString("Clip %1 has invalid timing or track data.")
                        .arg(clip.value("id").toInt()));
        Segment segment;
        segment.input = inputIndex++;
        segment.track = track;
        segment.blendMode = track < 3 ? qBound(0, clip.value("blendMode").toInt(0), 3) : 0;
        segment.start = startMs / 1000.0;
        segment.duration = durationMs / 1000.0;
        segment.sourceIn = sourceInMs / 1000.0;
        segment.rate = rate;
        segment.timelineStartMs = qRound64(startMs);
        segment.durationMs = qRound64(durationMs);
        segment.videoTransitionOut = qMax(0.0,
            clip.value("videoTransitionOutMs").toDouble(0.0)) / 1000.0;
        segment.scale = qBound(10.0, clip.value("scale").toDouble(100.0), 300.0) / 100.0;
        segment.positionX = qBound(-100.0, clip.value("positionX").toDouble(0.0), 100.0) / 100.0;
        segment.positionY = qBound(-100.0, clip.value("positionY").toDouble(0.0), 100.0) / 100.0;
        segment.opacity = qBound(0.0, clip.value("opacity").toDouble(100.0), 100.0) / 100.0;
        const QJsonArray opacityFrames = clip.value("opacityKeyframes").toArray();
        for (const QJsonValue &frameValue : opacityFrames) {
            if (!frameValue.isObject()) continue;
            const QJsonObject frame = frameValue.toObject();
            const double time = qBound(0.0, frame.value("timeMs").toDouble() / 1000.0, segment.duration);
            const double value = qBound(0.0, frame.value("value").toDouble(100.0) / 100.0, 1.0);
            segment.opacityKeyframes.append(QPointF(time, value));
        }
        std::sort(segment.opacityKeyframes.begin(), segment.opacityKeyframes.end(),
                  [](const QPointF &a, const QPointF &b) { return a.x() < b.x(); });
        const QJsonObject color = clip.value("color").toObject();
        for (const QJsonValue &frameValue : clip.value("brightnessKeyframes").toArray()) {
            if (!frameValue.isObject()) continue;
            const QJsonObject frame = frameValue.toObject();
            const double time = qBound(0.0, frame.value("timeMs").toDouble() / 1000.0, segment.duration);
            const double value = qBound(-100.0, frame.value("value").toDouble(), 100.0) / 255.0;
            segment.brightnessKeyframes.append(QPointF(time, value));
        }
        for (const QJsonValue &frameValue : clip.value("contrastKeyframes").toArray()) {
            if (!frameValue.isObject()) continue;
            const QJsonObject frame = frameValue.toObject();
            const double time = qBound(0.0, frame.value("timeMs").toDouble() / 1000.0, segment.duration);
            const double raw = qBound(-100.0, frame.value("value").toDouble(), 100.0);
            const double value = (259.0 * (raw + 255.0)) / (255.0 * (259.0 - raw));
            segment.contrastKeyframes.append(QPointF(time, value));
        }
        const QJsonArray transformFrames = clip.value("transformKeyframes").toArray();
        for (const QJsonValue &frameValue : transformFrames) {
            if (!frameValue.isObject()) continue;
            const QJsonObject frame = frameValue.toObject();
            const double time = qBound(0.0, frame.value("timeMs").toDouble() / 1000.0, segment.duration);
            segment.scaleKeyframes.append(QPointF(time, qBound(10.0, frame.value("scale").toDouble(100.0), 300.0) / 100.0));
            segment.positionXKeyframes.append(QPointF(time, qBound(-100.0, frame.value("x").toDouble(0.0), 100.0) / 100.0));
            segment.positionYKeyframes.append(QPointF(time, qBound(-100.0, frame.value("y").toDouble(0.0), 100.0) / 100.0));
        }
        auto sortFrames = [](QVector<QPointF> &frames) {
            std::sort(frames.begin(), frames.end(),
                [](const QPointF &a, const QPointF &b) { return a.x() < b.x(); });
        };
        sortFrames(segment.brightnessKeyframes);
        sortFrames(segment.contrastKeyframes);
        sortFrames(segment.scaleKeyframes);
        sortFrames(segment.positionXKeyframes);
        sortFrames(segment.positionYKeyframes);
        const int brightnessValue = qBound(-100, color.value("brightness").toInt(0), 100);
        const int contrastValue = qBound(-100, color.value("contrast").toInt(0), 100);
        const int saturationValue = qBound(0, color.value("saturation").toInt(100), 200);
        segment.brightness = brightnessValue / 255.0;
        segment.contrast = (259.0 * (contrastValue + 255.0))
            / (255.0 * (259.0 - contrastValue));
        segment.saturation = saturationValue / 100.0;
        segment.shadows = qBound(-100, color.value("shadows").toInt(0), 100) / 100.0;
        segment.midtones = qBound(-100, color.value("midtones").toInt(0), 100) / 100.0;
        segment.highlights = qBound(-100, color.value("highlights").toInt(0), 100) / 100.0;
        segment.redGamma = std::pow(2.0, -qBound(-100, color.value("redCurve").toInt(0), 100) / 100.0);
        segment.greenGamma = std::pow(2.0, -qBound(-100, color.value("greenCurve").toInt(0), 100) / 100.0);
        segment.blueGamma = std::pow(2.0, -qBound(-100, color.value("blueCurve").toInt(0), 100) / 100.0);
        segment.blur = qBound(0.0, clip.value("blur").toDouble(0.0), 100.0) / 100.0;
        segment.sharpen = qBound(0.0, clip.value("sharpen").toDouble(0.0), 100.0) / 100.0;
        segment.vignette = qBound(0.0, clip.value("vignette").toDouble(0.0), 100.0) / 100.0;
        segment.volume = qBound(0, clip.value("audioVolume").toInt(100), 100);
        segment.fadeInMs = qMax(0, clip.value("fadeInMs").toInt(0));
        segment.fadeOutMs = qMax(0, clip.value("fadeOutMs").toInt(0));
        segment.muted = clip.value("audioMuted").toBool(false);
        const QJsonArray volumeFrames = clip.value("audioVolumeKeyframes").toArray();
        for (const QJsonValue &frameValue : volumeFrames) {
            if (!frameValue.isObject()) continue;
            const QJsonObject frame = frameValue.toObject();
            const double time = qBound(0.0, frame.value("timeMs").toDouble() / 1000.0, segment.duration);
            const double value = qBound(0.0, frame.value("value").toDouble(100.0) / 100.0, 1.0);
            segment.audioVolumeKeyframes.append(QPointF(time, value));
        }
        std::sort(segment.audioVolumeKeyframes.begin(), segment.audioVolumeKeyframes.end(),
                  [](const QPointF &a, const QPointF &b) { return a.x() < b.x(); });
        segment.videoTransitionIn = qMax(0.0,
            clip.value("videoTransitionInMs").toDouble(0.0)) / 1000.0;
        if (track < 3) {
            if (segment.videoTransitionIn > segment.duration)
                return fail(QString("Clip %1 has a Cross Dissolve longer than the clip.")
                            .arg(clip.value("id").toInt()));
            video.append(segment);
        }
        else audio.append(segment);
        totalDuration = qMax(totalDuration, segment.start + segment.duration);
        // A still picture is a single frame; repeat it for as long as the clip lasts.
        if (track < 3 && KadrisMedia::isStillImage(path))
            *arguments << "-loop" << "1"
                       << "-framerate" << QString("%1/%2").arg(fpsNumerator).arg(fpsDenominator)
                       << "-t" << number(segment.sourceIn + segment.duration * segment.rate);
        *arguments << "-i" << path;
    }

    if (video.isEmpty()) return fail("Add at least one video clip to the timeline.");
    if (totalDuration <= 0.0) return fail("The timeline has no duration.");

    // Every transition must have exactly one counterpart. This allows multiple
    // independent dissolves in a sequence while rejecting ambiguous pairings.
    for (const Segment &incoming : video) {
        if (incoming.videoTransitionIn <= 0.0) continue;
        int matches = 0;
        for (const Segment &outgoing : video) {
            if (outgoing.videoTransitionOut <= 0.0) continue;
            if (KadrisAudio::validVideoCrossDissolve(
                    outgoing.timelineStartMs, outgoing.durationMs, outgoing.track,
                    qRound64(outgoing.videoTransitionOut * 1000.0),
                    incoming.timelineStartMs, incoming.durationMs, incoming.track,
                    qRound64(incoming.videoTransitionIn * 1000.0)))
                ++matches;
        }
        if (matches == 0)
            return fail("A Cross Dissolve has no matching outgoing clip on a lower video track.");
        if (matches > 1)
            return fail("A Cross Dissolve matches multiple outgoing clips; make the transition pairing unambiguous.");
    }
    for (const Segment &outgoing : video) {
        if (outgoing.videoTransitionOut <= 0.0) continue;
        int matches = 0;
        for (const Segment &incoming : video) {
            if (incoming.videoTransitionIn <= 0.0) continue;
            if (KadrisAudio::validVideoCrossDissolve(
                    outgoing.timelineStartMs, outgoing.durationMs, outgoing.track,
                    qRound64(outgoing.videoTransitionOut * 1000.0),
                    incoming.timelineStartMs, incoming.durationMs, incoming.track,
                    qRound64(incoming.videoTransitionIn * 1000.0)))
                ++matches;
        }
        if (matches == 0)
            return fail("A Cross Dissolve has no matching incoming clip on a higher video track.");
        if (matches > 1)
            return fail("A Cross Dissolve matches multiple incoming clips; make the transition pairing unambiguous.");
    }

    std::stable_sort(video.begin(), video.end(), [](const Segment &a, const Segment &b) {
        if (a.track != b.track) return a.track < b.track;
        return a.start < b.start;
    });

    const QString fps = QString("%1/%2").arg(fpsNumerator).arg(fpsDenominator);
    QStringList filters;
    filters << QString("color=c=black:s=%1x%2:r=%3:d=%4[base]")
                   .arg(width).arg(height).arg(fps, number(totalDuration));
    QString current = "base";
    int layer = 0;
    for (const Segment &segment : video) {
        const QString label = QString("v%1").arg(layer);
        QString videoChain = QString("[%1:v:0]trim=start=%2:duration=%3,"
                           "setpts=(PTS-STARTPTS)/%4+%5/TB,"
                           "fps=%6,scale=%7:%8:force_original_aspect_ratio=decrease,"
                           "pad=%7:%8:(ow-iw)/2:(oh-ih)/2:color=black@0,setsar=1,format=rgba")
                       .arg(segment.input).arg(number(segment.sourceIn))
                       .arg(number(segment.duration * segment.rate)).arg(number(segment.rate))
                       .arg(number(segment.start)).arg(fps).arg(width).arg(height);
        // Static and animated brightness/contrast use the same clip-local keyframes
        // as the Program Monitor, evaluated against the sequence clock at frame rate.
        const QString brightnessExpression = animatedValueExpression(
            segment.brightnessKeyframes, segment.brightness, segment.start);
        const QString contrastExpression = animatedValueExpression(
            segment.contrastKeyframes, segment.contrast, segment.start);
        if (!segment.brightnessKeyframes.isEmpty() || !segment.contrastKeyframes.isEmpty()
            || qAbs(segment.brightness) > 0.000001
            || qAbs(segment.contrast - 1.0) > 0.000001
            || qAbs(segment.saturation - 1.0) > 0.000001) {
            videoChain += QString(",eq=brightness='%1':contrast='%2':saturation=%3:eval=frame")
                .arg(brightnessExpression, contrastExpression)
                .arg(number(segment.saturation));
        }
        if (qAbs(segment.shadows) > 0.000001
            || qAbs(segment.midtones) > 0.000001
            || qAbs(segment.highlights) > 0.000001) {
            // The Program Monitor's wheel controls warm/cool the image by shifting
            // red and blue in each tonal range; colorbalance provides the matching ranges.
            const double shadowShift = segment.shadows * 42.0 / 255.0;
            const double midtoneShift = segment.midtones * 42.0 / 255.0;
            const double highlightShift = segment.highlights * 42.0 / 255.0;
            videoChain += QString(",colorbalance=rs=%1:gs=0:bs=%2:rm=%3:gm=0:bm=%4:rh=%5:gh=0:bh=%6:pl=0")
                .arg(number(shadowShift)).arg(number(-shadowShift))
                .arg(number(midtoneShift)).arg(number(-midtoneShift))
                .arg(number(highlightShift)).arg(number(-highlightShift));
        }
        if (qAbs(segment.redGamma - 1.0) > 0.000001
            || qAbs(segment.greenGamma - 1.0) > 0.000001
            || qAbs(segment.blueGamma - 1.0) > 0.000001) {
            videoChain += QString(",lutrgb=r='pow(val/255,%1)*255':g='pow(val/255,%2)*255':b='pow(val/255,%3)*255'")
                .arg(number(segment.redGamma))
                .arg(number(segment.greenGamma))
                .arg(number(segment.blueGamma));
        }
        if (segment.blur > 0.000001) {
            const double radius = qMax(1.0, segment.blur * 20.0);
            videoChain += QString(",boxblur=luma_radius=%1:luma_power=1:chroma_radius=%1:chroma_power=1")
                .arg(number(radius));
        }
        if (segment.sharpen > 0.000001) {
            const double amount = segment.sharpen * 2.0;
            videoChain += QString(",unsharp=5:5:%1:5:5:0") .arg(number(amount));
        }
        if (segment.vignette > 0.000001)
            videoChain += QString(",vignette=angle=PI/4*%1").arg(number(segment.vignette));
        // Transform keyframes animate scale on every rendered frame.
        const QString scaleExpression = animatedValueExpression(
            segment.scaleKeyframes, segment.scale, segment.start);
        if (!segment.scaleKeyframes.isEmpty() || qAbs(segment.scale - 1.0) > 0.000001)
            videoChain += QString(",scale=w=iw*'%1':h=ih*'%1':eval=frame").arg(scaleExpression);
        // Apply transition and clip opacity in one alpha expression. FFmpeg's
        // fade filter can reset or misinterpret timestamps after fps/setpts on
        // some builds; using geq's sequence timestamp keeps the dissolve aligned
        // with the timeline for both outgoing and incoming clips.
        QString opacityExpression = number(segment.opacity);
        if (!segment.opacityKeyframes.isEmpty()) {
            // Keyframe times are clip-local; geq's T is sequence time after setpts.
            opacityExpression = number(segment.opacityKeyframes.last().y());
            for (int i = segment.opacityKeyframes.size() - 2; i >= 0; --i) {
                const QPointF left = segment.opacityKeyframes.at(i);
                const QPointF right = segment.opacityKeyframes.at(i + 1);
                const double span = qMax(0.000001, right.x() - left.x());
                const QString interpolated = QString("%1+(%2)*((T-%3)/%4)")
                    .arg(number(left.y()))
                    .arg(number(right.y() - left.y()))
                    .arg(number(segment.start + left.x()))
                    .arg(number(span));
                opacityExpression = QString("if(lt(T\\,%1)\\,%2\\,%3)")
                    .arg(number(segment.start + right.x()), interpolated, opacityExpression);
            }
            const QPointF first = segment.opacityKeyframes.first();
            opacityExpression = QString("if(lt(T\\,%1)\\,%2\\,%3)")
                .arg(number(segment.start + first.x()), number(first.y()), opacityExpression);
        }

        QString transitionExpression = "1";
        if (segment.videoTransitionIn > 0.0) {
            const double transitionInEnd = segment.start + segment.videoTransitionIn;
            transitionExpression = QString("if(lt(T\\,%1)\\,0\\,if(lt(T\\,%2)\\,(T-%1)/%3\\,1))")
                .arg(number(segment.start), number(transitionInEnd),
                     number(segment.videoTransitionIn));
        }
        const QString combinedAlpha = QString("(%1)*(%2)")
            .arg(opacityExpression, transitionExpression);
        if (!segment.opacityKeyframes.isEmpty()
            || qAbs(segment.opacity - 1.0) > 0.000001
            || segment.videoTransitionIn > 0.0
            ) {
            videoChain += QString(",format=rgba,geq=r='r(X,Y)':g='g(X,Y)':b='b(X,Y)':a='clip(alpha(X,Y)*(%1),0,255)'")
                .arg(combinedAlpha);
        }
        videoChain += QString("[%1]").arg(label);
        filters << videoChain;
        const QString next = QString("mix%1").arg(layer);
        const QString xExpression = animatedValueExpression(
            segment.positionXKeyframes, segment.positionX, segment.start);
        const QString yExpression = animatedValueExpression(
            segment.positionYKeyframes, segment.positionY, segment.start);
        const QString overlayX = QString("(W-w)/2+W*(%1)").arg(xExpression);
        const QString overlayY = QString("(H-h)/2+H*(%1)").arg(yExpression);
        if (segment.blendMode == 0) {
            filters << QString("[%1][%2]overlay=x='%3':y='%4':eval=frame:eof_action=pass:shortest=0:"
                               "enable='gte(t,%5)'[%6]")
                           .arg(current, label, overlayX, overlayY)
                           .arg(number(segment.start)).arg(next);
        } else {
            // Blend only the visible pixels of the upper clip. Its transparent
            // padding is converted to an alpha mask so black letterbox pixels
            // never contaminate the lower video layer.
            const QString base = QString("blendbase%1").arg(layer);
            const QString blendLayer = QString("blendlayer%1").arg(layer);
            const QString maskLayer = QString("blendmasklayer%1").arg(layer);
            const QString blendResult = QString("blendresult%1").arg(layer);
            const QString mask = QString("blendmask%1").arg(layer);
            const QString merged = QString("mergedwindow%1").arg(layer);
            const QString timed = QString("blendtimed%1").arg(layer);
            // Give both inputs to blend identical clip-local timestamps. The
            // completed window is then placed back on the sequence clock.
            filters << QString("[%1]trim=start=%2:duration=%3,setpts=PTS-STARTPTS,format=gbrp[%4]")
                           .arg(current).arg(number(segment.start))
                           .arg(number(segment.duration)).arg(base);
            // Blend in planar RGB, then attach the upper clip's alpha mask
            // to the already-composited result. alphamerge avoids maskedmerge's
            // implicit pixel-format negotiation, which can quantize the mask
            // and leak the lower image through opaque pixels.
            filters << QString("[%1]format=rgba,split=2[%2][%3]")
                           .arg(label, blendLayer, maskLayer);
            filters << QString("[%1]format=gbrp,setpts=PTS-%2/TB[%3]")
                           .arg(blendLayer, number(segment.start), blendLayer + "local");
            filters << QString("[%1]setpts=PTS-%2/TB,alphaextract,format=gray[%3]")
                           .arg(maskLayer, number(segment.start), mask);
            const QString mode = segment.blendMode == 1 ? "multiply"
                : segment.blendMode == 2 ? "screen" : "overlay";
            filters << QString("[%1][%2]blend=c0_mode=%3:c1_mode=%3:c2_mode=%3:shortest=1[%4]")
                           .arg(base, blendLayer + "local", mode, blendResult);
            filters << QString("[%1][%2]alphamerge,format=rgba[%3]")
                           .arg(blendResult, mask, merged);
            filters << QString("[%1]setpts=PTS+%2/TB[%3]")
                           .arg(merged, number(segment.start), timed);
            filters << QString("[%1][%2]overlay=x=0:y=0:eof_action=pass:shortest=0:"
                               "enable='gte(t,%3)'[%4]")
                           .arg(current, timed).arg(number(segment.start)).arg(next);
        }
        current = next;
        ++layer;
    }
    filters << QString("[%1]trim=duration=%2,fps=%3,format=yuv420p[vout]")
                   .arg(current).arg(number(totalDuration)).arg(fps);

    // Match overlapping clips on the same audio track as equal-power crossfades.
    for (int i = 0; i < audio.size(); ++i) {
        int outgoingMatches = 0;
        int incomingMatches = 0;
        for (int j = 0; j < audio.size(); ++j) {
            if (i == j || audio[i].track != audio[j].track) continue;
            const int outgoingIndex = audio[i].start <= audio[j].start ? i : j;
            const int incomingIndex = outgoingIndex == i ? j : i;
            const double overlapStart = audio[incomingIndex].start;
            const double overlapEnd = qMin(audio[outgoingIndex].start + audio[outgoingIndex].duration,
                                            audio[incomingIndex].start + audio[incomingIndex].duration);
            const double overlap = overlapEnd - overlapStart;
            if (overlap <= 0.0) continue;
            if (outgoingIndex == i) ++outgoingMatches;
            if (incomingIndex == i) ++incomingMatches;
            audio[outgoingIndex].audioTransitionOut = qMax(audio[outgoingIndex].audioTransitionOut, overlap);
            audio[incomingIndex].audioTransitionIn = qMax(audio[incomingIndex].audioTransitionIn, overlap);
        }
        if (outgoingMatches > 1 || incomingMatches > 1)
            return fail("An audio clip overlaps multiple clips on the same track; split the edit into unambiguous crossfades before export.");
    }

    if (!audio.isEmpty()) {
        QStringList audioLabels;
        int audioNumber = 0;
        for (const Segment &segment : audio) {
            const QString label = QString("a%1").arg(audioNumber);
            QString chain = QString("[%1:a:0]atrim=start=%2:duration=%3,"
                                     "asetpts=PTS-STARTPTS,%4")
                                .arg(segment.input).arg(number(segment.sourceIn))
                                .arg(number(segment.duration * segment.rate))
                                .arg(atempoFilters(segment.rate));
            const double fadeIn = qMin(segment.duration, segment.fadeInMs / 1000.0);
            const double fadeOut = qMin(segment.duration, segment.fadeOutMs / 1000.0);
            if (fadeIn > 0.0)
                chain += QString(",afade=t=in:st=0:d=%1").arg(number(fadeIn));
            if (fadeOut > 0.0)
                chain += QString(",afade=t=out:st=%1:d=%2")
                             .arg(number(qMax(0.0, segment.duration - fadeOut)))
                             .arg(number(fadeOut));
            if (segment.audioTransitionIn > 0.0)
                chain += QString(",afade=t=in:st=0:d=%1:curve=qsin")
                             .arg(number(segment.audioTransitionIn));
            if (segment.audioTransitionOut > 0.0)
                chain += QString(",afade=t=out:st=%1:d=%2:curve=qsin")
                             .arg(number(qMax(0.0, segment.duration - segment.audioTransitionOut)))
                             .arg(number(segment.audioTransitionOut));
            QString volume = segment.muted ? "0" : number(segment.volume / 100.0);
            if (!segment.muted && !segment.audioVolumeKeyframes.isEmpty()) {
                QString expression = number(segment.audioVolumeKeyframes.last().y());
                for (int i = segment.audioVolumeKeyframes.size() - 2; i >= 0; --i) {
                    const QPointF left = segment.audioVolumeKeyframes.at(i);
                    const QPointF right = segment.audioVolumeKeyframes.at(i + 1);
                    const double span = qMax(0.000001, right.x() - left.x());
                    const QString interpolation = QString("%1+(%2-%1)*(t-%3)/%4")
                        .arg(number(left.y()), number(right.y()), number(left.x()), number(span));
                    expression = QString("if(lt(t\\,%1)\\,%2\\,%3)")
                        .arg(number(right.x()), interpolation, expression);
                }
                expression = QString("if(lt(t\\,%1)\\,%2\\,%3)")
                    .arg(number(segment.audioVolumeKeyframes.first().x()),
                         number(segment.audioVolumeKeyframes.first().y()), expression);
                volume = "'" + expression + "'";
            }
            // Keyframed volume depends on the audio frame timestamp. The
            // volume filter defaults to evaluating its expression only once,
            // which freezes automation at the first keyframe. Evaluate every
            // audio frame so automation follows the timeline.
            if (!segment.muted && !segment.audioVolumeKeyframes.isEmpty())
                chain += QString(",volume=%1:eval=frame").arg(volume);
            else
                chain += QString(",volume=%1").arg(volume);
            // Keep the delayed clip's leading silence intact. Padding/trimming
            // each delayed stream after atempo can collapse its timeline offset;
            // pad the final mix instead, once all clip delays have been applied.
            chain += QString(",adelay=%1|%1[%2]")
                         .arg(qRound64(segment.start * 1000.0)).arg(label);
            filters << chain;
            audioLabels << QString("[%1]").arg(label);
            ++audioNumber;
        }
        QString graph = filters.join(';');
        graph += ';' + audioLabels.join("") +
                 QString("amix=inputs=%1:duration=longest:dropout_transition=0:normalize=0,"
                         "alimiter=limit=0.95:level=disabled,apad,atrim=duration=%2[aout]")
                     .arg(audioLabels.size()).arg(number(totalDuration));
        *arguments << "-filter_complex" << graph << "-map" << "[vout]" << "-map" << "[aout]";
    } else {
        *arguments << "-filter_complex" << filters.join(';') << "-map" << "[vout]";
    }

    *arguments << "-t" << number(totalDuration)
               << "-c:v" << "libx264" << "-preset" << encodingPreset
               << "-crf" << QString::number(qualityCrf)
               << "-pix_fmt" << "yuv420p" << "-r" << fps;
    if (!audio.isEmpty()) *arguments << "-c:a" << "aac" << "-b:a" << QString("%1k").arg(audioBitrateKbps)
                                      << "-ar" << QString::number(audioSampleRate);
    *arguments << "-movflags" << "+faststart" << "-y" << outputPath;
    return true;
}
