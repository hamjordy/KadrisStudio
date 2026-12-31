#include "ffmpeg_export.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QStandardPaths>
#include <QFileInfo>
#include <QDebug>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cstdio>

#include <cassert>

int main()
{
    QString validationError;
    QStringList args;
    QString error;
    assert(FfmpegExport::validateProbeOutput(
        R"({"format":{"duration":"2.5"},"streams":[{"codec_type":"video","width":1280,"height":720},{"codec_type":"audio"}]})",
        &validationError));
    assert(validationError.isEmpty());
    // JSON producers may encode numeric metadata as either a string (FFprobe's
    // default) or a number; both represent valid positive durations.
    assert(FfmpegExport::validateProbeOutput(
        R"({"format":{"duration":2.5},"streams":[{"codec_type":"video","width":1280,"height":720}]})",
        &validationError));
    assert(validationError.isEmpty());
    // Reject a render whose container duration materially differs from the timeline.
    assert(FfmpegExport::validateProbeOutput(
        R"({"format":{"duration":"2.5"},"streams":[{"codec_type":"video","width":1280,"height":720}]})",
        &validationError, 2.5));
    assert(!FfmpegExport::validateProbeOutput(
        R"({"format":{"duration":"2.9"},"streams":[{"codec_type":"video","width":1280,"height":720}]})",
        &validationError, 2.5));
    assert(validationError.contains("duration does not match"));
    assert(!FfmpegExport::validateProbeOutput(
        R"({"format":{"duration":"2.5"},"streams":[{"codec_type":"video","width":0,"height":720}]})",
        &validationError));
    assert(validationError.contains("dimensions"));
    assert(!FfmpegExport::validateProbeOutput(
        R"({"format":{"duration":"2.5"},"streams":[{"codec_type":"video","width":1280}]})",
        &validationError));
    assert(validationError.contains("dimensions"));

    QJsonObject queueSettings{
        {"schemaVersion", 1},
        {"timeline", QJsonArray{
            QJsonObject{
                {"id", 1}, {"path", "ffmpeg-export-fixture.mp4"}, {"track", 0},
                {"timelineStartMs", 0}, {"sourceInMs", 0}, {"durationMs", 1000},
                {"playbackRate", 1}
            },
            QJsonObject{
                {"id", 2}, {"path", "ffmpeg-export-fixture.mp4"}, {"track", 3},
                {"timelineStartMs", 0}, {"sourceInMs", 0}, {"durationMs", 1000},
                {"playbackRate", 1}
            }
        }},
        {"width", 1920}, {"height", 1080},
        {"fpsNumerator", 25}, {"fpsDenominator", 1},
        {"qualityCrf", 23}, {"encodingPreset", "medium"},
        {"audioBitrateKbps", 192}, {"audioSampleRateHz", 48000}
    };
    // Duration is derived from the exact same timeline snapshot, not an estimate.
    assert(FfmpegExport::durationMsFromJob(queueSettings) == 1000);
    QJsonObject laterClip = queueSettings.value("timeline").toArray().first().toObject();
    laterClip.insert("timelineStartMs", 2500);
    QJsonObject durationSettings = queueSettings;
    durationSettings.insert("timeline", QJsonArray{queueSettings.value("timeline").toArray().first(), laterClip});
    assert(FfmpegExport::durationMsFromJob(durationSettings) == 3500);
    QJsonObject nestedDurationClip{{"id", 11}, {"path", "nest://11"}, {"track", 0},
        {"timelineStartMs", 3000}, {"durationMs", 3000}, {"nestedSequence", true},
        {"nestedClips", QJsonArray{QJsonObject{{"id", 12}, {"path", "nested.mp4"},
            {"track", 0}, {"timelineStartMs", 250}, {"durationMs", 1750}}}}};
    QJsonObject nestedDurationSettings = queueSettings;
    nestedDurationSettings.insert("timeline", QJsonArray{nestedDurationClip});
    assert(FfmpegExport::durationMsFromJob(nestedDurationSettings) == 5000);
    assert(FfmpegExport::durationMsFromJob(QJsonObject{}) == 0);

    // Never allow an export destination to overwrite a timeline source file.
    QTemporaryDir collisionDir;
    assert(collisionDir.isValid());
    const QString sourcePath = collisionDir.filePath("source.mp4");
    QFile sourceFile(sourcePath);
    assert(sourceFile.open(QIODevice::WriteOnly));
    sourceFile.write("source");
    sourceFile.close();
    QJsonObject sourceClip{{"path", sourcePath}, {"nestedSequence", false}};
    assert(!FfmpegExport::validateOutputPath(QJsonArray{sourceClip}, sourcePath, &validationError));
    assert(validationError.contains("source media"));
    assert(FfmpegExport::validateOutputPath(QJsonArray{sourceClip},
        collisionDir.filePath("safe-export.mp4"), &validationError));
    QJsonObject nestedSource{{"nestedSequence", true}, {"nestedClips", QJsonArray{sourceClip}}};
    assert(!FfmpegExport::validateOutputPath(QJsonArray{nestedSource}, sourcePath, &validationError));

    // A job snapshot must be complete before a worker can render it.
    assert(!FfmpegExport::buildArgumentsFromJob(queueSettings, "queued.mp4", &args, &validationError));
    assert(validationError.contains("missing"));
    assert(!FfmpegExport::buildArgumentsFromJob(QJsonObject{}, "queued.mp4", &args, &validationError));
    assert(validationError.contains("version"));

    assert(!FfmpegExport::validateProbeOutput(
        R"({"format":{"duration":"0"},"streams":[{"codec_type":"video","width":1280,"height":720}]})",
        &validationError));
    assert(validationError.contains("duration"));
    assert(!FfmpegExport::validateProbeOutput(
        R"({"format":{"duration":"-1.25"},"streams":[{"codec_type":"video","width":1280,"height":720}]})",
        &validationError));
    assert(validationError.contains("duration"));
    assert(!FfmpegExport::validateProbeOutput(
        R"({"format":{"duration":"NaN"},"streams":[{"codec_type":"video","width":1280,"height":720}]})",
        &validationError));
    assert(validationError.contains("duration"));
    assert(!FfmpegExport::validateProbeOutput(
        R"({"streams":[{"codec_type":"video","width":1280,"height":720}]})",
        &validationError));
    assert(validationError.contains("duration"));
    assert(!FfmpegExport::validateProbeOutput(
        R"({"format":{"duration":"2.5"},"streams":[{"codec_type":"audio"}]})",
        &validationError));
    assert(validationError.contains("video stream"));
    assert(!FfmpegExport::validateProbeOutput("{broken", &validationError));
    assert(!validationError.isEmpty());
    const QJsonObject clip{{"id", 1}, {"path", "fixture.mp4"}, {"track", 0},
        {"timelineStartMs", 1000}, {"sourceInMs", 500}, {"durationMs", 2000},
        {"playbackRate", 2}};
    assert(!FfmpegExport::buildArguments(QJsonArray{clip}, 1920, 1080, 25, 1,
                                         "out.mp4", &args, &error));
    assert(error.contains("missing"));

    QJsonObject audio{{"id", 2}, {"path", "fixture.wav"}, {"track", 3},
        {"timelineStartMs", 0}, {"sourceInMs", 0}, {"durationMs", 1000},
        {"fadeInMs", 200}, {"fadeOutMs", 300}};
    QJsonObject video{{"id", 3}, {"path", "fixture.mp4"}, {"track", 0},
        {"timelineStartMs", 500}, {"sourceInMs", 100}, {"durationMs", 2000},
        {"playbackRate", 2}};

    // A directory can exist, but it is not valid source media for FFmpeg.
    QJsonObject directoryAsMedia = video;
    directoryAsMedia.insert("path", collisionDir.path());
    assert(!FfmpegExport::buildArguments(QJsonArray{directoryAsMedia},
        1280, 720, 25, 1, "directory-source.mp4", &args, &error));
    assert(error.contains("not a file"));
    // Use existing paths in the test working directory only when supplied by CI.
    // Path validation is exercised separately above; this test uses a local placeholder
    // file to verify deterministic argument construction.
    QFile fixture("ffmpeg-export-fixture.mp4");
    assert(fixture.open(QIODevice::WriteOnly));
    fixture.write("fixture");
    fixture.close();

    // A complete, valid queue snapshot must produce the same deterministic
    // FFmpeg profile arguments as a direct export, using its saved media path.
    QJsonObject validQueueSettings = queueSettings;
    QJsonArray validTimeline = validQueueSettings.value("timeline").toArray();
    QJsonObject queuedClip = validTimeline.first().toObject();
    queuedClip.insert("path", fixture.fileName());
    validTimeline.replace(0, queuedClip);
    validQueueSettings.insert("timeline", validTimeline);
    assert(FfmpegExport::buildArgumentsFromJob(
        validQueueSettings, "queued-output.mp4", &args, &validationError));
    assert(validationError.isEmpty());
    assert(args.contains("-crf"));
    assert(args.contains("23"));
    assert(args.contains("-preset"));
    assert(args.contains("medium"));
    assert(args.contains("-b:a"));
    assert(args.contains("192k"));
    assert(args.contains("-ar"));
    assert(args.contains("48000"));
    assert(args.last() == "queued-output.mp4");

    QJsonObject invalidQueueProfile = validQueueSettings;
    invalidQueueProfile.insert("qualityCrf", 99);
    assert(!FfmpegExport::buildArgumentsFromJob(
        invalidQueueProfile, "queued-output.mp4", &args, &validationError));
    assert(validationError.contains("quality"));

    video.insert("path", fixture.fileName());
    audio.insert("path", fixture.fileName());

    assert(FfmpegExport::buildArguments(QJsonArray{video, audio}, 1280, 720, 25, 1,
                                        "render.mp4", &args, &error));
    assert(args.contains("-filter_complex"));
    assert(args.join(" ").contains("setpts=(PTS-STARTPTS)/2"));
    assert(args.join(" ").contains("amix=inputs=1"));
    assert(args.join(" ").contains("alimiter=limit=0.95:level=disabled"));
    assert(args.join(" ").contains("afade=t=in:st=0:d=0.2"));
    assert(args.join(" ").contains("afade=t=out:st=0.7:d=0.3"));
    assert(args.last() == "render.mp4");
    QJsonObject animatedAudio = audio;
    animatedAudio.insert("audioVolumeKeyframes", QJsonArray{
        QJsonObject{{"timeMs", 0}, {"value", 20}},
        QJsonObject{{"timeMs", 1000}, {"value", 80}}
    });
    assert(FfmpegExport::buildArguments(QJsonArray{video, animatedAudio}, 1280, 720, 25, 1,
                                        "animated-audio.mp4", &args, &error));
    assert(args.join(" ").contains("volume='if(lt(t\\,0)\\,0.2"));
    assert(args.join(" ").contains("if(lt(t\\,1)"));
    assert(args.join(" ").contains(":eval=frame"));

    QJsonObject overlappingAudio = audio;
    overlappingAudio.insert("id", 4);
    overlappingAudio.insert("timelineStartMs", 500);
    overlappingAudio.insert("durationMs", 1000);
    assert(FfmpegExport::buildArguments(QJsonArray{video, audio, overlappingAudio},
        1280, 720, 25, 1, "audio-crossfade.mp4", &args, &error));
    const QString audioCrossfadeGraph = args.join(" ");
    assert(audioCrossfadeGraph.contains("afade=t=in:st=0:d=0.5:curve=qsin"));
    assert(audioCrossfadeGraph.contains("afade=t=out:st=0.5:d=0.5:curve=qsin"));
    // The incoming clip must retain its timeline offset, and the final mix
    // must not normalize away the equal-power crossfade.
    assert(audioCrossfadeGraph.contains("adelay=500|500[a1]"));
    assert(audioCrossfadeGraph.contains("amix=inputs=2:duration=longest:dropout_transition=0:normalize=0"));
    assert(audioCrossfadeGraph.contains("apad,atrim=duration="));

    assert(args.contains("[vout]"));
    assert(args.contains("[aout]"));
    assert(args.contains("-crf"));
    assert(args.contains("23"));
    assert(args.contains("-preset"));
    assert(args.contains("medium"));
    assert(args.contains("-b:a"));
    assert(args.contains("192k"));
    assert(args.contains("-ar"));
    assert(args.contains("48000"));

    QJsonObject animatedOpacity = video;
    animatedOpacity.insert("opacity", 80);
    animatedOpacity.insert("opacityKeyframes", QJsonArray{
        QJsonObject{{"timeMs", 0}, {"value", 20}},
        QJsonObject{{"timeMs", 1000}, {"value", 100}}
    });
    assert(FfmpegExport::buildArguments(QJsonArray{animatedOpacity}, 1280, 720, 25, 1,
                                        "animated-opacity.mp4", &args, &error));
    const QString animatedOpacityGraph = args.join(" ");
    assert(animatedOpacityGraph.contains("geq=r='r(X,Y)':g='g(X,Y)':b='b(X,Y)'"));
    assert(animatedOpacityGraph.contains("alpha(X,Y)*((if(lt(T\\,0.5)\\,0.2"));
    assert(animatedOpacityGraph.contains(")*(1))"));
    assert(animatedOpacityGraph.contains("T\\,1"));
    assert(animatedOpacityGraph.contains("0.2"));

    // Brightness, contrast, and transform keyframes are rendered, not rejected.
    QJsonObject animatedGrade = video;
    animatedGrade.insert("brightnessKeyframes", QJsonArray{
        QJsonObject{{"timeMs", 0}, {"value", -50}},
        QJsonObject{{"timeMs", 1000}, {"value", 50}}
    });
    animatedGrade.insert("contrastKeyframes", QJsonArray{
        QJsonObject{{"timeMs", 0}, {"value", -20}},
        QJsonObject{{"timeMs", 1000}, {"value", 40}}
    });
    animatedGrade.insert("transformKeyframes", QJsonArray{
        QJsonObject{{"timeMs", 0}, {"scale", 100}, {"x", 0}, {"y", 0}},
        QJsonObject{{"timeMs", 1000}, {"scale", 150}, {"x", 25}, {"y", -10}}
    });
    assert(FfmpegExport::buildArguments(QJsonArray{animatedGrade}, 1280, 720, 25, 1,
                                        "animated-grade.mp4", &args, &error));
    const QString animatedGradeGraph = args.join(" ");
    assert(animatedGradeGraph.contains("eq=brightness='if(lt(t\\,0.5)"));
    assert(animatedGradeGraph.contains("contrast='if(lt(t\\,0.5)"));
    assert(animatedGradeGraph.contains("scale=w=iw*'if(lt(t\\,0.5)"));
    assert(animatedGradeGraph.contains("overlay=x='(W-w)/2+W*(if(lt(t\\,0.5)"));
    assert(animatedGradeGraph.contains("eval=frame"));

    QJsonObject imageEffects = video;
    imageEffects.insert("blur", 25);
    imageEffects.insert("sharpen", 50);
    imageEffects.insert("vignette", 75);
    assert(FfmpegExport::buildArguments(QJsonArray{imageEffects}, 1280, 720, 25, 1,
                                        "image-effects.mp4", &args, &error));
    const QString imageEffectsGraph = args.join(" ");
    assert(imageEffectsGraph.contains("boxblur=luma_radius=5:luma_power=1"));
    assert(imageEffectsGraph.contains("unsharp=5:5:1"));
    assert(imageEffectsGraph.contains("vignette=angle=PI/4*0.75"));

    QJsonObject outgoing = video;
    outgoing.insert("timelineStartMs", 0);
    outgoing.insert("durationMs", 2000);
    outgoing.insert("track", 0);
    outgoing.insert("videoTransitionOutMs", 500);
    QJsonObject incoming = video;
    incoming.insert("timelineStartMs", 1500);
    incoming.insert("durationMs", 2000);
    incoming.insert("track", 1);
    incoming.insert("videoTransitionInMs", 500);
    assert(FfmpegExport::buildArguments(QJsonArray{incoming, outgoing}, 1280, 720, 25, 1,
                                        "cross-dissolve.mp4", &args, &error));
    const QString dissolveGraph = args.join(" ");
    // The Cross Dissolve is evaluated against sequence timestamps in a
    // single alpha expression, avoiding per-filter fade timestamp drift.
    assert(dissolveGraph.contains("alpha(X,Y)"));
    assert(dissolveGraph.contains("(T-1.5)/0.5"));
    // The incoming clip fades over the opaque outgoing layer; fading both
    // clips would expose the black background and darken the dissolve.
    assert(!dissolveGraph.contains("(2-T)/0.5"));
    assert(!dissolveGraph.contains("fade=t=in"));
    assert(!dissolveGraph.contains("fade=t=out"));
    assert(dissolveGraph.contains("format=rgba"));
    assert(dissolveGraph.contains(":eof_action=pass:shortest=0"));
    assert(dissolveGraph.contains("+1.5/TB"));
    assert(dissolveGraph.contains(":eof_action=pass:shortest=0"));
    assert(dissolveGraph.contains("enable='gte(t,0)'"));
    assert(dissolveGraph.contains("enable='gte(t,1.5)'"));
    assert(dissolveGraph.indexOf("[1:v:0]") < dissolveGraph.indexOf("[0:v:0]"));

    // Multiple independent dissolves can be rendered in one multi-layer sequence.
    QJsonObject middle = video;
    middle.insert("timelineStartMs", 1500);
    middle.insert("durationMs", 2000);
    middle.insert("track", 1);
    middle.insert("videoTransitionInMs", 500);
    middle.insert("videoTransitionOutMs", 500);
    QJsonObject first = outgoing;
    QJsonObject last = video;
    last.insert("timelineStartMs", 3000);
    last.insert("durationMs", 2000);
    last.insert("track", 2);
    last.insert("videoTransitionInMs", 500);
    assert(FfmpegExport::buildArguments(QJsonArray{last, middle, first}, 1280, 720, 25, 1,
                                        "multiple-dissolves.mp4", &args, &error));
    const QString multipleDissolveGraph = args.join(" ");
    assert(multipleDissolveGraph.count("alpha(X,Y)") == 2);
    assert(multipleDissolveGraph.count("(T-1.5)/0.5") == 1);
    assert(multipleDissolveGraph.count("(T-3)/0.5") == 1);
    assert(!multipleDissolveGraph.contains("(2-T)/0.5"));
    assert(!multipleDissolveGraph.contains("(3.5-T)/0.5"));
    assert(!multipleDissolveGraph.contains("fade=t=in"));
    assert(!multipleDissolveGraph.contains("fade=t=out"));
    assert(multipleDissolveGraph.count(":eof_action=pass:shortest=0") == 3);

    // An incoming transition that could match two outgoing clips is rejected.
    QJsonObject ambiguousOutgoing = first;
    ambiguousOutgoing.insert("id", 44);
    assert(!FfmpegExport::buildArguments(
        QJsonArray{first, ambiguousOutgoing, incoming}, 1280, 720, 25, 1,
        "ambiguous-dissolve.mp4", &args, &error));
    assert(error.contains("multiple outgoing clips"));

    // End-to-end render check: create real source media, render a Cross Dissolve,
    // then decode the resulting MP4 to catch filter-graph/runtime failures.
    const QString ffmpegPath = QStandardPaths::findExecutable("ffmpeg");
    if (!ffmpegPath.isEmpty()) {
        QTemporaryDir renderDir;
        assert(renderDir.isValid());
        const QString redSourcePath = renderDir.filePath("red-source.mp4");
        const QString blueSourcePath = renderDir.filePath("blue-source.mp4");
        const QString renderedPath = renderDir.filePath("cross-dissolve.mp4");
        auto createColorSource = [&](const QString &color, const QString &path) {
            QProcess generator;
            generator.start(ffmpegPath, {"-f", "lavfi", "-i",
                QString("color=c=%1:s=64x64:r=25:d=2").arg(color),
                "-an", "-pix_fmt", "yuv420p", "-y", path});
            assert(generator.waitForStarted(10000));
            assert(generator.waitForFinished(60000));
            if (generator.exitStatus() != QProcess::NormalExit || generator.exitCode() != 0)
                qCritical().noquote() << "Could not create test source:" << generator.readAllStandardError();
            assert(generator.exitStatus() == QProcess::NormalExit && generator.exitCode() == 0);
        };
        createColorSource("red", redSourcePath);
        createColorSource("blue", blueSourcePath);

        // End-to-end test all three compositing modes against known solid colors.
        // Multiply(red, blue) is black; Screen is magenta; Overlay preserves red.
        const QStringList expectedBlendPixels{"", "0,0,0", "255,0,255", "255,0,0"};
        for (int blendMode = 1; blendMode <= 3; ++blendMode) {
            const QString blendOutputPath = renderDir.filePath(
                QString("blend-mode-%1.mp4").arg(blendMode));
            QJsonObject lower = video;
            lower.insert("path", redSourcePath);
            lower.insert("track", 0);
            lower.insert("timelineStartMs", 0);
            lower.insert("sourceInMs", 0);
            lower.insert("durationMs", 1500);
            lower.insert("playbackRate", 1);
            QJsonObject upper = lower;
            upper.insert("path", blueSourcePath);
            upper.insert("track", 1);
            upper.insert("blendMode", blendMode);
            assert(FfmpegExport::buildArguments(QJsonArray{lower, upper},
                64, 64, 25, 1, blendOutputPath, &args, &error));
            QProcess blendRenderer;
            blendRenderer.start(ffmpegPath, args);
            assert(blendRenderer.waitForStarted(10000));
            assert(blendRenderer.waitForFinished(120000));
            if (blendRenderer.exitStatus() != QProcess::NormalExit
                || blendRenderer.exitCode() != 0)
                qCritical().noquote() << "Blend-mode render failed:"
                                      << blendRenderer.readAllStandardError();
            assert(blendRenderer.exitStatus() == QProcess::NormalExit
                   && blendRenderer.exitCode() == 0);
            QProcess pixelSampler;
            // Sample an even-sized crop from the frame center. The outermost
            // pixel can be affected by edge padding/chroma reconstruction;
            // a 2x2 crop avoids odd-sized scaler paths on Windows FFmpeg.
            pixelSampler.start(ffmpegPath, {"-v", "error", "-ss", "0.5",
                "-i", blendOutputPath, "-vf", "crop=2:2:32:32",
                "-frames:v", "1", "-f", "rawvideo", "-pix_fmt", "rgb24", "-"});
            assert(pixelSampler.waitForStarted(10000));
            assert(pixelSampler.waitForFinished(60000));
            assert(pixelSampler.exitStatus() == QProcess::NormalExit
                   && pixelSampler.exitCode() == 0);
            const QByteArray pixel = pixelSampler.readAllStandardOutput();
            assert(pixel.size() >= 3);
            const QString actualPixel = QString("%1,%2,%3")
                .arg(static_cast<unsigned char>(pixel[0]))
                .arg(static_cast<unsigned char>(pixel[1]))
                .arg(static_cast<unsigned char>(pixel[2]));
            const QString expectedPixel = expectedBlendPixels.at(blendMode);
            if (actualPixel != expectedPixel) {
                std::fprintf(stderr, "Blend mode %d decoded RGB pixel: %s; expected: %s\\n",
                             blendMode, qPrintable(actualPixel), qPrintable(expectedPixel));
                std::fflush(stderr);
            }
            const auto channels = expectedPixel.split(',');
            assert(qAbs(actualPixel.split(',').at(0).toInt() - channels.at(0).toInt()) < 20);
            assert(qAbs(actualPixel.split(',').at(1).toInt() - channels.at(1).toInt()) < 20);
            assert(qAbs(actualPixel.split(',').at(2).toInt() - channels.at(2).toInt()) < 20);
        }

        // Render all three per-clip image effects through real FFmpeg filters.
        const QString effectsSourcePath = renderDir.filePath("effects-source.mp4");
        const QString effectsOutputPath = renderDir.filePath("image-effects.mp4");
        QProcess effectsGenerator;
        effectsGenerator.start(ffmpegPath, {"-f", "lavfi", "-i",
            "testsrc2=size=128x96:rate=25:duration=1.5",
            "-an", "-pix_fmt", "yuv420p", "-y", effectsSourcePath});
        assert(effectsGenerator.waitForStarted(10000));
        assert(effectsGenerator.waitForFinished(60000));
        if (effectsGenerator.exitStatus() != QProcess::NormalExit || effectsGenerator.exitCode() != 0)
            qCritical().noquote() << "Could not create image-effects source:"
                                  << effectsGenerator.readAllStandardError();
        assert(effectsGenerator.exitStatus() == QProcess::NormalExit
               && effectsGenerator.exitCode() == 0);
        QJsonObject effectedClip = video;
        effectedClip.insert("path", effectsSourcePath);
        effectedClip.insert("timelineStartMs", 0);
        effectedClip.insert("sourceInMs", 0);
        effectedClip.insert("durationMs", 1200);
        effectedClip.insert("playbackRate", 1);
        effectedClip.insert("blur", 35);
        effectedClip.insert("sharpen", 45);
        effectedClip.insert("vignette", 70);
        assert(FfmpegExport::buildArguments(QJsonArray{effectedClip},
            128, 96, 25, 1, effectsOutputPath, &args, &error));
        const QString effectsGraph = args.join(" ");
        assert(effectsGraph.contains("boxblur=luma_radius=7:luma_power=1"));
        assert(effectsGraph.contains("unsharp=5:5:0.9:5:5:0"));
        assert(effectsGraph.contains("vignette=angle=PI/4*0.7"));
        QProcess effectsRenderer;
        effectsRenderer.start(ffmpegPath, args);
        assert(effectsRenderer.waitForStarted(10000));
        assert(effectsRenderer.waitForFinished(120000));
        if (effectsRenderer.exitStatus() != QProcess::NormalExit || effectsRenderer.exitCode() != 0)
            qCritical().noquote() << "Image-effects MP4 render failed:"
                                  << effectsRenderer.readAllStandardError();
        assert(effectsRenderer.exitStatus() == QProcess::NormalExit
               && effectsRenderer.exitCode() == 0);
        assert(QFileInfo::exists(effectsOutputPath)
               && QFileInfo(effectsOutputPath).size() > 0);
        QProcess effectsDecoder;
        effectsDecoder.start(ffmpegPath, {"-v", "error", "-i", effectsOutputPath,
            "-frames:v", "1", "-f", "null", "-"});
        assert(effectsDecoder.waitForStarted(10000));
        assert(effectsDecoder.waitForFinished(60000));
        if (effectsDecoder.exitStatus() != QProcess::NormalExit || effectsDecoder.exitCode() != 0)
            qCritical().noquote() << "Image-effects MP4 decode failed:"
                                  << effectsDecoder.readAllStandardError();
        assert(effectsDecoder.exitStatus() == QProcess::NormalExit
               && effectsDecoder.exitCode() == 0);

        QJsonObject realOutgoing = outgoing;
        realOutgoing.insert("path", redSourcePath);
        realOutgoing.insert("sourceInMs", 0);
        realOutgoing.insert("playbackRate", 1);
        QJsonObject realIncoming = incoming;
        realIncoming.insert("path", blueSourcePath);
        realIncoming.insert("sourceInMs", 0);
        realIncoming.insert("playbackRate", 1);
        assert(FfmpegExport::buildArguments(QJsonArray{realIncoming, realOutgoing},
            64, 64, 25, 1, renderedPath, &args, &error));
        QProcess renderer;
        renderer.start(ffmpegPath, args);
        assert(renderer.waitForStarted(10000));
        assert(renderer.waitForFinished(120000));
        if (renderer.exitStatus() != QProcess::NormalExit || renderer.exitCode() != 0)
            qCritical().noquote() << "FFmpeg render failed:" << renderer.readAllStandardError();
        assert(renderer.exitStatus() == QProcess::NormalExit && renderer.exitCode() == 0);
        assert(QFile::exists(renderedPath) && QFileInfo(renderedPath).size() > 0);

        QProcess decoder;
        decoder.start(ffmpegPath, {"-v", "error", "-i", renderedPath, "-f", "null", "-"});
        assert(decoder.waitForStarted(10000));
        assert(decoder.waitForFinished(60000));
        if (decoder.exitStatus() != QProcess::NormalExit || decoder.exitCode() != 0)
            qCritical().noquote() << "Rendered MP4 could not be decoded:" << decoder.readAllStandardError();
        assert(decoder.exitStatus() == QProcess::NormalExit && decoder.exitCode() == 0);

        // Inspect actual decoded pixels: red before the transition, a red/blue
        // blend halfway through, and blue after the incoming clip is fully visible.
        auto readPixelAt = [&](const QString &time) {
            QProcess sampler;
            // Sample the center of the image, not the top-left edge where
            // scaling/padding and chroma reconstruction can alter a boundary pixel.
            sampler.start(ffmpegPath, {"-v", "error", "-i", renderedPath, "-ss", time,
                "-vf", "crop=2:2:32:32", "-frames:v", "1",
                "-f", "rawvideo", "-pix_fmt", "rgb24", "-"});
            assert(sampler.waitForStarted(10000));
            assert(sampler.waitForFinished(60000));
            assert(sampler.exitStatus() == QProcess::NormalExit && sampler.exitCode() == 0);
            const QByteArray pixels = sampler.readAllStandardOutput();
            assert(pixels.size() >= 3);
            return pixels;
        };
        const QByteArray before = readPixelAt("1.25");
        const QByteArray midpoint = readPixelAt("1.75");
        const QByteArray after = readPixelAt("2.25");
        auto logRgb = [](const char *label, const QByteArray &pixel) {
            std::fprintf(stderr, "%s RGB: %u,%u,%u\\n", label,
                static_cast<unsigned>(static_cast<unsigned char>(pixel[0])),
                static_cast<unsigned>(static_cast<unsigned char>(pixel[1])),
                static_cast<unsigned>(static_cast<unsigned char>(pixel[2])));
            std::fflush(stderr);
        };
        logRgb("Cross Dissolve before", before);
        logRgb("Cross Dissolve midpoint", midpoint);
        logRgb("Cross Dissolve after", after);
        assert(static_cast<unsigned char>(before[0]) > 150
               && static_cast<unsigned char>(before[2]) < 100);
        assert(static_cast<unsigned char>(midpoint[0]) > 50
               && static_cast<unsigned char>(midpoint[2]) > 50);
        assert(static_cast<unsigned char>(after[2]) > 150
               && static_cast<unsigned char>(after[0]) < 100);

        // Verify basic color correction in an actual MP4 render, not only
        // that the expected FFmpeg filter text was generated.
        const QString graySourcePath = renderDir.filePath("gray-source.mp4");
        const QString gradedRenderPath = renderDir.filePath("graded-render.mp4");
        QProcess grayGenerator;
        grayGenerator.start(ffmpegPath, {"-f", "lavfi", "-i",
            "color=c=0x404040:s=64x64:r=25:d=1.2",
            "-pix_fmt", "yuv420p", "-y", graySourcePath});
        assert(grayGenerator.waitForStarted(10000));
        assert(grayGenerator.waitForFinished(60000));
        if (grayGenerator.exitStatus() != QProcess::NormalExit || grayGenerator.exitCode() != 0)
            qCritical().noquote() << "Could not create color-grade test source:" << grayGenerator.readAllStandardError();
        assert(grayGenerator.exitStatus() == QProcess::NormalExit && grayGenerator.exitCode() == 0);

        QJsonObject gradedRuntimeClip = video;
        gradedRuntimeClip.insert("path", graySourcePath);
        gradedRuntimeClip.insert("timelineStartMs", 0);
        gradedRuntimeClip.insert("sourceInMs", 0);
        gradedRuntimeClip.insert("durationMs", 1000);
        gradedRuntimeClip.insert("playbackRate", 1);
        gradedRuntimeClip.insert("color", QJsonObject{
            {"brightness", 30}, {"contrast", 0}, {"saturation", 100}});
        assert(FfmpegExport::buildArguments(QJsonArray{gradedRuntimeClip},
            64, 64, 25, 1, gradedRenderPath, &args, &error));
        QProcess gradeRenderer;
        gradeRenderer.start(ffmpegPath, args);
        assert(gradeRenderer.waitForStarted(10000));
        assert(gradeRenderer.waitForFinished(120000));
        if (gradeRenderer.exitStatus() != QProcess::NormalExit || gradeRenderer.exitCode() != 0)
            qCritical().noquote() << "Color-correction render failed:" << gradeRenderer.readAllStandardError();
        assert(gradeRenderer.exitStatus() == QProcess::NormalExit && gradeRenderer.exitCode() == 0);

        QProcess gradeSampler;
        gradeSampler.start(ffmpegPath, {"-v", "error", "-ss", "0.5", "-i",
            gradedRenderPath, "-frames:v", "1", "-f", "rawvideo", "-pix_fmt", "rgb24", "-"});
        assert(gradeSampler.waitForStarted(10000));
        assert(gradeSampler.waitForFinished(60000));
        assert(gradeSampler.exitStatus() == QProcess::NormalExit && gradeSampler.exitCode() == 0);
        const QByteArray gradedPixels = gradeSampler.readAllStandardOutput();
        assert(gradedPixels.size() >= 3);
        assert(static_cast<unsigned char>(gradedPixels[0]) > 80);
        assert(static_cast<unsigned char>(gradedPixels[1]) > 80);
        assert(static_cast<unsigned char>(gradedPixels[2]) > 80);

        // Render per-channel gamma through the same FFmpeg path used by exports.
        const QString gammaRenderPath = renderDir.filePath("rgb-gamma-render.mp4");
        QJsonObject gammaRuntimeClip = gradedRuntimeClip;
        gammaRuntimeClip.insert("color", QJsonObject{
            {"brightness", 0}, {"contrast", 0}, {"saturation", 100},
            {"redCurve", 50}, {"greenCurve", -50}, {"blueCurve", 25}});
        assert(FfmpegExport::buildArguments(QJsonArray{gammaRuntimeClip},
            64, 64, 25, 1, gammaRenderPath, &args, &error));
        QProcess gammaRenderer;
        gammaRenderer.start(ffmpegPath, args);
        assert(gammaRenderer.waitForStarted(10000));
        assert(gammaRenderer.waitForFinished(120000));
        if (gammaRenderer.exitStatus() != QProcess::NormalExit || gammaRenderer.exitCode() != 0)
            qCritical().noquote() << "RGB gamma render failed:" << gammaRenderer.readAllStandardError();
        assert(gammaRenderer.exitStatus() == QProcess::NormalExit && gammaRenderer.exitCode() == 0);
        QProcess gammaSampler;
        gammaSampler.start(ffmpegPath, {"-v", "error", "-ss", "0.5", "-i",
            gammaRenderPath, "-frames:v", "1", "-f", "rawvideo", "-pix_fmt", "rgb24", "-"});
        assert(gammaSampler.waitForStarted(10000));
        assert(gammaSampler.waitForFinished(60000));
        assert(gammaSampler.exitStatus() == QProcess::NormalExit && gammaSampler.exitCode() == 0);
        const QByteArray gammaPixels = gammaSampler.readAllStandardOutput();
        assert(gammaPixels.size() >= 3);
        assert(static_cast<unsigned char>(gammaPixels[0])
               > static_cast<unsigned char>(gammaPixels[1]) + 10);

        const QString audioSourcePath = renderDir.filePath("tone.wav");
        const QString animatedAudioPath = renderDir.filePath("animated-audio.mp4");
        QProcess audioGenerator;
        audioGenerator.start(ffmpegPath, {"-f", "lavfi", "-i",
            "sine=frequency=440:sample_rate=48000:duration=1.2",
            "-filter:a", "volume=0.5", "-y", audioSourcePath});
        assert(audioGenerator.waitForStarted(10000));
        assert(audioGenerator.waitForFinished(60000));
        if (audioGenerator.exitStatus() != QProcess::NormalExit || audioGenerator.exitCode() != 0)
            qCritical().noquote() << "Could not create audio test source:" << audioGenerator.readAllStandardError();
        assert(audioGenerator.exitStatus() == QProcess::NormalExit && audioGenerator.exitCode() == 0);

        QJsonObject realAnimatedAudio = audio;
        realAnimatedAudio.insert("path", audioSourcePath);
        realAnimatedAudio.insert("timelineStartMs", 0);
        realAnimatedAudio.insert("durationMs", 1000);
        realAnimatedAudio.insert("fadeInMs", 0);
        realAnimatedAudio.insert("fadeOutMs", 0);
        realAnimatedAudio.insert("audioVolume", 100);
        realAnimatedAudio.insert("audioVolumeKeyframes", QJsonArray{
            QJsonObject{{"timeMs", 0}, {"value", 20}},
            QJsonObject{{"timeMs", 1000}, {"value", 80}}
        });
        QJsonObject audioTestVideo = video;
        audioTestVideo.insert("path", redSourcePath);
        audioTestVideo.insert("timelineStartMs", 0);
        audioTestVideo.insert("durationMs", 1200);
        audioTestVideo.insert("sourceInMs", 0);
        audioTestVideo.insert("playbackRate", 1);
        assert(FfmpegExport::buildArguments(QJsonArray{audioTestVideo, realAnimatedAudio},
            64, 64, 25, 1, animatedAudioPath, &args, &error));
        QProcess audioRenderer;
        audioRenderer.start(ffmpegPath, args);
        assert(audioRenderer.waitForStarted(10000));
        assert(audioRenderer.waitForFinished(120000));
        if (audioRenderer.exitStatus() != QProcess::NormalExit || audioRenderer.exitCode() != 0)
            qCritical().noquote() << "Animated audio render failed:" << audioRenderer.readAllStandardError();
        assert(audioRenderer.exitStatus() == QProcess::NormalExit && audioRenderer.exitCode() == 0);

        auto readAudioRms = [&](const QString &time) {
            QProcess sampler;
            sampler.start(ffmpegPath, {"-v", "error", "-ss", time, "-t", "0.12",
                "-i", animatedAudioPath, "-vn", "-ac", "1", "-ar", "48000",
                "-f", "s16le", "-"});
            assert(sampler.waitForStarted(10000));
            assert(sampler.waitForFinished(60000));
            assert(sampler.exitStatus() == QProcess::NormalExit && sampler.exitCode() == 0);
            const QByteArray samples = sampler.readAllStandardOutput();
            assert(samples.size() >= 4);
            const int sampleCount = samples.size() / static_cast<int>(sizeof(qint16));
            long double sumSquares = 0;
            for (int i = 0; i < sampleCount; ++i) {
                qint16 pcmSample = 0;
                std::memcpy(&pcmSample, samples.constData() + i * static_cast<int>(sizeof(qint16)),
                            sizeof(pcmSample));
                const long double sample = pcmSample;
                sumSquares += sample * sample;
            }
            return std::sqrt(static_cast<double>(sumSquares / sampleCount));
        };
        const double earlyRms = readAudioRms("0.1");
        const double lateRms = readAudioRms("0.82");
        assert(earlyRms > 0);
        assert(lateRms > earlyRms * 2.2);

        // Verify a rendered same-track audio crossfade using two distinct tones.
        const QString lowTonePath = renderDir.filePath("low-tone.wav");
        const QString highTonePath = renderDir.filePath("high-tone.wav");
        const QString crossfadedAudioPath = renderDir.filePath("audio-crossfade.mp4");
        auto createTone = [&](int frequency, const QString &path) {
            QProcess generator;
            generator.start(ffmpegPath, {"-f", "lavfi", "-i",
                QString("sine=frequency=%1:sample_rate=48000:duration=2.2").arg(frequency),
                "-y", path});
            assert(generator.waitForStarted(10000));
            assert(generator.waitForFinished(60000));
            if (generator.exitStatus() != QProcess::NormalExit || generator.exitCode() != 0)
                qCritical().noquote() << "Could not create crossfade tone:" << generator.readAllStandardError();
            assert(generator.exitStatus() == QProcess::NormalExit && generator.exitCode() == 0);
        };
        createTone(440, lowTonePath);
        createTone(880, highTonePath);

        QJsonObject outgoingTone = audio;
        outgoingTone.insert("path", lowTonePath);
        outgoingTone.insert("timelineStartMs", 0);
        outgoingTone.insert("durationMs", 2000);
        outgoingTone.insert("fadeInMs", 0);
        outgoingTone.insert("fadeOutMs", 0);
        outgoingTone.insert("audioVolume", 100);
        outgoingTone.insert("audioMuted", false);
        QJsonObject incomingTone = outgoingTone;
        incomingTone.insert("id", 5);
        incomingTone.insert("path", highTonePath);
        incomingTone.insert("timelineStartMs", 1000);
        QJsonObject crossfadeVideo = video;
        crossfadeVideo.insert("path", redSourcePath);
        crossfadeVideo.insert("timelineStartMs", 0);
        crossfadeVideo.insert("durationMs", 3000);
        crossfadeVideo.insert("sourceInMs", 0);
        crossfadeVideo.insert("playbackRate", 1);
        assert(FfmpegExport::buildArguments(
            QJsonArray{crossfadeVideo, outgoingTone, incomingTone},
            64, 64, 25, 1, crossfadedAudioPath, &args, &error));
        QProcess crossfadeRenderer;
        crossfadeRenderer.start(ffmpegPath, args);
        assert(crossfadeRenderer.waitForStarted(10000));
        assert(crossfadeRenderer.waitForFinished(120000));
        if (crossfadeRenderer.exitStatus() != QProcess::NormalExit || crossfadeRenderer.exitCode() != 0)
            qCritical().noquote() << "Audio crossfade render failed:" << crossfadeRenderer.readAllStandardError();
        assert(crossfadeRenderer.exitStatus() == QProcess::NormalExit && crossfadeRenderer.exitCode() == 0);

        // Measure the actual 440 Hz and 880 Hz components with a
        // single-frequency DFT. Broad high/low-pass filters let substantial
        // energy from the other tone leak into each measurement.
        auto readToneRms = [&](const QString &time, int frequency) {
            QProcess sampler;
            sampler.start(ffmpegPath, {"-v", "error", "-ss", time, "-t", "0.15",
                "-i", crossfadedAudioPath, "-vn", "-ac", "1", "-ar", "48000",
                "-f", "s16le", "-"});
            assert(sampler.waitForStarted(10000));
            assert(sampler.waitForFinished(60000));
            assert(sampler.exitStatus() == QProcess::NormalExit && sampler.exitCode() == 0);
            const QByteArray samples = sampler.readAllStandardOutput();
            const int sampleCount = samples.size() / static_cast<int>(sizeof(qint16));
            assert(sampleCount >= 4);
            constexpr long double pi = 3.141592653589793238462643383279502884L;
            long double real = 0.0L;
            long double imag = 0.0L;
            for (int i = 0; i < sampleCount; ++i) {
                qint16 sample = 0;
                std::memcpy(&sample,
                            samples.constData() + i * static_cast<int>(sizeof(qint16)),
                            sizeof(sample));
                const long double phase = 2.0L * pi * frequency * i / 48000.0L;
                real += sample * std::cos(phase);
                imag += sample * std::sin(phase);
            }
            const long double scale = 2.0L / sampleCount;
            const long double peak = std::sqrt(
                (real * scale) * (real * scale) + (imag * scale) * (imag * scale));
            return static_cast<double>(peak / std::sqrt(2.0L));
        };
        const double outgoingBefore = readToneRms("0.45", 440);
        const double incomingBefore = readToneRms("0.45", 880);
        const double outgoingAfter = readToneRms("2.35", 440);
        const double incomingAfter = readToneRms("2.35", 880);
        const double outgoingMid = readToneRms("1.45", 440);
        const double incomingMid = readToneRms("1.45", 880);
        std::fprintf(stderr, "Audio crossfade tone RMS: outgoing before=%.2f after=%.2f mid=%.2f; incoming before=%.2f after=%.2f mid=%.2f\\n",
            outgoingBefore, outgoingAfter, outgoingMid, incomingBefore, incomingAfter, incomingMid);
        std::fflush(stderr);
        assert(outgoingBefore > outgoingAfter * 4);
        assert(incomingAfter > incomingBefore * 4);
        assert(outgoingMid > 100 && incomingMid > 100);
    } else {
        qInfo() << "Skipping FFmpeg runtime render check: ffmpeg executable not found.";
    }

    assert(FfmpegExport::buildArguments(QJsonArray{video}, 1280, 720, 25, 1,
                                        "render.mp4", &args, &error, 18, "slow"));
    assert(args.contains("18"));
    assert(args.contains("slow"));
    assert(FfmpegExport::buildArguments(QJsonArray{video, audio}, 1280, 720, 25, 1,
                                        "render.mp4", &args, &error, 23, "medium", 320, 44100));
    assert(args.contains("320k"));
    assert(args.contains("44100"));
    assert(!FfmpegExport::buildArguments(QJsonArray{video, audio}, 1280, 720, 25, 1,
                                         "render.mp4", &args, &error, 23, "medium", 500, 48000));
    assert(error.contains("audio"));
    assert(!FfmpegExport::buildArguments(QJsonArray{video}, 1280, 720, 25, 1,
                                         "render.mp4", &args, &error, 60, "slow"));
    assert(error.contains("quality"));

    QJsonObject transformed = video;
    transformed.insert("scale", 150);
    transformed.insert("positionX", 25);
    transformed.insert("positionY", -10);
    transformed.insert("opacity", 50);
    assert(FfmpegExport::buildArguments(QJsonArray{transformed}, 1280, 720, 25, 1,
                                        "transformed.mp4", &args, &error));
    const QString transformGraph = args.join(" ");
    assert(transformGraph.contains("scale=w=iw*'1.5':h=ih*'1.5':eval=frame"));
    assert(transformGraph.contains("geq=r='r(X,Y)':g='g(X,Y)':b='b(X,Y)':a='clip(alpha(X,Y)*((0.5)*(1)),0,255)'"));
    assert(transformGraph.contains("overlay=x='(W-w)/2+W*(0.25)':y='(H-h)/2+H*(-0.1)':eval=frame"));

    QJsonObject graded = video;
    graded.insert("color", QJsonObject{
        {"brightness", 10}, {"contrast", 0}, {"saturation", 150}});
    assert(FfmpegExport::buildArguments(QJsonArray{graded}, 1280, 720, 25, 1,
                                        "graded.mp4", &args, &error));
    const QString gradeGraph = args.join(" ");
    assert(gradeGraph.contains("eq=brightness='0.039216':contrast='1':saturation=1.5:eval=frame"));
    QJsonObject wheeled = video;
    wheeled.insert("color", QJsonObject{
        {"brightness", 0}, {"contrast", 0}, {"saturation", 100},
        {"shadows", 50}, {"midtones", -25}, {"highlights", 75}});
    assert(FfmpegExport::buildArguments(QJsonArray{wheeled}, 1280, 720, 25, 1,
                                        "wheeled.mp4", &args, &error));
    const QString wheelGraph = args.join(" ");
    assert(wheelGraph.contains("colorbalance=rs=0.082353:gs=0:bs=-0.082353"));
    assert(wheelGraph.contains("rm=-0.041176:gm=0:bm=0.041176"));
    assert(wheelGraph.contains("rh=0.123529:gh=0:bh=-0.123529"));
    QJsonObject rgbGamma = video;
    rgbGamma.insert("color", QJsonObject{
        {"brightness", 0}, {"contrast", 0}, {"saturation", 100},
        {"redCurve", 50}, {"greenCurve", -50}, {"blueCurve", 25}});
    assert(FfmpegExport::buildArguments(QJsonArray{rgbGamma}, 1280, 720, 25, 1,
                                        "rgb-gamma.mp4", &args, &error));
    const QString gammaGraph = args.join(" ");
    assert(gammaGraph.contains("lutrgb=r='pow(val/255,0.707107)*255':g='pow(val/255,1.414214)*255':b='pow(val/255,0.840896)*255'"));
    const QStringList blendModeNames{"", "multiply", "screen", "overlay"};
    for (int blendMode = 1; blendMode <= 3; ++blendMode) {
        QJsonObject blendedVideo = video;
        blendedVideo.insert("track", 1);
        blendedVideo.insert("blendMode", blendMode);
        assert(FfmpegExport::buildArguments(QJsonArray{video, blendedVideo},
                                            1280, 720, 25, 1,
                                            "blend-mode.mp4", &args, &error));
        const QString blendGraph = args.join(" ");
        const QString mode = blendModeNames.at(blendMode);
        assert(blendGraph.contains("color=black@0"));
        assert(blendGraph.contains("format=gbrp"));
        assert(blendGraph.contains("alphaextract"));
        assert(blendGraph.contains("alphamerge"));
        assert(blendGraph.contains("c0_mode=" + mode));
        assert(blendGraph.contains("c1_mode=" + mode));
        assert(blendGraph.contains("c2_mode=" + mode));
    }

    QJsonObject nestedVideo = video;
    nestedVideo.insert("timelineStartMs", 250);
    QJsonObject nestedAudio = audio;
    nestedAudio.insert("timelineStartMs", 500);
    QJsonObject nested{{"id", 10}, {"path", "nest://10"}, {"track", 0},
        {"timelineStartMs", 3000}, {"durationMs", 3000}, {"durationKnown", true},
        {"nestedSequence", true}, {"nestedName", "Intro"},
        {"nestedClips", QJsonArray{nestedVideo, nestedAudio}}};
    assert(FfmpegExport::buildArguments(QJsonArray{nested}, 1920, 1080, 25, 1,
                                        "nested-render.mp4", &args, &error));
    const QString nestedGraph = args.join(" ");
    assert(!nestedGraph.contains("nest://"));
    assert(nestedGraph.contains("+3.25/TB"));
    assert(nestedGraph.contains("adelay=3500|3500[a0]"));
    assert(nestedGraph.contains("amix=inputs=1"));

    QJsonObject unsupportedNested = nested;
    unsupportedNested.insert("playbackRate", 2);
    assert(!FfmpegExport::buildArguments(QJsonArray{unsupportedNested}, 1920, 1080, 25, 1,
                                         "nested-render.mp4", &args, &error));
    assert(error.contains("Nested sequence"));

    // Extreme timeline values must not overflow the microsecond progress clock.
    QJsonObject oversizedClip = queueSettings.value("timeline").toArray().first().toObject();
    oversizedClip.insert("timelineStartMs", 1.0e20);
    QJsonObject oversizedSettings = queueSettings;
    oversizedSettings.insert("timeline", QJsonArray{oversizedClip});
    assert(FfmpegExport::durationMsFromJob(oversizedSettings) == 0);

    QJsonObject overflowingClip = queueSettings.value("timeline").toArray().first().toObject();
    overflowingClip.insert("timelineStartMs", 1.0e308);
    overflowingClip.insert("durationMs", 1.0e308);
    QJsonObject overflowingSettings = queueSettings;
    overflowingSettings.insert("timeline", QJsonArray{overflowingClip});
    assert(FfmpegExport::durationMsFromJob(overflowingSettings) == 0);
    // The argument builder must reject the same overflow directly instead of
    // passing an infinite timeline timestamp to FFmpeg.
    assert(!FfmpegExport::buildArgumentsFromJob(
        overflowingSettings, "overflowing-output.mp4", &args, &validationError));
    assert(validationError.contains("timing"));

    QJsonObject nestedOverflow = queueSettings.value("timeline").toArray().first().toObject();
    nestedOverflow.insert("timelineStartMs", 1.0e308);
    nestedOverflow.insert("nestedSequence", true);
    nestedOverflow.insert("durationMs", 1.0e308);
    nestedOverflow.insert("nestedClips", QJsonArray{
        QJsonObject{{"id", 99}, {"path", fixture.fileName()}, {"track", 0},
            {"timelineStartMs", 1.0e308}, {"durationMs", 1000}}
    });
    QJsonObject nestedOverflowSettings = queueSettings;
    nestedOverflowSettings.insert("timeline", QJsonArray{nestedOverflow});
    assert(!FfmpegExport::buildArgumentsFromJob(
        nestedOverflowSettings, "nested-overflow.mp4", &args, &validationError));
    assert(validationError.contains("timing"));

    // Reject overflow while accumulating nested offsets, before flattening.
    QJsonObject overflowingNestedOffset = nested;
    overflowingNestedOffset.insert("timelineStartMs", 1.0e308);
    QJsonArray offsetChildren = overflowingNestedOffset.value("nestedClips").toArray();
    QJsonObject offsetChild = offsetChildren.first().toObject();
    offsetChild.insert("timelineStartMs", 1.0e308);
    offsetChildren[0] = offsetChild;
    overflowingNestedOffset.insert("nestedClips", offsetChildren);
    assert(!FfmpegExport::buildArguments(
        QJsonArray{overflowingNestedOffset}, 1920, 1080, 25, 1,
        "nested-offset-overflow.mp4", &args, &error));
    assert(error.contains("timing"));

    // Reject a leaf clip whose end timestamp overflows during expansion.
    QJsonObject overflowingLeaf = video;
    overflowingLeaf.insert("timelineStartMs", 1.0e308);
    overflowingLeaf.insert("durationMs", 1.0e308);
    assert(!FfmpegExport::buildArguments(
        QJsonArray{overflowingLeaf}, 1920, 1080, 25, 1,
        "leaf-end-overflow.mp4", &args, &error));
    assert(error.contains("timing"));

    fixture.remove();
    return 0;
}
