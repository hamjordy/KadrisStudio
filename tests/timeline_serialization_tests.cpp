#include "timelinewidget.h"
#include "audio_crossfade.h"
#include "source_range.h"
#include "thumbnail_cache.h"

#include <QApplication>
#include <QMouseEvent>
#include <QJsonArray>
#include <QJsonObject>
#include <QFile>
#include <QDir>
#include <QTemporaryDir>
#include <limits>

#include <cassert>

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    assert(TimelineWidget::saturatingAdd(10, 20) == 30);
    assert(TimelineWidget::saturatingAdd(
        std::numeric_limits<qint64>::max() - 5, 10)
        == std::numeric_limits<qint64>::max());
    assert(TimelineWidget::saturatingAdd(
        std::numeric_limits<qint64>::min() + 5, -10)
        == std::numeric_limits<qint64>::min());
    assert(TimelineWidget::absoluteTimeDifference(10, 3) == 7);
    assert(TimelineWidget::absoluteTimeDifference(3, 10) == 7);
    assert(TimelineWidget::absoluteTimeDifference(5, 5) == 0);
    assert(TimelineWidget::absoluteTimeDifference(
        std::numeric_limits<qint64>::min(), 0)
        == std::numeric_limits<qint64>::max());
    assert(TimelineWidget::absoluteTimeDifference(
        0, std::numeric_limits<qint64>::max())
        == std::numeric_limits<qint64>::max());
    assert(TimelineWidget::absoluteTimeDifference(
        std::numeric_limits<qint64>::max(),
        std::numeric_limits<qint64>::min())
        == std::numeric_limits<qint64>::max());
    // Multicam synchronization must not overflow when camera starts are far apart.
    const QJsonArray multicamOffsets{
        QJsonObject{{"track", 0}, {"timelineStartMs", 1000}},
        QJsonObject{{"track", 1}, {"timelineStartMs", 3500}}
    };
    const auto multicamAnalysis =
        TimelineWidget::analyzeMulticamSynchronization(multicamOffsets);
    assert(multicamAnalysis.at(0).offsetMs == 0);
    assert(multicamAnalysis.at(1).offsetMs == 2500);
    const QJsonArray extremeAlignedMulticam =
        TimelineWidget::alignMulticamClipsByFirstStart(multicamOffsets);
    assert(qRound64(extremeAlignedMulticam.at(1).toObject()
        .value("timelineStartMs").toDouble()) == 1000);

    // Audio alignment clamps negative starts and safely applies large offsets.
    const QJsonArray extremeAudioAligned =
        TimelineWidget::alignMulticamClipsByAudioOffsets(
            QJsonArray{
                QJsonObject{{"track", 0}, {"timelineStartMs", 1000}},
                QJsonObject{{"track", 1}, {"timelineStartMs", 2000}}
            }, QVector<qint64>{0, -5000, 0});
    assert(qRound64(extremeAudioAligned.at(1).toObject()
        .value("timelineStartMs").toDouble()) == 0);
    assert(!TimelineWidget::hasMultipleVideoAngles({0}));
    assert(!TimelineWidget::hasMultipleVideoAngles({3, 4}));
    assert(!TimelineWidget::hasMultipleVideoAngles({0, 3}));
    assert(TimelineWidget::hasMultipleVideoAngles({0, 1}));
    assert(TimelineWidget::hasMultipleVideoAngles({0, 2, 3}));
    assert(TimelineWidget::isMulticamAngleVisible(false, 0, 2));
    assert(TimelineWidget::isMulticamAngleVisible(true, 1, 1));
    assert(!TimelineWidget::isMulticamAngleVisible(true, 0, 1));
    assert(TimelineWidget::isMulticamAngleVisible(true, 2, 99));
    // Equal-power crossfade starts/ends cleanly and preserves combined power.
    constexpr qint64 overlapStart = 1000;
    constexpr qint64 overlapEnd = 3000;
    assert(qAbs(KadrisAudio::equalPowerCrossfadeGain(
        overlapStart, overlapStart, overlapEnd, false) - 1.0) < 0.000001);
    assert(qAbs(KadrisAudio::equalPowerCrossfadeGain(
        overlapStart, overlapStart, overlapEnd, true)) < 0.000001);
    for (qint64 position : {1500, 2000, 2500}) {
        const double outgoing = KadrisAudio::equalPowerCrossfadeGain(
            position, overlapStart, overlapEnd, false);
        const double incoming = KadrisAudio::equalPowerCrossfadeGain(
            position, overlapStart, overlapEnd, true);
        assert(qAbs(outgoing * outgoing + incoming * incoming - 1.0) < 0.000001);
    }
    assert(qAbs(KadrisAudio::equalPowerCrossfadeGain(
        overlapEnd, overlapStart, overlapEnd, false)) < 0.000001);
    assert(qAbs(KadrisAudio::equalPowerCrossfadeGain(
        overlapEnd, overlapStart, overlapEnd, true) - 1.0) < 0.000001);
    assert(KadrisAudio::equalPowerCrossfadeGain(
        1500, 2000, 1000, false) == 1.0);

    // Crossfade envelopes must remain finite and correctly clamped even when
    // the interval spans almost the entire signed timestamp range.
    const qint64 minTimestamp = std::numeric_limits<qint64>::min();
    const qint64 maxTimestamp = std::numeric_limits<qint64>::max();
    const double extremeAudioMidpoint = KadrisAudio::equalPowerCrossfadeGain(
        0, minTimestamp, maxTimestamp, true);
    assert(std::isfinite(extremeAudioMidpoint));
    assert(qAbs(extremeAudioMidpoint - std::sqrt(0.5)) < 0.000001);
    assert(KadrisAudio::equalPowerCrossfadeGain(
        minTimestamp, minTimestamp, maxTimestamp, false) == 1.0);
    assert(KadrisAudio::equalPowerCrossfadeGain(
        maxTimestamp, minTimestamp, maxTimestamp, true) == 1.0);
    const double extremeVideoMidpoint = KadrisAudio::videoCrossDissolveOpacity(
        0, minTimestamp, maxTimestamp, true);
    assert(std::isfinite(extremeVideoMidpoint));
    assert(qAbs(extremeVideoMidpoint - 0.5) < 0.000001);
    assert(KadrisAudio::videoCrossDissolveOpacity(
        minTimestamp, minTimestamp, maxTimestamp, false) == 1.0);
    assert(KadrisAudio::videoCrossDissolveOpacity(
        maxTimestamp, minTimestamp, maxTimestamp, true) == 1.0);

    // Export only accepts matching Cross Dissolve metadata on adjacent
    // overlapping clips, with the incoming image on the higher layer.
    assert(KadrisAudio::validVideoCrossDissolve(
        0, 4000, 0, 2000, 2000, 3000, 1, 2000));
    assert(!KadrisAudio::validVideoCrossDissolve(
        0, 4000, 1, 2000, 2000, 3000, 0, 2000));
    assert(!KadrisAudio::validVideoCrossDissolve(
        0, 4000, 0, 1500, 2000, 3000, 1, 2000));
    assert(!KadrisAudio::validVideoCrossDissolve(
        0, 1000, 0, 500, 2000, 1000, 1, 500));
    // Valid overlap remains detectable when clip end timestamps would
    // overflow qint64 if calculated by direct addition.
    assert(KadrisAudio::validVideoCrossDissolve(
        maxTimestamp - 100, 1000, 0, 50,
        maxTimestamp - 50, 50, 1, 50));
    assert(!KadrisAudio::validVideoCrossDissolve(
        maxTimestamp - 100, 1000, 0, 51,
        maxTimestamp - 50, 50, 1, 51));
    assert(!KadrisAudio::validVideoCrossDissolve(
        minTimestamp, 100, 0, 50,
        maxTimestamp - 50, 100, 1, 50));

    // Peak hold decays normally, but clipping remains latched until reset.
    float heldPeak = 0.0f;
    bool clipLatched = false;
    assert(qAbs(KadrisAudio::updatePeakHold(0.8f, heldPeak, clipLatched) - 0.8f) < 0.0001f);
    assert(!clipLatched);
    const float decayedPeak = KadrisAudio::updatePeakHold(0.2f, heldPeak, clipLatched);
    assert(decayedPeak < 0.8f && decayedPeak > 0.2f);
    assert(KadrisAudio::updatePeakHold(1.0f, heldPeak, clipLatched) == 1.0f);
    assert(clipLatched && heldPeak == 1.0f);
    KadrisAudio::updatePeakHold(0.1f, heldPeak, clipLatched);
    assert(clipLatched && heldPeak == 1.0f);
    KadrisAudio::resetPeakHold(heldPeak, clipLatched);
    assert(heldPeak == 0.0f && !clipLatched);
    assert(KadrisAudio::updatePeakHold(0.0f, heldPeak, clipLatched) == 0.0f);

    // Cross Dissolve is only applied to two selected, overlapping video clips
    // on separate layers, and its duration follows the actual overlap.
    TimelineWidget dissolveTimeline;
    dissolveTimeline.resize(1600, 300);
    dissolveTimeline.fromJson(QJsonArray{
        QJsonObject{{"id", 501}, {"path", "outgoing.mp4"}, {"track", 0},
            {"timelineStartMs", 0}, {"durationMs", 4000}},
        QJsonObject{{"id", 502}, {"path", "incoming.mp4"}, {"track", 1},
            {"timelineStartMs", 2000}, {"durationMs", 3000}}
    });
    QMouseEvent selectOutgoing(QEvent::MouseButtonPress, QPointF(230, 55),
        Qt::LeftButton, Qt::LeftButton, Qt::ControlModifier);
    QApplication::sendEvent(&dissolveTimeline, &selectOutgoing);
    QMouseEvent selectIncoming(QEvent::MouseButtonPress, QPointF(390, 96),
        Qt::LeftButton, Qt::LeftButton, Qt::ControlModifier);
    QApplication::sendEvent(&dissolveTimeline, &selectIncoming);
    assert(dissolveTimeline.applyCrossDissolveToSelectedClips());
    const QJsonArray dissolvedClips = dissolveTimeline.toJson();
    assert(dissolvedClips.size() == 2);
    assert(dissolvedClips.at(0).toObject().value("videoTransitionOutMs").toInt() == 2000);
    assert(dissolvedClips.at(1).toObject().value("videoTransitionInMs").toInt() == 2000);

    TimelineWidget nonOverlappingDissolve;
    nonOverlappingDissolve.resize(1600, 300);
    nonOverlappingDissolve.fromJson(QJsonArray{
        QJsonObject{{"id", 511}, {"path", "first.mp4"}, {"track", 0},
            {"timelineStartMs", 0}, {"durationMs", 1000}},
        QJsonObject{{"id", 512}, {"path", "second.mp4"}, {"track", 1},
            {"timelineStartMs", 2000}, {"durationMs", 1000}}
    });
    QMouseEvent selectFirstDissolve(QEvent::MouseButtonPress, QPointF(230, 55),
        Qt::LeftButton, Qt::LeftButton, Qt::ControlModifier);
    QApplication::sendEvent(&nonOverlappingDissolve, &selectFirstDissolve);
    QMouseEvent selectSecondDissolve(QEvent::MouseButtonPress, QPointF(310, 96),
        Qt::LeftButton, Qt::LeftButton, Qt::ControlModifier);
    QApplication::sendEvent(&nonOverlappingDissolve, &selectSecondDissolve);
    assert(!nonOverlappingDissolve.applyCrossDissolveToSelectedClips());

    // Project loading must discard clip times outside qint64 rather than
    // converting huge JSON doubles into invalid timeline positions.
    TimelineWidget invalidProjectTimes;
    invalidProjectTimes.fromJson(QJsonArray{
        QJsonObject{{"id", 490}, {"path", "overflow-start.mp4"}, {"track", 0},
            {"timelineStartMs", 1.0e300}, {"durationMs", 1000}},
        QJsonObject{{"id", 491}, {"path", "overflow-duration.mp4"}, {"track", 0},
            {"timelineStartMs", 0}, {"durationMs", 1.0e300}},
        QJsonObject{{"id", 492}, {"path", "valid-time.mp4"}, {"track", 0},
            {"timelineStartMs", 250}, {"sourceInMs", 9000}, {"durationMs", 1000}}
    });
    const QJsonArray validatedProjectTimes = invalidProjectTimes.toJson();
    assert(validatedProjectTimes.size() == 1);
    assert(validatedProjectTimes.first().toObject()
        .value("timelineStartMs").toDouble() == 250);
    assert(validatedProjectTimes.first().toObject()
        .value("sourceInMs").toDouble() == 9000);

    TimelineWidget timeline;

    timeline.addClip("missing-media.mp4");
    TimelineWidget::ClipInfo clip;
    assert(timeline.selectedClipInfo(&clip));
    const int clipId = clip.id;

    assert(timeline.setClipColorSettings(clipId, 12, -8, 115, 4, -5, 6, 7, -9, 10));
    assert(timeline.setClipTransformSettings(clipId, 125, 18, -22));
    assert(timeline.setClipOpacity(clipId, 73));
    assert(timeline.setClipImageEffects(clipId, 24, 38, 52));
    assert(timeline.setClipBlendMode(clipId, 2));
    assert(timeline.setClipAudioSettings(clipId, 82, 450, 700));
    assert(timeline.setClipAudioMuted(clipId, true));

    assert(timeline.addBrightnessKeyframe(clipId, 800, 35));
    assert(timeline.addContrastKeyframe(clipId, 1200, -25));
    assert(timeline.addContrastKeyframe(clipId, 2200, 75));
    assert(timeline.addTransformKeyframe(clipId, 1600, 140, 25, -15));
    assert(timeline.addTransformKeyframe(clipId, 3600, 200, 45, 25));
    assert(timeline.addOpacityKeyframe(clipId, 2000, 60));
    assert(timeline.addOpacityKeyframe(clipId, 4000, 100));
    assert(timeline.addAudioVolumeKeyframe(clipId, 2400, 55));
    assert(timeline.transformKeyframeCount(clipId) == 2);
    assert(timeline.opacityKeyframeCount(clipId) == 2);
    assert(timeline.evaluatedOpacity(clipId, 2000) == 60);
    assert(timeline.setClipKeyframeInterpolation(
        clipId, TimelineWidget::KeyframeInterpolation::EaseIn));
    // Ease In at the midpoint uses t^2 (0.25), not linear interpolation (0.5).
    assert(timeline.evaluatedOpacity(clipId, 3000) == 70);
    assert(timeline.evaluatedContrast(clipId, 1700) == 0);
    assert(timeline.setClipKeyframeInterpolation(
        clipId, TimelineWidget::KeyframeInterpolation::Bezier));
    assert(timeline.setClipBezierControlPoints(clipId, 0.0, 0.0, 1.0, 0.0));
    // The Bezier curve's midpoint is deliberately below the linear midpoint.
    assert(timeline.evaluatedOpacity(clipId, 3000) == 65);
    assert(timeline.setClipBezierControlPoints(clipId, -1.0, 3.0, 2.0, -3.0));
    TimelineWidget::ClipInfo bezierInfo;
    assert(timeline.selectedClipInfo(&bezierInfo));
    assert(bezierInfo.bezierX1 == 0.0 && bezierInfo.bezierY1 == 2.0);
    assert(bezierInfo.bezierX2 == 1.0 && bezierInfo.bezierY2 == -2.0);
    assert(timeline.setClipBezierControlPoints(clipId, 0.0, 0.0, 1.0, 0.0));
    const double invalidBezierValue = std::numeric_limits<double>::quiet_NaN();
    assert(!timeline.setClipBezierControlPoints(
        clipId, invalidBezierValue, 0.0, 1.0, 0.0));
    assert(timeline.selectedClipInfo(&bezierInfo));
    assert(bezierInfo.bezierX1 == 0.0 && bezierInfo.bezierY1 == 0.0
        && bezierInfo.bezierX2 == 1.0 && bezierInfo.bezierY2 == 0.0);
    int animatedScale = 0, animatedX = 0, animatedY = 0;
    timeline.evaluatedTransform(clipId, 1600, &animatedScale, &animatedX, &animatedY);
    assert(animatedScale == 140 && animatedX == 25 && animatedY == -15);
    assert(timeline.setTransformKeyframeInterpolation(
        clipId, 1600, TimelineWidget::KeyframeInterpolation::EaseIn));
    timeline.evaluatedTransform(clipId, 2600, &animatedScale, &animatedX, &animatedY);
    assert(animatedScale == 155 && animatedX == 30 && animatedY == -5);
    assert(timeline.setTransformKeyframeInterpolation(
        clipId, 1600, TimelineWidget::KeyframeInterpolation::Bezier, 0.0, 0.0, 1.0, 0.0));
    assert(!timeline.setTransformKeyframeInterpolation(
        clipId, 1600, TimelineWidget::KeyframeInterpolation::Bezier,
        0.0, invalidBezierValue, 1.0, 0.0));
    timeline.evaluatedTransform(clipId, 2600, &animatedScale, &animatedX, &animatedY);
    // Check that Bezier easing remains within the segment and differs from linear.
    assert(animatedScale > 140 && animatedScale < 155);
    assert(animatedX > 25 && animatedX < 45);
    assert(animatedY > -15 && animatedY < 25);

    timeline.setPlayheadMs(3200);
    timeline.addMarker();
    QJsonArray trackStates;
    trackStates.append(QJsonObject{{"locked", true}, {"muted", false}});
    trackStates.append(QJsonObject{{"locked", false}, {"muted", true}});
    timeline.trackStatesFromJson(trackStates);
    QJsonArray advancedTrackStates = timeline.trackStatesToJson();
    QJsonObject videoOne = advancedTrackStates.at(0).toObject();
    videoOne.insert("targeted", false);
    videoOne.insert("syncLocked", true);
    videoOne.insert("group", "Dialogue");
    advancedTrackStates[0] = videoOne;
    timeline.trackStatesFromJson(advancedTrackStates);
    assert(!timeline.isTrackTargeted(0));
    assert(timeline.isTrackSyncLocked(0));
    assert(timeline.trackGroup(0) == "Dialogue");

    // Loading project files must apply the same track-group limits as editing
    // them in the UI, including trimming whitespace and rejecting non-strings.
    TimelineWidget sanitizedTrackGroups;
    sanitizedTrackGroups.trackStatesFromJson(QJsonArray{
        QJsonObject{{"group", QString(48, QLatin1Char('A'))}},
        QJsonObject{{"group", "   "}},
        QJsonObject{{"group", 123}}
    });
    assert(sanitizedTrackGroups.trackGroup(0) == QString(32, QLatin1Char('A')));
    assert(sanitizedTrackGroups.trackGroup(1).isEmpty());
    assert(sanitizedTrackGroups.trackGroup(2).isEmpty());

    QTemporaryDir temporaryDirectory;
    assert(temporaryDirectory.isValid());
    const QString replacementPath = temporaryDirectory.filePath("replacement.mp4");
    QFile replacementFile(replacementPath);
    const bool replacementOpened = replacementFile.open(QIODevice::WriteOnly);
    assert(replacementOpened);
    if (!replacementOpened) return 1;
    replacementFile.write("test");
    replacementFile.close();

    // Copy/paste attributes changes the creative settings while preserving
    // each destination clip's media identity, source range, and timeline edit.
    const QJsonObject attributeSource{
        {"id", 710}, {"path", replacementPath}, {"track", 0},
        {"timelineStartMs", 0}, {"sourceInMs", 100}, {"durationMs", 5000},
        {"durationKnown", true}, {"sourceDurationMs", 9000}, {"playbackRate", 1.25},
        {"color", QJsonObject{{"brightness", 24}, {"contrast", -12}, {"saturation", 135},
            {"shadows", 10}, {"midtones", -5}, {"highlights", 18},
            {"redCurve", 7}, {"greenCurve", -8}, {"blueCurve", 11}}},
        {"keyframeInterpolation", 4}, {"bezierX1", 0.3}, {"bezierY1", 0.0},
        {"bezierX2", 0.7}, {"bezierY2", 1.0},
        {"brightnessKeyframes", QJsonArray{
            QJsonObject{{"timeMs", 500}, {"value", 15}},
            QJsonObject{{"timeMs", 3500}, {"value", 40}}}},
        {"contrastKeyframes", QJsonArray{
            QJsonObject{{"timeMs", 700}, {"value", -10}}}},
        {"saturationKeyframes", QJsonArray{
            QJsonObject{{"timeMs", 900}, {"value", 125}}}},
        {"scale", 145}, {"positionX", 18}, {"positionY", -22}, {"opacity", 68},
        {"blur", 12}, {"sharpen", 24}, {"vignette", 31}, {"blendMode", 2},
        {"transformKeyframes", QJsonArray{
            QJsonObject{{"timeMs", 600}, {"scale", 150}, {"x", 20}, {"y", -10},
                {"interpolation", 4}, {"bezierX1", 0.3}, {"bezierY1", 0.0},
                {"bezierX2", 0.7}, {"bezierY2", 1.0}}}},
        {"opacityKeyframes", QJsonArray{
            QJsonObject{{"timeMs", 800}, {"value", 60}, {"interpolation", 3}}}},
        {"audioVolume", 63}, {"audioMuted", true}, {"fadeInMs", 300},
        {"fadeOutMs", 450}, {"videoTransitionInMs", 250}, {"videoTransitionOutMs", 400},
        {"audioVolumeKeyframes", QJsonArray{
            QJsonObject{{"timeMs", 650}, {"value", 35}, {"interpolation", 4},
                {"bezierX1", 0.25}, {"bezierY1", 0.0},
                {"bezierX2", 0.75}, {"bezierY2", 1.0}},
            QJsonObject{{"timeMs", 3500}, {"value", 85}}}}
    };
    const QJsonObject attributeTargetA{
        {"id", 711}, {"path", "target-a.mp4"}, {"track", 1},
        {"timelineStartMs", 1000}, {"sourceInMs", 250}, {"durationMs", 2000},
        {"durationKnown", true}, {"sourceDurationMs", 7000}, {"playbackRate", 1.5},
        {"brightness", 0}, {"audioVolume", 100}};
    const QJsonObject attributeTargetB{
        {"id", 712}, {"path", "target-b.mp4"}, {"track", 2},
        {"timelineStartMs", 1000}, {"sourceInMs", 500}, {"durationMs", 3000},
        {"durationKnown", true}, {"sourceDurationMs", 8000}, {"playbackRate", 0.8},
        {"brightness", -5}, {"audioVolume", 90}};

    TimelineWidget attributePasteTimeline;
    attributePasteTimeline.resize(1600, 300);
    attributePasteTimeline.fromJson(QJsonArray{
        attributeSource, attributeTargetA, attributeTargetB});
    assert(attributePasteTimeline.selectClipById(710));
    assert(attributePasteTimeline.copySelectedClipAttributes());
    assert(attributePasteTimeline.hasCopiedClipAttributes());
    assert(attributePasteTimeline.selectClipById(711));
    QMouseEvent selectSecondPasteTarget(QEvent::MouseButtonPress,
        QPointF(230, 143), Qt::LeftButton, Qt::LeftButton, Qt::ControlModifier);
    QApplication::sendEvent(&attributePasteTimeline, &selectSecondPasteTarget);
    QMouseEvent releaseSecondPasteTarget(QEvent::MouseButtonRelease,
        QPointF(230, 143), Qt::LeftButton, Qt::NoButton, Qt::ControlModifier);
    QApplication::sendEvent(&attributePasteTimeline, &releaseSecondPasteTarget);
    assert(attributePasteTimeline.pasteClipAttributesToSelectedClips());

    QJsonObject pastedTargetA;
    QJsonObject pastedTargetB;
    for (const QJsonValue &value : attributePasteTimeline.toJson()) {
        const QJsonObject clip = value.toObject();
        if (clip.value("id").toInt() == 711) pastedTargetA = clip;
        if (clip.value("id").toInt() == 712) pastedTargetB = clip;
    }
    assert(!pastedTargetA.isEmpty() && !pastedTargetB.isEmpty());
    assert(pastedTargetA.value("path").toString() == "target-a.mp4");
    assert(pastedTargetA.value("timelineStartMs").toInt() == 1000);
    assert(pastedTargetA.value("sourceInMs").toInt() == 250);
    assert(pastedTargetA.value("durationMs").toInt() == 2000);
    assert(pastedTargetA.value("playbackRate").toDouble() == 1.5);
    assert(pastedTargetA.value("color").toObject().value("brightness").toInt() == 24);
    assert(pastedTargetA.value("scale").toInt() == 145);
    assert(pastedTargetA.value("opacity").toInt() == 68);
    assert(pastedTargetA.value("audioVolume").toInt() == 63);
    assert(pastedTargetA.value("audioMuted").toBool());
    assert(pastedTargetA.value("fadeInMs").toInt() == 300);
    assert(pastedTargetA.value("fadeOutMs").toInt() == 450);
    assert(pastedTargetA.value("brightnessKeyframes").toArray().size() == 2);
    assert(pastedTargetA.value("brightnessKeyframes").toArray().last()
        .toObject().value("timeMs").toInt() == 2000);
    assert(pastedTargetA.value("transformKeyframes").toArray().size() == 1);
    assert(pastedTargetA.value("opacityKeyframes").toArray().size() == 1);
    assert(pastedTargetA.value("audioVolumeKeyframes").toArray().size() == 2);
    assert(pastedTargetA.value("audioVolumeKeyframes").toArray().last()
        .toObject().value("timeMs").toInt() == 2000);
    assert(pastedTargetA.value("audioVolumeKeyframes").toArray().first()
        .toObject().value("interpolation").toInt() == 4);
    assert(pastedTargetB.value("path").toString() == "target-b.mp4");
    assert(pastedTargetB.value("timelineStartMs").toInt() == 1000);
    assert(pastedTargetB.value("durationMs").toInt() == 3000);
    assert(pastedTargetB.value("playbackRate").toDouble() == 0.8);
    assert(pastedTargetB.value("color").toObject().value("brightness").toInt() == 24);

    // Paste is atomic when any selected destination track is locked.
    QJsonArray attributeTrackStates = attributePasteTimeline.trackStatesToJson();
    QJsonObject lockedAttributeTrack = attributeTrackStates.at(1).toObject();
    lockedAttributeTrack.insert("locked", true);
    attributeTrackStates[1] = lockedAttributeTrack;
    attributePasteTimeline.trackStatesFromJson(attributeTrackStates);
    assert(attributePasteTimeline.selectClipById(711));
    const QJsonArray beforeRejectedAttributePaste = attributePasteTimeline.toJson();
    assert(!attributePasteTimeline.pasteClipAttributesToSelectedClips());
    assert(attributePasteTimeline.toJson() == beforeRejectedAttributePaste);

    // Relinking must reject directories even though they exist on disk.
    QTemporaryDir invalidMediaDirectory;
    assert(invalidMediaDirectory.isValid());
    const QString directoryPath = invalidMediaDirectory.filePath("not-a-media-file");
    assert(QDir().mkpath(directoryPath));
    TimelineWidget directoryRelinkTimeline;
    directoryRelinkTimeline.fromJson(QJsonArray{QJsonObject{
        {"id", 880}, {"path", "missing-media.mp4"}, {"track", 0},
        {"timelineStartMs", 0}, {"durationMs", 1000}
    }});
    assert(directoryRelinkTimeline.replaceMediaPath(
        "missing-media.mp4", directoryPath) == 0);
    assert(directoryRelinkTimeline.toJson().first().toObject()
        .value("path").toString() == "missing-media.mp4");

    const int replacedCount = timeline.replaceMediaPath("missing-media.mp4", replacementPath);
    assert(replacedCount == 1);
    if (replacedCount != 1) return 1;
    int expectedScale = 0, expectedX = 0, expectedY = 0;
    timeline.evaluatedTransform(clipId, 2600, &expectedScale, &expectedX, &expectedY);
    const QJsonArray clipsBefore = timeline.toJson();
    assert(clipsBefore.first().toObject().value("path").toString() == replacementPath);
    const QJsonArray markersBefore = timeline.markersToJson();
    const QJsonArray tracksBefore = timeline.trackStatesToJson();

    TimelineWidget restored;
    restored.fromJson(clipsBefore);
    restored.markersFromJson(markersBefore);
    restored.trackStatesFromJson(tracksBefore);

    assert(restored.toJson() == clipsBefore);
    QMouseEvent selectRestoredClip(QEvent::MouseButtonPress, QPointF(230, 55),
        Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&restored, &selectRestoredClip);
    TimelineWidget::ClipInfo restoredEffects;
    assert(restored.selectedClipInfo(&restoredEffects));
    assert(restoredEffects.blur == 24);
    assert(restoredEffects.sharpen == 38);
    assert(restoredEffects.vignette == 52);
    assert(restoredEffects.keyframeInterpolation == static_cast<int>(TimelineWidget::KeyframeInterpolation::Bezier));
    assert(restoredEffects.bezierX1 == 0.0 && restoredEffects.bezierY1 == 0.0);
    assert(restoredEffects.bezierX2 == 1.0 && restoredEffects.bezierY2 == 0.0);
    assert(restored.evaluatedOpacity(restoredEffects.id, 3000) == 65);
    restored.evaluatedTransform(restoredEffects.id, 2600, &animatedScale, &animatedX, &animatedY);
    assert(animatedScale == expectedScale && animatedX == expectedX && animatedY == expectedY);
    assert(restored.markersToJson() == markersBefore);
    assert(restored.trackStatesToJson() == tracksBefore);
    assert(!restored.isTrackTargeted(0));
    assert(restored.isTrackSyncLocked(0));
    assert(restored.trackGroup(0) == "Dialogue");
    restored.setTrackGroup(1, "Dialogue");
    assert(restored.trackGroup(1) == restored.trackGroup(0));
    assert(restored.selectedClipInfo(&clip));
    assert(clip.path == replacementPath);
    assert(clip.brightness == 12);
    assert(clip.contrast == -8);
    assert(clip.saturation == 115);
    assert(clip.scale == 125);
    assert(clip.positionX == 18);
    assert(clip.positionY == -22);
    assert(clip.opacity == 73);
    assert(clip.blendMode == 2);
    assert(clip.audioVolume == 82);
    assert(clip.audioMuted);
    assert(clip.fadeInMs == 450);
    assert(clip.fadeOutMs == 700);

    // Nesting keeps every selected clip's settings and relative timing in the project.
    QJsonArray nestInput{
        QJsonObject{{"id", 201}, {"path", "clip-a.mp4"}, {"track", 0},
            {"timelineStartMs", 1000}, {"durationMs", 3000}},
        QJsonObject{{"id", 202}, {"path", "clip-b.mp4"}, {"track", 1},
            {"timelineStartMs", 2500}, {"durationMs", 2000}}
    };
    TimelineWidget nestTimeline;
    nestTimeline.fromJson(nestInput);
    const QJsonArray nestedTrackStates{
        QJsonObject{{"locked", false}, {"muted", true}, {"targeted", false}, {"syncLocked", true}, {"group", "Dialogue"}},
        QJsonObject{{"locked", false}, {"muted", false}, {"targeted", true}, {"syncLocked", false}, {"group", "Music"}}
    };
    nestTimeline.trackStatesFromJson(nestedTrackStates);
    assert(nestTimeline.nestSelectedClips("Intro Montage") == false);
    // Select both clips using the public timeline interaction path.
    nestTimeline.resize(1600, 300);
    QMouseEvent selectFirst(QEvent::MouseButtonPress, QPointF(230, 55),
        Qt::LeftButton, Qt::LeftButton, Qt::ControlModifier);
    QApplication::sendEvent(&nestTimeline, &selectFirst);
    QMouseEvent selectSecond(QEvent::MouseButtonPress, QPointF(350, 96),
        Qt::LeftButton, Qt::LeftButton, Qt::ControlModifier);
    QApplication::sendEvent(&nestTimeline, &selectSecond);
    assert(nestTimeline.nestSelectedClips("Intro Montage"));
    QJsonArray nestedSaved = nestTimeline.toJson();
    assert(nestedSaved.size() == 1);
    assert(nestedSaved.first().toObject().value("nestedSequence").toBool());
    assert(nestedSaved.first().toObject().value("nestedName").toString() == "Intro Montage");
    assert(nestedSaved.first().toObject().value("nestedClips").toArray().size() == 2);
    const QJsonArray savedNestedTrackStates = nestedSaved.first().toObject().value("nestedTrackStates").toArray();
    assert(savedNestedTrackStates.at(0) == nestedTrackStates.at(0));
    assert(savedNestedTrackStates.at(1) == nestedTrackStates.at(1));
    TimelineWidget nestedReloaded;
    nestedReloaded.fromJson(nestedSaved);
    assert(nestedReloaded.toJson() == nestedSaved);
    assert(nestedReloaded.renameSelectedNestedSequence("Opening Credits"));
    QJsonArray renamedNested = nestedReloaded.toJson();
    assert(renamedNested.first().toObject().value("nestedName").toString() == "Opening Credits");
    assert(!nestedReloaded.renameSelectedNestedSequence("   "));
    nestedReloaded.fromJson(nestedSaved);
    const int originalNestId = nestedSaved.first().toObject().value("id").toInt();
    assert(nestedReloaded.duplicateSelectedClip());
    const QJsonArray duplicatedNestClips = nestedReloaded.toJson();
    assert(duplicatedNestClips.size() == 2);
    const QJsonObject duplicatedNest = duplicatedNestClips.last().toObject();
    assert(duplicatedNest.value("nestedSequence").toBool());
    assert(duplicatedNest.value("id").toInt() != originalNestId);
    assert(duplicatedNest.value("nestedClips").toArray()
           == nestedSaved.first().toObject().value("nestedClips").toArray());
    const int duplicatedNestId = duplicatedNest.value("id").toInt();
    assert(nestedReloaded.selectClipById(duplicatedNestId));
    assert(nestedReloaded.renameSelectedNestedSequence("Duplicate Montage"));
    assert(nestedReloaded.selectClipById(originalNestId));
    TimelineWidget::ClipInfo originalAfterDuplicateEdit;
    assert(nestedReloaded.selectedClipInfo(&originalAfterDuplicateEdit));
    assert(originalAfterDuplicateEdit.nestedName == "Intro Montage");
    assert(nestedReloaded.selectClipById(duplicatedNestId));
    TimelineWidget::ClipInfo duplicateAfterEdit;
    assert(nestedReloaded.selectedClipInfo(&duplicateAfterEdit));
    assert(duplicateAfterEdit.nestedName == "Duplicate Montage");
    assert(duplicateAfterEdit.nestedSequence);
    assert(duplicateAfterEdit.nestedClips
           == duplicatedNest.value("nestedClips").toArray());
    assert(duplicateAfterEdit.nestedTrackStates
           == duplicatedNest.value("nestedTrackStates").toArray());
    nestedReloaded.fromJson(nestedSaved);
    nestedReloaded.setTrackGroup(4, "Parent FX");
    QJsonArray parentTrackSettings = nestedReloaded.trackStatesToJson();
    QJsonObject parentTrackFive = parentTrackSettings.at(4).toObject();
    parentTrackFive.insert("muted", true);
    parentTrackSettings[4] = parentTrackFive;
    nestedReloaded.trackStatesFromJson(parentTrackSettings);
    assert(nestedReloaded.unnestSelectedClip());
    const QJsonArray restoredTrackStates = nestedReloaded.trackStatesToJson();
    assert(restoredTrackStates.at(0) == nestedTrackStates.at(0));
    assert(restoredTrackStates.at(1) == nestedTrackStates.at(1));
    assert(restoredTrackStates.at(4).toObject().value("group").toString() == "Parent FX");
    assert(restoredTrackStates.at(4).toObject().value("muted").toBool());
    const QJsonArray unnestedClips = nestedReloaded.toJson();
    assert(unnestedClips.size() == 2);
    const QJsonObject unnestedFirst = unnestedClips.at(0).toObject();
    const QJsonObject unnestedSecond = unnestedClips.at(1).toObject();
    assert(unnestedFirst.value("path").toString() == "clip-a.mp4");
    assert(unnestedSecond.value("path").toString() == "clip-b.mp4");
    assert(unnestedFirst.value("timelineStartMs").toInt() == 1000);
    assert(unnestedSecond.value("timelineStartMs").toInt() == 2500);
    assert(unnestedFirst.value("track").toInt() == 0);
    assert(unnestedSecond.value("track").toInt() == 1);
    assert(unnestedFirst.value("id").toInt() != 201);
    assert(unnestedSecond.value("id").toInt() != 202);
    TimelineWidget::ClipInfo selectedUnnestedChild;
    assert(nestedReloaded.selectedClipInfo(&selectedUnnestedChild));
    assert(selectedUnnestedChild.id == unnestedFirst.value("id").toInt());
    assert(selectedUnnestedChild.path == "clip-a.mp4");

    // Double-clicking a nested clip selects it and requests opening its sequence.
    TimelineWidget nestedOpenGesture;
    nestedOpenGesture.resize(1600, 300);
    nestedOpenGesture.fromJson(nestedSaved);
    int openedNestedClipId = -1;
    QObject::connect(&nestedOpenGesture, &TimelineWidget::nestedSequenceDoubleClicked,
                     [&openedNestedClipId](int id) { openedNestedClipId = id; });
    const int nestedTrack = nestedSaved.first().toObject().value("track").toInt();
    const int nestedTrackY = 55 + nestedTrack * 41;
    QMouseEvent openNestedEvent(QEvent::MouseButtonDblClick,
        QPointF(230, nestedTrackY), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&nestedOpenGesture, &openNestedEvent);
    assert(openedNestedClipId > 0);
    TimelineWidget::ClipInfo openedNestedInfo;
    assert(nestedOpenGesture.selectedClipInfo(&openedNestedInfo));
    assert(openedNestedInfo.id == openedNestedClipId);
    assert(openedNestedInfo.nestedSequence);

    // A nested sequence can itself contain another nested sequence and survives reload.
    QJsonObject innerContainer;
    innerContainer.insert("id", 303);
    innerContainer.insert("path", "nest://303");
    innerContainer.insert("track", 0);
    innerContainer.insert("timelineStartMs", 0);
    innerContainer.insert("durationMs", 5000);
    innerContainer.insert("sourceDurationMs", 5000);
    innerContainer.insert("nestedSequence", true);
    innerContainer.insert("nestedName", "Inner Montage");
    innerContainer.insert("nestedClips", nestedSaved);
    innerContainer.insert("nestedTrackStates", savedNestedTrackStates);
    TimelineWidget recursiveNested;
    recursiveNested.fromJson(QJsonArray{innerContainer});
    const QJsonArray recursiveSaved = recursiveNested.toJson();
    assert(recursiveSaved.size() == 1);
    const QJsonObject restoredInner = recursiveSaved.first().toObject();
    assert(restoredInner.value("nestedSequence").toBool());
    assert(restoredInner.value("nestedClips").toArray() == nestedSaved);
    assert(restoredInner.value("nestedTrackStates").toArray() == savedNestedTrackStates);
    TimelineWidget recursivePreview;
    recursivePreview.fromJson(recursiveSaved);
    TimelineWidget::ClipInfo recursiveResolved;
    assert(recursivePreview.clipAtTimeOnTrack(1200, 0, &recursiveResolved));
    assert(recursiveResolved.path == "clip-a.mp4");
    assert(recursiveResolved.nestedContent);
    assert(recursivePreview.clipAtTimeOnTrack(3000, 0, &recursiveResolved));
    assert(recursiveResolved.path == "clip-b.mp4");

    // Nested sequences retain every active video layer, not just one flattened child.
    QJsonObject nestedLayerOne{
        {"id", 401}, {"path", "layer-bottom.mp4"}, {"track", 0},
        {"timelineStartMs", 0}, {"durationMs", 4000}
    };
    QJsonObject nestedLayerTwo{
        {"id", 402}, {"path", "layer-top.mp4"}, {"track", 2},
        {"timelineStartMs", 500}, {"durationMs", 3000}
    };
    QJsonObject layeredContainer{
        {"id", 403}, {"path", "nest://403"}, {"track", 1},
        {"timelineStartMs", 1000}, {"durationMs", 5000},
        {"sourceDurationMs", 5000}, {"nestedSequence", true},
        {"nestedName", "Layered Scene"},
        {"nestedClips", QJsonArray{nestedLayerOne, nestedLayerTwo}}
    };
    TimelineWidget layeredPreview;
    layeredPreview.fromJson(QJsonArray{layeredContainer});
    const QVector<TimelineWidget::ClipInfo> activeNestedLayers =
        layeredPreview.clipsAtTimeOnTrack(2000, 1);
    assert(activeNestedLayers.size() == 2);
    assert(activeNestedLayers.at(0).path == "layer-bottom.mp4");
    assert(activeNestedLayers.at(0).nestedTrack == 0);
    assert(activeNestedLayers.at(1).path == "layer-top.mp4");
    assert(activeNestedLayers.at(1).nestedTrack == 2);
    assert(activeNestedLayers.at(0).track == 1);
    assert(activeNestedLayers.at(1).track == 1);

    // Nested audio layers are resolved independently on AUDIO parent tracks.
    QJsonObject nestedAudioOne{
        {"id", 421}, {"path", "nested-voice.wav"}, {"track", 3},
        {"timelineStartMs", 0}, {"durationMs", 4000},
        {"audioVolume", 75}, {"fadeInMs", 600}, {"fadeOutMs", 900},
        {"audioVolumeKeyframes", QJsonArray{
            QJsonObject{{"timeMs", 0}, {"value", 20}},
            QJsonObject{{"timeMs", 2000}, {"value", 80}}
        }}
    };
    QJsonObject nestedAudioTwo{
        {"id", 422}, {"path", "nested-music.wav"}, {"track", 4},
        {"timelineStartMs", 500}, {"durationMs", 3000},
        {"audioVolume", 60}, {"fadeInMs", 400}, {"fadeOutMs", 700}
    };
    QJsonObject nestedAudioContainer{
        {"id", 423}, {"path", "nest://423"}, {"track", 3},
        {"timelineStartMs", 1000}, {"durationMs", 5000},
        {"sourceDurationMs", 5000}, {"nestedSequence", true},
        {"nestedName", "Audio Scene"},
        {"nestedClips", QJsonArray{nestedAudioOne, nestedAudioTwo}}
    };
    TimelineWidget nestedAudioPreview;
    nestedAudioPreview.fromJson(QJsonArray{nestedAudioContainer});
    const auto activeNestedAudio = nestedAudioPreview.clipsAtTimeOnTrack(2000, 3);
    assert(activeNestedAudio.size() == 2);
    assert(activeNestedAudio.at(0).path == "nested-voice.wav");
    assert(activeNestedAudio.at(0).nestedTrack == 3);
    assert(activeNestedAudio.at(1).path == "nested-music.wav");
    assert(activeNestedAudio.at(1).nestedTrack == 4);
    assert(activeNestedAudio.at(0).track == 3);
    assert(activeNestedAudio.at(1).track == 3);
    assert(activeNestedAudio.at(0).audioVolume == 75);
    assert(activeNestedAudio.at(0).fadeInMs == 600);
    assert(activeNestedAudio.at(0).fadeOutMs == 900);
    assert(activeNestedAudio.at(0).audioVolumeKeyframes.size() == 2);
    assert(activeNestedAudio.at(0).audioVolumeKeyframes.at(0).x() == 1000.0);
    assert(activeNestedAudio.at(0).audioVolumeKeyframes.at(1).x() == 3000.0);
    assert(activeNestedAudio.at(1).audioVolume == 60);
    assert(activeNestedAudio.at(1).fadeInMs == 400);
    assert(activeNestedAudio.at(1).fadeOutMs == 700);

    // Nested audio keyframes follow the accumulated playback rate of their containers.
    QJsonObject rateAdjustedAudio{
        {"id", 424}, {"path", "rate-adjusted-audio.wav"}, {"track", 3},
        {"timelineStartMs", 0}, {"durationMs", 3000},
        {"fadeInMs", 600}, {"fadeOutMs", 900},
        {"audioVolumeKeyframes", QJsonArray{
            QJsonObject{{"timeMs", 1000}, {"value", 25}},
            QJsonObject{{"timeMs", 3000}, {"value", 85}}
        }}
    };
    QJsonObject rateAdjustedAudioContainer{
        {"id", 425}, {"path", "nest://425"}, {"track", 3},
        {"timelineStartMs", 1000}, {"durationMs", 1500},
        {"sourceDurationMs", 3000}, {"playbackRate", 2.0},
        {"nestedSequence", true}, {"nestedName", "Fast Audio Scene"},
        {"nestedClips", QJsonArray{rateAdjustedAudio}}
    };
    TimelineWidget rateAdjustedAudioPreview;
    rateAdjustedAudioPreview.fromJson(QJsonArray{rateAdjustedAudioContainer});
    const auto rateAdjustedAudioLayers =
        rateAdjustedAudioPreview.clipsAtTimeOnTrack(1750, 3);
    assert(rateAdjustedAudioLayers.size() == 1);
    assert(rateAdjustedAudioLayers.first().playbackRate == 2.0);
    assert(rateAdjustedAudioLayers.first().fadeInMs == 300);
    assert(rateAdjustedAudioLayers.first().fadeOutMs == 450);
    assert(rateAdjustedAudioLayers.first().audioVolumeKeyframes.size() == 2);
    assert(rateAdjustedAudioLayers.first().audioVolumeKeyframes.at(0).x() == 1500.0);
    assert(rateAdjustedAudioLayers.first().audioVolumeKeyframes.at(1).x() == 2500.0);

    // Track mute state is retained inside a nested sequence and exposed to the mixer.
    QJsonArray nestedAudioTrackStates;
    for (int track = 0; track < 5; ++track) {
        nestedAudioTrackStates.append(QJsonObject{{"muted", track == 4}});
    }
    QJsonObject mutedAudioContainer = nestedAudioContainer;
    mutedAudioContainer.insert("nestedTrackStates", nestedAudioTrackStates);
    TimelineWidget mutedNestedAudioPreview;
    mutedNestedAudioPreview.fromJson(QJsonArray{mutedAudioContainer});
    const auto mutedNestedAudio = mutedNestedAudioPreview.clipsAtTimeOnTrack(2000, 3);
    assert(mutedNestedAudio.size() == 2);
    assert(!mutedNestedAudio.at(0).nestedTrackMuted);
    assert(mutedNestedAudio.at(1).nestedTrackMuted);

    // Nested track mute settings survive saving and reopening the parent project.
    const QJsonArray savedMutedNestedAudio = mutedNestedAudioPreview.toJson();
    TimelineWidget reopenedMutedNestedAudio;
    reopenedMutedNestedAudio.fromJson(savedMutedNestedAudio);
    assert(savedMutedNestedAudio.first().toObject()
               .value("nestedTrackStates").toArray().size() == 5);
    const auto reopenedMutedLayers =
        reopenedMutedNestedAudio.clipsAtTimeOnTrack(2000, 3);
    assert(reopenedMutedLayers.size() == 2);
    assert(!reopenedMutedLayers.at(0).nestedTrackMuted);
    assert(reopenedMutedLayers.at(1).nestedTrackMuted);

    // Nested sequence speed changes both the child timeline mapping and source rate.
    QJsonObject rateAdjustedChild{
        {"id", 411}, {"path", "rate-adjusted-child.mp4"}, {"track", 1},
        {"timelineStartMs", 1000}, {"sourceInMs", 250},
        {"durationMs", 3000}, {"playbackRate", 1.0}
    };
    QJsonObject rateAdjustedNest{
        {"id", 412}, {"path", "nest://412"}, {"track", 0},
        {"timelineStartMs", 0}, {"durationMs", 2500},
        {"sourceDurationMs", 5000}, {"playbackRate", 2.0},
        {"nestedSequence", true}, {"nestedName", "Fast Nested Scene"},
        {"nestedClips", QJsonArray{rateAdjustedChild}}
    };
    TimelineWidget rateAdjustedPreview;
    rateAdjustedPreview.fromJson(QJsonArray{rateAdjustedNest});
    const auto fastNestedLayers =
        rateAdjustedPreview.clipsAtTimeOnTrack(750, 0);
    assert(fastNestedLayers.size() == 1);
    assert(fastNestedLayers.first().path == "rate-adjusted-child.mp4");
    assert(fastNestedLayers.first().timelineStartMs == 500);
    assert(fastNestedLayers.first().durationMs == 1500);
    assert(qAbs(fastNestedLayers.first().playbackRate - 2.0) < 0.001);
    const qint64 fastNestedSourcePosition =
        fastNestedLayers.first().sourceInMs
        + qRound64((750 - fastNestedLayers.first().timelineStartMs)
                   * fastNestedLayers.first().playbackRate);
    assert(fastNestedSourcePosition == 750);

    // Preview lookup resolves child media at the nested sequence's absolute timeline time.
    TimelineWidget previewNested;
    previewNested.fromJson(nestedSaved);
    TimelineWidget::ClipInfo nestedPreviewClip;
    const int nestedParentTrack = nestedSaved.first().toObject().value("track").toInt();
    assert(previewNested.clipAtTimeOnTrack(1200, nestedParentTrack, &nestedPreviewClip));
    assert(nestedPreviewClip.path == "clip-a.mp4");
    assert(nestedPreviewClip.timelineStartMs == 1000);
    assert(previewNested.clipAtTimeOnTrack(3000, nestedParentTrack, &nestedPreviewClip));
    assert(nestedPreviewClip.path == "clip-b.mp4");
    assert(nestedPreviewClip.timelineStartMs == 2500);

    // Slip edits shift the source window while preserving timeline placement and duration.
    QJsonObject slipItem;
    slipItem.insert("id", 77);
    slipItem.insert("path", replacementPath);
    slipItem.insert("track", 0);
    slipItem.insert("timelineStartMs", 9000);
    slipItem.insert("sourceInMs", 1000);
    slipItem.insert("durationMs", 5000);
    slipItem.insert("durationKnown", true);
    slipItem.insert("sourceDurationMs", 12000);
    TimelineWidget slipTimeline;
    slipTimeline.fromJson(QJsonArray{slipItem});
    TimelineWidget::ClipInfo slipBefore;
    assert(slipTimeline.selectedClipInfo(&slipBefore));
    assert(slipTimeline.slipClip(77, 1000));
    TimelineWidget::ClipInfo slipAfter;
    assert(slipTimeline.selectedClipInfo(&slipAfter));
    assert(slipAfter.sourceInMs == 2000);
    assert(slipAfter.timelineStartMs == slipBefore.timelineStartMs);
    assert(slipAfter.durationMs == slipBefore.durationMs);
    assert(slipTimeline.slipClip(77, 100000));
    assert(slipTimeline.selectedClipInfo(&slipAfter));
    assert(slipAfter.sourceInMs == 7000);
    assert(slipTimeline.slipClip(77, -100000));
    assert(slipTimeline.selectedClipInfo(&slipAfter));
    assert(slipAfter.sourceInMs == 0);

    // Slip offsets and source bounds scale with the clip playback rate.
    QJsonObject fastSlipItem{{"id", 78}, {"path", replacementPath}, {"track", 0},
        {"timelineStartMs", 0}, {"sourceInMs", 1000}, {"durationMs", 4000},
        {"durationKnown", true}, {"sourceDurationMs", 12000}, {"playbackRate", 2.0}};
    TimelineWidget fastSlipTimeline;
    fastSlipTimeline.fromJson(QJsonArray{fastSlipItem});
    assert(fastSlipTimeline.slipClip(78, 1000));
    TimelineWidget::ClipInfo fastSlipInfo;
    assert(fastSlipTimeline.selectedClipInfo(&fastSlipInfo));
    assert(fastSlipInfo.sourceInMs == 3000);
    assert(fastSlipTimeline.slipClip(78, 100000));
    assert(fastSlipTimeline.selectedClipInfo(&fastSlipInfo));
    assert(fastSlipInfo.sourceInMs == 4000);

    // Extreme signed drag distances clamp safely instead of overflowing while
    // negating INT64_MIN or converting a rate-scaled source offset to qint64.
    QJsonObject extremeSlipItem{{"id", 780}, {"path", replacementPath}, {"track", 0},
        {"timelineStartMs", 0}, {"sourceInMs", 4000}, {"durationMs", 5000},
        {"durationKnown", true}, {"sourceDurationMs", 12000}, {"playbackRate", 2.0}};
    TimelineWidget extremeSlipTimeline;
    extremeSlipTimeline.fromJson(QJsonArray{extremeSlipItem});
    assert(extremeSlipTimeline.slipClip(780, std::numeric_limits<qint64>::min()));
    TimelineWidget::ClipInfo extremeSlipInfo;
    assert(extremeSlipTimeline.selectedClipInfo(&extremeSlipInfo));
    assert(extremeSlipInfo.sourceInMs == 0);
    assert(extremeSlipTimeline.slipClip(780, std::numeric_limits<qint64>::max()));
    assert(extremeSlipTimeline.selectedClipInfo(&extremeSlipInfo));
    assert(extremeSlipInfo.sourceInMs == 2000);

    // Rate Stretch keeps the source span fixed and stores the playback speed.
    QJsonObject rateItem{{"id", 79}, {"path", replacementPath}, {"track", 0},
        {"timelineStartMs", 0}, {"sourceInMs", 1000}, {"durationMs", 4000},
        {"durationKnown", true}, {"sourceDurationMs", 12000}};
    TimelineWidget rateTimeline;
    rateTimeline.fromJson(QJsonArray{rateItem});
    assert(rateTimeline.rateStretchClip(79, 2000));
    QJsonObject rateSaved = rateTimeline.toJson().at(0).toObject();
    assert(rateSaved.value("durationMs").toInt() == 2000);
    assert(qAbs(rateSaved.value("playbackRate").toDouble() - 2.0) < 0.001);
    TimelineWidget rateRestored;
    rateRestored.fromJson(QJsonArray{rateSaved});
    TimelineWidget::ClipInfo rateInfo;
    assert(rateRestored.selectedClipInfo(&rateInfo));
    assert(qAbs(rateInfo.playbackRate - 2.0) < 0.001);
    assert(!rateRestored.rateStretchClip(79, 100));
    assert(!rateRestored.rateStretchClip(79, 20000));

    // Slide edits move the selected clip while trimming the two adjacent clips.
    QJsonObject previousItem{{"id", 81}, {"path", replacementPath}, {"track", 0},
        {"timelineStartMs", 0}, {"sourceInMs", 0}, {"durationMs", 4000},
        {"durationKnown", true}, {"sourceDurationMs", 10000}};
    QJsonObject selectedItem{{"id", 82}, {"path", replacementPath}, {"track", 0},
        {"timelineStartMs", 4000}, {"sourceInMs", 1000}, {"durationMs", 3000},
        {"durationKnown", true}, {"sourceDurationMs", 10000}};
    QJsonObject nextItem{{"id", 83}, {"path", replacementPath}, {"track", 0},
        {"timelineStartMs", 7000}, {"sourceInMs", 2000}, {"durationMs", 5000},
        {"durationKnown", true}, {"sourceDurationMs", 10000}};
    TimelineWidget slideTimeline;
    slideTimeline.fromJson(QJsonArray{previousItem, selectedItem, nextItem});
    assert(slideTimeline.slideClip(82, 1000));
    const QJsonArray slideClips = slideTimeline.toJson();
    const QJsonObject slidPrevious = slideClips.at(0).toObject();
    const QJsonObject slidSelected = slideClips.at(1).toObject();
    const QJsonObject slidNext = slideClips.at(2).toObject();
    assert(slidPrevious.value("durationMs").toInt() == 5000);
    assert(slidSelected.value("timelineStartMs").toInt() == 5000);
    assert(slidSelected.value("durationMs").toInt() == 3000);
    assert(slidNext.value("timelineStartMs").toInt() == 8000);
    assert(slidNext.value("sourceInMs").toInt() == 3000);
    assert(slidNext.value("durationMs").toInt() == 4000);

    // Slide advances the next clip's source window at that clip's playback rate.
    nextItem.insert("playbackRate", 2.0);
    TimelineWidget fastSlideTimeline;
    fastSlideTimeline.fromJson(QJsonArray{previousItem, selectedItem, nextItem});
    assert(fastSlideTimeline.slideClip(82, 1000));
    const QJsonObject fastSlidNext = fastSlideTimeline.toJson().at(2).toObject();
    assert(fastSlidNext.value("sourceInMs").toInt() == 4000);
    assert(fastSlidNext.value("durationMs").toInt() == 4000);

    // Slide Edit clamps at the previous clip's available source boundary.
    QJsonObject boundaryPrevious = previousItem;
    boundaryPrevious.insert("durationMs", 8000);
    boundaryPrevious.insert("sourceDurationMs", 10000);
    QJsonObject boundarySelected = selectedItem;
    boundarySelected.insert("timelineStartMs", 8000);
    QJsonObject boundaryNext = nextItem;
    boundaryNext.insert("timelineStartMs", 11000);
    boundaryNext.insert("durationMs", 5000);
    boundaryNext.insert("sourceInMs", 1000);
    TimelineWidget boundarySlideTimeline;
    boundarySlideTimeline.fromJson(
        QJsonArray{boundaryPrevious, boundarySelected, boundaryNext});
    assert(boundarySlideTimeline.slideClip(82, 5000));
    const QJsonArray boundarySlideClips = boundarySlideTimeline.toJson();
    assert(boundarySlideClips.at(0).toObject().value("durationMs").toInt() == 10000);
    assert(boundarySlideClips.at(1).toObject().value("timelineStartMs").toInt() == 10000);
    assert(boundarySlideClips.at(1).toObject().value("durationMs").toInt() == 3000);
    assert(boundarySlideClips.at(2).toObject().value("timelineStartMs").toInt() == 13000);
    assert(boundarySlideClips.at(2).toObject().value("sourceInMs").toInt() == 5000);
    assert(boundarySlideClips.at(2).toObject().value("durationMs").toInt() == 3000);

    // Slide Edit must refuse to alter a locked track.
    TimelineWidget lockedSlideTimeline;
    lockedSlideTimeline.fromJson(QJsonArray{previousItem, selectedItem, nextItem});
    QJsonArray lockedSlideTracks = lockedSlideTimeline.trackStatesToJson();
    QJsonObject lockedSlideTrack = lockedSlideTracks.at(0).toObject();
    lockedSlideTrack.insert("locked", true);
    lockedSlideTracks[0] = lockedSlideTrack;
    lockedSlideTimeline.trackStatesFromJson(lockedSlideTracks);
    assert(!lockedSlideTimeline.slideClip(82, 1000));
    assert(lockedSlideTimeline.toJson().at(1).toObject()
        .value("timelineStartMs").toInt() == 4000);
    // Negative Slide Edit is bounded by the next clip's available source head.
    QJsonObject reverseSlideNext = nextItem;
    reverseSlideNext.insert("sourceInMs", 1000);
    reverseSlideNext.insert("sourceDurationMs", 16000);
    TimelineWidget reverseSlideTimeline;
    reverseSlideTimeline.fromJson(
        QJsonArray{previousItem, selectedItem, reverseSlideNext});
    assert(reverseSlideTimeline.slideClip(82, -5000));
    const QJsonArray reverseSlideClips = reverseSlideTimeline.toJson();
    assert(reverseSlideClips.at(0).toObject().value("durationMs").toInt() == 3500);
    assert(reverseSlideClips.at(1).toObject().value("timelineStartMs").toInt() == 3500);
    assert(reverseSlideClips.at(2).toObject().value("timelineStartMs").toInt() == 6500);
    assert(reverseSlideClips.at(2).toObject().value("sourceInMs").toInt() == 0);
    assert(reverseSlideClips.at(2).toObject().value("durationMs").toInt() == 5500);

    // Slide Edit must refuse to extend a previous clip with no source material left.
    QJsonObject exhaustedPrevious = previousItem;
    exhaustedPrevious.insert("durationMs", 8000);
    exhaustedPrevious.insert("sourceInMs", 2000);
    QJsonObject exhaustedSelected = selectedItem;
    exhaustedSelected.insert("timelineStartMs", 8000);
    QJsonObject exhaustedNext = nextItem;
    exhaustedNext.insert("timelineStartMs", 11000);
    exhaustedNext.insert("sourceInMs", 0);
    exhaustedNext.insert("playbackRate", 1.0);
    exhaustedNext.insert("sourceDurationMs", 10000);
    TimelineWidget exhaustedSlideTimeline;
    exhaustedSlideTimeline.fromJson(
        QJsonArray{exhaustedPrevious, exhaustedSelected, exhaustedNext});
    assert(!exhaustedSlideTimeline.slideClip(82, 500));
    const QJsonArray exhaustedSlideClips = exhaustedSlideTimeline.toJson();
    assert(exhaustedSlideClips.at(0).toObject().value("durationMs").toInt() == 8000);
    assert(exhaustedSlideClips.at(1).toObject().value("timelineStartMs").toInt() == 8000);
    assert(exhaustedSlideClips.at(2).toObject().value("timelineStartMs").toInt() == 11000);

    // Splitting a 2x clip must advance the second segment by twice the timeline offset.
    QJsonObject fastSplitItem{{"id", 84}, {"path", replacementPath}, {"track", 0},
        {"timelineStartMs", 0}, {"sourceInMs", 1000}, {"durationMs", 6000},
        {"durationKnown", true}, {"sourceDurationMs", 16000}, {"playbackRate", 2.0}};
    TimelineWidget fastSplitTimeline;
    fastSplitTimeline.fromJson(QJsonArray{fastSplitItem});
    fastSplitTimeline.setPlayheadMs(2000);
    assert(fastSplitTimeline.splitSelectedClipAtPlayhead());
    const QJsonArray fastSplitClips = fastSplitTimeline.toJson();
    assert(fastSplitClips.size() == 2);
    assert(fastSplitClips.at(0).toObject().value("durationMs").toInt() == 2000);
    assert(fastSplitClips.at(1).toObject().value("sourceInMs").toInt() == 5000);
    assert(fastSplitClips.at(1).toObject().value("durationMs").toInt() == 4000);

    QJsonObject fastSplitAllItem = fastSplitItem;
    fastSplitAllItem.insert("id", 85);
    TimelineWidget fastSplitAllTimeline;
    fastSplitAllTimeline.fromJson(QJsonArray{fastSplitAllItem});
    fastSplitAllTimeline.setPlayheadMs(2000);
    assert(fastSplitAllTimeline.splitAllClipsAtPlayhead() == 1);
    const QJsonArray fastSplitAllClips = fastSplitAllTimeline.toJson();
    assert(fastSplitAllClips.at(1).toObject().value("sourceInMs").toInt() == 5000);

    // Shift-clicking a track control applies it to every track in its group.
    TimelineWidget groupedControls;
    QJsonArray groupedStates = groupedControls.trackStatesToJson();
    for (int track = 0; track < 2; ++track) {
        QJsonObject state = groupedStates.at(track).toObject();
        state.insert("group", "Dialogue");
        groupedStates[track] = state;
    }
    groupedControls.trackStatesFromJson(groupedStates);
    QMouseEvent groupedSyncClick(QEvent::MouseButtonPress, QPointF(92, 55),
        Qt::LeftButton, Qt::LeftButton, Qt::ShiftModifier);
    QApplication::sendEvent(&groupedControls, &groupedSyncClick);
    assert(groupedControls.isTrackSyncLocked(0));
    assert(groupedControls.isTrackSyncLocked(1));

    // Track targeting limits Add Edit to All Tracks to enabled tracks.
    QJsonArray targetedSplitInput{
        QJsonObject{{"id", 91}, {"path", replacementPath}, {"track", 0},
            {"timelineStartMs", 0}, {"durationMs", 5000}},
        QJsonObject{{"id", 92}, {"path", replacementPath}, {"track", 1},
            {"timelineStartMs", 0}, {"durationMs", 5000}}
    };
    TimelineWidget targetedSplitTimeline;
    targetedSplitTimeline.fromJson(targetedSplitInput);
    QJsonArray targetStates = targetedSplitTimeline.trackStatesToJson();
    QJsonObject disabledTarget = targetStates.at(1).toObject();
    disabledTarget.insert("targeted", false);
    targetStates[1] = disabledTarget;
    targetedSplitTimeline.trackStatesFromJson(targetStates);
    targetedSplitTimeline.setPlayheadMs(2000);
    assert(targetedSplitTimeline.splitAllClipsAtPlayhead() == 1);

    // Ripple delete also shifts later clips on sync-locked tracks.
    QJsonArray syncRippleInput{
        QJsonObject{{"id", 93}, {"path", replacementPath}, {"track", 0},
            {"timelineStartMs", 0}, {"durationMs", 2000}},
        QJsonObject{{"id", 94}, {"path", replacementPath}, {"track", 0},
            {"timelineStartMs", 2000}, {"durationMs", 3000}},
        QJsonObject{{"id", 95}, {"path", replacementPath}, {"track", 1},
            {"timelineStartMs", 3000}, {"durationMs", 2000}}
    };
    TimelineWidget syncRippleTimeline;
    syncRippleTimeline.fromJson(syncRippleInput);
    QJsonArray syncStates = syncRippleTimeline.trackStatesToJson();
    QJsonObject syncTrack = syncStates.at(1).toObject();
    syncTrack.insert("syncLocked", true);
    syncStates[1] = syncTrack;
    syncRippleTimeline.trackStatesFromJson(syncStates);
    assert(syncRippleTimeline.rippleDeleteSelectedClip());
    const QJsonArray syncRippleResult = syncRippleTimeline.toJson();
    assert(syncRippleResult.size() == 2);
    bool shiftedSyncClip = false;
    for (const QJsonValue &value : syncRippleResult) {
        const QJsonObject clip = value.toObject();
        if (clip.value("id").toInt() == 95) {
            shiftedSyncClip = clip.value("timelineStartMs").toInt() == 1000;
        }
    }
    assert(shiftedSyncClip);

    // Mouse-driven trim and roll edits must translate timeline movement
    // into source movement using each clip's playback rate.
    auto dragTimeline = [](TimelineWidget &widget, const QPoint &from,
                           const QPoint &to, Qt::KeyboardModifiers modifiers) {
        QMouseEvent press(QEvent::MouseButtonPress, QPointF(from), QPointF(from),
            Qt::LeftButton, Qt::LeftButton, modifiers);
        QApplication::sendEvent(&widget, &press);
        QMouseEvent move(QEvent::MouseMove, QPointF(to), QPointF(to),
            Qt::NoButton, Qt::LeftButton, modifiers);
        QApplication::sendEvent(&widget, &move);
        QMouseEvent release(QEvent::MouseButtonRelease, QPointF(to), QPointF(to),
            Qt::LeftButton, Qt::NoButton, modifiers);
        QApplication::sendEvent(&widget, &release);
    };

    // Double-clicking an audio clip's automation lane inserts a volume point
    // at the clicked timeline position and volume level.
    TimelineWidget audioKeyframeInsertTimeline;
    audioKeyframeInsertTimeline.resize(1600, 300);
    audioKeyframeInsertTimeline.fromJson(QJsonArray{QJsonObject{
        {"id", 619}, {"path", replacementPath}, {"track", 3},
        {"timelineStartMs", 0}, {"durationMs", 5000},
        {"audioVolumeKeyframes", QJsonArray{
            QJsonObject{{"timeMs", 1000}, {"value", 30}},
            QJsonObject{{"timeMs", 4000}, {"value", 80}}
        }}
    }});
    QMouseEvent insertAudioKeyframe(QEvent::MouseButtonDblClick,
        QPointF(381, 192), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&audioKeyframeInsertTimeline, &insertAudioKeyframe);
    const QJsonArray insertedAudioFrames = audioKeyframeInsertTimeline.toJson().first()
        .toObject().value("audioVolumeKeyframes").toArray();
    assert(insertedAudioFrames.size() == 3);
    bool foundInsertedAudioFrame = false;
    for (const QJsonValue &value : insertedAudioFrames) {
        const QJsonObject frame = value.toObject();
        if (qAbs(frame.value("timeMs").toDouble() - 3000.0) <= 1.0
            && frame.value("value").toInt() == 50)
            foundInsertedAudioFrame = true;
    }
    assert(foundInsertedAudioFrame);

    // Locked audio tracks reject attempts to insert automation points.
    TimelineWidget lockedAudioInsertTimeline;
    lockedAudioInsertTimeline.resize(1600, 300);
    lockedAudioInsertTimeline.fromJson(QJsonArray{QJsonObject{
        {"id", 618}, {"path", replacementPath}, {"track", 3},
        {"timelineStartMs", 0}, {"durationMs", 5000},
        {"audioVolumeKeyframes", QJsonArray{
            QJsonObject{{"timeMs", 1000}, {"value", 30}},
            QJsonObject{{"timeMs", 4000}, {"value", 80}}
        }}
    }});
    QJsonArray lockedAudioStates = lockedAudioInsertTimeline.trackStatesToJson();
    QJsonObject lockedAudioTrack = lockedAudioStates.at(3).toObject();
    lockedAudioTrack.insert("locked", true);
    lockedAudioStates[3] = lockedAudioTrack;
    lockedAudioInsertTimeline.trackStatesFromJson(lockedAudioStates);
    QMouseEvent rejectLockedAudioKeyframe(QEvent::MouseButtonDblClick,
        QPointF(381, 192), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&lockedAudioInsertTimeline, &rejectLockedAudioKeyframe);
    assert(lockedAudioInsertTimeline.audioVolumeKeyframeCount(618) == 2);

    // Audio volume keyframes can be dragged directly on the audio clip:
    // horizontal movement changes time and vertical movement changes volume.
    TimelineWidget audioKeyframeDragTimeline;
    audioKeyframeDragTimeline.resize(1600, 300);
    audioKeyframeDragTimeline.fromJson(QJsonArray{QJsonObject{
        {"id", 620}, {"path", replacementPath}, {"track", 3},
        {"timelineStartMs", 0}, {"durationMs", 5000},
        {"audioVolumeKeyframes", QJsonArray{
            QJsonObject{{"timeMs", 1000}, {"value", 50}, {"interpolation", 4},
                {"bezierX1", 0.3}, {"bezierY1", 0.0}, {"bezierX2", 0.7}, {"bezierY2", 1.0}},
            QJsonObject{{"timeMs", 3000}, {"value", 70}}
        }}
    }});
    dragTimeline(audioKeyframeDragTimeline, QPoint(224, 192), QPoint(303, 189),
        Qt::NoModifier);
    QJsonArray movedAudioFrames = audioKeyframeDragTimeline.toJson().first().toObject()
        .value("audioVolumeKeyframes").toArray();
    assert(movedAudioFrames.size() == 2);
    const QJsonObject movedAudioFrame = movedAudioFrames.first().toObject();
    assert(movedAudioFrame.value("timeMs").toInt() == 2000);
    assert(movedAudioFrame.value("value").toInt() == 75);
    assert(movedAudioFrame.value("interpolation").toInt() == 4);
    assert(qAbs(movedAudioFrame.value("bezierX1").toDouble() - 0.3) < 0.0001);

    // Dragging a keyframe across its neighbour keeps at least one frame of
    // separation and preserves the chronological automation order.
    TimelineWidget audioKeyframeNoCrossTimeline;
    audioKeyframeNoCrossTimeline.resize(1600, 300);
    audioKeyframeNoCrossTimeline.fromJson(QJsonArray{QJsonObject{
        {"id", 621}, {"path", replacementPath}, {"track", 3},
        {"timelineStartMs", 0}, {"durationMs", 5000},
        {"audioVolumeKeyframes", QJsonArray{
            QJsonObject{{"timeMs", 1000}, {"value", 50}},
            QJsonObject{{"timeMs", 3000}, {"value", 70}}
        }}
    }});
    dragTimeline(audioKeyframeNoCrossTimeline, QPoint(224, 192), QPoint(460, 192),
        Qt::NoModifier);
    const QJsonArray orderedAudioFrames = audioKeyframeNoCrossTimeline.toJson().first()
        .toObject().value("audioVolumeKeyframes").toArray();
    assert(orderedAudioFrames.size() == 2);
    const qint64 firstAudioTime = orderedAudioFrames.at(0).toObject()
        .value("timeMs").toVariant().toLongLong();
    const qint64 secondAudioTime = orderedAudioFrames.at(1).toObject()
        .value("timeMs").toVariant().toLongLong();
    assert(firstAudioTime < secondAudioTime);
    assert(secondAudioTime - firstAudioTime >= 1);

    // Right-clicking an audio automation point removes only that keyframe.
    QMouseEvent removeDraggedAudioKeyframe(QEvent::MouseButtonPress, QPointF(303, 189),
        Qt::RightButton, Qt::RightButton, Qt::NoModifier);
    QApplication::sendEvent(&audioKeyframeDragTimeline, &removeDraggedAudioKeyframe);
    const QJsonArray audioFramesAfterRemoval = audioKeyframeDragTimeline.toJson().first()
        .toObject().value("audioVolumeKeyframes").toArray();
    assert(audioFramesAfterRemoval.size() == 1);
    assert(audioFramesAfterRemoval.first().toObject().value("timeMs").toInt() == 3000);

    // Alt+Shift-dragging a clip body must invoke Slide Edit and preserve
    // the selected clip's duration while extending/shortening its neighbours.
    TimelineWidget mouseSlideTimeline;
    mouseSlideTimeline.resize(1600, 300);
    mouseSlideTimeline.fromJson(QJsonArray{previousItem, selectedItem, nextItem});
    dragTimeline(mouseSlideTimeline, QPoint(582, 55), QPoint(662, 55),
        Qt::AltModifier | Qt::ShiftModifier);
    const QJsonArray mouseSlide = mouseSlideTimeline.toJson();
    assert(mouseSlide.size() == 3);
    assert(mouseSlide.at(0).toObject().value("durationMs").toInt() == 5000);
    assert(mouseSlide.at(1).toObject().value("timelineStartMs").toInt() == 5000);
    assert(mouseSlide.at(1).toObject().value("durationMs").toInt() == 3000);
    assert(mouseSlide.at(2).toObject().value("timelineStartMs").toInt() == 8000);
    assert(mouseSlide.at(2).toObject().value("sourceInMs").toInt() == 4000);
    assert(mouseSlide.at(2).toObject().value("durationMs").toInt() == 4000);

    QJsonObject fastTrimLeftItem{{"id", 86}, {"path", replacementPath}, {"track", 0},
        {"timelineStartMs", 0}, {"sourceInMs", 2000}, {"durationMs", 5000},
        {"durationKnown", true}, {"sourceDurationMs", 16000}, {"playbackRate", 2.0}};
    TimelineWidget fastTrimLeftTimeline;
    fastTrimLeftTimeline.fromJson(QJsonArray{fastTrimLeftItem});
    dragTimeline(fastTrimLeftTimeline, QPoint(144, 50), QPoint(224, 50), Qt::NoModifier);
    const QJsonObject fastTrimLeft = fastTrimLeftTimeline.toJson().at(0).toObject();
    assert(fastTrimLeft.value("timelineStartMs").toInt() == 1000);
    assert(fastTrimLeft.value("sourceInMs").toInt() == 4000);
    assert(fastTrimLeft.value("durationMs").toInt() == 4000);

    QJsonObject fastTrimRightItem{{"id", 87}, {"path", replacementPath}, {"track", 0},
        {"timelineStartMs", 0}, {"sourceInMs", 1000}, {"durationMs", 5000},
        {"durationKnown", true}, {"sourceDurationMs", 16000}, {"playbackRate", 2.0}};
    TimelineWidget fastTrimRightTimeline;
    fastTrimRightTimeline.fromJson(QJsonArray{fastTrimRightItem});
    dragTimeline(fastTrimRightTimeline, QPoint(540, 50), QPoint(620, 50), Qt::NoModifier);
    const QJsonObject fastTrimRight = fastTrimRightTimeline.toJson().at(0).toObject();
    assert(fastTrimRight.value("durationMs").toInt() == 6000);
    assert(fastTrimRight.value("sourceInMs").toInt() == 1000);

    // Ctrl+Alt-dragging inside a clip must perform Slip Edit while keeping
    // its timeline position and duration unchanged, including at 2x playback.
    QJsonObject mouseSlipItem{{"id", 99}, { "path", replacementPath}, { "track", 0},
        {"timelineStartMs", 0}, {"sourceInMs", 1000}, {"durationMs", 4000},
        {"durationKnown", true}, {"sourceDurationMs", 16000}, {"playbackRate", 2.0}};
    TimelineWidget mouseSlipTimeline;
    mouseSlipTimeline.resize(1600, 300);
    mouseSlipTimeline.fromJson(QJsonArray{mouseSlipItem});
    dragTimeline(mouseSlipTimeline, QPoint(230, 55), QPoint(310, 55),
        Qt::ControlModifier | Qt::AltModifier);
    const QJsonObject mouseSlip = mouseSlipTimeline.toJson().at(0).toObject();
    assert(mouseSlip.value("timelineStartMs").toInt() == 0);
    assert(mouseSlip.value("durationMs").toInt() == 4000);
    assert(mouseSlip.value("sourceInMs").toInt() == 3000);

    // Ctrl+Shift-dragging the right edge must use Rate Stretch, not ordinary trim.
    QJsonObject mouseRateItem{{"id", 90}, {"path", replacementPath}, {"track", 0},
        {"timelineStartMs", 0}, {"sourceInMs", 1000}, {"durationMs", 5000},
        {"durationKnown", true}, {"sourceDurationMs", 16000}};
    TimelineWidget mouseRateTimeline;
    mouseRateTimeline.fromJson(QJsonArray{mouseRateItem});
    dragTimeline(mouseRateTimeline, QPoint(540, 50), QPoint(620, 50),
        Qt::ControlModifier | Qt::ShiftModifier);
    const QJsonObject mouseRate = mouseRateTimeline.toJson().at(0).toObject();
    assert(mouseRate.value("durationMs").toInt() == 6000);
    assert(qAbs(mouseRate.value("playbackRate").toDouble() - (5.0 / 6.0)) < 0.001);

    // Rate Stretch rejects speeds above 400% without changing clip state.
    TimelineWidget rateStretchFastLimit;
    rateStretchFastLimit.resize(1600, 300);
    rateStretchFastLimit.fromJson(QJsonArray{mouseRateItem});
    const QJsonArray rateStretchFastBefore = rateStretchFastLimit.toJson();
    dragTimeline(rateStretchFastLimit, QPoint(540, 50), QPoint(220, 50),
        Qt::ControlModifier | Qt::ShiftModifier);
    assert(rateStretchFastLimit.toJson() == rateStretchFastBefore);

    // Rate Stretch rejects speeds below 25% without changing clip state.
    TimelineWidget rateStretchSlowLimit;
    rateStretchSlowLimit.resize(1600, 300);
    rateStretchSlowLimit.fromJson(QJsonArray{mouseRateItem});
    const QJsonArray rateStretchSlowBefore = rateStretchSlowLimit.toJson();
    dragTimeline(rateStretchSlowLimit, QPoint(540, 50), QPoint(2140, 50),
        Qt::ControlModifier | Qt::ShiftModifier);
    assert(rateStretchSlowLimit.toJson() == rateStretchSlowBefore);

    // Ripple trim propagates its duration change to sync-locked tracks.
    QJsonArray syncTrimInput{
        QJsonObject{{"id", 96}, {"path", replacementPath}, {"track", 0},
            {"timelineStartMs", 0}, {"durationMs", 5000}},
        QJsonObject{{"id", 97}, {"path", replacementPath}, {"track", 0},
            {"timelineStartMs", 5000}, {"durationMs", 3000}},
        QJsonObject{{"id", 98}, {"path", replacementPath}, {"track", 1},
            {"timelineStartMs", 6000}, {"durationMs", 2000}}
    };
    TimelineWidget syncTrimTimeline;
    syncTrimTimeline.fromJson(syncTrimInput);
    QJsonArray syncTrimStates = syncTrimTimeline.trackStatesToJson();
    QJsonObject syncTrimTrack = syncTrimStates.at(1).toObject();
    syncTrimTrack.insert("syncLocked", true);
    syncTrimStates[1] = syncTrimTrack;
    syncTrimTimeline.trackStatesFromJson(syncTrimStates);
    dragTimeline(syncTrimTimeline, QPoint(540, 50), QPoint(620, 50), Qt::ShiftModifier);
    bool shiftedTrimSyncClip = false;
    for (const QJsonValue &value : syncTrimTimeline.toJson()) {
        const QJsonObject clip = value.toObject();
        if (clip.value("id").toInt() == 98)
            shiftedTrimSyncClip = clip.value("timelineStartMs").toInt() == 7000;
    }
    assert(shiftedTrimSyncClip);

    QJsonObject fastRollOut{{"id", 88}, {"path", replacementPath}, {"track", 0},
        {"timelineStartMs", 0}, {"sourceInMs", 0}, {"durationMs", 4000},
        {"durationKnown", true}, {"sourceDurationMs", 12000}, {"playbackRate", 2.0}};
    QJsonObject fastRollIn{{"id", 89}, {"path", replacementPath}, {"track", 0},
        {"timelineStartMs", 4000}, {"sourceInMs", 1000}, {"durationMs", 5000},
        {"durationKnown", true}, {"sourceDurationMs", 12000}, {"playbackRate", 2.0}};
    TimelineWidget fastRollTimeline;
    fastRollTimeline.fromJson(QJsonArray{fastRollOut, fastRollIn});
    dragTimeline(fastRollTimeline, QPoint(461, 50), QPoint(541, 50), Qt::AltModifier);
    const QJsonArray fastRollClips = fastRollTimeline.toJson();
    assert(fastRollClips.at(0).toObject().value("durationMs").toInt() == 5000);
    assert(fastRollClips.at(1).toObject().value("timelineStartMs").toInt() == 5000);
    assert(fastRollClips.at(1).toObject().value("sourceInMs").toInt() == 3000);
    assert(fastRollClips.at(1).toObject().value("durationMs").toInt() == 4000);

    // Video fade envelopes reach zero at each edge and full opacity outside fades.
    assert(qAbs(KadrisAudio::videoFadeOpacity(0, 4000, 1000, 1000)) < 0.000001);
    assert(qAbs(KadrisAudio::videoFadeOpacity(500, 4000, 1000, 1000) - 0.5) < 0.000001);
    assert(qAbs(KadrisAudio::videoFadeOpacity(1500, 4000, 1000, 1000) - 1.0) < 0.000001);
    assert(qAbs(KadrisAudio::videoFadeOpacity(3500, 4000, 1000, 1000) - 0.5) < 0.000001);
    assert(qAbs(KadrisAudio::videoFadeOpacity(4000, 4000, 1000, 1000)) < 0.000001);
    assert(qAbs(KadrisAudio::videoFadeOpacity(2000, 4000, 0, 0) - 1.0) < 0.000001);

    // Video Cross Dissolve uses complementary linear image opacities.
    assert(qAbs(KadrisAudio::videoCrossDissolveOpacity(1000, 1000, 2000, false) - 1.0) < 0.000001);
    assert(qAbs(KadrisAudio::videoCrossDissolveOpacity(1000, 1000, 2000, true)) < 0.000001);
    assert(qAbs(KadrisAudio::videoCrossDissolveOpacity(1500, 1000, 2000, false) - 0.5) < 0.000001);
    assert(qAbs(KadrisAudio::videoCrossDissolveOpacity(1500, 1000, 2000, true) - 0.5) < 0.000001);
    assert(qAbs(KadrisAudio::videoCrossDissolveOpacity(2000, 1000, 2000, false)) < 0.000001);
    assert(qAbs(KadrisAudio::videoCrossDissolveOpacity(2000, 1000, 2000, true) - 1.0) < 0.000001);
    assert(qAbs(KadrisAudio::videoCrossDissolveOpacity(500, 1000, 2000, false) - 1.0) < 0.000001);
    assert(qAbs(KadrisAudio::videoCrossDissolveOpacity(2500, 1000, 2000, true) - 1.0) < 0.000001);
    assert(qAbs(KadrisAudio::videoCrossDissolveOpacity(1500, 2000, 1000, false)) < 0.000001);
    assert(qAbs(KadrisAudio::videoCrossDissolveOpacity(1500, 2000, 1000, true) - 1.0) < 0.000001);

    // Multicam metadata survives save/restore and marks every resolved child angle.
    const QJsonObject multicamChildA{{"id", 701}, {"path", "camera-a.mp4"},
        {"track", 0}, {"timelineStartMs", 0}, {"durationMs", 3000}};
    const QJsonObject multicamChildB{{"id", 702}, {"path", "camera-b.mp4"},
        {"track", 1}, {"timelineStartMs", 0}, {"durationMs", 3000}};
    const QJsonObject multicamContainer{{"id", 700}, {"path", "nest://700"},
        {"track", 0}, {"timelineStartMs", 0}, {"durationMs", 3000},
        {"nestedSequence", true}, {"multicamSource", true},
        {"nestedClips", QJsonArray{multicamChildA, multicamChildB}}};
    TimelineWidget multicamTimeline;
    multicamTimeline.fromJson(QJsonArray{multicamContainer});
    const QJsonArray multicamSaved = multicamTimeline.toJson();
    assert(multicamSaved.first().toObject().value("multicamSource").toBool());
    TimelineWidget multicamRestored;
    multicamRestored.fromJson(multicamSaved);
    const auto resolvedAngles = multicamRestored.clipsAtTimeOnTrack(1000, 0);
    assert(resolvedAngles.size() == 2);
    assert(resolvedAngles.at(0).multicamSource);
    assert(resolvedAngles.at(1).multicamSource);
    assert(TimelineWidget::isMulticamAngleVisible(
        resolvedAngles.at(0).multicamSource, resolvedAngles.at(0).nestedTrack, 0));
    assert(!TimelineWidget::isMulticamAngleVisible(
        resolvedAngles.at(1).multicamSource, resolvedAngles.at(1).nestedTrack, 0));
    assert(TimelineWidget::isMulticamAudioAngleActive(true, 0, 0, false));
    assert(!TimelineWidget::isMulticamAudioAngleActive(true, 1, 0, false));
    assert(!TimelineWidget::isMulticamAudioAngleActive(true, 0, 0, true));
    assert(!TimelineWidget::isMulticamAudioAngleActive(false, 0, 0, false));

    // Multicam synchronization analysis reports each angle's earliest clip,
    // relative offset, clip count, and missing angles without modifying media.
    const auto syncReport = TimelineWidget::analyzeMulticamSynchronization(
        QJsonArray{
            QJsonObject{{"track", 0}, {"timelineStartMs", 250}, {"durationMs", 3000}},
            QJsonObject{{"track", 0}, {"timelineStartMs", 4000}, {"durationMs", 1000}},
            QJsonObject{{"track", 1}, {"timelineStartMs", 500}, {"durationMs", 3000}}
        });
    assert(syncReport.size() == 3);
    assert(syncReport.at(0).present && syncReport.at(0).clipCount == 2);
    assert(syncReport.at(0).firstStartMs == 250);
    assert(syncReport.at(0).offsetMs == 0);
    assert(syncReport.at(1).present && syncReport.at(1).clipCount == 1);
    assert(syncReport.at(1).firstStartMs == 500);
    assert(syncReport.at(1).offsetMs == 250);
    assert(!syncReport.at(2).present);
    assert(syncReport.at(2).clipCount == 0);

    const QJsonArray alignedMulticam = TimelineWidget::alignMulticamClipsByFirstStart(
        QJsonArray{
            QJsonObject{{"id", 1}, {"track", 0}, {"timelineStartMs", 250}},
            QJsonObject{{"id", 2}, {"track", 0}, {"timelineStartMs", 1250}},
            QJsonObject{{"id", 3}, {"track", 1}, {"timelineStartMs", 500}},
            QJsonObject{{"id", 4}, {"track", 1}, {"timelineStartMs", 1500}},
            QJsonObject{{"id", 5}, {"track", 2}, {"timelineStartMs", 700}}
        });
    assert(alignedMulticam.at(0).toObject().value("timelineStartMs").toInt() == 250);
    assert(alignedMulticam.at(1).toObject().value("timelineStartMs").toInt() == 1250);
    assert(alignedMulticam.at(2).toObject().value("timelineStartMs").toInt() == 250);
    assert(alignedMulticam.at(3).toObject().value("timelineStartMs").toInt() == 1250);
    assert(alignedMulticam.at(4).toObject().value("timelineStartMs").toInt() == 250);
    const QVector<qint64> audioOffsets{-100, 250, 0};
    const QJsonArray audioAligned = TimelineWidget::alignMulticamClipsByAudioOffsets(
        QJsonArray{
            QJsonObject{{"id", 11}, {"track", 0}, {"timelineStartMs", 500}},
            QJsonObject{{"id", 12}, {"track", 0}, {"timelineStartMs", 1500}},
            QJsonObject{{"id", 13}, {"track", 1}, {"timelineStartMs", 500}},
            QJsonObject{{"id", 14}, {"track", 1}, {"timelineStartMs", 1500}},
            QJsonObject{{"id", 15}, {"track", 2}, {"timelineStartMs", 500}}
        }, audioOffsets);
    assert(audioAligned.at(0).toObject().value("timelineStartMs").toInt() == 400);
    assert(audioAligned.at(1).toObject().value("timelineStartMs").toInt() == 1400);
    assert(audioAligned.at(2).toObject().value("timelineStartMs").toInt() == 750);
    assert(audioAligned.at(3).toObject().value("timelineStartMs").toInt() == 1750);
    assert(audioAligned.at(4).toObject().value("timelineStartMs").toInt() == 500);
    const QJsonArray audioClamped = TimelineWidget::alignMulticamClipsByAudioOffsets(
        QJsonArray{QJsonObject{{"track", 0}, {"timelineStartMs", 50}}},
        QVector<qint64>{-100, 0, 0});
    assert(audioClamped.at(0).toObject().value("timelineStartMs").toInt() == 0);
    // When a requested negative shift crosses zero, clamp the whole angle
    // equally so the gap between its clips is preserved.
    const QJsonArray spacingPreserved = TimelineWidget::alignMulticamClipsByAudioOffsets(
        QJsonArray{
            QJsonObject{{"track", 0}, {"timelineStartMs", 50}},
            QJsonObject{{"track", 0}, {"timelineStartMs", 1050}}
        }, QVector<qint64>{-100, 0, 0});
    assert(spacingPreserved.at(0).toObject().value("timelineStartMs").toInt() == 0);
    assert(spacingPreserved.at(1).toObject().value("timelineStartMs").toInt() == 1000);

    const QJsonArray alreadyAligned = TimelineWidget::alignMulticamClipsByFirstStart(
        QJsonArray{
            QJsonObject{{"track", 0}, {"timelineStartMs", 0}},
            QJsonObject{{"track", 1}, {"timelineStartMs", 0}}
        });
    assert((alreadyAligned == QJsonArray{
        QJsonObject{{"track", 0}, {"timelineStartMs", 0}},
        QJsonObject{{"track", 1}, {"timelineStartMs", 0}}
    }));

    const auto emptySyncReport =
        TimelineWidget::analyzeMulticamSynchronization(QJsonArray{});
    assert(!emptySyncReport.at(0).present
        && !emptySyncReport.at(1).present
        && !emptySyncReport.at(2).present);
    // Camera audio crossfades linearly over the angle-switch transition.
    assert(qAbs(TimelineWidget::multicamAudioCrossfadeGain(
        true, 0, 0, 1, 0, 180, false) - 0.0) < 0.001);
    assert(qAbs(TimelineWidget::multicamAudioCrossfadeGain(
        true, 1, 0, 1, 0, 180, false) - 1.0) < 0.001);
    assert(qAbs(TimelineWidget::multicamAudioCrossfadeGain(
        true, 0, 0, 1, 90, 180, false) - 0.5) < 0.001);
    assert(qAbs(TimelineWidget::multicamAudioCrossfadeGain(
        true, 1, 0, 1, 90, 180, false) - 0.5) < 0.001);
    assert(qAbs(TimelineWidget::multicamAudioCrossfadeGain(
        true, 0, 0, 1, 180, 180, false) - 1.0) < 0.001);
    assert(qAbs(TimelineWidget::multicamAudioCrossfadeGain(
        true, 1, 0, 1, 180, 180, false) - 0.0) < 0.001);
    assert(qAbs(TimelineWidget::multicamAudioCrossfadeGain(
        false, 0, 0, 1, 90, 180, false)) < 0.001);

    // Explicit clip-ID selection restores the exact clip and emits one selection update.
    TimelineWidget explicitSelectionTimeline;
    explicitSelectionTimeline.fromJson(QJsonArray{
        QJsonObject{{"id", 501}, {"path", "first.mp4"}, {"track", 0},
            {"timelineStartMs", 0}, {"durationMs", 2000}},
        QJsonObject{{"id", 502}, {"path", "second.mp4"}, {"track", 1},
            {"timelineStartMs", 0}, {"durationMs", 2000}}
    });
    int selectionSignalCount = 0;
    int lastSelectedId = -1;
    QObject::connect(&explicitSelectionTimeline, &TimelineWidget::clipSelectionChanged,
        [&selectionSignalCount, &lastSelectedId](int id, const QString &, int) {
            ++selectionSignalCount;
            lastSelectedId = id;
        });
    assert(explicitSelectionTimeline.selectClipById(502));
    TimelineWidget::ClipInfo explicitlySelectedClip;
    assert(explicitSelectionTimeline.selectedClipInfo(&explicitlySelectedClip));
    assert(explicitlySelectedClip.id == 502);
    assert(lastSelectedId == 502);
    assert(selectionSignalCount == 1);
    assert(!explicitSelectionTimeline.selectClipById(9999));
    assert(explicitSelectionTimeline.selectedClipInfo(&explicitlySelectedClip));
    assert(explicitlySelectedClip.id == 502);
    assert(selectionSignalCount == 1);

    // Ripple Trim must be atomic when a sync-locked destination track is locked.
    QJsonArray lockedRippleInput{
        QJsonObject{{"id", 991}, {"path", replacementPath}, {"track", 0},
            {"timelineStartMs", 0}, {"durationMs", 5000}},
        QJsonObject{{"id", 992}, {"path", replacementPath}, {"track", 0},
            {"timelineStartMs", 5000}, {"durationMs", 3000}},
        QJsonObject{{"id", 993}, {"path", replacementPath}, {"track", 1},
            {"timelineStartMs", 6000}, {"durationMs", 2000}}
    };
    TimelineWidget lockedRippleTimeline;
    lockedRippleTimeline.fromJson(lockedRippleInput);
    QJsonArray lockedRippleStates = lockedRippleTimeline.trackStatesToJson();
    QJsonObject lockedRippleSyncTrack = lockedRippleStates.at(1).toObject();
    lockedRippleSyncTrack.insert("syncLocked", true);
    lockedRippleSyncTrack.insert("locked", true);
    lockedRippleStates[1] = lockedRippleSyncTrack;
    lockedRippleTimeline.trackStatesFromJson(lockedRippleStates);
    const QJsonArray lockedRippleBefore = lockedRippleTimeline.toJson();
    assert(!lockedRippleTimeline.rippleTrimClip(991, 1000));
    assert(lockedRippleTimeline.toJson() == lockedRippleBefore);

    // Ripple Trim respects the source out-point and does not move later clips
    // when the requested extension cannot be satisfied.
    QJsonArray boundedRippleInput{
        QJsonObject{{"id", 994}, {"path", replacementPath}, {"track", 0},
            {"timelineStartMs", 0}, {"sourceInMs", 1000}, {"durationMs", 5000},
            {"durationKnown", true}, {"sourceDurationMs", 6000}},
        QJsonObject{{"id", 995}, {"path", replacementPath}, {"track", 0},
            {"timelineStartMs", 5000}, {"durationMs", 2000}}
    };
    TimelineWidget boundedRippleTimeline;
    boundedRippleTimeline.fromJson(boundedRippleInput);
    const QJsonArray boundedRippleBefore = boundedRippleTimeline.toJson();
    assert(!boundedRippleTimeline.rippleTrimClip(994, 1000));
    assert(boundedRippleTimeline.toJson() == boundedRippleBefore);

    // Shift-dragging the right edge invokes Ripple Trim and moves following clips.
    QJsonArray mouseRippleInput{
        QJsonObject{{"id", 996}, {"path", replacementPath}, {"track", 0},
            {"timelineStartMs", 0}, {"durationMs", 5000}},
        QJsonObject{{"id", 997}, {"path", replacementPath}, {"track", 0},
            {"timelineStartMs", 5000}, {"durationMs", 2000}}
    };
    TimelineWidget mouseRippleTimeline;
    mouseRippleTimeline.resize(1600, 300);
    mouseRippleTimeline.fromJson(mouseRippleInput);
    dragTimeline(mouseRippleTimeline, QPoint(540, 50), QPoint(620, 50),
        Qt::ShiftModifier);
    const QJsonArray mouseRippleResult = mouseRippleTimeline.toJson();
    assert(mouseRippleResult.at(0).toObject().value("durationMs").toInt() == 6000);
    assert(mouseRippleResult.at(1).toObject().value("timelineStartMs").toInt() == 6000);

    // A locked sync destination rejects a mouse Ripple Trim without partial edits.
    QJsonArray mouseLockedRippleInput{
        QJsonObject{{"id", 998}, {"path", replacementPath}, {"track", 0},
            {"timelineStartMs", 0}, {"durationMs", 5000}},
        QJsonObject{{"id", 999}, {"path", replacementPath}, {"track", 1},
            {"timelineStartMs", 6000}, {"durationMs", 2000}}
    };
    TimelineWidget mouseLockedRippleTimeline;
    mouseLockedRippleTimeline.resize(1600, 300);
    mouseLockedRippleTimeline.fromJson(mouseLockedRippleInput);
    QJsonArray mouseLockedRippleStates = mouseLockedRippleTimeline.trackStatesToJson();
    QJsonObject mouseLockedSyncTrack = mouseLockedRippleStates.at(1).toObject();
    mouseLockedSyncTrack.insert("syncLocked", true);
    mouseLockedSyncTrack.insert("locked", true);
    mouseLockedRippleStates[1] = mouseLockedSyncTrack;
    mouseLockedRippleTimeline.trackStatesFromJson(mouseLockedRippleStates);
    const QJsonArray mouseLockedRippleBefore = mouseLockedRippleTimeline.toJson();
    dragTimeline(mouseLockedRippleTimeline, QPoint(540, 50), QPoint(620, 50),
        Qt::ShiftModifier);
    assert(mouseLockedRippleTimeline.toJson() == mouseLockedRippleBefore);

    // Opacity keyframe interpolation belongs to the outgoing keyframe and survives project save/load.
    TimelineWidget perKeyframeInterpolation;
    perKeyframeInterpolation.fromJson(QJsonArray{QJsonObject{
        {"id", 610}, {"path", replacementPath}, {"track", 0},
        {"timelineStartMs", 0}, {"durationMs", 5000},
        {"opacityKeyframes", QJsonArray{
            QJsonObject{{"timeMs", 0}, {"value", 0}},
            QJsonObject{{"timeMs", 4000}, {"value", 100}}
        }}
    }});
    assert(perKeyframeInterpolation.setOpacityKeyframeInterpolation(
        610, 0, TimelineWidget::KeyframeInterpolation::EaseIn));
    assert(perKeyframeInterpolation.evaluatedOpacity(610, 2000) == 25);
    assert(perKeyframeInterpolation.setOpacityKeyframeInterpolation(
        610, 0, TimelineWidget::KeyframeInterpolation::Bezier, 0.42, 0.0, 0.58, 1.0));
    const double infiniteBezierValue = std::numeric_limits<double>::infinity();
    assert(!perKeyframeInterpolation.setOpacityKeyframeInterpolation(
        610, 0, TimelineWidget::KeyframeInterpolation::Bezier,
        0.42, invalidBezierValue, 0.58, 1.0));
    assert(!perKeyframeInterpolation.setOpacityKeyframeInterpolation(
        610, 0, TimelineWidget::KeyframeInterpolation::Bezier,
        0.42, 0.0, infiniteBezierValue, 1.0));
    // Extreme caller timestamps must clamp safely instead of overflowing signed subtraction.
    assert(perKeyframeInterpolation.evaluatedOpacity(610, std::numeric_limits<qint64>::min()) >= 0);
    assert(perKeyframeInterpolation.evaluatedOpacity(610, std::numeric_limits<qint64>::max()) <= 100);
    const QJsonArray perKeyframeSaved = perKeyframeInterpolation.toJson();
    TimelineWidget perKeyframeRestored;
    perKeyframeRestored.fromJson(perKeyframeSaved);
    assert(perKeyframeRestored.evaluatedOpacity(610, 2000)
        == perKeyframeInterpolation.evaluatedOpacity(610, 2000));
    const QJsonObject savedOpacityFrame = perKeyframeSaved.first().toObject()
        .value("opacityKeyframes").toArray().first().toObject();
    assert(savedOpacityFrame.value("interpolation").toInt() == 4);
    assert(qAbs(savedOpacityFrame.value("bezierX1").toDouble() - 0.42) < 0.0001);

    // Audio volume keyframe easing is stored on the outgoing keyframe and survives project restore.
    TimelineWidget easedAudio;
    easedAudio.fromJson(QJsonArray{QJsonObject{
        {"id", 612}, {"path", replacementPath}, {"track", 3},
        {"timelineStartMs", 0}, {"durationMs", 5000},
        {"audioVolumeKeyframes", QJsonArray{
            QJsonObject{{"timeMs", 0}, {"value", 0}},
            QJsonObject{{"timeMs", 4000}, {"value", 100}}
        }}
    }});
    assert(easedAudio.setAudioVolumeKeyframeInterpolation(
        612, 0, TimelineWidget::KeyframeInterpolation::EaseIn));
    assert(easedAudio.evaluatedAudioVolume(612, 2000) == 25);
    assert(easedAudio.setAudioVolumeKeyframeInterpolation(
        612, 0, TimelineWidget::KeyframeInterpolation::Bezier, 0.25, 0.0, 0.25, 1.0));
    const int easedMidpointVolume = easedAudio.evaluatedAudioVolume(612, 2000);
    assert(easedMidpointVolume > 50 && easedMidpointVolume < 100);
    const QJsonArray easedAudioSaved = easedAudio.toJson();
    TimelineWidget easedAudioRestored;
    easedAudioRestored.fromJson(easedAudioSaved);
    assert(easedAudioRestored.evaluatedAudioVolume(612, 2000)
        == easedAudio.evaluatedAudioVolume(612, 2000));
    const QJsonObject savedAudioFrame = easedAudioSaved.first().toObject()
        .value("audioVolumeKeyframes").toArray().first().toObject();
    assert(savedAudioFrame.value("interpolation").toInt() == 4);
    assert(qAbs(savedAudioFrame.value("bezierX1").toDouble() - 0.25) < 0.0001);
    int restoredAudioInterpolation = -1;
    double restoredAudioX1 = 0.0, restoredAudioY1 = 0.0;
    double restoredAudioX2 = 0.0, restoredAudioY2 = 0.0;
    assert(easedAudioRestored.audioVolumeKeyframeSettings(612, 0,
        &restoredAudioInterpolation, &restoredAudioX1, &restoredAudioY1,
        &restoredAudioX2, &restoredAudioY2));
    assert(restoredAudioInterpolation == 4);
    assert(qAbs(restoredAudioX1 - 0.25) < 0.0001);
    const auto playbackAudioClips = easedAudioRestored.clipsAtTimeOnTrack(2000, 3);
    assert(playbackAudioClips.size() == 1);
    assert(playbackAudioClips.first().audioVolumeAutomation.size() == 2);
    assert(playbackAudioClips.first().audioVolumeAutomation.first().interpolation == 4);
    assert(qAbs(playbackAudioClips.first().audioVolumeAutomation.first().bezierX1 - 0.25) < 0.0001);

    // Inspector timing updates keep timeline position and source range coherent.
    QJsonObject inspectorTimingItem{{"id", 600}, {"path", replacementPath}, {"track", 0},
        {"timelineStartMs", 0}, {"sourceInMs", 1000}, {"durationMs", 4000},
        {"durationKnown", true}, {"sourceDurationMs", 10000}, {"playbackRate", 2.0}};
    TimelineWidget inspectorTimingTimeline;
    inspectorTimingTimeline.fromJson(QJsonArray{inspectorTimingItem});
    assert(inspectorTimingTimeline.setClipTimingSettings(600, 2000, 2000, 3000));
    const QJsonObject inspectorTimingResult = inspectorTimingTimeline.toJson().at(0).toObject();
    assert(inspectorTimingResult.value("timelineStartMs").toInt() == 2000);
    assert(inspectorTimingResult.value("sourceInMs").toInt() == 2000);
    assert(inspectorTimingResult.value("durationMs").toInt() == 3000);
    assert(qRound64(inspectorTimingResult.value("sourceInMs").toInt()
        + inspectorTimingResult.value("durationMs").toInt()
            * inspectorTimingResult.value("playbackRate").toDouble()) == 8000);

    // Inspector timing rejects source ranges beyond the media duration atomically.
    const QJsonArray inspectorTimingBeforeInvalid = inspectorTimingTimeline.toJson();
    assert(!inspectorTimingTimeline.setClipTimingSettings(600, 3000, 7000, 2000));
    assert(inspectorTimingTimeline.toJson() == inspectorTimingBeforeInvalid);

    // Inspector timing cannot modify a locked track.
    QJsonArray inspectorTimingTrackStates = inspectorTimingTimeline.trackStatesToJson();
    QJsonObject inspectorTimingLockedTrack = inspectorTimingTrackStates.at(0).toObject();
    inspectorTimingLockedTrack.insert("locked", true);
    inspectorTimingTrackStates[0] = inspectorTimingLockedTrack;
    inspectorTimingTimeline.trackStatesFromJson(inspectorTimingTrackStates);
    const QJsonArray inspectorTimingBeforeLocked = inspectorTimingTimeline.toJson();
    assert(!inspectorTimingTimeline.setClipTimingSettings(600, 4000, 1000, 2000));
    assert(inspectorTimingTimeline.toJson() == inspectorTimingBeforeLocked);


    // Marker loading normalizes ordering and labels, deduplicates frame
    // positions, and rejects malformed or out-of-range timestamps.
    TimelineWidget normalizedMarkers;
    normalizedMarkers.setFrameRate(30, 1);
    normalizedMarkers.markersFromJson(QJsonArray{
        QJsonObject{{"timeMs", 3000}, {"label", " Later "}},
        QJsonObject{{"timeMs", 1000}, {"label", "   "}},
        QJsonObject{{"timeMs", 1001}, {"label", "Duplicate frame"}},
        QJsonObject{{"timeMs", 2000}, {"label", "  Middle  "}},
        QJsonObject{{"timeMs", -1}, {"label", "Negative"}},
        QJsonObject{{"timeMs", "not-a-time"}, {"label", "Invalid"}},
        QJsonObject{{"timeMs", 9.223372036854776e18}, {"label", "Overflow"}}
    });
    const QJsonArray normalizedMarkerData = normalizedMarkers.markersToJson();
    assert(normalizedMarkerData.size() == 3);
    assert(normalizedMarkerData.at(0).toObject().value("timeMs").toDouble() == 1000.0);
    assert(normalizedMarkerData.at(0).toObject().value("label").toString() == "Marker 1");
    assert(normalizedMarkerData.at(1).toObject().value("timeMs").toDouble() == 2000.0);
    assert(normalizedMarkerData.at(1).toObject().value("label").toString() == "Middle");
    assert(normalizedMarkerData.at(2).toObject().value("timeMs").toDouble() == 3000.0);
    assert(normalizedMarkerData.at(2).toObject().value("label").toString() == "Later");

    // Editing tools: the razor cuts at the pointer without moving the playhead,
    // and a single-purpose tool never moves a clip.
    {
        TimelineWidget timeline;
        timeline.resize(1400, 320);
        timeline.fromJson(QJsonArray{QJsonObject{{"id", 1}, {"path", "a.mp4"}, {"track", 0},
            {"timelineStartMs", 0}, {"sourceInMs", 0}, {"durationMs", 10000}}});
        const auto send = [&timeline](QEvent::Type type, const QPointF &pos) {
            QMouseEvent event(type, pos, pos, Qt::LeftButton,
                type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(&timeline, &event);
        };
        timeline.setTool(TimelineWidget::Tool::Razor);
        send(QEvent::MouseButtonPress, QPointF(500, 60));
        send(QEvent::MouseButtonRelease, QPointF(500, 60));
        assert(timeline.toJson().size() == 2);
        assert(timeline.playheadMs() == 0);
        timeline.setTool(TimelineWidget::Tool::Ripple);
        const QJsonArray before = timeline.toJson();
        send(QEvent::MouseButtonPress, QPointF(300, 60));
        send(QEvent::MouseMove, QPointF(380, 60));
        send(QEvent::MouseButtonRelease, QPointF(380, 60));
        assert(timeline.toJson() == before);
    }

    // Cutting keeps animation and fades as they were: values continue across
    // the cut and fades stay on the outer edges.
    {
        TimelineWidget timeline;
        timeline.addClip("a.mp4", -1, -1, 0, 10000, 10000);
        const int id = timeline.selectedClipId();
        assert(timeline.addOpacityKeyframe(id, 0, 0));
        assert(timeline.addOpacityKeyframe(id, 10000, 100));
        assert(timeline.setClipAudioSettings(id, 100, 1000, 2000));
        timeline.setPlayheadMs(4000);
        assert(timeline.splitSelectedClipAtPlayhead());
        const int rightId = timeline.selectedClipId();
        assert(timeline.evaluatedOpacity(id, 2000) == 20);
        assert(timeline.evaluatedOpacity(id, 4000) == 40);
        assert(timeline.evaluatedOpacity(rightId, 4000) == 40);
        assert(timeline.evaluatedOpacity(rightId, 7000) == 70);
        TimelineWidget::ClipInfo left, right;
        assert(timeline.selectedClipInfo(&right));
        assert(timeline.selectClipById(id) && timeline.selectedClipInfo(&left));
        assert(left.fadeInMs == 1000 && left.fadeOutMs == 0);
        assert(right.fadeInMs == 0 && right.fadeOutMs == 2000);
    }

    // In/out marks: crossing marks drop the older one, and a marked part
    // lands on the timeline with that source offset and length.
    {
        SourceRange range;
        range.markIn(2000);
        range.markOut(5000);
        assert(range.lengthMs(10000) == 3000);
        range.markIn(6000);
        assert(range.outMs == -1 && range.lengthMs(10000) == 4000);
        range.markOut(1000);
        assert(range.inMs == -1 && range.startMs() == 0 && range.lengthMs(10000) == 1000);

        TimelineWidget timeline;
        timeline.addClip("a.mp4", -1, -1, 2000, 3000, 10000);
        const QJsonObject clip = timeline.toJson().at(0).toObject();
        assert(clip.value("sourceInMs").toDouble() == 2000);
        assert(clip.value("durationMs").toDouble() == 3000);
    }

    // Image thumbnails are available at once, preserve aspect ratio, and
    // refresh when media is replaced at the same path.
    {
        QTemporaryDir directory;
        const QString path = directory.filePath("still.png");
        QImage image(400, 400, QImage::Format_RGB32);
        image.fill(Qt::red);
        assert(image.save(path));
        assert(ThumbnailCache::instance().thumbnail(path).size() == QSize(54, 54));

        QImage replacement(800, 400, QImage::Format_RGB32);
        replacement.fill(Qt::blue);
        assert(replacement.save(path, "PNG"));
        assert(ThumbnailCache::instance().thumbnail(path).size() == QSize(96, 48));

        assert(QFile::remove(path));
        assert(ThumbnailCache::instance().thumbnail(path).isNull());
    }

    return 0;
}
