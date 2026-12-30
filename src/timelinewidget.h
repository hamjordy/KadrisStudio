#pragma once

#include "frame_timebase.h"

#include <QJsonArray>
#include <QPoint>
#include <QPointF>
#include <QRect>
#include <QSet>
#include <QStringList>
#include <QVector>
#include <QWidget>

class QDragEnterEvent;
class QDragMoveEvent;
class QDropEvent;
class QKeyEvent;
class QMouseEvent;
class QWheelEvent;
class QPaintEvent;

class TimelineWidget final : public QWidget
{
    Q_OBJECT

public:
    explicit TimelineWidget(QWidget *parent = nullptr);

    enum class Tool { Select, Razor, Ripple, Rolling, RateStretch, Slip, Slide };
    void setTool(Tool tool) { m_tool = tool; unsetCursor(); }
    Tool tool() const { return m_tool; }

    enum class KeyframeInterpolation { Linear = 0, EaseIn = 1, EaseOut = 2, EaseInOut = 3, Bezier = 4 };
    bool setClipKeyframeInterpolation(int clipId, KeyframeInterpolation interpolation);
    bool setClipBezierControlPoints(int clipId, double x1, double y1, double x2, double y2);
    bool setOpacityKeyframeInterpolation(int clipId, qint64 timelineTimeMs, KeyframeInterpolation interpolation,
                                         double x1 = 0.25, double y1 = 0.1,
                                         double x2 = 0.25, double y2 = 1.0);

    struct AudioVolumeKeyframeInfo {
        qint64 timeMs = 0;
        double value = 100.0;
        int interpolation = 0;
        double bezierX1 = 0.25, bezierY1 = 0.1, bezierX2 = 0.25, bezierY2 = 1.0;
    };

    static qint64 saturatingAdd(qint64 left, qint64 right);
    static qint64 absoluteTimeDifference(qint64 left, qint64 right);

    static double evaluateKeyframeInterpolation(double t, int mode,
        double x1 = 0.25, double y1 = 0.1, double x2 = 0.25, double y2 = 1.0);

    struct ClipInfo {
        int id = -1;
        QString path;
        int track = 0;
        qint64 timelineStartMs = 0;
        qint64 sourceInMs = 0;
        qint64 durationMs = 0;
        qint64 sourceDurationMs = 0;
        double playbackRate = 1.0;
        bool durationKnown = false;
        bool nestedSequence = false;
        bool nestedContent = false;
        bool multicamSource = false;
        int nestedTrack = -1;
        QString nestedName;
        int brightness = 0, contrast = 0, saturation = 100;
        int keyframeInterpolation = 0;
        double bezierX1 = 0.25, bezierY1 = 0.1, bezierX2 = 0.25, bezierY2 = 1.0;
        int shadows = 0, midtones = 0, highlights = 0;
        int redCurve = 0, greenCurve = 0, blueCurve = 0;
        int keyframeCount = 0;
        int scale = 100, positionX = 0, positionY = 0;
        int opacity = 100;
        int blur = 0, sharpen = 0, vignette = 0;
        int blendMode = 0;
        int audioVolume = 100;
        bool audioMuted = false;
        QVector<QPointF> audioVolumeKeyframes;
        QVector<AudioVolumeKeyframeInfo> audioVolumeAutomation;
        QVector<QPointF> saturationKeyframes;
        bool nestedTrackMuted = false;
        QVector<float> waveformPeaks;
        QJsonArray nestedClips;
        QJsonArray nestedTrackStates;
        int fadeInMs = 0, fadeOutMs = 0;
        int videoTransitionInMs = 0, videoTransitionOutMs = 0;
    };

    // A positive rangeMs adds only that part of the source, starting at sourceInMs.
    void addClip(const QString &path, int targetTrack = -1, qint64 timelineStartMs = -1,
                 qint64 sourceInMs = 0, qint64 rangeMs = 0, qint64 sourceDurationMs = 0);
    void setFrameRate(int numerator, int denominator);
    int frameRateNumerator() const;
    int frameRateDenominator() const;
    int replaceMediaPath(const QString &oldPath, const QString &newPath);
    void zoomIn();
    void zoomOut();
    void resetZoom();
    void setSnappingEnabled(bool enabled);
    bool isSnappingEnabled() const;
    void addMarker();
    void removeNearestMarker();
    bool removeMarkerAtTime(qint64 timeMs);
    bool isTrackLocked(int track) const;
    bool isTrackMuted(int track) const;
    bool isTrackTargeted(int track) const;
    bool isTrackSyncLocked(int track) const;
    QString trackGroup(int track) const;
    void setTrackGroup(int track, const QString &groupName);
    QJsonArray trackStatesToJson() const;
    void trackStatesFromJson(const QJsonArray &states);
    void goToNextMarker();
    void goToPreviousMarker();
    QJsonArray markersToJson() const;
    void markersFromJson(const QJsonArray &markers);
    void clearClips();
    bool clipAtTime(qint64 positionMs, ClipInfo *clip) const;
    int selectedClipId() const;
    bool selectClipById(int clipId);
    bool selectedClipInfo(ClipInfo *clip) const;
    bool copySelectedClipAttributes();
    bool pasteClipAttributesToSelectedClips();
    bool hasCopiedClipAttributes() const;
    bool setClipTimingSettings(int clipId, qint64 timelineStartMs, qint64 sourceInMs, qint64 durationMs);
    bool setClipColorSettings(int clipId, int brightness, int contrast, int saturation,
                              int shadows, int midtones, int highlights,
                              int redCurve, int greenCurve, int blueCurve);
    bool addBrightnessKeyframe(int clipId, qint64 timelineTimeMs, int value);
    bool addContrastKeyframe(int clipId, qint64 timelineTimeMs, int value);
    bool addSaturationKeyframe(int clipId, qint64 timelineTimeMs, int value);
    bool setClipTransformSettings(int clipId, int scale, int positionX, int positionY);
    bool setClipOpacity(int clipId, int opacity);
    bool setClipImageEffects(int clipId, int blur, int sharpen, int vignette);
    bool setClipBlendMode(int clipId, int blendMode);
    bool setClipAudioSettings(int clipId, int volume, int fadeInMs, int fadeOutMs);
    bool applyCrossDissolveToSelectedClips();
    bool setClipAudioMuted(int clipId, bool muted);
    bool addAudioVolumeKeyframe(int clipId, qint64 timelineTimeMs, int volume);
    bool setAudioVolumeKeyframeInterpolation(int clipId, qint64 timelineTimeMs,
        KeyframeInterpolation interpolation, double x1 = 0.25, double y1 = 0.1,
        double x2 = 0.25, double y2 = 1.0);
    bool audioVolumeKeyframeSettings(int clipId, qint64 timelineTimeMs,
        int *interpolation, double *x1, double *y1, double *x2, double *y2) const;
    bool removeAudioVolumeKeyframeAt(int clipId, qint64 timelineTimeMs);
    int audioVolumeKeyframeCount(int clipId) const;
    int evaluatedAudioVolume(int clipId, qint64 timelineTimeMs) const;
    bool addOpacityKeyframe(int clipId, qint64 timelineTimeMs, int opacity);
    bool removeOpacityKeyframeAt(int clipId, qint64 timelineTimeMs);
    int opacityKeyframeCount(int clipId) const;
    int evaluatedOpacity(int clipId, qint64 timelineTimeMs) const;
    bool addTransformKeyframe(int clipId, qint64 timelineTimeMs, int scale, int positionX, int positionY);
    bool setTransformKeyframeInterpolation(int clipId, qint64 timelineTimeMs,
        KeyframeInterpolation interpolation, double x1 = 0.25, double y1 = 0.1,
        double x2 = 0.25, double y2 = 1.0);
    bool transformKeyframeSettings(int clipId, qint64 timelineTimeMs,
        int *interpolation, double *x1, double *y1, double *x2, double *y2) const;
    bool removeTransformKeyframeAt(int clipId, qint64 timelineTimeMs);
    int transformKeyframeCount(int clipId) const;
    void evaluatedTransform(int clipId, qint64 timelineTimeMs, int *scale, int *positionX, int *positionY) const;
    bool removeBrightnessKeyframeAt(int clipId, qint64 timelineTimeMs);
    bool removeContrastKeyframeAt(int clipId, qint64 timelineTimeMs);
    bool removeSaturationKeyframeAt(int clipId, qint64 timelineTimeMs);
    int brightnessKeyframeCount(int clipId) const;
    int contrastKeyframeCount(int clipId) const;
    int saturationKeyframeCount(int clipId) const;
    int evaluatedBrightness(int clipId, qint64 timelineTimeMs) const;
    int evaluatedContrast(int clipId, qint64 timelineTimeMs) const;
    int evaluatedSaturation(int clipId, qint64 timelineTimeMs) const;
    bool clipAtTimeOnTrack(qint64 positionMs, int track, ClipInfo *clip) const;
    QVector<ClipInfo> clipsAtTimeOnTrack(qint64 positionMs, int track) const;
    bool nextVideoClipAtOrAfter(qint64 positionMs, ClipInfo *clip) const;
    qint64 sequenceDurationMs() const;
    qint64 playheadMs() const;
    void setPlayheadMs(qint64 positionMs, bool notify = false);
    bool splitSelectedClipAtPlayhead();
    int splitAllClipsAtPlayhead();
    bool deleteSelectedClip();
    bool duplicateSelectedClip();
    bool nestSelectedClips(const QString &name, bool multicamSource = false);
    bool createMulticamSource(const QString &name);
    static bool isMulticamAngleVisible(bool multicamSource, int nestedTrack, int activeAngle)
    {
        return !multicamSource || nestedTrack == qBound(0, activeAngle, 2);
    }
    static bool isMulticamAudioAngleActive(bool multicamSource, int nestedTrack,
        int activeAngle, bool clipMuted)
    {
        return multicamSource && !clipMuted
            && nestedTrack == qBound(0, activeAngle, 2);
    }
    static double multicamAudioCrossfadeGain(bool multicamSource, int nestedTrack,
        int activeAngle, int previousAngle, qint64 elapsedMs, qint64 durationMs,
        bool clipMuted)
    {
        if (!multicamSource || clipMuted || nestedTrack < 0 || nestedTrack > 2)
            return 0.0;
        const int active = qBound(0, activeAngle, 2);
        if (previousAngle < 0 || previousAngle > 2 || previousAngle == active
            || durationMs <= 0 || elapsedMs >= durationMs)
            return nestedTrack == active ? 1.0 : 0.0;
        const double progress = qBound(0.0,
            static_cast<double>(elapsedMs) / static_cast<double>(durationMs), 1.0);
        if (nestedTrack == active) return progress;
        if (nestedTrack == previousAngle) return 1.0 - progress;
        return 0.0;
    }
    static bool hasMultipleVideoAngles(const QVector<int> &selectedTracks)
    {
        int videoAngles = 0;
        for (int track : selectedTracks)
            if (track >= 0 && track < 3) ++videoAngles;
        return videoAngles >= 2;
    }
    struct MulticamAngleSyncInfo {
        bool present = false;
        qint64 firstStartMs = 0;
        qint64 offsetMs = 0;
        int clipCount = 0;
    };
    static QVector<MulticamAngleSyncInfo> analyzeMulticamSynchronization(
        const QJsonArray &nestedClips);
    static QJsonArray alignMulticamClipsByFirstStart(const QJsonArray &nestedClips);
    static QJsonArray alignMulticamClipsByAudioOffsets(
        const QJsonArray &nestedClips, const QVector<qint64> &trackOffsetsMs);
    bool alignSelectedMulticamByFirstClip();
    bool alignSelectedMulticamByAudioOffsets(const QVector<qint64> &trackOffsetsMs);
    bool renameSelectedNestedSequence(const QString &name);
    bool unnestSelectedClip();
    bool rippleDeleteSelectedClip();
    bool nudgeSelectedClip(int frameDirection);
    bool slipClip(int clipId, qint64 deltaMs);
    bool slideClip(int clipId, qint64 deltaMs);
    bool rateStretchClip(int clipId, qint64 newDurationMs);
    bool rollEditClip(int clipId, qint64 deltaMs);
    bool rippleTrimClip(int clipId, qint64 deltaMs);
    bool trimClipIn(int clipId, qint64 deltaMs);
    bool trimClipOut(int clipId, qint64 deltaMs);
    QJsonArray toJson() const;
    void fromJson(const QJsonArray &clips);

signals:
    void clipActivated(const QString &path);
    void clipSelectionChanged(int clipId, const QString &path, int track);
    void playheadChanged(qint64 positionMs);
    void timelineEdited();
    void markersChanged();
    void trackStateChanged(int track);
    void nestedSequenceDoubleClicked(int clipId);

protected:
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    struct Keyframe {
        qint64 timeMs = 0;
        double value = 0.0;
        KeyframeInterpolation interpolation = KeyframeInterpolation::Linear;
        double bezierX1 = 0.25, bezierY1 = 0.1, bezierX2 = 0.25, bezierY2 = 1.0;
    };

    struct Clip {
        int id = 0;
        QString path;
        int track = 0;
        qint64 timelineStartMs = 0;
        qint64 sourceInMs = 0;
        qint64 durationMs = 5000;
        qint64 sourceDurationMs = 0;
        double playbackRate = 1.0;
        bool durationKnown = false;
        bool nestedSequence = false;
        bool multicamSource = false;
        QString nestedName;
        int brightness = 0, contrast = 0, saturation = 100;
        KeyframeInterpolation keyframeInterpolation = KeyframeInterpolation::Linear;
        double bezierX1 = 0.25, bezierY1 = 0.1, bezierX2 = 0.25, bezierY2 = 1.0;
        int shadows = 0, midtones = 0, highlights = 0;
        int redCurve = 0, greenCurve = 0, blueCurve = 0;
        QVector<Keyframe> brightnessKeyframes;
        QVector<Keyframe> contrastKeyframes;
        QVector<Keyframe> saturationKeyframes;
        int opacity = 100;
        int blur = 0, sharpen = 0, vignette = 0;
        int blendMode = 0;
        int audioVolume = 100;
        bool audioMuted = false;
        QVector<float> waveformPeaks;
        QJsonArray nestedClips;
        QJsonArray nestedTrackStates;
        int fadeInMs = 0, fadeOutMs = 0;
        int videoTransitionInMs = 0, videoTransitionOutMs = 0;
        QVector<Keyframe> audioVolumeKeyframes;
        QVector<Keyframe> opacityKeyframes;
        struct TransformKeyframe {
            qint64 timeMs = 0;
            double scale = 100.0;
            double x = 0.0;
            double y = 0.0;
            KeyframeInterpolation interpolation = KeyframeInterpolation::Linear;
            double bezierX1 = 0.25, bezierY1 = 0.1, bezierX2 = 0.25, bezierY2 = 1.0;
        };
        int scale = 100, positionX = 0, positionY = 0;
        QVector<TransformKeyframe> transformKeyframes;
    };

    enum class DragMode { None, Move, TrimLeft, RollTrimLeft, TrimRight, RippleTrimRight, RollTrimRight, Slip, Slide, RateStretchRight, MoveKeyframe };
    enum class KeyframeProperty { None, Brightness, Contrast, Saturation, Opacity, Transform, AudioVolume };

    // Divides keyframes, fades and transitions between the two halves of a cut.
    static void divideAtCut(Clip &left, Clip &right, qint64 cutMs);
    QRect clipRect(int index) const;
    int clipIndexAt(const QPoint &position) const;
    int trackAt(int y) const;
    qint64 timeAt(int x) const;
    qint64 snapDropTime(qint64 timeMs, int track) const;
    void updateCanvasSize();
    void probeMediaDuration(int clipId, const QString &path);
    void addDroppedFilesSequentially(const QStringList &paths, int targetTrack,
                                     qint64 startMs, int index = 0);
    int indexForClipId(int clipId) const;
    QString formatTime(qint64 milliseconds) const;
    qint64 frameDurationMs() const;

    struct Marker { qint64 timeMs = 0; QString label; };
    QVector<Clip> m_clips;
    QVector<Marker> m_markers;
    bool m_trackLocked[5] = {false, false, false, false, false};
    bool m_trackMuted[5] = {false, false, false, false, false};
    bool m_trackTargeted[5] = {true, true, true, true, true};
    bool m_trackSyncLocked[5] = {false, false, false, false, false};
    QString m_trackGroups[5];
    int m_selectedClip = -1;
    int m_nextClipId = 1;
    qint64 m_playheadMs = 0;
    int m_pixelsPerSecond = 80;
    bool m_snappingEnabled = true;
    FrameTimebase m_timebase;

    Tool m_tool = Tool::Select;
    DragMode m_dragMode = DragMode::None;
    KeyframeProperty m_dragKeyframeProperty = KeyframeProperty::None;
    qint64 m_dragKeyframeTimeMs = -1;
    QPoint m_dragOrigin;
    Clip m_dragSnapshot;
    Clip m_rollPartnerSnapshot;
    Clip m_slidePreviousSnapshot;
    Clip m_slideNextSnapshot;
    Clip m_clipAttributesClipboard;
    bool m_hasClipAttributesClipboard = false;
    QSet<int> m_selectedClipIds;
    QVector<Clip> m_dragGroupSnapshot;
};
