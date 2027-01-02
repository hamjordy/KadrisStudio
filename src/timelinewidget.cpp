#include "timelinewidget.h"
#include "thumbnail_cache.h"
#include "language_settings.h"

#include <QApplication>

static QString timelineText(const QString &source)
{
    const QString language = qApp ? qApp->property("kadrisLanguage").toString() : QStringLiteral("en");
    return KadrisLanguage::uiText(language, source);
}

static qint64 positiveTimeMagnitude(qint64 value)
{
    return value == std::numeric_limits<qint64>::min()
        ? std::numeric_limits<qint64>::max() : -value;
}

static bool safeTimelineTime(double value, qint64 *time)
{
    // Keep the upper bound exclusive because double rounds qint64 max to 2^63.
    constexpr double kUpperExclusive = 9223372036854775808.0;
    constexpr double kLowerInclusive = -9223372036854775808.0;
    if (!time || !std::isfinite(value) || value < kLowerInclusive
        || value >= kUpperExclusive) return false;
    *time = static_cast<qint64>(value);
    return true;
}

static qint64 saturatingRoundedScale(qint64 value, double scale)
{
    if (!std::isfinite(scale)) return 0;
    const double scaled = static_cast<double>(value) * scale;
    constexpr double kUpperExclusive = 9223372036854775808.0;
    constexpr double kLowerInclusive = -9223372036854775808.0;
    if (!std::isfinite(scaled) || scaled >= kUpperExclusive)
        return std::numeric_limits<qint64>::max();
    if (scaled <= kLowerInclusive)
        return std::numeric_limits<qint64>::min();
    return static_cast<qint64>(std::round(scaled));
}

static qint64 saturatingTimeDifference(qint64 value, qint64 origin)
{
    if (origin > 0 && value < std::numeric_limits<qint64>::min() + origin)
        return std::numeric_limits<qint64>::min();
    if (origin < 0 && value > std::numeric_limits<qint64>::max() + origin)
        return std::numeric_limits<qint64>::max();
    return value - origin;
}

static qint64 nonNegativeTimeDifference(qint64 value, qint64 origin)
{
    if (value <= origin) return 0;
    if (origin < 0 && value > std::numeric_limits<qint64>::max() + origin)
        return std::numeric_limits<qint64>::max();
    return value - origin;
}

qint64 TimelineWidget::absoluteTimeDifference(qint64 left, qint64 right)
{
    return left >= right
        ? nonNegativeTimeDifference(left, right)
        : nonNegativeTimeDifference(right, left);
}

static double cubicBezier(double p1, double p2, double t)
{
    const double inverse = 1.0 - t;
    return 3.0 * inverse * inverse * t * p1
        + 3.0 * inverse * t * t * p2 + t * t * t;
}

static double applyKeyframeInterpolation(double t, int mode,
    double x1 = 0.25, double y1 = 0.1, double x2 = 0.25, double y2 = 1.0)
{
    t = qBound(0.0, t, 1.0);
    switch (mode) {
    case 1: return t * t;
    case 2: return 1.0 - (1.0 - t) * (1.0 - t);
    case 3: return t * t * (3.0 - 2.0 * t);
    case 4: {
        double low = 0.0, high = 1.0, parameter = t;
        for (int i = 0; i < 24; ++i) {
            parameter = (low + high) * 0.5;
            if (cubicBezier(x1, x2, parameter) < t) low = parameter;
            else high = parameter;
        }
        return cubicBezier(y1, y2, parameter);
    }
    default: return t;
    }
}
#include "frame_timebase.h"

#include <QFile>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QMimeData>
#include <QtEndian>
#include <cstring>
#include <QInputDialog>
#include <QLineEdit>
#include <QJsonObject>
#include <QKeyEvent>
#include <QMediaPlayer>
#include <QMouseEvent>

qint64 TimelineWidget::saturatingAdd(qint64 left, qint64 right)
{
    if (right > 0 && left > std::numeric_limits<qint64>::max() - right)
        return std::numeric_limits<qint64>::max();
    if (right < 0 && left < std::numeric_limits<qint64>::min() - right)
        return std::numeric_limits<qint64>::min();
    return left + right;
}

double TimelineWidget::evaluateKeyframeInterpolation(double t, int mode,
    double x1, double y1, double x2, double y2)
{
    return applyKeyframeInterpolation(t, mode, x1, y1, x2, y2);
}

#include <QPainter>
#include <QScrollArea>
#include <QScrollBar>
#include <QWheelEvent>
#include <QSizePolicy>
#include <QStringList>
#include <limits>
#include <memory>
#include <algorithm>
#include <functional>
#include <QTimer>
#include <QUrl>

#include <cmath>

namespace {
constexpr int kHeaderHeight = 34;
constexpr int kTrackLabelWidth = 126;
constexpr int kTrackTop = 44;
constexpr int kTrackHeight = 34;
constexpr int kTrackGap = 7;
constexpr int kTimelineStartX = 142;
constexpr int kClipMinimumWidth = 18;
constexpr qint64 kDefaultClipDurationMs = 5000;
constexpr qint64 kMinimumClipDurationMs = 250;
constexpr int kTrimHandleWidth = 8;
constexpr int kTrackCount = 5;

// Drops anywhere in the timeline work area are assigned to the nearest track.
// This includes the track-name gutter and the narrow gaps between tracks.
int trackAtDropY(int y, int canvasHeight)
{
    if (y < kHeaderHeight || y >= canvasHeight) return -1;
    const int firstCenter = kTrackTop + kTrackHeight / 2;
    const int lastCenter = kTrackTop + (kTrackCount - 1) * (kTrackHeight + kTrackGap)
        + kTrackHeight / 2;
    const int clampedY = qBound(firstCenter, y, lastCenter);
    const int stride = kTrackHeight + kTrackGap;
    return qBound(0, qRound(static_cast<double>(clampedY - firstCenter) / stride),
                  kTrackCount - 1);
}

QVector<float> readWaveformPeaks(const QString &path)
{
    QVector<float> peaks;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return peaks;
    // Read only the RIFF header and chunk metadata first. Avoid loading an
    // entire multi-gigabyte WAV into memory just to build a small thumbnail.
    QByteArray header = file.read(12);
    if (header.size() != 12 || header.left(4) != "RIFF"
        || header.mid(8, 4) != "WAVE") return peaks;

    quint16 format = 0, channels = 0, bitsPerSample = 0, blockAlign = 0;
    qint64 dataOffset = -1;
    qint64 dataSize = 0;
    while (!file.atEnd()) {
        const QByteArray chunkHeader = file.read(8);
        if (chunkHeader.size() != 8) break;
        const quint32 chunkSize = qFromLittleEndian<quint32>(
            reinterpret_cast<const uchar *>(chunkHeader.constData() + 4));
        const qint64 payload = file.pos();
        if (chunkHeader.left(4) == "fmt " && chunkSize >= 16) {
            const QByteArray fmt = file.read(16);
            if (fmt.size() != 16) return peaks;
            format = qFromLittleEndian<quint16>(
                reinterpret_cast<const uchar *>(fmt.constData()));
            channels = qFromLittleEndian<quint16>(
                reinterpret_cast<const uchar *>(fmt.constData() + 2));
            blockAlign = qFromLittleEndian<quint16>(
                reinterpret_cast<const uchar *>(fmt.constData() + 12));
            bitsPerSample = qFromLittleEndian<quint16>(
                reinterpret_cast<const uchar *>(fmt.constData() + 14));
        } else if (chunkHeader.left(4) == "data") {
            dataOffset = payload;
            dataSize = chunkSize;
            break;
        }
        const qint64 nextChunk = payload + chunkSize + (chunkSize & 1u);
        if (nextChunk < payload || !file.seek(nextChunk)) break;
    }

    if (dataOffset < 0 || dataSize <= 0 || channels == 0 || blockAlign == 0
        || (format != 1 && format != 3)
        || (bitsPerSample != 8 && bitsPerSample != 16
            && bitsPerSample != 24 && bitsPerSample != 32)
        || (format == 3 && bitsPerSample != 32)) return peaks;

    const int bytesPerSample = bitsPerSample / 8;
    if (blockAlign < channels * bytesPerSample) return peaks;
    dataSize = qMin<qint64>(dataSize, file.size() - dataOffset);
    const qint64 frameCount = dataSize / blockAlign;
    if (frameCount <= 0 || !file.seek(dataOffset)) return peaks;
    const int bucketCount = static_cast<int>(qMin<qint64>(1600, frameCount));
    peaks.fill(0.0f, bucketCount);
    QByteArray frameBuffer;

    for (qint64 frame = 0; frame < frameCount; ++frame) {
        if (frameBuffer.size() != blockAlign) frameBuffer.resize(blockAlign);
        if (file.read(frameBuffer.data(), blockAlign) != blockAlign) break;
        const auto *frameData = reinterpret_cast<const uchar *>(frameBuffer.constData());
        float framePeak = 0.0f;
        for (quint16 channel = 0; channel < channels; ++channel) {
            const uchar *sample = frameData + channel * bytesPerSample;
            double value = 0.0;
            if (format == 3) {
                float decoded = 0.0f;
                std::memcpy(&decoded, sample, sizeof(float));
                value = std::isfinite(decoded) ? decoded : 0.0;
            } else if (bitsPerSample == 8) {
                value = (static_cast<int>(sample[0]) - 128) / 128.0;
            } else if (bitsPerSample == 16) {
                value = qFromLittleEndian<qint16>(sample) / 32768.0;
            } else if (bitsPerSample == 24) {
                qint32 decoded = static_cast<qint32>(sample[0])
                    | (static_cast<qint32>(sample[1]) << 8)
                    | (static_cast<qint32>(sample[2]) << 16);
                if (decoded & 0x800000) decoded |= static_cast<qint32>(0xff000000);
                value = decoded / 8388608.0;
            } else {
                value = qFromLittleEndian<qint32>(sample) / 2147483648.0;
            }
            framePeak = qMax(framePeak, static_cast<float>(qBound(0.0, std::abs(value), 1.0)));
        }
        const int bucket = static_cast<int>(
            (static_cast<long double>(frame) * bucketCount) / frameCount);
        if (bucket < bucketCount)
            peaks[bucket] = qMax(peaks.at(bucket), framePeak);
    }
    return peaks;
}

}

TimelineWidget::TimelineWidget(QWidget *parent) : QWidget(parent)
{
    connect(&ThumbnailCache::instance(), &ThumbnailCache::ready, this,
            [this]() { update(); });
    setObjectName("timelineCanvas");
    setMinimumSize(760, 270);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setMouseTracking(true);
    setAcceptDrops(true);
    setToolTip(timelineText("Ctrl+= = zoom in; Ctrl+- = zoom out; Ctrl+0 = reset zoom; Ctrl+A = select all; Ctrl+Shift+A = deselect; Ctrl+D = duplicate; Ctrl+K = split; Shift+Delete = ripple delete; Ctrl+Alt + drag = Slip Edit; Alt+Shift + drag = Slide Edit; Ctrl+Shift + drag edge = Rate Stretch; Alt + drag edge = Rolling Edit; track controls: T = target, L = lock, S = sync lock, M = mute"));
    setFocusPolicy(Qt::StrongFocus);
}

void TimelineWidget::setFrameRate(int numerator, int denominator)
{
    m_timebase = FrameTimebase(numerator, denominator);
    m_playheadMs = m_timebase.snapMilliseconds(m_playheadMs);
    update();
}

int TimelineWidget::frameRateNumerator() const
{
    return static_cast<int>(m_timebase.fpsNumerator());
}

int TimelineWidget::frameRateDenominator() const
{
    return static_cast<int>(m_timebase.fpsDenominator());
}

qint64 TimelineWidget::frameDurationMs() const
{
    return m_timebase.frameToMilliseconds(1);
}

int TimelineWidget::replaceMediaPath(const QString &oldPath, const QString &newPath)
{
    if (oldPath.isEmpty() || newPath.isEmpty() || oldPath == newPath
        || !QFileInfo(newPath).isFile()) return 0;

    int replaced = 0;
    auto replaceNestedPaths = [&oldPath, &newPath, &replaced](
        auto &&self, QJsonArray &nestedClips) -> void {
        for (int i = 0; i < nestedClips.size(); ++i) {
            if (!nestedClips.at(i).isObject()) continue;
            QJsonObject nestedClip = nestedClips.at(i).toObject();
            if (nestedClip.value("path").toString() == oldPath) {
                nestedClip.insert("path", newPath);
                ++replaced;
            }
            QJsonArray children = nestedClip.value("nestedClips").toArray();
            if (!children.isEmpty()) {
                self(self, children);
                nestedClip.insert("nestedClips", children);
            }
            nestedClips.replace(i, nestedClip);
        }
    };

    for (Clip &clip : m_clips) {
        if (clip.path == oldPath) {
            clip.path = newPath;
            clip.waveformPeaks.clear();
            if (clip.track >= 3 && QFileInfo(newPath).suffix().compare(
                    "wav", Qt::CaseInsensitive) == 0) {
                clip.waveformPeaks = readWaveformPeaks(newPath);
            }
            ++replaced;
            if (clip.id == selectedClipId()) {
                emit clipActivated(clip.path);
                emit clipSelectionChanged(clip.id, clip.path, clip.track);
            }
        }
        replaceNestedPaths(replaceNestedPaths, clip.nestedClips);
    }

    if (replaced > 0) {
        update();
        emit timelineEdited();
    }
    return replaced;
}

void TimelineWidget::zoomIn()
{
    QScrollArea *scrollArea = nullptr;
    for (QWidget *ancestor = parentWidget(); ancestor; ancestor = ancestor->parentWidget()) {
        if ((scrollArea = qobject_cast<QScrollArea *>(ancestor))) break;
    }
    const int oldOffset = scrollArea ? scrollArea->horizontalScrollBar()->value() : 0;
    const int playheadViewportX = kTimelineStartX
        + qRound(static_cast<double>(m_playheadMs) * m_pixelsPerSecond / 1000.0)
        - oldOffset;

    m_pixelsPerSecond = qMin(240, m_pixelsPerSecond + 20);
    updateCanvasSize();
    if (scrollArea) {
        const int nextOffset = kTimelineStartX
            + qRound(static_cast<double>(m_playheadMs) * m_pixelsPerSecond / 1000.0)
            - playheadViewportX;
        scrollArea->horizontalScrollBar()->setValue(nextOffset);
    }
    update();
}

void TimelineWidget::zoomOut()
{
    QScrollArea *scrollArea = nullptr;
    for (QWidget *ancestor = parentWidget(); ancestor; ancestor = ancestor->parentWidget()) {
        if ((scrollArea = qobject_cast<QScrollArea *>(ancestor))) break;
    }
    const int oldOffset = scrollArea ? scrollArea->horizontalScrollBar()->value() : 0;
    const int playheadViewportX = kTimelineStartX
        + qRound(static_cast<double>(m_playheadMs) * m_pixelsPerSecond / 1000.0)
        - oldOffset;

    m_pixelsPerSecond = qMax(20, m_pixelsPerSecond - 20);
    updateCanvasSize();
    if (scrollArea) {
        const int nextOffset = kTimelineStartX
            + qRound(static_cast<double>(m_playheadMs) * m_pixelsPerSecond / 1000.0)
            - playheadViewportX;
        scrollArea->horizontalScrollBar()->setValue(nextOffset);
    }
    update();
}

void TimelineWidget::setSnappingEnabled(bool enabled)
{
    if (m_snappingEnabled == enabled) return;
    m_snappingEnabled = enabled;
    setProperty("dropPreviewSnapped", false);
    setProperty("editSnapGuideValid", false);
    update();
}

bool TimelineWidget::isSnappingEnabled() const
{
    return m_snappingEnabled;
}

void TimelineWidget::resetZoom()
{
    QScrollArea *scrollArea = nullptr;
    for (QWidget *ancestor = parentWidget(); ancestor; ancestor = ancestor->parentWidget()) {
        if ((scrollArea = qobject_cast<QScrollArea *>(ancestor))) break;
    }
    const int oldOffset = scrollArea ? scrollArea->horizontalScrollBar()->value() : 0;
    const int playheadViewportX = kTimelineStartX
        + qRound(static_cast<double>(m_playheadMs) * m_pixelsPerSecond / 1000.0)
        - oldOffset;

    m_pixelsPerSecond = 80;
    updateCanvasSize();
    if (scrollArea) {
        const int nextOffset = kTimelineStartX
            + qRound(static_cast<double>(m_playheadMs) * m_pixelsPerSecond / 1000.0)
            - playheadViewportX;
        scrollArea->horizontalScrollBar()->setValue(nextOffset);
    }
    update();
}

void TimelineWidget::addMarker()
{
    const qint64 markerTime = m_timebase.snapMilliseconds(m_playheadMs);
    for (const Marker &marker : m_markers) {
        if (marker.timeMs == markerTime) {
            m_playheadMs = marker.timeMs;
            update();
            return;
        }
    }
    Marker marker;
    marker.timeMs = markerTime;
    marker.label = timelineText("Marker %1").arg(m_markers.size() + 1);
    m_markers.append(marker);
    update();
    emit markersChanged();
    emit timelineEdited();
}

void TimelineWidget::removeNearestMarker()
{
    if (m_markers.isEmpty()) return;
    int nearestIndex = -1;
    qint64 nearestDistance = std::numeric_limits<qint64>::max();
    for (int i = 0; i < m_markers.size(); ++i) {
        const qint64 distance = absoluteTimeDifference(m_markers.at(i).timeMs, m_playheadMs);
        if (distance < nearestDistance) {
            nearestDistance = distance;
            nearestIndex = i;
        }
    }
    const qint64 tolerance = qMax<qint64>(
        frameDurationMs(), qRound64(12.0 * 1000.0 / m_pixelsPerSecond));
    if (nearestIndex >= 0 && nearestDistance <= tolerance) {
        m_markers.removeAt(nearestIndex);
        update();
        emit markersChanged();
        emit timelineEdited();
    }
}

bool TimelineWidget::removeMarkerAtTime(qint64 timeMs)
{
    for (int i = 0; i < m_markers.size(); ++i) {
        if (m_markers.at(i).timeMs == timeMs) {
            m_markers.removeAt(i);
            update();
            emit markersChanged();
            emit timelineEdited();
            return true;
        }
    }
    return false;
}

bool TimelineWidget::isTrackLocked(int track) const
{
    return track >= 0 && track < kTrackCount && m_trackLocked[track];
}

bool TimelineWidget::isTrackMuted(int track) const
{
    return track >= 0 && track < kTrackCount && m_trackMuted[track];
}

bool TimelineWidget::isTrackTargeted(int track) const
{
    return track >= 0 && track < kTrackCount && m_trackTargeted[track];
}

bool TimelineWidget::isTrackSyncLocked(int track) const
{
    return track >= 0 && track < kTrackCount && m_trackSyncLocked[track];
}

QString TimelineWidget::trackGroup(int track) const
{
    return track >= 0 && track < kTrackCount ? m_trackGroups[track] : QString();
}

void TimelineWidget::setTrackGroup(int track, const QString &groupName)
{
    if (track < 0 || track >= kTrackCount) return;
    const QString normalized = groupName.trimmed().left(32);
    if (m_trackGroups[track] == normalized) return;
    m_trackGroups[track] = normalized;
    update();
    emit trackStateChanged(track);
    emit timelineEdited();
}

QJsonArray TimelineWidget::trackStatesToJson() const
{
    QJsonArray states;
    for (int track = 0; track < kTrackCount; ++track) {
        QJsonObject state;
        state.insert("locked", m_trackLocked[track]);
        state.insert("muted", m_trackMuted[track]);
        state.insert("targeted", m_trackTargeted[track]);
        state.insert("syncLocked", m_trackSyncLocked[track]);
        state.insert("group", m_trackGroups[track]);
        states.append(state);
    }
    return states;
}

void TimelineWidget::trackStatesFromJson(const QJsonArray &states)
{
    for (int track = 0; track < kTrackCount; ++track) {
        const QJsonObject state = track < states.size() ? states.at(track).toObject() : QJsonObject{};
        m_trackLocked[track] = state.value("locked").toBool(false);
        m_trackMuted[track] = state.value("muted").toBool(false);
        m_trackTargeted[track] = state.value("targeted").toBool(true);
        m_trackSyncLocked[track] = state.value("syncLocked").toBool(false);
        m_trackGroups[track] = state.value("group").toString().trimmed().left(32);
    }
    update();
    for (int track = 0; track < kTrackCount; ++track)
        emit trackStateChanged(track);
}

void TimelineWidget::goToNextMarker()
{
    qint64 target = std::numeric_limits<qint64>::max();
    for (const Marker &marker : m_markers) {
        if (marker.timeMs > m_playheadMs && marker.timeMs < target)
            target = marker.timeMs;
    }
    if (target != std::numeric_limits<qint64>::max())
        setPlayheadMs(target, true);
}

void TimelineWidget::goToPreviousMarker()
{
    qint64 target = -1;
    for (const Marker &marker : m_markers) {
        if (marker.timeMs < m_playheadMs && marker.timeMs > target)
            target = marker.timeMs;
    }
    if (target >= 0)
        setPlayheadMs(target, true);
}

QJsonArray TimelineWidget::markersToJson() const
{
    QJsonArray result;
    for (const Marker &marker : m_markers) {
        QJsonObject item;
        item.insert("timeMs", static_cast<double>(marker.timeMs));
        item.insert("label", marker.label);
        result.append(item);
    }
    return result;
}

void TimelineWidget::markersFromJson(const QJsonArray &markers)
{
    m_markers.clear();
    for (const QJsonValue &value : markers) {
        if (!value.isObject()) continue;
        const QJsonObject item = value.toObject();
        const double rawTime = item.value("timeMs").toDouble(-1.0);
        if (!std::isfinite(rawTime) || rawTime < 0.0
            || rawTime >= 9223372036854775808.0)
            continue;

        Marker marker;
        marker.timeMs = m_timebase.snapMilliseconds(
            static_cast<qint64>(rawTime));
        marker.label = item.value("label").toString().trimmed();
        m_markers.append(marker);
    }

    // Projects may have been edited externally or saved by older builds.
    // Normalize marker order and discard duplicate frame positions on load.
    std::stable_sort(m_markers.begin(), m_markers.end(),
        [](const Marker &left, const Marker &right) {
            return left.timeMs < right.timeMs;
        });
    for (int i = m_markers.size() - 1; i > 0; --i) {
        if (m_markers.at(i).timeMs == m_markers.at(i - 1).timeMs)
            m_markers.removeAt(i);
    }
    // Assign fallback labels only after sorting and deduplication so numbering
    // follows the final chronological marker order.
    for (int i = 0; i < m_markers.size(); ++i) {
        if (m_markers[i].label.isEmpty())
            m_markers[i].label = timelineText("Marker %1").arg(i + 1);
    }

    update();
    emit markersChanged();
}

void TimelineWidget::addClip(const QString &path, int targetTrack, qint64 timelineStartMs,
                             qint64 sourceInMs, qint64 rangeMs, qint64 sourceDurationMs)
{
    if (path.isEmpty()) return;

    const QString suffix = QFileInfo(path).suffix().toLower();
    const QStringList audioExtensions = {
        "mp3", "wav", "aac", "flac", "ogg", "m4a", "aiff", "wma"
    };
    if (targetTrack < 0)
        targetTrack = audioExtensions.contains(suffix) ? 3 : 0;
    if (targetTrack < 0 || targetTrack >= kTrackCount || isTrackLocked(targetTrack))
        return;

    if (timelineStartMs < 0) {
        timelineStartMs = 0;
        for (const Clip &existing : m_clips) {
            if (existing.track == targetTrack) {
                timelineStartMs = qMax(timelineStartMs,
                    saturatingAdd(existing.timelineStartMs, existing.durationMs));
            }
        }
    }

    Clip clip;
    clip.id = m_nextClipId++;
    clip.path = path;
    clip.track = targetTrack;
    clip.timelineStartMs = timelineStartMs;
    clip.durationMs = kDefaultClipDurationMs;
    clip.durationKnown = false;
    const bool hasRange = rangeMs > 0;
    if (hasRange) {
        clip.sourceInMs = sourceInMs;
        clip.durationMs = rangeMs;
        clip.sourceDurationMs = sourceDurationMs;
        clip.durationKnown = true;
    }
    if (audioExtensions.contains(suffix) && suffix == "wav")
        clip.waveformPeaks = readWaveformPeaks(path);

    m_clips.append(clip);
    m_selectedClip = m_clips.size() - 1;
    m_selectedClipIds.clear();
    m_selectedClipIds.insert(clip.id);
    m_playheadMs = clip.timelineStartMs;
    updateCanvasSize();
    update();

    emit clipActivated(path);
    emit clipSelectionChanged(clip.id, clip.path, clip.track);
    emit playheadChanged(m_playheadMs);
    emit timelineEdited();

    // A marked range already has its length; probing would overwrite it.
    if (hasRange) return;

    if (QFileInfo::exists(path) && !audioExtensions.contains(suffix)
        && suffix != "png" && suffix != "jpg" && suffix != "jpeg"
        && suffix != "bmp" && suffix != "gif" && suffix != "tif"
        && suffix != "tiff" && suffix != "webp") {
        probeMediaDuration(clip.id, path);
    } else if (audioExtensions.contains(suffix) && QFileInfo::exists(path)) {
        probeMediaDuration(clip.id, path);
    }
}

void TimelineWidget::addDroppedFilesSequentially(const QStringList &paths,
    int targetTrack, qint64 startMs, int index)
{
    if (index >= paths.size()) return;

    const QString path = paths.at(index);
    const QString suffix = QFileInfo(path).suffix().toLower();
    const QStringList audioExtensions = {
        "mp3", "wav", "aac", "flac", "ogg", "m4a", "aiff", "wma"
    };
    const QStringList imageExtensions = {
        "png", "jpg", "jpeg", "bmp", "gif", "tif", "tiff", "webp"
    };
    const int fileTrack = targetTrack >= 0
        ? targetTrack : (audioExtensions.contains(suffix) ? 3 : 0);

    if (!QFileInfo::exists(path) || fileTrack < 0
        || fileTrack >= kTrackCount || isTrackLocked(fileTrack)) {
        addDroppedFilesSequentially(paths, targetTrack, startMs, index + 1);
        return;
    }

    addClip(path, fileTrack, startMs);
    if (index + 1 >= paths.size()) return;

    // Still images have no source duration; retain the editor's five-second
    // default. Audio/video advance only after Qt reports their real duration.
    if (imageExtensions.contains(suffix)) {
        addDroppedFilesSequentially(paths, targetTrack,
            saturatingAdd(startMs, kDefaultClipDurationMs), index + 1);
        return;
    }

    auto *probe = new QMediaPlayer(this);
    auto completed = std::make_shared<bool>(false);
    auto advance = [this, probe, paths, targetTrack, startMs, index, completed]
        (qint64 durationMs) {
            if (*completed) return;
            *completed = true;
            probe->stop();
            probe->deleteLater();
            const qint64 spacing = durationMs > 0
                ? durationMs : kDefaultClipDurationMs;
            QTimer::singleShot(0, this,
                [this, paths, targetTrack, nextStart = saturatingAdd(startMs, spacing),
                 nextIndex = index + 1]() {
                    addDroppedFilesSequentially(paths, targetTrack,
                        nextStart, nextIndex);
                });
        };

    connect(probe, &QMediaPlayer::durationChanged, this,
        [advance](qint64 duration) {
            if (duration > 0) advance(duration);
        });
    connect(probe, &QMediaPlayer::errorOccurred, this,
        [advance](QMediaPlayer::Error, const QString &) {
            advance(0);
        });
    QTimer::singleShot(5000, probe, [advance]() { advance(0); });
    probe->setSource(QUrl::fromLocalFile(path));
}

void TimelineWidget::probeMediaDuration(int clipId, const QString &path)
{
    auto *probe = new QMediaPlayer(this);

    connect(probe, &QMediaPlayer::durationChanged, this,
        [this, probe, clipId](qint64 duration) {
            if (duration <= 0) return;

            const int index = indexForClipId(clipId);
            if (index >= 0) {
                m_clips[index].durationMs = duration;
                m_clips[index].sourceDurationMs = duration;
                m_clips[index].durationKnown = true;
                updateCanvasSize();
                update();
                emit timelineEdited();
            }

            probe->stop();
            probe->deleteLater();
        });

    connect(probe, &QMediaPlayer::errorOccurred, this,
        [probe](QMediaPlayer::Error, const QString &) {
            probe->stop();
            probe->deleteLater();
        });

    QTimer::singleShot(15000, probe, [probe]() {
        probe->stop();
        probe->deleteLater();
    });

    probe->setSource(QUrl::fromLocalFile(path));
}

int TimelineWidget::selectedClipId() const
{
    return m_selectedClip >= 0 && m_selectedClip < m_clips.size()
        ? m_clips.at(m_selectedClip).id : -1;
}

bool TimelineWidget::selectClipById(int clipId)
{
    const int index = indexForClipId(clipId);
    if (index < 0) return false;
    const Clip &clip = m_clips.at(index);
    m_selectedClip = index;
    m_selectedClipIds.clear();
    m_selectedClipIds.insert(clip.id);
    m_dragGroupSnapshot.clear();
    m_dragMode = DragMode::None;
    emit clipSelectionChanged(clip.id, clip.path, clip.track);
    update();
    return true;
}

bool TimelineWidget::selectedClipInfo(ClipInfo *result) const
{
    if (m_selectedClip < 0 || m_selectedClip >= m_clips.size()) return false;
    const Clip &clip = m_clips.at(m_selectedClip);
    if (result) {
        result->id = clip.id;
        result->path = clip.path;
        result->track = clip.track;
        result->timelineStartMs = clip.timelineStartMs;
        result->sourceInMs = clip.sourceInMs;
        result->durationMs = clip.durationMs;
        result->sourceDurationMs = clip.sourceDurationMs;
        result->playbackRate = clip.playbackRate;
        result->durationKnown = clip.durationKnown;
        result->nestedSequence = clip.nestedSequence;
        result->multicamSource = clip.multicamSource;
        result->nestedName = clip.nestedName;
        result->nestedClips = clip.nestedClips;
        result->nestedTrackStates = clip.nestedTrackStates;
        result->brightness = clip.brightness; result->contrast = clip.contrast;
        result->saturation = clip.saturation;
        result->keyframeInterpolation = static_cast<int>(clip.keyframeInterpolation);
    result->bezierX1 = clip.bezierX1; result->bezierY1 = clip.bezierY1;
    result->bezierX2 = clip.bezierX2; result->bezierY2 = clip.bezierY2;
        result->shadows = clip.shadows;
        result->midtones = clip.midtones; result->highlights = clip.highlights;
        result->redCurve = clip.redCurve; result->greenCurve = clip.greenCurve;
        result->blueCurve = clip.blueCurve;
        result->scale = clip.scale; result->positionX = clip.positionX;
        result->positionY = clip.positionY;
        result->opacity = clip.opacity;
        result->blur = clip.blur; result->sharpen = clip.sharpen; result->vignette = clip.vignette;
        result->blendMode = clip.blendMode;
        result->audioVolume = clip.audioVolume;
        result->audioMuted = clip.audioMuted;
        result->fadeInMs = clip.fadeInMs;
        result->fadeOutMs = clip.fadeOutMs;
    }
    return true;
}

bool TimelineWidget::copySelectedClipAttributes()
{
    const int index = indexForClipId(selectedClipId());
    if (index < 0) return false;
    m_clipAttributesClipboard = m_clips.at(index);
    m_hasClipAttributesClipboard = true;
    return true;
}

bool TimelineWidget::hasCopiedClipAttributes() const
{
    return m_hasClipAttributesClipboard;
}

bool TimelineWidget::pasteClipAttributesToSelectedClips()
{
    if (!m_hasClipAttributesClipboard) return false;

    QSet<int> targetIds = m_selectedClipIds;
    if (targetIds.isEmpty() && selectedClipId() >= 0)
        targetIds.insert(selectedClipId());
    if (targetIds.isEmpty()) return false;

    QVector<int> targetIndices;
    for (int index = 0; index < m_clips.size(); ++index) {
        if (!targetIds.contains(m_clips.at(index).id)) continue;
        if (isTrackLocked(m_clips.at(index).track))
            return false;
        targetIndices.append(index);
    }
    if (targetIndices.isEmpty() || targetIndices.size() != targetIds.size())
        return false;

    const Clip &source = m_clipAttributesClipboard;
    for (int index : targetIndices) {
        Clip &target = m_clips[index];

        target.brightness = source.brightness;
        target.contrast = source.contrast;
        target.saturation = source.saturation;
        target.keyframeInterpolation = source.keyframeInterpolation;
        target.bezierX1 = source.bezierX1;
        target.bezierY1 = source.bezierY1;
        target.bezierX2 = source.bezierX2;
        target.bezierY2 = source.bezierY2;
        target.shadows = source.shadows;
        target.midtones = source.midtones;
        target.highlights = source.highlights;
        target.redCurve = source.redCurve;
        target.greenCurve = source.greenCurve;
        target.blueCurve = source.blueCurve;
        target.brightnessKeyframes = source.brightnessKeyframes;
        target.contrastKeyframes = source.contrastKeyframes;
        target.saturationKeyframes = source.saturationKeyframes;

        target.scale = source.scale;
        target.positionX = source.positionX;
        target.positionY = source.positionY;
        target.opacity = source.opacity;
        target.blur = source.blur;
        target.sharpen = source.sharpen;
        target.vignette = source.vignette;
        target.blendMode = source.blendMode;
        target.transformKeyframes = source.transformKeyframes;
        target.opacityKeyframes = source.opacityKeyframes;

        target.audioVolume = source.audioVolume;
        target.audioMuted = source.audioMuted;
        target.fadeInMs = qBound(0, source.fadeInMs,
            static_cast<int>(qMin<qint64>(target.durationMs, std::numeric_limits<int>::max())));
        target.fadeOutMs = qBound(0, source.fadeOutMs,
            static_cast<int>(qMin<qint64>(target.durationMs, std::numeric_limits<int>::max())));
        target.audioVolumeKeyframes = source.audioVolumeKeyframes;

        target.videoTransitionInMs = qBound(0, source.videoTransitionInMs,
            static_cast<int>(qMin<qint64>(target.durationMs, std::numeric_limits<int>::max())));
        target.videoTransitionOutMs = qBound(0, source.videoTransitionOutMs,
            static_cast<int>(qMin<qint64>(target.durationMs, std::numeric_limits<int>::max())));

        // Keyframes are clip-relative. Clamp to the destination duration,
        // snap to the sequence frame grid, and collapse collisions by keeping
        // the later keyframe so shorter target clips remain valid.
        auto normalizeKeyframes = [this, &target](auto &frames) {
            for (auto &frame : frames) {
                frame.timeMs = qBound<qint64>(0,
                    m_timebase.snapMilliseconds(qBound<qint64>(
                        0, frame.timeMs, target.durationMs)),
                    target.durationMs);
            }
            std::sort(frames.begin(), frames.end(),
                [](const auto &a, const auto &b) { return a.timeMs < b.timeMs; });
            for (int i = 1; i < frames.size();) {
                if (frames.at(i - 1).timeMs == frames.at(i).timeMs)
                    frames.removeAt(i - 1);
                else
                    ++i;
            }
        };
        normalizeKeyframes(target.brightnessKeyframes);
        normalizeKeyframes(target.contrastKeyframes);
        normalizeKeyframes(target.saturationKeyframes);
        normalizeKeyframes(target.opacityKeyframes);
        normalizeKeyframes(target.transformKeyframes);
        normalizeKeyframes(target.audioVolumeKeyframes);
    }

    update();
    emit timelineEdited();
    if (m_selectedClip >= 0 && m_selectedClip < m_clips.size()) {
        const Clip &selected = m_clips.at(m_selectedClip);
        emit clipSelectionChanged(selected.id, selected.path, selected.track);
    }
    return true;
}

bool TimelineWidget::setClipTimingSettings(int clipId, qint64 timelineStartMs,
                                                   qint64 sourceInMs, qint64 durationMs)
{
    const int index = indexForClipId(clipId);
    if (index < 0 || timelineStartMs < 0 || sourceInMs < 0 || durationMs < 250)
        return false;

    Clip &clip = m_clips[index];
    if (isTrackLocked(clip.track) || clip.playbackRate <= 0.0)
        return false;

    const qint64 snappedStart = m_timebase.snapMilliseconds(timelineStartMs);
    const qint64 snappedSourceIn = m_timebase.snapMilliseconds(sourceInMs);
    const qint64 snappedDuration = m_timebase.snapMilliseconds(durationMs);
    if (snappedDuration < 250) return false;

    const qint64 sourceSpan = saturatingRoundedScale(snappedDuration, clip.playbackRate);
    if (clip.durationKnown && clip.sourceDurationMs > 0
        && (snappedSourceIn > clip.sourceDurationMs
            || sourceSpan > clip.sourceDurationMs - snappedSourceIn))
        return false;

    clip.timelineStartMs = snappedStart;
    clip.sourceInMs = snappedSourceIn;
    clip.durationMs = snappedDuration;
    update();
    emit timelineEdited();
    return true;
}

bool TimelineWidget::setClipColorSettings(int clipId, int brightness, int contrast, int saturation,
                                              int shadows, int midtones, int highlights,
                                              int redCurve, int greenCurve, int blueCurve)
{
    const int index = indexForClipId(clipId);
    if (index < 0) return false;
    Clip &clip = m_clips[index];
    clip.brightness = qBound(-100, brightness, 100);
    clip.contrast = qBound(-100, contrast, 100);
    clip.saturation = qBound(0, saturation, 200);
    clip.shadows = qBound(-100, shadows, 100);
    clip.midtones = qBound(-100, midtones, 100);
    clip.highlights = qBound(-100, highlights, 100);
    clip.redCurve = qBound(-100, redCurve, 100);
    clip.greenCurve = qBound(-100, greenCurve, 100);
    clip.blueCurve = qBound(-100, blueCurve, 100);
    emit timelineEdited();
    update();
    return true;
}

bool TimelineWidget::setClipKeyframeInterpolation(
    int clipId, KeyframeInterpolation interpolation)
{
    const int index = indexForClipId(clipId);
    if (index < 0) return false;
    if (static_cast<int>(interpolation) < 0 || static_cast<int>(interpolation) > 4)
        return false;
    Clip &clip = m_clips[index];
    clip.keyframeInterpolation = interpolation;
    // Keep the clip-level interpolation control backward-compatible: it is
    // the default for every opacity segment until a keyframe is edited directly.
    for (Keyframe &keyframe : clip.opacityKeyframes)
        keyframe.interpolation = interpolation;
    for (Clip::TransformKeyframe &keyframe : clip.transformKeyframes)
        keyframe.interpolation = interpolation;
    update();
    emit timelineEdited();
    return true;
}

bool TimelineWidget::setClipBezierControlPoints(
    int clipId, double x1, double y1, double x2, double y2)
{
    const int index = indexForClipId(clipId);
    if (index < 0 || !std::isfinite(x1) || !std::isfinite(y1)
        || !std::isfinite(x2) || !std::isfinite(y2)) return false;
    Clip &clip = m_clips[index];
    clip.bezierX1 = qBound(0.0, x1, 1.0);
    clip.bezierY1 = qBound(-2.0, y1, 2.0);
    clip.bezierX2 = qBound(0.0, x2, 1.0);
    clip.bezierY2 = qBound(-2.0, y2, 2.0);
    // Apply clip-level Bezier defaults to existing opacity keyframes too.
    for (Keyframe &keyframe : clip.opacityKeyframes) {
        keyframe.bezierX1 = clip.bezierX1;
        keyframe.bezierY1 = clip.bezierY1;
        keyframe.bezierX2 = clip.bezierX2;
        keyframe.bezierY2 = clip.bezierY2;
    }
    for (Clip::TransformKeyframe &keyframe : clip.transformKeyframes) {
        keyframe.bezierX1 = clip.bezierX1;
        keyframe.bezierY1 = clip.bezierY1;
        keyframe.bezierX2 = clip.bezierX2;
        keyframe.bezierY2 = clip.bezierY2;
    }
    update();
    emit timelineEdited();
    return true;
}

bool TimelineWidget::addBrightnessKeyframe(int clipId, qint64 timelineTimeMs, int value)
{
    const int index = indexForClipId(clipId);
    if (index < 0) return false;
    Clip &clip = m_clips[index];
    const qint64 localTime = qBound<qint64>(0, nonNegativeTimeDifference(timelineTimeMs, clip.timelineStartMs),
                                            clip.durationMs);
    const qint64 snappedTime = m_timebase.snapMilliseconds(localTime);
    for (Keyframe &keyframe : clip.brightnessKeyframes) {
        if (keyframe.timeMs == snappedTime) {
            keyframe.value = qBound(-100, value, 100);
            update();
            emit timelineEdited();
            return true;
        }
    }
    clip.brightnessKeyframes.append({snappedTime, static_cast<double>(qBound(-100, value, 100))});
    std::sort(clip.brightnessKeyframes.begin(), clip.brightnessKeyframes.end(),
        [](const Keyframe &a, const Keyframe &b) { return a.timeMs < b.timeMs; });
    update();
    emit timelineEdited();
    return true;
}

bool TimelineWidget::removeBrightnessKeyframeAt(int clipId, qint64 timelineTimeMs)
{
    const int index = indexForClipId(clipId);
    if (index < 0) return false;
    Clip &clip = m_clips[index];
    const qint64 localTime = qMax<qint64>(0, nonNegativeTimeDifference(timelineTimeMs, clip.timelineStartMs));
    int nearest = -1;
    qint64 distance = std::numeric_limits<qint64>::max();
    for (int i = 0; i < clip.brightnessKeyframes.size(); ++i) {
        const qint64 candidate = absoluteTimeDifference(clip.brightnessKeyframes.at(i).timeMs, localTime);
        if (candidate < distance) { distance = candidate; nearest = i; }
    }
    if (nearest < 0 || distance > qMax<qint64>(80, frameDurationMs() * 2)) return false;
    clip.brightnessKeyframes.removeAt(nearest);
    update();
    emit timelineEdited();
    return true;
}

int TimelineWidget::brightnessKeyframeCount(int clipId) const
{
    const int index = indexForClipId(clipId);
    return index < 0 ? 0 : m_clips.at(index).brightnessKeyframes.size();
}

int TimelineWidget::evaluatedBrightness(int clipId, qint64 timelineTimeMs) const
{
    const int index = indexForClipId(clipId);
    if (index < 0) return 0;
    const Clip &clip = m_clips.at(index);
    if (clip.brightnessKeyframes.isEmpty()) return clip.brightness;
    const qint64 localTime = qBound<qint64>(0, nonNegativeTimeDifference(timelineTimeMs, clip.timelineStartMs),
                                            clip.durationMs);
    const auto &frames = clip.brightnessKeyframes;
    if (localTime <= frames.first().timeMs) return qRound(frames.first().value);
    if (localTime >= frames.last().timeMs) return qRound(frames.last().value);
    for (int i = 1; i < frames.size(); ++i) {
        const Keyframe &right = frames.at(i);
        const Keyframe &left = frames.at(i - 1);
        if (localTime <= right.timeMs) {
            const double span = (static_cast<double>(right.timeMs) - static_cast<double>(left.timeMs));
            const double t = span <= 0.0 ? 0.0
                : (static_cast<double>(localTime) - static_cast<double>(left.timeMs)) / span;
            const double eased = applyKeyframeInterpolation(t, static_cast<int>(clip.keyframeInterpolation),
                clip.bezierX1, clip.bezierY1, clip.bezierX2, clip.bezierY2);
            return qBound(-100, qRound(left.value + (right.value - left.value) * eased), 100);
        }
    }
    return clip.brightness;
}

bool TimelineWidget::addContrastKeyframe(int clipId, qint64 timelineTimeMs, int value)
{
    const int index = indexForClipId(clipId);
    if (index < 0) return false;
    Clip &clip = m_clips[index];
    const qint64 localTime = qBound<qint64>(0, nonNegativeTimeDifference(timelineTimeMs, clip.timelineStartMs),
                                            clip.durationMs);
    const qint64 snappedTime = m_timebase.snapMilliseconds(localTime);
    for (Keyframe &keyframe : clip.contrastKeyframes) {
        if (keyframe.timeMs == snappedTime) {
            keyframe.value = qBound(-100, value, 100);
            update();
            emit timelineEdited();
            return true;
        }
    }
    clip.contrastKeyframes.append({snappedTime, static_cast<double>(qBound(-100, value, 100))});
    std::sort(clip.contrastKeyframes.begin(), clip.contrastKeyframes.end(),
        [](const Keyframe &a, const Keyframe &b) { return a.timeMs < b.timeMs; });
    update();
    emit timelineEdited();
    return true;
}

bool TimelineWidget::removeContrastKeyframeAt(int clipId, qint64 timelineTimeMs)
{
    const int index = indexForClipId(clipId);
    if (index < 0) return false;
    Clip &clip = m_clips[index];
    const qint64 localTime = qMax<qint64>(0, nonNegativeTimeDifference(timelineTimeMs, clip.timelineStartMs));
    int nearest = -1;
    qint64 distance = std::numeric_limits<qint64>::max();
    for (int i = 0; i < clip.contrastKeyframes.size(); ++i) {
        const qint64 candidate = absoluteTimeDifference(clip.contrastKeyframes.at(i).timeMs, localTime);
        if (candidate < distance) { distance = candidate; nearest = i; }
    }
    if (nearest < 0 || distance > qMax<qint64>(80, frameDurationMs() * 2)) return false;
    clip.contrastKeyframes.removeAt(nearest);
    update();
    emit timelineEdited();
    return true;
}

int TimelineWidget::contrastKeyframeCount(int clipId) const
{
    const int index = indexForClipId(clipId);
    return index < 0 ? 0 : m_clips.at(index).contrastKeyframes.size();
}

int TimelineWidget::evaluatedContrast(int clipId, qint64 timelineTimeMs) const
{
    const int index = indexForClipId(clipId);
    if (index < 0) return 0;
    const Clip &clip = m_clips.at(index);
    if (clip.contrastKeyframes.isEmpty()) return clip.contrast;
    const qint64 localTime = qBound<qint64>(0, nonNegativeTimeDifference(timelineTimeMs, clip.timelineStartMs),
                                            clip.durationMs);
    const auto &frames = clip.contrastKeyframes;
    if (localTime <= frames.first().timeMs) return qRound(frames.first().value);
    if (localTime >= frames.last().timeMs) return qRound(frames.last().value);
    for (int i = 1; i < frames.size(); ++i) {
        const Keyframe &right = frames.at(i);
        const Keyframe &left = frames.at(i - 1);
        if (localTime <= right.timeMs) {
            const double span = (static_cast<double>(right.timeMs) - static_cast<double>(left.timeMs));
            const double t = span <= 0.0 ? 0.0
                : (static_cast<double>(localTime) - static_cast<double>(left.timeMs)) / span;
            const double eased = applyKeyframeInterpolation(t, static_cast<int>(clip.keyframeInterpolation),
                clip.bezierX1, clip.bezierY1, clip.bezierX2, clip.bezierY2);
            return qBound(-100, qRound(left.value + (right.value - left.value) * eased), 100);
        }
    }
    return clip.contrast;
}





bool TimelineWidget::addSaturationKeyframe(int clipId, qint64 timelineTimeMs, int value)
{
    const int index = indexForClipId(clipId);
    if (index < 0) return false;
    Clip &clip = m_clips[index];
    const qint64 localTime = qBound<qint64>(0, nonNegativeTimeDifference(timelineTimeMs, clip.timelineStartMs),
                                            clip.durationMs);
    const qint64 snappedTime = m_timebase.snapMilliseconds(localTime);
    for (Keyframe &keyframe : clip.saturationKeyframes) {
        if (keyframe.timeMs == snappedTime) {
            keyframe.value = qBound(0, value, 200);
            update();
            emit timelineEdited();
            return true;
        }
    }
    clip.saturationKeyframes.append({snappedTime, static_cast<double>(qBound(0, value, 200))});
    std::sort(clip.saturationKeyframes.begin(), clip.saturationKeyframes.end(),
        [](const Keyframe &a, const Keyframe &b) { return a.timeMs < b.timeMs; });
    update();
    emit timelineEdited();
    return true;
}

bool TimelineWidget::removeSaturationKeyframeAt(int clipId, qint64 timelineTimeMs)
{
    const int index = indexForClipId(clipId);
    if (index < 0) return false;
    Clip &clip = m_clips[index];
    const qint64 localTime = qMax<qint64>(0, nonNegativeTimeDifference(timelineTimeMs, clip.timelineStartMs));
    int nearest = -1;
    qint64 distance = std::numeric_limits<qint64>::max();
    for (int i = 0; i < clip.saturationKeyframes.size(); ++i) {
        const qint64 candidate = absoluteTimeDifference(clip.saturationKeyframes.at(i).timeMs, localTime);
        if (candidate < distance) { distance = candidate; nearest = i; }
    }
    if (nearest < 0 || distance > qMax<qint64>(80, frameDurationMs() * 2)) return false;
    clip.saturationKeyframes.removeAt(nearest);
    update();
    emit timelineEdited();
    return true;
}

int TimelineWidget::saturationKeyframeCount(int clipId) const
{
    const int index = indexForClipId(clipId);
    return index < 0 ? 0 : m_clips.at(index).saturationKeyframes.size();
}

int TimelineWidget::evaluatedSaturation(int clipId, qint64 timelineTimeMs) const
{
    const int index = indexForClipId(clipId);
    if (index < 0) return 100;
    const Clip &clip = m_clips.at(index);
    if (clip.saturationKeyframes.isEmpty()) return clip.saturation;
    const qint64 localTime = qBound<qint64>(0, nonNegativeTimeDifference(timelineTimeMs, clip.timelineStartMs),
                                            clip.durationMs);
    const auto &frames = clip.saturationKeyframes;
    if (localTime <= frames.first().timeMs) return qRound(frames.first().value);
    if (localTime >= frames.last().timeMs) return qRound(frames.last().value);
    for (int i = 1; i < frames.size(); ++i) {
        const Keyframe &right = frames.at(i);
        const Keyframe &left = frames.at(i - 1);
        if (localTime <= right.timeMs) {
            const double span = (static_cast<double>(right.timeMs) - static_cast<double>(left.timeMs));
            const double t = span <= 0.0 ? 0.0
                : (static_cast<double>(localTime) - static_cast<double>(left.timeMs)) / span;
            const double eased = applyKeyframeInterpolation(t, static_cast<int>(clip.keyframeInterpolation),
                clip.bezierX1, clip.bezierY1, clip.bezierX2, clip.bezierY2);
            return qBound(0, qRound(left.value + (right.value - left.value) * eased), 200);
        }
    }
    return clip.saturation;
}





bool TimelineWidget::setClipImageEffects(int clipId, int blur, int sharpen, int vignette)
{
    const int index = indexForClipId(clipId);
    if (index < 0) return false;
    Clip &clip = m_clips[index];
    clip.blur = qBound(0, blur, 100);
    clip.sharpen = qBound(0, sharpen, 100);
    clip.vignette = qBound(0, vignette, 100);
    emit timelineEdited();
    update();
    return true;
}

bool TimelineWidget::setClipBlendMode(int clipId, int blendMode)
{
    const int index = indexForClipId(clipId);
    if (index < 0) return false;
    m_clips[index].blendMode = qBound(0, blendMode, 3);
    update();
    emit timelineEdited();
    return true;
}


bool TimelineWidget::setClipOpacity(int clipId, int opacity)
{
    const int index = indexForClipId(clipId);
    if (index < 0) return false;
    m_clips[index].opacity = qBound(0, opacity, 100);
    update(); emit timelineEdited(); return true;
}
bool TimelineWidget::setClipAudioSettings(int clipId, int volume, int fadeInMs, int fadeOutMs)
{
    const int index = indexForClipId(clipId);
    if (index < 0) return false;
    Clip &clip = m_clips[index];
    clip.audioVolume = qBound(0, volume, 100);
    clip.fadeInMs = qBound(0, fadeInMs, 5000);
    clip.fadeOutMs = qBound(0, fadeOutMs, 5000);
    emit timelineEdited();
    update();
    return true;
}

bool TimelineWidget::applyCrossDissolveToSelectedClips()
{
    if (m_selectedClipIds.size() != 2) return false;

    Clip *first = nullptr;
    Clip *second = nullptr;
    for (Clip &clip : m_clips) {
        if (!m_selectedClipIds.contains(clip.id)) continue;
        if (clip.track >= 3 || clip.nestedSequence || isTrackLocked(clip.track))
            return false;
        if (!first) first = &clip;
        else second = &clip;
    }
    if (!first || !second || first->track == second->track) return false;

    Clip *outgoing = first;
    Clip *incoming = second;
    if (incoming->timelineStartMs < outgoing->timelineStartMs)
        std::swap(outgoing, incoming);

    // The incoming image must be composited above the outgoing image.
    // The overlap is the explicit transition duration; ordinary clip
    // overlaps remain untouched unless both clips are selected.
    if (incoming->track <= outgoing->track) return false;
    const qint64 overlapStart = incoming->timelineStartMs;
    const qint64 overlapEnd = qMin(
        saturatingAdd(outgoing->timelineStartMs, outgoing->durationMs),
        saturatingAdd(incoming->timelineStartMs, incoming->durationMs));
    const qint64 overlapMs = nonNegativeTimeDifference(overlapEnd, overlapStart);
    if (overlapMs < kMinimumClipDurationMs || overlapMs > 5000) return false;

    outgoing->videoTransitionOutMs = static_cast<int>(overlapMs);
    incoming->videoTransitionInMs = static_cast<int>(overlapMs);
    update();
    emit timelineEdited();
    return true;
}

bool TimelineWidget::setClipAudioMuted(int clipId, bool muted)
{
    const int index = indexForClipId(clipId);
    if (index < 0) return false;
    if (m_clips[index].audioMuted == muted) return true;
    m_clips[index].audioMuted = muted;
    emit timelineEdited();
    update();
    return true;
}

bool TimelineWidget::addAudioVolumeKeyframe(int clipId, qint64 timelineTimeMs, int volume)
{
    const int index = indexForClipId(clipId);
    if (index < 0) return false;
    Clip &clip = m_clips[index];
    const qint64 localTime = m_timebase.snapMilliseconds(qBound<qint64>(0, nonNegativeTimeDifference(timelineTimeMs, clip.timelineStartMs), clip.durationMs));
    const double value = qBound(0, volume, 100);
    for (Keyframe &keyframe : clip.audioVolumeKeyframes) {
        if (keyframe.timeMs == localTime) { keyframe.value = value; update(); emit timelineEdited(); return true; }
    }
    clip.audioVolumeKeyframes.append({localTime, value});
    std::sort(clip.audioVolumeKeyframes.begin(), clip.audioVolumeKeyframes.end(), [](const Keyframe &a, const Keyframe &b) { return a.timeMs < b.timeMs; });
    update(); emit timelineEdited(); return true;
}

bool TimelineWidget::removeAudioVolumeKeyframeAt(int clipId, qint64 timelineTimeMs)
{
    const int index = indexForClipId(clipId);
    if (index < 0) return false;
    Clip &clip = m_clips[index];
    const qint64 localTime = qMax<qint64>(0, nonNegativeTimeDifference(timelineTimeMs, clip.timelineStartMs));
    int nearest = -1; qint64 distance = std::numeric_limits<qint64>::max();
    for (int i = 0; i < clip.audioVolumeKeyframes.size(); ++i) {
        const qint64 candidate = absoluteTimeDifference(clip.audioVolumeKeyframes.at(i).timeMs, localTime);
        if (candidate < distance) { distance = candidate; nearest = i; }
    }
    if (nearest < 0 || distance > qMax<qint64>(80, frameDurationMs() * 2)) return false;
    clip.audioVolumeKeyframes.removeAt(nearest); update(); emit timelineEdited(); return true;
}

bool TimelineWidget::setAudioVolumeKeyframeInterpolation(int clipId, qint64 timelineTimeMs,
    KeyframeInterpolation interpolation, double x1, double y1, double x2, double y2)
{
    const int index = indexForClipId(clipId);
    if (index < 0 || static_cast<int>(interpolation) < 0
        || static_cast<int>(interpolation) > 4
        || !std::isfinite(x1) || !std::isfinite(y1)
        || !std::isfinite(x2) || !std::isfinite(y2)) return false;
    Clip &clip = m_clips[index];
    const qint64 localTime = qMax<qint64>(0, nonNegativeTimeDifference(timelineTimeMs, clip.timelineStartMs));
    int nearest = -1;
    qint64 distance = std::numeric_limits<qint64>::max();
    for (int i = 0; i < clip.audioVolumeKeyframes.size(); ++i) {
        const qint64 candidate = absoluteTimeDifference(clip.audioVolumeKeyframes.at(i).timeMs, localTime);
        if (candidate < distance) { distance = candidate; nearest = i; }
    }
    if (nearest < 0 || distance > qMax<qint64>(80, frameDurationMs() * 2)) return false;
    Keyframe &keyframe = clip.audioVolumeKeyframes[nearest];
    keyframe.interpolation = interpolation;
    keyframe.bezierX1 = qBound(0.0, x1, 1.0);
    keyframe.bezierY1 = qBound(-2.0, y1, 2.0);
    keyframe.bezierX2 = qBound(0.0, x2, 1.0);
    keyframe.bezierY2 = qBound(-2.0, y2, 2.0);
    update();
    emit timelineEdited();
    return true;
}

bool TimelineWidget::audioVolumeKeyframeSettings(int clipId, qint64 timelineTimeMs,
    int *interpolation, double *x1, double *y1, double *x2, double *y2) const
{
    const int index = indexForClipId(clipId);
    if (index < 0) return false;
    const Clip &clip = m_clips.at(index);
    const qint64 localTime = qMax<qint64>(0, nonNegativeTimeDifference(timelineTimeMs, clip.timelineStartMs));
    int nearest = -1;
    qint64 distance = std::numeric_limits<qint64>::max();
    for (int i = 0; i < clip.audioVolumeKeyframes.size(); ++i) {
        const qint64 candidate = absoluteTimeDifference(clip.audioVolumeKeyframes.at(i).timeMs, localTime);
        if (candidate < distance) { distance = candidate; nearest = i; }
    }
    if (nearest < 0 || distance > qMax<qint64>(80, frameDurationMs() * 2)) return false;
    const Keyframe &keyframe = clip.audioVolumeKeyframes.at(nearest);
    if (interpolation) *interpolation = static_cast<int>(keyframe.interpolation);
    if (x1) *x1 = keyframe.bezierX1;
    if (y1) *y1 = keyframe.bezierY1;
    if (x2) *x2 = keyframe.bezierX2;
    if (y2) *y2 = keyframe.bezierY2;
    return true;
}

int TimelineWidget::audioVolumeKeyframeCount(int clipId) const
{
    const int index = indexForClipId(clipId);
    return index < 0 ? 0 : m_clips.at(index).audioVolumeKeyframes.size();
}

int TimelineWidget::evaluatedAudioVolume(int clipId, qint64 timelineTimeMs) const
{
    const int index = indexForClipId(clipId);
    if (index < 0) return 100;
    const Clip &clip = m_clips.at(index);
    const auto &frames = clip.audioVolumeKeyframes;
    if (frames.isEmpty()) return clip.audioVolume;
    const qint64 localTime = qBound<qint64>(0, nonNegativeTimeDifference(timelineTimeMs, clip.timelineStartMs), clip.durationMs);
    if (localTime <= frames.first().timeMs) return qRound(frames.first().value);
    if (localTime >= frames.last().timeMs) return qRound(frames.last().value);
    for (int i = 1; i < frames.size(); ++i) {
        const Keyframe &right = frames.at(i), &left = frames.at(i - 1);
        if (localTime <= right.timeMs) {
            const double span = (static_cast<double>(right.timeMs) - static_cast<double>(left.timeMs));
            const double t = span <= 0.0 ? 0.0 : (static_cast<double>(localTime) - static_cast<double>(left.timeMs)) / span;
            const double eased = applyKeyframeInterpolation(t, static_cast<int>(left.interpolation),
                left.bezierX1, left.bezierY1, left.bezierX2, left.bezierY2);
            return qBound(0, qRound(left.value + (right.value - left.value) * eased), 100);
        }
    }
    return clip.audioVolume;
}

bool TimelineWidget::addOpacityKeyframe(int clipId, qint64 timelineTimeMs, int opacity)
{
    const int index = indexForClipId(clipId);
    if (index < 0) return false;
    Clip &clip = m_clips[index];
    const qint64 localTime = qBound<qint64>(0, nonNegativeTimeDifference(timelineTimeMs, clip.timelineStartMs), clip.durationMs);
    const qint64 snappedTime = m_timebase.snapMilliseconds(localTime);
    for (Keyframe &keyframe : clip.opacityKeyframes) {
        if (keyframe.timeMs == snappedTime) { keyframe.value = qBound(0, opacity, 100); update(); emit timelineEdited(); return true; }
    }
    clip.opacityKeyframes.append({snappedTime, static_cast<double>(qBound(0, opacity, 100))});
    std::sort(clip.opacityKeyframes.begin(), clip.opacityKeyframes.end(), [](const Keyframe &a, const Keyframe &b) { return a.timeMs < b.timeMs; });
    update(); emit timelineEdited(); return true;
}
bool TimelineWidget::setOpacityKeyframeInterpolation(int clipId, qint64 timelineTimeMs,
    KeyframeInterpolation interpolation, double x1, double y1, double x2, double y2)
{
    const int index = indexForClipId(clipId);
    if (index < 0 || static_cast<int>(interpolation) < 0
        || static_cast<int>(interpolation) > 4
        || !std::isfinite(x1) || !std::isfinite(y1)
        || !std::isfinite(x2) || !std::isfinite(y2)) return false;
    Clip &clip = m_clips[index];
    const qint64 localTime = qMax<qint64>(0, nonNegativeTimeDifference(timelineTimeMs, clip.timelineStartMs));
    int nearest = -1;
    qint64 distance = std::numeric_limits<qint64>::max();
    for (int i = 0; i < clip.opacityKeyframes.size(); ++i) {
        const qint64 candidate = absoluteTimeDifference(clip.opacityKeyframes.at(i).timeMs, localTime);
        if (candidate < distance) { distance = candidate; nearest = i; }
    }
    if (nearest < 0 || distance > qMax<qint64>(80, frameDurationMs() * 2)) return false;
    Keyframe &keyframe = clip.opacityKeyframes[nearest];
    keyframe.interpolation = interpolation;
    keyframe.bezierX1 = qBound(0.0, x1, 1.0);
    keyframe.bezierY1 = qBound(-2.0, y1, 2.0);
    keyframe.bezierX2 = qBound(0.0, x2, 1.0);
    keyframe.bezierY2 = qBound(-2.0, y2, 2.0);
    update();
    emit timelineEdited();
    return true;
}

bool TimelineWidget::removeOpacityKeyframeAt(int clipId, qint64 timelineTimeMs)
{
    const int index = indexForClipId(clipId);
    if (index < 0) return false;
    Clip &clip = m_clips[index];
    const qint64 localTime = qMax<qint64>(0, nonNegativeTimeDifference(timelineTimeMs, clip.timelineStartMs));
    int nearest = -1; qint64 distance = std::numeric_limits<qint64>::max();
    for (int i = 0; i < clip.opacityKeyframes.size(); ++i) {
        const qint64 candidate = absoluteTimeDifference(clip.opacityKeyframes.at(i).timeMs, localTime);
        if (candidate < distance) { distance = candidate; nearest = i; }
    }
    if (nearest < 0 || distance > qMax<qint64>(80, frameDurationMs() * 2)) return false;
    clip.opacityKeyframes.removeAt(nearest); update(); emit timelineEdited(); return true;
}
int TimelineWidget::opacityKeyframeCount(int clipId) const
{
    const int index = indexForClipId(clipId);
    return index < 0 ? 0 : m_clips.at(index).opacityKeyframes.size();
}
int TimelineWidget::evaluatedOpacity(int clipId, qint64 timelineTimeMs) const
{
    const int index = indexForClipId(clipId);
    if (index < 0) return 100;
    const Clip &clip = m_clips.at(index);
    const auto &frames = clip.opacityKeyframes;
    if (frames.isEmpty()) return clip.opacity;
    const qint64 localTime = qBound<qint64>(0, nonNegativeTimeDifference(timelineTimeMs, clip.timelineStartMs), clip.durationMs);
    if (localTime <= frames.first().timeMs) return qRound(frames.first().value);
    if (localTime >= frames.last().timeMs) return qRound(frames.last().value);
    for (int i = 1; i < frames.size(); ++i) {
        const Keyframe &right = frames.at(i), &left = frames.at(i - 1);
        if (localTime <= right.timeMs) {
            const double span = (static_cast<double>(right.timeMs) - static_cast<double>(left.timeMs));
            const double t = span <= 0.0 ? 0.0 : (static_cast<double>(localTime) - static_cast<double>(left.timeMs)) / span;
            const double eased = applyKeyframeInterpolation(t, static_cast<int>(left.interpolation),
                left.bezierX1, left.bezierY1, left.bezierX2, left.bezierY2);
            return qBound(0, qRound(left.value + (right.value - left.value) * eased), 100);
        }
    }
    return clip.opacity;
}

bool TimelineWidget::setClipTransformSettings(int clipId, int scale, int positionX, int positionY)
{
    const int index = indexForClipId(clipId);
    if (index < 0) return false;
    Clip &clip = m_clips[index];
    clip.scale = qBound(10, scale, 300);
    clip.positionX = qBound(-100, positionX, 100);
    clip.positionY = qBound(-100, positionY, 100);
    update();
    emit timelineEdited();
    return true;
}

bool TimelineWidget::addTransformKeyframe(int clipId, qint64 timelineTimeMs,
                                           int scale, int positionX, int positionY)
{
    const int index = indexForClipId(clipId);
    if (index < 0) return false;
    Clip &clip = m_clips[index];
    const qint64 localTime = qBound<qint64>(0, nonNegativeTimeDifference(timelineTimeMs, clip.timelineStartMs),
                                            clip.durationMs);
    const qint64 snappedTime = m_timebase.snapMilliseconds(localTime);
    for (Clip::TransformKeyframe &keyframe : clip.transformKeyframes) {
        if (keyframe.timeMs == snappedTime) {
            keyframe.scale = qBound(10, scale, 300);
            keyframe.x = qBound(-100, positionX, 100);
            keyframe.y = qBound(-100, positionY, 100);
            update(); emit timelineEdited(); return true;
        }
    }
    clip.transformKeyframes.append({snappedTime, static_cast<double>(qBound(10, scale, 300)),
        static_cast<double>(qBound(-100, positionX, 100)),
        static_cast<double>(qBound(-100, positionY, 100))});
    std::sort(clip.transformKeyframes.begin(), clip.transformKeyframes.end(),
        [](const Clip::TransformKeyframe &a, const Clip::TransformKeyframe &b) {
            return a.timeMs < b.timeMs;
        });
    update(); emit timelineEdited(); return true;
}

bool TimelineWidget::setTransformKeyframeInterpolation(int clipId, qint64 timelineTimeMs,
    KeyframeInterpolation interpolation, double x1, double y1, double x2, double y2)
{
    const int index = indexForClipId(clipId);
    if (index < 0 || static_cast<int>(interpolation) < 0
        || static_cast<int>(interpolation) > 4
        || !std::isfinite(x1) || !std::isfinite(y1)
        || !std::isfinite(x2) || !std::isfinite(y2)) return false;
    Clip &clip = m_clips[index];
    const qint64 localTime = qMax<qint64>(0, nonNegativeTimeDifference(timelineTimeMs, clip.timelineStartMs));
    int nearest = -1;
    qint64 distance = std::numeric_limits<qint64>::max();
    for (int i = 0; i < clip.transformKeyframes.size(); ++i) {
        const qint64 candidate = absoluteTimeDifference(clip.transformKeyframes.at(i).timeMs, localTime);
        if (candidate < distance) { distance = candidate; nearest = i; }
    }
    if (nearest < 0 || distance > qMax<qint64>(80, frameDurationMs() * 2)) return false;
    Clip::TransformKeyframe &keyframe = clip.transformKeyframes[nearest];
    keyframe.interpolation = interpolation;
    keyframe.bezierX1 = qBound(0.0, x1, 1.0);
    keyframe.bezierY1 = qBound(-2.0, y1, 2.0);
    keyframe.bezierX2 = qBound(0.0, x2, 1.0);
    keyframe.bezierY2 = qBound(-2.0, y2, 2.0);
    update();
    emit timelineEdited();
    return true;
}

bool TimelineWidget::transformKeyframeSettings(int clipId, qint64 timelineTimeMs,
    int *interpolation, double *x1, double *y1, double *x2, double *y2) const
{
    const int index = indexForClipId(clipId);
    if (index < 0) return false;
    const Clip &clip = m_clips.at(index);
    const qint64 localTime = qMax<qint64>(0, nonNegativeTimeDifference(timelineTimeMs, clip.timelineStartMs));
    int nearest = -1;
    qint64 distance = std::numeric_limits<qint64>::max();
    for (int i = 0; i < clip.transformKeyframes.size(); ++i) {
        const qint64 candidate = absoluteTimeDifference(clip.transformKeyframes.at(i).timeMs, localTime);
        if (candidate < distance) { distance = candidate; nearest = i; }
    }
    if (nearest < 0 || distance > qMax<qint64>(80, frameDurationMs() * 2)) return false;
    const Clip::TransformKeyframe &keyframe = clip.transformKeyframes.at(nearest);
    if (interpolation) *interpolation = static_cast<int>(keyframe.interpolation);
    if (x1) *x1 = keyframe.bezierX1;
    if (y1) *y1 = keyframe.bezierY1;
    if (x2) *x2 = keyframe.bezierX2;
    if (y2) *y2 = keyframe.bezierY2;
    return true;
}

bool TimelineWidget::removeTransformKeyframeAt(int clipId, qint64 timelineTimeMs)
{
    const int index = indexForClipId(clipId);
    if (index < 0) return false;
    Clip &clip = m_clips[index];
    const qint64 localTime = qMax<qint64>(0, nonNegativeTimeDifference(timelineTimeMs, clip.timelineStartMs));
    int nearest = -1;
    qint64 distance = std::numeric_limits<qint64>::max();
    for (int i = 0; i < clip.transformKeyframes.size(); ++i) {
        const qint64 candidate = absoluteTimeDifference(clip.transformKeyframes.at(i).timeMs, localTime);
        if (candidate < distance) { distance = candidate; nearest = i; }
    }
    if (nearest < 0 || distance > qMax<qint64>(80, frameDurationMs() * 2)) return false;
    clip.transformKeyframes.removeAt(nearest);
    update(); emit timelineEdited(); return true;
}

int TimelineWidget::transformKeyframeCount(int clipId) const
{
    const int index = indexForClipId(clipId);
    return index < 0 ? 0 : m_clips.at(index).transformKeyframes.size();
}

void TimelineWidget::evaluatedTransform(int clipId, qint64 timelineTimeMs,
                                         int *scale, int *positionX, int *positionY) const
{
    const int index = indexForClipId(clipId);
    if (index < 0) return;
    const Clip &clip = m_clips.at(index);
    double s = clip.scale, x = clip.positionX, y = clip.positionY;
    const auto &frames = clip.transformKeyframes;
    if (!frames.isEmpty()) {
        const qint64 localTime = qBound<qint64>(0, nonNegativeTimeDifference(timelineTimeMs, clip.timelineStartMs),
                                                clip.durationMs);
        const Clip::TransformKeyframe *left = &frames.first();
        const Clip::TransformKeyframe *right = &frames.last();
        if (localTime <= frames.first().timeMs) right = left;
        else if (localTime >= frames.last().timeMs) left = right;
        else {
            for (int i = 1; i < frames.size(); ++i) {
                if (localTime <= frames.at(i).timeMs) {
                    left = &frames.at(i - 1); right = &frames.at(i); break;
                }
            }
        }
        const double span = static_cast<double>(right->timeMs - left->timeMs);
        const double t = span <= 0.0 ? 0.0
            : qBound(0.0, static_cast<double>(localTime - left->timeMs) / span, 1.0);
        const double eased = applyKeyframeInterpolation(t, static_cast<int>(left->interpolation),
                left->bezierX1, left->bezierY1, left->bezierX2, left->bezierY2);
        s = left->scale + (right->scale - left->scale) * eased;
        x = left->x + (right->x - left->x) * eased;
        y = left->y + (right->y - left->y) * eased;
    }
    if (scale) *scale = qBound(10, qRound(s), 300);
    if (positionX) *positionX = qBound(-100, qRound(x), 100);
    if (positionY) *positionY = qBound(-100, qRound(y), 100);
}

bool TimelineWidget::clipAtTime(qint64 positionMs, ClipInfo *result) const
{
    int bestIndex = -1;
    int bestTrack = -1;

    for (int i = 0; i < m_clips.size(); ++i) {
        const Clip &clip = m_clips.at(i);
        if (clip.track >= 3) continue;

        const qint64 clipEnd = saturatingAdd(clip.timelineStartMs, clip.durationMs);
        if (positionMs >= clip.timelineStartMs && positionMs < clipEnd
            && clip.track > bestTrack) {
            bestIndex = i;
            bestTrack = clip.track;
        }
    }

    if (bestIndex < 0) return false;

    const Clip &clip = m_clips.at(bestIndex);
    if (result) {
        result->id = clip.id;
        result->path = clip.path;
        result->track = clip.track;
        result->timelineStartMs = clip.timelineStartMs;
        result->sourceInMs = clip.sourceInMs;
        result->durationMs = clip.durationMs;
        result->brightness = clip.brightness; result->contrast = clip.contrast;
        result->saturation = clip.saturation; result->shadows = clip.shadows;
        result->midtones = clip.midtones; result->highlights = clip.highlights;
        result->redCurve = clip.redCurve; result->greenCurve = clip.greenCurve;
        result->blueCurve = clip.blueCurve;
        result->scale = clip.scale; result->positionX = clip.positionX;
        result->positionY = clip.positionY;
    }
    return true;
}

QVector<TimelineWidget::ClipInfo> TimelineWidget::clipsAtTimeOnTrack(
    qint64 positionMs, int track) const
{
    QVector<ClipInfo> result;
    if (track < 0 || track >= kTrackCount) return result;

    const auto readClip = [](const QJsonObject &item, int parentTrack,
                             int nestedTrack, qint64 absoluteStart,
                             double accumulatedRate, bool multicamSource) {
        ClipInfo clip;
        clip.id = item.value("id").toInt(-1);
        clip.path = item.value("path").toString();
        clip.track = parentTrack;
        clip.nestedTrack = nestedTrack;
        clip.timelineStartMs = absoluteStart;
        clip.sourceInMs = static_cast<qint64>(item.value("sourceInMs").toDouble());
        clip.durationMs = qMax<qint64>(1, qRound64(
            item.value("durationMs").toDouble() / accumulatedRate));
        clip.playbackRate = item.value("playbackRate").toDouble(1.0)
            * accumulatedRate;
        clip.nestedSequence = false;
        clip.nestedContent = nestedTrack >= 0;
        clip.multicamSource = multicamSource;
        const QJsonObject color = item.value("color").toObject();
        clip.brightness = color.value("brightness").toInt(0);
        clip.contrast = color.value("contrast").toInt(0);
        clip.saturation = color.value("saturation").toInt(100);
        clip.shadows = color.value("shadows").toInt(0);
        clip.midtones = color.value("midtones").toInt(0);
        clip.highlights = color.value("highlights").toInt(0);
        clip.redCurve = color.value("redCurve").toInt(0);
        clip.greenCurve = color.value("greenCurve").toInt(0);
        clip.blueCurve = color.value("blueCurve").toInt(0);
        for (const QJsonValue &frameValue : item.value("saturationKeyframes").toArray()) {
            if (!frameValue.isObject()) continue;
            const QJsonObject frame = frameValue.toObject();
            clip.saturationKeyframes.append(QPointF(
                qMax<qint64>(0, qRound64(frame.value("timeMs").toDouble())),
                static_cast<double>(qBound(0, frame.value("value").toInt(100), 200))));
        }
        std::sort(clip.saturationKeyframes.begin(), clip.saturationKeyframes.end(),
            [](const QPointF &a, const QPointF &b) { return a.x() < b.x(); });
        clip.scale = item.value("scale").toInt(100);
        clip.positionX = item.value("positionX").toInt(0);
        clip.positionY = item.value("positionY").toInt(0);
        clip.opacity = item.value("opacity").toInt(100);
        clip.blur = qBound(0, item.value("blur").toInt(0), 100);
        clip.sharpen = qBound(0, item.value("sharpen").toInt(0), 100);
        clip.vignette = qBound(0, item.value("vignette").toInt(0), 100);
        clip.blendMode = item.value("blendMode").toInt(0);
        clip.audioVolume = item.value("audioVolume").toInt(100);
        clip.audioMuted = item.value("audioMuted").toBool(false);
        const QJsonArray volumeFrames = item.value("audioVolumeKeyframes").toArray();
        for (const QJsonValue &frameValue : volumeFrames) {
            const QJsonObject frame = frameValue.toObject();
            const double localTime = frame.value("timeMs").toDouble();
            const double absoluteTime = absoluteStart + localTime / accumulatedRate;
            const double volume = frame.value("value").toDouble(100.0);
            clip.audioVolumeKeyframes.append(QPointF(absoluteTime, volume));
            AudioVolumeKeyframeInfo automation;
            automation.timeMs = qRound64(absoluteTime);
            automation.value = volume;
            automation.interpolation = qBound(0, frame.value("interpolation").toInt(0), 4);
            automation.bezierX1 = qBound(0.0, frame.value("bezierX1").toDouble(0.25), 1.0);
            automation.bezierY1 = qBound(-2.0, frame.value("bezierY1").toDouble(0.1), 2.0);
            automation.bezierX2 = qBound(0.0, frame.value("bezierX2").toDouble(0.25), 1.0);
            automation.bezierY2 = qBound(-2.0, frame.value("bezierY2").toDouble(1.0), 2.0);
            clip.audioVolumeAutomation.append(automation);
        }
        std::sort(clip.audioVolumeAutomation.begin(), clip.audioVolumeAutomation.end(),
            [](const AudioVolumeKeyframeInfo &a, const AudioVolumeKeyframeInfo &b) {
                return a.timeMs < b.timeMs;
            });
        // Fade durations live in the child sequence's clock. Convert them
        // to parent timeline time just like clip duration and keyframes.
        clip.fadeInMs = qMax(0, qRound(item.value("fadeInMs").toDouble()
                                      / accumulatedRate));
        clip.fadeOutMs = qMax(0, qRound(item.value("fadeOutMs").toDouble()
                                       / accumulatedRate));
        clip.videoTransitionInMs = qMax(0, qRound(item.value("videoTransitionInMs").toDouble()
                                                  / accumulatedRate));
        clip.videoTransitionOutMs = qMax(0, qRound(item.value("videoTransitionOutMs").toDouble()
                                                   / accumulatedRate));
        return clip;
    };

    const auto toSafeTimelineTime = [](double value, qint64 *time) {
        // The upper bound is exclusive: double cannot represent qint64 max
        // separately from 2^63, while -2^63 is exactly representable.
        constexpr double kQint64UpperExclusive = 9223372036854775808.0;
        constexpr double kQint64LowerInclusive = -9223372036854775808.0;
        if (!time || !std::isfinite(value) || value < kQint64LowerInclusive
            || value >= kQint64UpperExclusive) return false;
        *time = static_cast<qint64>(value);
        return true;
    };
    const auto toSafeRoundedTimelineTime = [&](double value, qint64 *time) {
        if (!std::isfinite(value)) return false;
        const double rounded = std::round(value);
        return toSafeTimelineTime(rounded, time);
    };

    std::function<void(const QJsonArray &, const QJsonArray &, qint64, qint64, int, int, double, bool)> collectNested;
    collectNested = [&](const QJsonArray &children, const QJsonArray &trackStates,
                        qint64 localPosition, qint64 absoluteOffset,
                        int parentTrack, int depth, double accumulatedRate, bool inMulticam) {
        if (depth > 8 || !std::isfinite(accumulatedRate) || accumulatedRate <= 0.0) return;
        for (const QJsonValue &value : children) {
            if (!value.isObject()) continue;
            const QJsonObject item = value.toObject();
            qint64 start = 0;
            qint64 duration = 0;
            if (!toSafeTimelineTime(item.value("timelineStartMs").toDouble(), &start)
                || !toSafeTimelineTime(item.value("durationMs").toDouble(), &duration)
                || duration <= 0) continue;
            if (localPosition < start
                || localPosition >= saturatingAdd(start, duration)) continue;

            qint64 scaledStart = 0;
            if (!toSafeRoundedTimelineTime(start / accumulatedRate, &scaledStart))
                continue;
            const qint64 absoluteStart = saturatingAdd(absoluteOffset, scaledStart);
            if (item.value("nestedSequence").toBool(false)) {
                const double nestedRate = item.value("playbackRate").toDouble(1.0);
                const double combinedRate = accumulatedRate * nestedRate;
                if (!std::isfinite(nestedRate) || nestedRate <= 0.0
                    || !std::isfinite(combinedRate) || combinedRate <= 0.0) continue;
                qint64 nestedPosition = 0;
                const double scaledPosition = static_cast<double>(
                    nonNegativeTimeDifference(localPosition, start)) * nestedRate;
                if (!toSafeRoundedTimelineTime(scaledPosition, &nestedPosition)) continue;
                collectNested(item.value("nestedClips").toArray(),
                    item.value("nestedTrackStates").toArray(),
                    nestedPosition, absoluteStart, parentTrack, depth + 1,
                    combinedRate,
                    inMulticam || item.value("multicamSource").toBool(false));
                continue;
            }

            const int childTrack = item.value("track").toInt(-1);
            // Nested video layers map only to video tracks; nested audio layers
            // map only to audio tracks. Preserve the child track index so the
            // playback mixer can route each layer independently.
            if (childTrack < 0 || childTrack >= kTrackCount
                || (parentTrack < 3 && childTrack >= 3)
                || (parentTrack >= 3 && childTrack < 3)) continue;
            ClipInfo resolved = readClip(item, parentTrack, childTrack,
                                          absoluteStart, accumulatedRate, inMulticam);
            if (childTrack < trackStates.size())
                resolved.nestedTrackMuted = trackStates.at(childTrack).toObject()
                    .value("muted").toBool(false);
            result.append(resolved);
        }
    };

    for (const Clip &clip : m_clips) {
        if (clip.track != track || positionMs < clip.timelineStartMs
            || positionMs >= saturatingAdd(clip.timelineStartMs, clip.durationMs)) continue;

        if (clip.nestedSequence) {
            const double nestedRate = qMax(0.01, clip.playbackRate);
            collectNested(clip.nestedClips, clip.nestedTrackStates,
                qRound64(static_cast<double>(nonNegativeTimeDifference(
                    positionMs, clip.timelineStartMs)) * nestedRate),
                clip.timelineStartMs, track, 0, nestedRate, clip.multicamSource);
        } else {
            QJsonObject item;
            item.insert("id", clip.id);
            item.insert("path", clip.path);
            item.insert("sourceInMs", static_cast<double>(clip.sourceInMs));
            item.insert("durationMs", static_cast<double>(clip.durationMs));
            item.insert("playbackRate", clip.playbackRate);
        item.insert("keyframeInterpolation", static_cast<int>(clip.keyframeInterpolation));
        item.insert("bezierX1", clip.bezierX1); item.insert("bezierY1", clip.bezierY1);
        item.insert("bezierX2", clip.bezierX2); item.insert("bezierY2", clip.bezierY2);
            QJsonObject color;
            color.insert("brightness", clip.brightness);
            color.insert("contrast", clip.contrast);
            color.insert("saturation", clip.saturation);
            color.insert("shadows", clip.shadows);
            color.insert("midtones", clip.midtones);
            color.insert("highlights", clip.highlights);
            color.insert("redCurve", clip.redCurve);
            color.insert("greenCurve", clip.greenCurve);
            color.insert("blueCurve", clip.blueCurve);
            item.insert("color", color);
            item.insert("scale", clip.scale);
            item.insert("positionX", clip.positionX);
            item.insert("positionY", clip.positionY);
            item.insert("opacity", clip.opacity);
            item.insert("blur", clip.blur);
            item.insert("sharpen", clip.sharpen);
            item.insert("vignette", clip.vignette);
            item.insert("blendMode", clip.blendMode);
            item.insert("audioVolume", clip.audioVolume);
            item.insert("audioMuted", clip.audioMuted);
            item.insert("fadeInMs", clip.fadeInMs);
            item.insert("fadeOutMs", clip.fadeOutMs);
            item.insert("videoTransitionInMs", clip.videoTransitionInMs);
            item.insert("videoTransitionOutMs", clip.videoTransitionOutMs);
            QJsonArray volumeFrames;
            for (const Keyframe &keyframe : clip.audioVolumeKeyframes) {
                QJsonObject frame;
                frame.insert("timeMs", static_cast<double>(keyframe.timeMs));
                frame.insert("value", keyframe.value);
                frame.insert("interpolation", static_cast<int>(keyframe.interpolation));
                frame.insert("bezierX1", keyframe.bezierX1);
                frame.insert("bezierY1", keyframe.bezierY1);
                frame.insert("bezierX2", keyframe.bezierX2);
                frame.insert("bezierY2", keyframe.bezierY2);
                volumeFrames.append(frame);
            }
            item.insert("audioVolumeKeyframes", volumeFrames);
            result.append(readClip(item, track, -1, clip.timelineStartMs, 1.0, false));
        }
    }

    std::stable_sort(result.begin(), result.end(),
        [](const ClipInfo &a, const ClipInfo &b) {
            if (a.nestedTrack != b.nestedTrack)
                return a.nestedTrack < b.nestedTrack;
            return a.timelineStartMs < b.timelineStartMs;
        });
    return result;
}

bool TimelineWidget::clipAtTimeOnTrack(qint64 positionMs, int track,
                                       ClipInfo *result) const
{
    const QVector<ClipInfo> clips = clipsAtTimeOnTrack(positionMs, track);
    if (clips.isEmpty()) return false;
    if (result) *result = clips.last();
    return true;
}

bool TimelineWidget::nextVideoClipAtOrAfter(qint64 positionMs, ClipInfo *result) const
{
    int bestIndex = -1;
    qint64 bestStart = std::numeric_limits<qint64>::max();

    for (int i = 0; i < m_clips.size(); ++i) {
        const Clip &clip = m_clips.at(i);
        if (clip.track >= 3 || clip.timelineStartMs < positionMs) continue;

        if (clip.timelineStartMs < bestStart) {
            bestIndex = i;
            bestStart = clip.timelineStartMs;
        }
    }

    if (bestIndex < 0) return false;

    const Clip &clip = m_clips.at(bestIndex);
    if (result) {
        result->id = clip.id;
        result->path = clip.path;
        result->track = clip.track;
        result->timelineStartMs = clip.timelineStartMs;
        result->sourceInMs = clip.sourceInMs;
        result->durationMs = clip.durationMs;
        result->brightness = clip.brightness; result->contrast = clip.contrast;
        result->saturation = clip.saturation; result->shadows = clip.shadows;
        result->midtones = clip.midtones; result->highlights = clip.highlights;
        result->redCurve = clip.redCurve; result->greenCurve = clip.greenCurve;
        result->blueCurve = clip.blueCurve;
        result->scale = clip.scale; result->positionX = clip.positionX;
        result->positionY = clip.positionY;
    }
    return true;
}
qint64 TimelineWidget::sequenceDurationMs() const
{
    qint64 result = 0;
    for (const Clip &clip : m_clips)
        result = qMax(result, saturatingAdd(clip.timelineStartMs, clip.durationMs));
    return result;
}

qint64 TimelineWidget::playheadMs() const
{
    return m_playheadMs;
}

void TimelineWidget::setPlayheadMs(qint64 positionMs, bool notify)
{
    m_playheadMs = m_timebase.snapMilliseconds(qMax<qint64>(0, positionMs));
    update();
    if (notify) emit playheadChanged(m_playheadMs);
}

int TimelineWidget::indexForClipId(int clipId) const
{
    for (int i = 0; i < m_clips.size(); ++i) {
        if (m_clips.at(i).id == clipId) return i;
    }
    return -1;
}

void TimelineWidget::clearClips()
{
    m_clips.clear();
    m_markers.clear();
    emit markersChanged();
    m_selectedClip = -1;
    m_nextClipId = 1;
    m_playheadMs = 0;
    m_dragMode = DragMode::None;
    updateCanvasSize();
    update();
    emit playheadChanged(0);
    emit timelineEdited();
}

bool TimelineWidget::splitSelectedClipAtPlayhead()
{
    if (m_selectedClip < 0 || m_selectedClip >= m_clips.size()) return false;

    const Clip original = m_clips.at(m_selectedClip);
    if (isTrackLocked(original.track)) return false;
    const qint64 clipEnd = saturatingAdd(original.timelineStartMs, original.durationMs);
    if (m_playheadMs <= saturatingAdd(original.timelineStartMs, kMinimumClipDurationMs)
        || m_playheadMs >= clipEnd - kMinimumClipDurationMs) {
        return false;
    }

    const qint64 leftDuration = nonNegativeTimeDifference(m_playheadMs, original.timelineStartMs);
    Clip right = original;
    right.id = m_nextClipId++;
    right.timelineStartMs = m_playheadMs;
    right.sourceInMs = saturatingAdd(right.sourceInMs,
        saturatingRoundedScale(leftDuration, original.playbackRate));
    right.durationMs -= leftDuration;

    m_clips[m_selectedClip].durationMs = leftDuration;
    divideAtCut(m_clips[m_selectedClip], right, leftDuration);
    m_clips.insert(m_selectedClip + 1, right);
    ++m_selectedClip;
    m_selectedClipIds.clear();
    m_selectedClipIds.insert(right.id);

    updateCanvasSize();
    update();
    emit timelineEdited();
    return true;
}

void TimelineWidget::divideAtCut(Clip &left, Clip &right, qint64 cutMs)
{
    // Keyframe times are relative to the clip start. Both halves get a keyframe
    // with the value at the cut, so neither changes on screen or in sound.
    const auto divide = [cutMs](auto &leftFrames, auto &rightFrames, int fixedMode,
                                const Clip &clip, auto interpolate) {
        if (leftFrames.isEmpty()) return;
        const auto frames = leftFrames;
        int after = 0;
        while (after < frames.size() && frames.at(after).timeMs < cutMs) ++after;
        auto boundary = frames.at(qMin(after, static_cast<int>(frames.size()) - 1));
        if (after > 0 && after < frames.size() && boundary.timeMs != cutMs) {
            const auto &from = frames.at(after - 1);
            const auto &to = frames.at(after);
            const double t = static_cast<double>(cutMs - from.timeMs) / (to.timeMs - from.timeMs);
            const double eased = fixedMode >= 0
                ? applyKeyframeInterpolation(t, fixedMode, clip.bezierX1, clip.bezierY1,
                                             clip.bezierX2, clip.bezierY2)
                : applyKeyframeInterpolation(t, static_cast<int>(from.interpolation),
                                             from.bezierX1, from.bezierY1, from.bezierX2, from.bezierY2);
            boundary = from;
            interpolate(boundary, to, eased);
        } else if (after >= frames.size()) {
            boundary = frames.last();
        }
        leftFrames.clear();
        rightFrames.clear();
        for (const auto &frame : frames) {
            if (frame.timeMs < cutMs) leftFrames.append(frame);
            if (frame.timeMs > cutMs) {
                auto shifted = frame;
                shifted.timeMs -= cutMs;
                rightFrames.append(shifted);
            }
        }
        boundary.timeMs = cutMs;
        leftFrames.append(boundary);
        boundary.timeMs = 0;
        rightFrames.prepend(boundary);
    };
    const auto value = [](Keyframe &result, const Keyframe &to, double eased) {
        result.value += (to.value - result.value) * eased;
    };
    const Clip original = left;
    const int clipMode = static_cast<int>(original.keyframeInterpolation);
    divide(left.brightnessKeyframes, right.brightnessKeyframes, clipMode, original, value);
    divide(left.contrastKeyframes, right.contrastKeyframes, clipMode, original, value);
    divide(left.saturationKeyframes, right.saturationKeyframes, clipMode, original, value);
    divide(left.opacityKeyframes, right.opacityKeyframes, -1, original, value);
    divide(left.audioVolumeKeyframes, right.audioVolumeKeyframes, -1, original, value);
    divide(left.transformKeyframes, right.transformKeyframes, -1, original,
        [](Clip::TransformKeyframe &result, const Clip::TransformKeyframe &to, double eased) {
            result.scale += (to.scale - result.scale) * eased;
            result.x += (to.x - result.x) * eased;
            result.y += (to.y - result.y) * eased;
        });

    // Fades and transitions belong to the outer edges, not to the new cut.
    left.fadeOutMs = 0;
    left.videoTransitionOutMs = 0;
    right.fadeInMs = 0;
    right.videoTransitionInMs = 0;
    left.fadeInMs = static_cast<int>(qMin<qint64>(left.fadeInMs, left.durationMs));
    right.fadeOutMs = static_cast<int>(qMin<qint64>(right.fadeOutMs, right.durationMs));
}

int TimelineWidget::splitAllClipsAtPlayhead()
{
    const qint64 splitTime = m_timebase.snapMilliseconds(
        qMax<qint64>(0, m_playheadMs));
    int splitCount = 0;
    int lastRightClipId = -1;

    // Iterate backwards so inserting right-hand segments never invalidates
    // the indices of clips that are still waiting to be examined.
    for (int i = m_clips.size() - 1; i >= 0; --i) {
        const Clip original = m_clips.at(i);
        if (isTrackLocked(original.track) || !isTrackTargeted(original.track)) continue;

        const qint64 clipEnd = saturatingAdd(original.timelineStartMs, original.durationMs);
        if (splitTime <= saturatingAdd(original.timelineStartMs, kMinimumClipDurationMs)
            || splitTime >= clipEnd - kMinimumClipDurationMs) continue;

        const qint64 leftDuration = nonNegativeTimeDifference(splitTime, original.timelineStartMs);
        Clip right = original;
        right.id = m_nextClipId++;
        right.timelineStartMs = splitTime;
        right.sourceInMs = saturatingAdd(right.sourceInMs,
            saturatingRoundedScale(leftDuration, original.playbackRate));
        right.durationMs -= leftDuration;

        m_clips[i].durationMs = leftDuration;
        divideAtCut(m_clips[i], right, leftDuration);
        m_clips.insert(i + 1, right);
        lastRightClipId = right.id;
        ++splitCount;
    }

    if (splitCount == 0) return 0;

    m_selectedClip = indexForClipId(lastRightClipId);
    m_selectedClipIds.clear();
    if (lastRightClipId >= 0) m_selectedClipIds.insert(lastRightClipId);
    updateCanvasSize();
    update();
    emit timelineEdited();
    return splitCount;
}

bool TimelineWidget::deleteSelectedClip()
{
    if (m_selectedClip < 0 || m_selectedClip >= m_clips.size()) return false;

    if (m_selectedClipIds.size() > 1) {
        // Treat a multi-delete as one operation: do not partially delete a
        // selection that includes a clip on a locked track.
        for (const Clip &clip : m_clips) {
            if (m_selectedClipIds.contains(clip.id) && isTrackLocked(clip.track))
                return false;
        }
        for (int i = m_clips.size() - 1; i >= 0; --i) {
            if (m_selectedClipIds.contains(m_clips.at(i).id))
                m_clips.removeAt(i);
        }
        m_selectedClip = -1;
        m_selectedClipIds.clear();
        m_dragGroupSnapshot.clear();
    } else {
        if (isTrackLocked(m_clips.at(m_selectedClip).track)) return false;
        m_selectedClipIds.clear();
        m_clips.removeAt(m_selectedClip);
        if (m_clips.isEmpty()) m_selectedClip = -1;
        else m_selectedClip = qMin(m_selectedClip, m_clips.size() - 1);
    }

    updateCanvasSize();
    update();
    emit timelineEdited();
    return true;
}

bool TimelineWidget::rippleDeleteSelectedClip()
{
    if (m_selectedClip < 0 || m_selectedClip >= m_clips.size()) return false;

    QSet<int> ids = m_selectedClipIds;
    if (ids.isEmpty()) ids.insert(m_clips.at(m_selectedClip).id);

    qint64 rippleStart = std::numeric_limits<qint64>::max();
    qint64 rippleEnd = 0;
    for (const Clip &clip : m_clips) {
        if (!ids.contains(clip.id)) continue;
        if (isTrackLocked(clip.track)) return false;
        rippleStart = qMin(rippleStart, clip.timelineStartMs);
        rippleEnd = qMax(rippleEnd, saturatingAdd(clip.timelineStartMs, clip.durationMs));
    }
    if (rippleStart == std::numeric_limits<qint64>::max()
        || rippleEnd <= rippleStart) return false;

    const qint64 rippleDuration = nonNegativeTimeDifference(rippleEnd, rippleStart);
    const int sourceTrack = m_clips.at(m_selectedClip).track;
    // The source track always ripples; any additional sync-locked track
    // follows the edit. Refuse the edit if one of those tracks is locked.
    for (const Clip &clip : m_clips) {
        const bool followsRipple = clip.track == sourceTrack || isTrackSyncLocked(clip.track);
        if (!ids.contains(clip.id) && followsRipple
            && clip.timelineStartMs >= rippleEnd && isTrackLocked(clip.track))
            return false;
    }

    for (int i = m_clips.size() - 1; i >= 0; --i) {
        if (ids.contains(m_clips.at(i).id))
            m_clips.removeAt(i);
    }
    for (Clip &clip : m_clips) {
        const bool followsRipple = clip.track == sourceTrack || isTrackSyncLocked(clip.track);
        if (followsRipple && clip.timelineStartMs >= rippleEnd)
            clip.timelineStartMs = qMax<qint64>(0,
                m_timebase.snapMilliseconds(saturatingTimeDifference(clip.timelineStartMs, rippleDuration)));
    }

    m_selectedClip = -1;
    m_selectedClipIds.clear();
    m_dragGroupSnapshot.clear();
    m_playheadMs = rippleStart;
    updateCanvasSize();
    update();
    emit playheadChanged(m_playheadMs);
    emit timelineEdited();
    return true;
}

bool TimelineWidget::slipClip(int clipId, qint64 deltaMs)
{
    const int index = indexForClipId(clipId);
    if (index < 0 || deltaMs == 0) return false;
    Clip &clip = m_clips[index];
    if (!clip.durationKnown || clip.sourceDurationMs <= 0
        || !std::isfinite(clip.playbackRate) || clip.playbackRate <= 0.0
        || clip.durationMs <= 0) return false;

    // Work in long double until the requested source position is clamped.
    // In particular, negating INT64_MIN and multiplying a very large drag
    // distance by the playback rate must never overflow an integer.
    const std::uint64_t requestedMagnitude = deltaMs < 0
        ? static_cast<std::uint64_t>(-(deltaMs + 1)) + 1u
        : static_cast<std::uint64_t>(deltaMs);
    const std::uint64_t maximumSignedMagnitude =
        static_cast<std::uint64_t>(std::numeric_limits<qint64>::max());
    const qint64 snapInput = static_cast<qint64>(
        std::min(requestedMagnitude, maximumSignedMagnitude));
    const qint64 snappedMagnitude = m_timebase.snapMilliseconds(snapInput);
    const long double snappedDelta = deltaMs < 0
        ? -static_cast<long double>(snappedMagnitude)
        : static_cast<long double>(snappedMagnitude);

    const long double sourceSpan =
        static_cast<long double>(clip.durationMs) * clip.playbackRate;
    if (!std::isfinite(sourceSpan) || sourceSpan < 0.0L) return false;
    const long double maximumSourceIn = std::max(
        0.0L, static_cast<long double>(clip.sourceDurationMs) - sourceSpan);
    const long double requestedSourceIn =
        static_cast<long double>(clip.sourceInMs) + snappedDelta * clip.playbackRate;
    const long double boundedSourceIn = std::clamp(
        requestedSourceIn, 0.0L, maximumSourceIn);
    const qint64 nextSourceIn = static_cast<qint64>(std::floor(
        boundedSourceIn + 0.5L));
    if (nextSourceIn == clip.sourceInMs) return false;

    clip.sourceInMs = nextSourceIn;
    update();
    emit timelineEdited();
    return true;
}


bool TimelineWidget::slideClip(int clipId, qint64 deltaMs)
{
    const int selectedIndex = indexForClipId(clipId);
    if (selectedIndex < 0 || deltaMs == 0) return false;
    const Clip selected = m_clips.at(selectedIndex);
    const qint64 selectedEnd = saturatingAdd(selected.timelineStartMs, selected.durationMs);
    int previousIndex = -1;
    int nextIndex = -1;
    for (int i = 0; i < m_clips.size(); ++i) {
        const Clip &candidate = m_clips.at(i);
        if (candidate.id == clipId || candidate.track != selected.track) continue;
        if (saturatingAdd(candidate.timelineStartMs, candidate.durationMs) == selected.timelineStartMs)
            previousIndex = i;
        if (candidate.timelineStartMs == selectedEnd)
            nextIndex = i;
    }
    if (previousIndex < 0 || nextIndex < 0
        || isTrackLocked(selected.track)) return false;
    const Clip previous = m_clips.at(previousIndex);
    const Clip next = m_clips.at(nextIndex);
    if (isTrackLocked(previous.track) || isTrackLocked(next.track)) return false;

    if (!previous.durationKnown || previous.sourceDurationMs <= 0
        || previous.playbackRate <= 0.0 || next.playbackRate <= 0.0) return false;
    const qint64 minimumDelta = std::max<qint64>({
        -selected.timelineStartMs,
        kMinimumClipDurationMs - previous.durationMs,
        -qFloor(static_cast<double>(next.sourceInMs) / next.playbackRate)
    });
    qint64 maximumDelta = next.durationMs - kMinimumClipDurationMs;
    const qint64 previousSourceRemaining = saturatingTimeDifference(
        saturatingTimeDifference(previous.sourceDurationMs, previous.sourceInMs),
        saturatingRoundedScale(previous.durationMs, previous.playbackRate));
    maximumDelta = qMin(maximumDelta, qFloor(
        static_cast<double>(previousSourceRemaining) / previous.playbackRate));
    if (minimumDelta > maximumDelta) return false;

    const qint64 snappedDelta = deltaMs < 0
        ? -m_timebase.snapMilliseconds(positiveTimeMagnitude(deltaMs))
        : m_timebase.snapMilliseconds(deltaMs);
    const qint64 safeDelta = qBound(minimumDelta, snappedDelta, maximumDelta);
    if (safeDelta == 0) return false;

    Clip &previousClip = m_clips[previousIndex];
    Clip &selectedClip = m_clips[selectedIndex];
    Clip &nextClip = m_clips[nextIndex];
    previousClip.durationMs = saturatingAdd(previous.durationMs, safeDelta);
    selectedClip.timelineStartMs = saturatingAdd(selected.timelineStartMs, safeDelta);
    nextClip.timelineStartMs = saturatingAdd(next.timelineStartMs, safeDelta);
    nextClip.sourceInMs = saturatingAdd(nextClip.sourceInMs,
        saturatingRoundedScale(safeDelta, nextClip.playbackRate));
    nextClip.durationMs = saturatingTimeDifference(nextClip.durationMs, safeDelta);
    updateCanvasSize();
    update();
    emit timelineEdited();
    return true;
}

bool TimelineWidget::rateStretchClip(int clipId, qint64 newDurationMs)
{
    const int index = indexForClipId(clipId);
    if (index < 0 || isTrackLocked(m_clips.at(index).track)) return false;
    Clip &clip = m_clips[index];
    if (newDurationMs < kMinimumClipDurationMs || newDurationMs == clip.durationMs)
        return false;
    const qint64 sourceSpanMs = saturatingRoundedScale(clip.durationMs, clip.playbackRate);
    if (clip.durationKnown && clip.sourceDurationMs > 0
        && (clip.sourceInMs > clip.sourceDurationMs
            || sourceSpanMs > saturatingTimeDifference(clip.sourceDurationMs, clip.sourceInMs)))
        return false;
    const double nextRate = static_cast<double>(sourceSpanMs) / static_cast<double>(newDurationMs);
    if (nextRate < 0.25 || nextRate > 4.0) return false;
    clip.durationMs = newDurationMs;
    clip.playbackRate = nextRate;
    updateCanvasSize();
    update();
    emit timelineEdited();
    return true;
}

bool TimelineWidget::rollEditClip(int clipId, qint64 deltaMs)
{
    const int outgoingIndex = indexForClipId(clipId);
    if (outgoingIndex < 0 || deltaMs == 0) return false;

    const Clip outgoingSnapshot = m_clips.at(outgoingIndex);
    if (isTrackLocked(outgoingSnapshot.track) || outgoingSnapshot.playbackRate <= 0.0)
        return false;

    const qint64 cutTime = saturatingAdd(outgoingSnapshot.timelineStartMs, outgoingSnapshot.durationMs);
    int incomingIndex = -1;
    for (int i = 0; i < m_clips.size(); ++i) {
        const Clip &candidate = m_clips.at(i);
        if (candidate.id != clipId && candidate.track == outgoingSnapshot.track
            && candidate.timelineStartMs == cutTime) {
            incomingIndex = i;
            break;
        }
    }
    if (incomingIndex < 0) return false;

    const Clip incomingSnapshot = m_clips.at(incomingIndex);
    if (isTrackLocked(incomingSnapshot.track) || incomingSnapshot.playbackRate <= 0.0)
        return false;

    qint64 minimumDelta = std::max<qint64>(
        kMinimumClipDurationMs - outgoingSnapshot.durationMs,
        -qFloor(static_cast<double>(incomingSnapshot.sourceInMs)
                / incomingSnapshot.playbackRate));
    qint64 maximumDelta = incomingSnapshot.durationMs - kMinimumClipDurationMs;
    if (outgoingSnapshot.durationKnown && outgoingSnapshot.sourceDurationMs > 0) {
        const qint64 outgoingSourceRemaining = saturatingTimeDifference(
            saturatingTimeDifference(outgoingSnapshot.sourceDurationMs, outgoingSnapshot.sourceInMs),
            saturatingRoundedScale(outgoingSnapshot.durationMs, outgoingSnapshot.playbackRate));
        maximumDelta = qMin(maximumDelta, qFloor(
            static_cast<double>(outgoingSourceRemaining) / outgoingSnapshot.playbackRate));
    }
    if (minimumDelta > maximumDelta) return false;

    const qint64 boundedDelta = qBound(minimumDelta, deltaMs, maximumDelta);
    const qint64 snappedDelta = boundedDelta < 0
        ? -m_timebase.snapMilliseconds(positiveTimeMagnitude(boundedDelta))
        : m_timebase.snapMilliseconds(boundedDelta);
    const qint64 safeDelta = qBound(minimumDelta, snappedDelta, maximumDelta);
    if (safeDelta == 0) return false;

    Clip &outgoing = m_clips[outgoingIndex];
    Clip &incoming = m_clips[incomingIndex];
    outgoing.durationMs = saturatingAdd(outgoingSnapshot.durationMs, safeDelta);
    incoming.timelineStartMs = saturatingAdd(incomingSnapshot.timelineStartMs, safeDelta);
    incoming.sourceInMs = saturatingAdd(incomingSnapshot.sourceInMs,
        saturatingRoundedScale(safeDelta, incomingSnapshot.playbackRate));
    incoming.durationMs = saturatingTimeDifference(incomingSnapshot.durationMs, safeDelta);

    updateCanvasSize();
    update();
    emit timelineEdited();
    return true;
}

bool TimelineWidget::trimClipIn(int clipId, qint64 deltaMs)
{
    const int index = indexForClipId(clipId);
    if (index < 0 || deltaMs == 0) return false;
    const Clip snapshot = m_clips.at(index);
    if (isTrackLocked(snapshot.track) || snapshot.playbackRate <= 0.0) return false;
    const qint64 requested = deltaMs < 0
        ? -m_timebase.snapMilliseconds(positiveTimeMagnitude(deltaMs))
        : m_timebase.snapMilliseconds(deltaMs);
    const qint64 minimumDelta = qMax<qint64>(
        -qFloor(static_cast<double>(snapshot.sourceInMs) / snapshot.playbackRate),
        -snapshot.timelineStartMs);
    const qint64 maximumDelta = snapshot.durationMs - kMinimumClipDurationMs;
    const qint64 safeDelta = qBound(minimumDelta, requested, maximumDelta);
    if (safeDelta == 0) return false;
    Clip &clip = m_clips[index];
    clip.timelineStartMs = saturatingAdd(clip.timelineStartMs, safeDelta);
    clip.sourceInMs = saturatingAdd(clip.sourceInMs,
        saturatingRoundedScale(safeDelta, snapshot.playbackRate));
    clip.durationMs = saturatingTimeDifference(clip.durationMs, safeDelta);
    updateCanvasSize();
    update();
    emit timelineEdited();
    return true;
}

bool TimelineWidget::trimClipOut(int clipId, qint64 deltaMs)
{
    const int index = indexForClipId(clipId);
    if (index < 0 || deltaMs == 0) return false;
    const Clip snapshot = m_clips.at(index);
    if (isTrackLocked(snapshot.track) || snapshot.playbackRate <= 0.0) return false;
    const qint64 requested = deltaMs < 0
        ? -m_timebase.snapMilliseconds(positiveTimeMagnitude(deltaMs))
        : m_timebase.snapMilliseconds(deltaMs);
    const qint64 minimumDelta = kMinimumClipDurationMs - snapshot.durationMs;
    qint64 maximumDelta = std::numeric_limits<qint64>::max() / 4;
    if (snapshot.durationKnown && snapshot.sourceDurationMs > 0) {
        const qint64 availableSource = saturatingTimeDifference(
            saturatingTimeDifference(snapshot.sourceDurationMs, snapshot.sourceInMs),
            saturatingRoundedScale(snapshot.durationMs, snapshot.playbackRate));
        maximumDelta = qFloor(static_cast<double>(availableSource) / snapshot.playbackRate);
    }
    const qint64 safeDelta = qBound(minimumDelta, requested, maximumDelta);
    if (safeDelta == 0) return false;
    m_clips[index].durationMs = saturatingAdd(snapshot.durationMs, safeDelta);
    updateCanvasSize();
    update();
    emit timelineEdited();
    return true;
}

bool TimelineWidget::rippleTrimClip(int clipId, qint64 deltaMs)
{
    const int index = indexForClipId(clipId);
    if (index < 0 || deltaMs == 0) return false;
    const Clip snapshot = m_clips.at(index);
    if (isTrackLocked(snapshot.track) || snapshot.playbackRate <= 0.0) return false;

    qint64 newDuration = qMax(kMinimumClipDurationMs,
        m_timebase.snapMilliseconds(saturatingAdd(snapshot.durationMs, deltaMs)));
    if (snapshot.durationKnown && snapshot.sourceDurationMs > 0) {
        if (snapshot.sourceInMs < 0 || snapshot.sourceInMs > snapshot.sourceDurationMs)
            return false;
        const qint64 availableSource = saturatingTimeDifference(
            snapshot.sourceDurationMs, snapshot.sourceInMs);
        const qint64 maximumDuration = qFloor(
            static_cast<double>(availableSource) / snapshot.playbackRate);
        newDuration = qMin(newDuration, maximumDuration);
    }
    if (newDuration < kMinimumClipDurationMs || newDuration == snapshot.durationMs)
        return false;

    const qint64 durationDelta = saturatingTimeDifference(newDuration, snapshot.durationMs);
    const qint64 oldEnd = saturatingAdd(snapshot.timelineStartMs, snapshot.durationMs);
    // Validate the edited track and every sync-locked track before mutating anything.
    for (const Clip &other : m_clips) {
        const bool followsRipple = other.track == snapshot.track
            || isTrackSyncLocked(other.track);
        if (other.id == clipId || !followsRipple || other.timelineStartMs < oldEnd)
            continue;
        if (isTrackLocked(other.track)) return false;
    }

    for (Clip &other : m_clips) {
        const bool followsRipple = other.track == snapshot.track
            || isTrackSyncLocked(other.track);
        if (other.id == clipId || !followsRipple || other.timelineStartMs < oldEnd)
            continue;
        other.timelineStartMs = m_timebase.snapMilliseconds(
            qMax<qint64>(0, saturatingAdd(other.timelineStartMs, durationDelta)));
    }

    m_clips[index].durationMs = newDuration;
    updateCanvasSize();
    update();
    emit timelineEdited();
    return true;
}

bool TimelineWidget::nudgeSelectedClip(int frameDirection)
{
    if (m_selectedClip < 0 || m_selectedClip >= m_clips.size()
        || frameDirection == 0) return false;

    QSet<int> ids = m_selectedClipIds;
    if (ids.isEmpty()) ids.insert(m_clips.at(m_selectedClip).id);

    for (const Clip &clip : m_clips) {
        if (ids.contains(clip.id) && isTrackLocked(clip.track))
            return false;
    }

    qint64 delta = frameDirection < 0 ? -frameDurationMs() : frameDurationMs();
    if (delta < 0) {
        qint64 earliestStart = std::numeric_limits<qint64>::max();
        for (const Clip &clip : m_clips) {
            if (ids.contains(clip.id))
                earliestStart = qMin(earliestStart, clip.timelineStartMs);
        }
        if (earliestStart == std::numeric_limits<qint64>::max()) return false;
        delta = qMax<qint64>(delta, -earliestStart);
    }

    if (delta == 0) return false;
    for (Clip &clip : m_clips) {
        if (ids.contains(clip.id))
            clip.timelineStartMs = m_timebase.snapMilliseconds(
                qMax<qint64>(0, saturatingAdd(clip.timelineStartMs, delta)));
    }

    updateCanvasSize();
    update();
    emit timelineEdited();
    return true;
}

bool TimelineWidget::duplicateSelectedClip()
{
    if (m_selectedClip < 0 || m_selectedClip >= m_clips.size()) return false;

    QSet<int> ids = m_selectedClipIds;
    if (ids.isEmpty()) ids.insert(m_clips.at(m_selectedClip).id);

    QVector<Clip> originals;
    qint64 groupStart = std::numeric_limits<qint64>::max();
    qint64 groupEnd = 0;
    for (const Clip &clip : m_clips) {
        if (!ids.contains(clip.id)) continue;
        if (isTrackLocked(clip.track)) return false;
        originals.append(clip);
        groupStart = qMin(groupStart, clip.timelineStartMs);
        groupEnd = qMax(groupEnd, saturatingAdd(clip.timelineStartMs, clip.durationMs));
    }
    if (originals.isEmpty()) return false;

    const qint64 offset = m_timebase.snapMilliseconds(nonNegativeTimeDifference(groupEnd, groupStart));
    QVector<Clip> duplicates;
    duplicates.reserve(originals.size());
    for (const Clip &original : originals) {
        Clip duplicate = original;
        duplicate.id = m_nextClipId++;
        duplicate.timelineStartMs = m_timebase.snapMilliseconds(
            saturatingAdd(original.timelineStartMs, offset));
        duplicates.append(duplicate);
    }

    m_selectedClipIds.clear();
    for (const Clip &duplicate : duplicates) {
        m_clips.append(duplicate);
        m_selectedClipIds.insert(duplicate.id);
    }
    m_selectedClip = m_clips.size() - 1;
    const Clip &lastDuplicate = m_clips.at(m_selectedClip);
    m_playheadMs = lastDuplicate.timelineStartMs;

    updateCanvasSize();
    update();
    emit playheadChanged(m_playheadMs);
    emit clipActivated(lastDuplicate.path);
    emit clipSelectionChanged(lastDuplicate.id, lastDuplicate.path, lastDuplicate.track);
    emit timelineEdited();
    return true;
}

bool TimelineWidget::createMulticamSource(const QString &name)
{
    QSet<int> selectedIds = m_selectedClipIds;
    if (selectedIds.isEmpty() && selectedClipId() >= 0)
        selectedIds.insert(selectedClipId());

    QVector<int> selectedTracks;
    for (const Clip &clip : m_clips) {
        if (selectedIds.contains(clip.id))
            selectedTracks.append(clip.track);
    }
    if (!hasMultipleVideoAngles(selectedTracks))
        return false;

    const QString sourceName = name.trimmed().isEmpty()
        ? QStringLiteral("Multicam Source")
        : QStringLiteral("Multicam: %1").arg(name.trimmed());
    return nestSelectedClips(sourceName, true);
}

QVector<TimelineWidget::MulticamAngleSyncInfo>
TimelineWidget::analyzeMulticamSynchronization(const QJsonArray &nestedClips)
{
    QVector<MulticamAngleSyncInfo> result(3);
    qint64 referenceStart = std::numeric_limits<qint64>::max();

    for (const QJsonValue &value : nestedClips) {
        if (!value.isObject()) continue;
        const QJsonObject clip = value.toObject();
        const int track = clip.value("track").toInt(-1);
        if (track < 0 || track >= result.size()) continue;
        const qint64 startMs = qRound64(clip.value("timelineStartMs").toDouble());
        MulticamAngleSyncInfo &angle = result[track];
        if (!angle.present || startMs < angle.firstStartMs)
            angle.firstStartMs = startMs;
        angle.present = true;
        ++angle.clipCount;
        referenceStart = qMin(referenceStart, startMs);
    }

    if (referenceStart != std::numeric_limits<qint64>::max()) {
        for (MulticamAngleSyncInfo &angle : result) {
            if (angle.present)
                angle.offsetMs = nonNegativeTimeDifference(angle.firstStartMs, referenceStart);
        }
    }
    return result;
}

QJsonArray TimelineWidget::alignMulticamClipsByFirstStart(const QJsonArray &nestedClips)
{
    const auto analysis = analyzeMulticamSynchronization(nestedClips);
    int presentAngles = 0;
    for (const auto &angle : analysis)
        if (angle.present) ++presentAngles;
    if (presentAngles < 2) return nestedClips;

    QJsonArray aligned;
    for (const QJsonValue &value : nestedClips) {
        if (!value.isObject()) {
            aligned.append(value);
            continue;
        }
        QJsonObject clip = value.toObject();
        const int track = clip.value("track").toInt(-1);
        if (track >= 0 && track < analysis.size() && analysis.at(track).present) {
            const qint64 offset = analysis.at(track).offsetMs;
            if (offset != 0) {
                const qint64 start = saturatingTimeDifference(qRound64(
                    clip.value("timelineStartMs").toDouble()), offset);
                clip.insert("timelineStartMs", static_cast<double>(start));
            }
        }
        aligned.append(clip);
    }
    return aligned;
}

QJsonArray TimelineWidget::alignMulticamClipsByAudioOffsets(
    const QJsonArray &nestedClips, const QVector<qint64> &trackOffsetsMs)
{
    if (trackOffsetsMs.size() < 3) return nestedClips;

    // Clamp each camera adjustment once, based on its earliest clip. This
    // prevents negative positions without compressing gaps within an angle.
    std::array<qint64, 3> earliestStarts = {
        std::numeric_limits<qint64>::max(),
        std::numeric_limits<qint64>::max(),
        std::numeric_limits<qint64>::max()
    };
    for (const QJsonValue &value : nestedClips) {
        if (!value.isObject()) continue;
        const QJsonObject clip = value.toObject();
        const int track = clip.value("track").toInt(-1);
        if (track < 0 || track >= 3) continue;
        const qint64 start = qRound64(clip.value("timelineStartMs").toDouble());
        auto &earliest = earliestStarts[static_cast<std::size_t>(track)];
        earliest = qMin(earliest, start);
    }

    std::array<qint64, 3> safeOffsets = {
        trackOffsetsMs.at(0), trackOffsetsMs.at(1), trackOffsetsMs.at(2)
    };
    for (int track = 0; track < 3; ++track) {
        const qint64 earliest = earliestStarts[static_cast<std::size_t>(track)];
        if (earliest != std::numeric_limits<qint64>::max())
            safeOffsets[static_cast<std::size_t>(track)] =
                qMax(safeOffsets[static_cast<std::size_t>(track)],
                    earliest < 0 ? positiveTimeMagnitude(earliest) : -earliest);
    }

    QJsonArray aligned;
    for (const QJsonValue &value : nestedClips) {
        if (!value.isObject()) {
            aligned.append(value);
            continue;
        }
        QJsonObject clip = value.toObject();
        const int track = clip.value("track").toInt(-1);
        if (track >= 0 && track < 3) {
            const qint64 start = qRound64(clip.value("timelineStartMs").toDouble());
            const qint64 shifted = saturatingAdd(
                start, safeOffsets[static_cast<std::size_t>(track)]);
            clip.insert("timelineStartMs", static_cast<double>(shifted));
        }
        aligned.append(clip);
    }
    return aligned;
}

bool TimelineWidget::alignSelectedMulticamByAudioOffsets(
    const QVector<qint64> &trackOffsetsMs)
{
    if (m_selectedClip < 0 || m_selectedClip >= m_clips.size()
        || trackOffsetsMs.size() < 3)
        return false;
    Clip &clip = m_clips[m_selectedClip];
    if (!clip.nestedSequence || !clip.multicamSource) return false;
    const QJsonArray aligned = alignMulticamClipsByAudioOffsets(
        clip.nestedClips, trackOffsetsMs);
    if (aligned == clip.nestedClips) return false;
    clip.nestedClips = aligned;
    update();
    emit timelineEdited();
    emit clipSelectionChanged(clip.id, clip.path, clip.track);
    return true;
}

bool TimelineWidget::alignSelectedMulticamByFirstClip()
{
    if (m_selectedClip < 0 || m_selectedClip >= m_clips.size())
        return false;
    Clip &clip = m_clips[m_selectedClip];
    if (!clip.nestedSequence || !clip.multicamSource)
        return false;

    const QJsonArray aligned = alignMulticamClipsByFirstStart(clip.nestedClips);
    if (aligned == clip.nestedClips)
        return false;
    clip.nestedClips = aligned;
    update();
    emit timelineEdited();
    emit clipSelectionChanged(clip.id, clip.path, clip.track);
    return true;
}

bool TimelineWidget::nestSelectedClips(const QString &name, bool multicamSource)
{
    QSet<int> selectedIds = m_selectedClipIds;
    if (selectedIds.isEmpty() && selectedClipId() >= 0)
        selectedIds.insert(selectedClipId());
    if (selectedIds.size() < 2) return false;

    QVector<Clip> selected;
    qint64 groupStart = std::numeric_limits<qint64>::max();
    qint64 groupEnd = 0;
    int parentTrack = -1;
    for (const Clip &clip : m_clips) {
        if (!selectedIds.contains(clip.id)) continue;
        if (isTrackLocked(clip.track)) return false;
        selected.append(clip);
        groupStart = qMin(groupStart, clip.timelineStartMs);
        groupEnd = qMax(groupEnd, saturatingAdd(clip.timelineStartMs, clip.durationMs));
        if (clip.id == selectedClipId()) parentTrack = clip.track;
    }
    if (selected.size() < 2 || parentTrack < 0) return false;

    const QJsonArray serialized = toJson();
    QJsonArray children;
    for (const QJsonValue &value : serialized) {
        const QJsonObject item = value.toObject();
        if (!selectedIds.contains(item.value("id").toInt())) continue;
        QJsonObject child = item;
        child.insert("timelineStartMs",
            item.value("timelineStartMs").toDouble() - static_cast<double>(groupStart));
        children.append(child);
    }

    Clip nested;
    nested.id = m_nextClipId++;
    nested.path = QStringLiteral("nest://%1").arg(nested.id);
    nested.track = parentTrack;
    nested.timelineStartMs = groupStart;
    nested.durationMs = qMax<qint64>(kMinimumClipDurationMs,
        nonNegativeTimeDifference(groupEnd, groupStart));
    nested.durationKnown = true;
    nested.sourceDurationMs = nested.durationMs;
    nested.nestedSequence = true;
    nested.multicamSource = multicamSource;
    nested.nestedName = name.trimmed().isEmpty()
        ? QString("Nested Sequence %1").arg(nested.id) : name.trimmed();
    nested.nestedClips = children;
    nested.nestedTrackStates = trackStatesToJson();

    for (int i = m_clips.size() - 1; i >= 0; --i) {
        if (selectedIds.contains(m_clips.at(i).id))
            m_clips.removeAt(i);
    }
    m_clips.append(nested);
    m_selectedClip = m_clips.size() - 1;
    m_selectedClipIds.clear();
    m_selectedClipIds.insert(nested.id);
    m_playheadMs = nested.timelineStartMs;
    updateCanvasSize();
    update();
    emit playheadChanged(m_playheadMs);
    emit clipSelectionChanged(nested.id, nested.path, nested.track);
    emit timelineEdited();
    return true;
}

bool TimelineWidget::renameSelectedNestedSequence(const QString &name)
{
    const QString trimmedName = name.trimmed();
    if (trimmedName.isEmpty()) return false;
    const int index = indexForClipId(selectedClipId());
    if (index < 0 || !m_clips.at(index).nestedSequence
        || isTrackLocked(m_clips.at(index).track)) return false;

    m_clips[index].nestedName = trimmedName;
    update();
    emit clipSelectionChanged(m_clips.at(index).id,
                              m_clips.at(index).path,
                              m_clips.at(index).track);
    emit timelineEdited();
    return true;
}

bool TimelineWidget::unnestSelectedClip()
{
    const int index = indexForClipId(selectedClipId());
    if (index < 0 || !m_clips.at(index).nestedSequence) return false;
    const Clip nested = m_clips.at(index);
    if (isTrackLocked(nested.track)) return false;

    QJsonArray restored = toJson();
    restored.removeAt(index);
    int firstRestoredChildId = -1;
    for (const QJsonValue &value : nested.nestedClips) {
        if (!value.isObject()) continue;
        QJsonObject child = value.toObject();
        const int restoredId = m_nextClipId++;
        child.insert("id", restoredId);
        if (firstRestoredChildId < 0) firstRestoredChildId = restoredId;
        child.insert("timelineStartMs",
            child.value("timelineStartMs").toDouble()
            + static_cast<double>(nested.timelineStartMs));
        restored.append(child);
    }
    fromJson(restored);
    // Merge only tracks represented by restored children; leave unrelated
    // parent tracks' settings untouched.
    QJsonArray mergedTrackStates = trackStatesToJson();
    for (const QJsonValue &childValue : nested.nestedClips) {
        if (!childValue.isObject()) continue;
        const int childTrack = childValue.toObject().value("track").toInt(-1);
        if (childTrack < 0 || childTrack >= mergedTrackStates.size()
            || childTrack >= nested.nestedTrackStates.size())
            continue;
        mergedTrackStates[childTrack] = nested.nestedTrackStates.at(childTrack);
    }
    trackStatesFromJson(mergedTrackStates);
    m_selectedClipIds.clear();
    m_selectedClip = indexForClipId(firstRestoredChildId);
    if (m_selectedClip >= 0) {
        const Clip &selected = m_clips.at(m_selectedClip);
        m_selectedClipIds.insert(selected.id);
        emit clipSelectionChanged(selected.id, selected.path, selected.track);
        emit clipActivated(selected.path);
    } else {
        m_selectedClip = -1;
        emit clipSelectionChanged(-1, QString(), -1);
    }
    updateCanvasSize();
    update();
    emit timelineEdited();
    return true;
}

QJsonArray TimelineWidget::toJson() const
{
    QJsonArray result;
    for (const Clip &clip : m_clips) {
        QJsonObject item;
        item.insert("id", clip.id);
        item.insert("path", clip.path);
        item.insert("track", clip.track);
        item.insert("timelineStartMs", static_cast<double>(clip.timelineStartMs));
        item.insert("sourceInMs", static_cast<double>(clip.sourceInMs));
        item.insert("durationMs", static_cast<double>(clip.durationMs));
        item.insert("durationKnown", clip.durationKnown);
        item.insert("sourceDurationMs", static_cast<double>(clip.sourceDurationMs));
        item.insert("playbackRate", clip.playbackRate);
        item.insert("keyframeInterpolation", static_cast<int>(clip.keyframeInterpolation));
        item.insert("bezierX1", clip.bezierX1);
        item.insert("bezierY1", clip.bezierY1);
        item.insert("bezierX2", clip.bezierX2);
        item.insert("bezierY2", clip.bezierY2);
        if (clip.nestedSequence) {
            item.insert("nestedSequence", true);
            if (clip.multicamSource) item.insert("multicamSource", true);
            item.insert("nestedName", clip.nestedName);
            item.insert("nestedClips", clip.nestedClips);
            item.insert("nestedTrackStates", clip.nestedTrackStates);
        }
        QJsonObject color;
        color.insert("brightness", clip.brightness);
        color.insert("contrast", clip.contrast);
        color.insert("saturation", clip.saturation);
        color.insert("shadows", clip.shadows);
        color.insert("midtones", clip.midtones);
        color.insert("highlights", clip.highlights);
        color.insert("redCurve", clip.redCurve);
        color.insert("greenCurve", clip.greenCurve);
        color.insert("blueCurve", clip.blueCurve);
        item.insert("color", color);
        QJsonArray keyframes;
        for (const Keyframe &keyframe : clip.brightnessKeyframes) {
            QJsonObject frame;
            frame.insert("timeMs", static_cast<double>(keyframe.timeMs));
            frame.insert("value", keyframe.value);
            keyframes.append(frame);
        }
        item.insert("brightnessKeyframes", keyframes);
        QJsonArray contrastKeyframes;
        for (const Keyframe &keyframe : clip.contrastKeyframes) {
            QJsonObject frame;
            frame.insert("timeMs", static_cast<double>(keyframe.timeMs));
            frame.insert("value", keyframe.value);
            contrastKeyframes.append(frame);
        }
        item.insert("contrastKeyframes", contrastKeyframes);
        QJsonArray saturationKeyframes;
        for (const Keyframe &keyframe : clip.saturationKeyframes) {
            QJsonObject frame;
            frame.insert("timeMs", static_cast<double>(keyframe.timeMs));
            frame.insert("value", keyframe.value);
            saturationKeyframes.append(frame);
        }
        item.insert("saturationKeyframes", saturationKeyframes);
        item.insert("scale", clip.scale);
        item.insert("positionX", clip.positionX);
        item.insert("positionY", clip.positionY);
        item.insert("opacity", clip.opacity);
        item.insert("blur", clip.blur);
        item.insert("sharpen", clip.sharpen);
        item.insert("vignette", clip.vignette);
        item.insert("blendMode", clip.blendMode);
        item.insert("audioVolume", clip.audioVolume);
        item.insert("audioMuted", clip.audioMuted);
        item.insert("fadeInMs", clip.fadeInMs);
        item.insert("fadeOutMs", clip.fadeOutMs);
        item.insert("videoTransitionInMs", clip.videoTransitionInMs);
        item.insert("videoTransitionOutMs", clip.videoTransitionOutMs);
        QJsonArray audioVolumeKeyframes;
        for (const Keyframe &keyframe : clip.audioVolumeKeyframes) {
            QJsonObject frame; frame.insert("timeMs", static_cast<double>(keyframe.timeMs));
            frame.insert("value", keyframe.value);
            frame.insert("interpolation", static_cast<int>(keyframe.interpolation));
            frame.insert("bezierX1", keyframe.bezierX1);
            frame.insert("bezierY1", keyframe.bezierY1);
            frame.insert("bezierX2", keyframe.bezierX2);
            frame.insert("bezierY2", keyframe.bezierY2);
            audioVolumeKeyframes.append(frame);
        }
        item.insert("audioVolumeKeyframes", audioVolumeKeyframes);
        QJsonArray opacityKeyframes;
        for (const Keyframe &keyframe : clip.opacityKeyframes) {
            QJsonObject frame; frame.insert("timeMs", static_cast<double>(keyframe.timeMs));
            frame.insert("value", keyframe.value);
            frame.insert("interpolation", static_cast<int>(keyframe.interpolation));
            frame.insert("bezierX1", keyframe.bezierX1);
            frame.insert("bezierY1", keyframe.bezierY1);
            frame.insert("bezierX2", keyframe.bezierX2);
            frame.insert("bezierY2", keyframe.bezierY2);
            opacityKeyframes.append(frame);
        }
        item.insert("opacityKeyframes", opacityKeyframes);
        QJsonArray transformKeyframes;
        for (const Clip::TransformKeyframe &keyframe : clip.transformKeyframes) {
            QJsonObject frame;
            frame.insert("timeMs", static_cast<double>(keyframe.timeMs));
            frame.insert("scale", keyframe.scale);
            frame.insert("x", keyframe.x);
            frame.insert("y", keyframe.y);
            frame.insert("interpolation", static_cast<int>(keyframe.interpolation));
            frame.insert("bezierX1", keyframe.bezierX1);
            frame.insert("bezierY1", keyframe.bezierY1);
            frame.insert("bezierX2", keyframe.bezierX2);
            frame.insert("bezierY2", keyframe.bezierY2);
            transformKeyframes.append(frame);
        }
        item.insert("transformKeyframes", transformKeyframes);
        result.append(item);
    }
    return result;
}

void TimelineWidget::fromJson(const QJsonArray &clips)
{
    m_clips.clear();
    m_selectedClip = -1;
    m_nextClipId = 1;
    m_playheadMs = 0;

    qint64 legacyTrackEnd[kTrackCount] = {0, 0, 0, 0, 0};

    for (const QJsonValue &value : clips) {
        if (!value.isObject()) continue;
        const QJsonObject item = value.toObject();
        const QString path = item.value("path").toString();
        const bool isNested = item.value("nestedSequence").toBool(false);
        const int track = item.value("track").toInt(0);
        if ((path.isEmpty() && !isNested) || track < 0 || track >= kTrackCount) continue;

        Clip clip;
        clip.id = item.value("id").toInt(m_nextClipId);
        if (clip.id <= 0) clip.id = m_nextClipId;
        m_nextClipId = qMax(m_nextClipId, clip.id + 1);
        clip.path = path;
        clip.track = track;
        clip.keyframeInterpolation = static_cast<KeyframeInterpolation>(
            qBound(0, item.value("keyframeInterpolation").toInt(0), 4));
        clip.bezierX1 = qBound(0.0, item.value("bezierX1").toDouble(0.25), 1.0);
        clip.bezierY1 = qBound(-2.0, item.value("bezierY1").toDouble(0.1), 2.0);
        clip.bezierX2 = qBound(0.0, item.value("bezierX2").toDouble(0.25), 1.0);
        clip.bezierY2 = qBound(-2.0, item.value("bezierY2").toDouble(1.0), 2.0);
        clip.nestedSequence = isNested;
        clip.multicamSource = item.value("multicamSource").toBool(false);
        clip.nestedName = item.value("nestedName").toString("Nested Sequence");
        clip.nestedClips = item.value("nestedClips").toArray();
        clip.nestedTrackStates = item.value("nestedTrackStates").toArray();
        if (track >= 3 && QFileInfo(path).suffix().compare(
                "wav", Qt::CaseInsensitive) == 0 && QFileInfo::exists(path)) {
            clip.waveformPeaks = readWaveformPeaks(path);
        }
        if (item.contains("timelineStartMs")) {
            if (!safeTimelineTime(item.value("timelineStartMs").toDouble(),
                                  &clip.timelineStartMs)) continue;
        } else {
            clip.timelineStartMs = legacyTrackEnd[track];
        }
        if (!safeTimelineTime(item.value("sourceInMs").toDouble(),
                              &clip.sourceInMs))
            clip.sourceInMs = 0;
        if (item.contains("durationMs")) {
            if (!safeTimelineTime(item.value("durationMs").toDouble(),
                                  &clip.durationMs) || clip.durationMs <= 0)
                continue;
        } else {
            clip.durationMs = kDefaultClipDurationMs;
        }
        clip.durationMs = qMax(kMinimumClipDurationMs, clip.durationMs);
        clip.durationKnown = item.value("durationKnown").toBool(false);
        if (!safeTimelineTime(item.value("sourceDurationMs").toDouble(),
                              &clip.sourceDurationMs)
            || clip.sourceDurationMs < 0)
            clip.sourceDurationMs = 0;
        clip.playbackRate = qBound(0.25, item.value("playbackRate").toDouble(1.0), 4.0);
        if (clip.durationKnown && clip.sourceDurationMs <= 0)
            clip.sourceDurationMs = saturatingAdd(clip.sourceInMs, clip.durationMs);
        const QJsonObject color = item.value("color").toObject();
        clip.brightness = color.value("brightness").toInt(0);
        clip.contrast = color.value("contrast").toInt(0);
        clip.saturation = color.value("saturation").toInt(100);
        clip.shadows = color.value("shadows").toInt(0);
        clip.midtones = color.value("midtones").toInt(0);
        clip.highlights = color.value("highlights").toInt(0);
        clip.redCurve = color.value("redCurve").toInt(0);
        clip.greenCurve = color.value("greenCurve").toInt(0);
        clip.blueCurve = color.value("blueCurve").toInt(0);
        const QJsonArray keyframes = item.value("brightnessKeyframes").toArray();
        for (const QJsonValue &frameValue : keyframes) {
            if (!frameValue.isObject()) continue;
            const QJsonObject frame = frameValue.toObject();
            Keyframe keyframe;
            keyframe.timeMs = qBound<qint64>(0,
                m_timebase.snapMilliseconds(static_cast<qint64>(frame.value("timeMs").toDouble())),
                clip.durationMs);
            keyframe.value = qBound(-100.0, frame.value("value").toDouble(), 100.0);
            clip.brightnessKeyframes.append(keyframe);
        }
        std::sort(clip.brightnessKeyframes.begin(), clip.brightnessKeyframes.end(),
            [](const Keyframe &a, const Keyframe &b) { return a.timeMs < b.timeMs; });
        const QJsonArray contrastKeyframes = item.value("contrastKeyframes").toArray();
        for (const QJsonValue &frameValue : contrastKeyframes) {
            if (!frameValue.isObject()) continue;
            const QJsonObject frame = frameValue.toObject();
            Keyframe keyframe;
            keyframe.timeMs = qBound<qint64>(0,
                m_timebase.snapMilliseconds(static_cast<qint64>(frame.value("timeMs").toDouble())),
                clip.durationMs);
            keyframe.value = qBound(-100.0, frame.value("value").toDouble(), 100.0);
            clip.contrastKeyframes.append(keyframe);
        }
        std::sort(clip.contrastKeyframes.begin(), clip.contrastKeyframes.end(),
            [](const Keyframe &a, const Keyframe &b) { return a.timeMs < b.timeMs; });
        clip.scale = qBound(10, item.value("scale").toInt(100), 300);
        clip.positionX = qBound(-100, item.value("positionX").toInt(0), 100);
        clip.positionY = qBound(-100, item.value("positionY").toInt(0), 100);
        clip.opacity = qBound(0, item.value("opacity").toInt(100), 100);
        clip.blur = qBound(0, item.value("blur").toInt(0), 100);
        clip.sharpen = qBound(0, item.value("sharpen").toInt(0), 100);
        clip.vignette = qBound(0, item.value("vignette").toInt(0), 100);
        clip.blendMode = qBound(0, item.value("blendMode").toInt(0), 3);
        clip.audioVolume = qBound(0, item.value("audioVolume").toInt(100), 100);
        clip.audioMuted = item.value("audioMuted").toBool(false);
        clip.fadeInMs = qBound(0, item.value("fadeInMs").toInt(0), 5000);
        clip.fadeOutMs = qBound(0, item.value("fadeOutMs").toInt(0), 5000);
        clip.videoTransitionInMs = qBound(0, item.value("videoTransitionInMs").toInt(0), 5000);
        clip.videoTransitionOutMs = qBound(0, item.value("videoTransitionOutMs").toInt(0), 5000);
        const QJsonArray audioVolumeKeyframes = item.value("audioVolumeKeyframes").toArray();
        for (const QJsonValue &frameValue : audioVolumeKeyframes) {
            if (!frameValue.isObject()) continue;
            const QJsonObject frame = frameValue.toObject();
            Keyframe keyframe;
            keyframe.timeMs = qBound<qint64>(0, m_timebase.snapMilliseconds(static_cast<qint64>(frame.value("timeMs").toDouble())), clip.durationMs);
            keyframe.value = qBound(0.0, frame.value("value").toDouble(100.0), 100.0);
            keyframe.interpolation = static_cast<KeyframeInterpolation>(
                qBound(0, frame.value("interpolation").toInt(0), 4));
            keyframe.bezierX1 = qBound(0.0, frame.value("bezierX1").toDouble(0.25), 1.0);
            keyframe.bezierY1 = qBound(-2.0, frame.value("bezierY1").toDouble(0.1), 2.0);
            keyframe.bezierX2 = qBound(0.0, frame.value("bezierX2").toDouble(0.25), 1.0);
            keyframe.bezierY2 = qBound(-2.0, frame.value("bezierY2").toDouble(1.0), 2.0);
            clip.audioVolumeKeyframes.append(keyframe);
        }
        std::sort(clip.audioVolumeKeyframes.begin(), clip.audioVolumeKeyframes.end(), [](const Keyframe &a, const Keyframe &b) { return a.timeMs < b.timeMs; });
        const QJsonArray opacityKeyframes = item.value("opacityKeyframes").toArray();
        for (const QJsonValue &frameValue : opacityKeyframes) {
            if (!frameValue.isObject()) continue;
            const QJsonObject frame = frameValue.toObject();
            Keyframe keyframe;
            keyframe.timeMs = qBound<qint64>(0, m_timebase.snapMilliseconds(static_cast<qint64>(frame.value("timeMs").toDouble())), clip.durationMs);
            keyframe.value = qBound(0.0, frame.value("value").toDouble(100.0), 100.0);
            keyframe.interpolation = static_cast<KeyframeInterpolation>(
                qBound(0, frame.value("interpolation").toInt(0), 4));
            keyframe.bezierX1 = qBound(0.0, frame.value("bezierX1").toDouble(0.25), 1.0);
            keyframe.bezierY1 = qBound(-2.0, frame.value("bezierY1").toDouble(0.1), 2.0);
            keyframe.bezierX2 = qBound(0.0, frame.value("bezierX2").toDouble(0.25), 1.0);
            keyframe.bezierY2 = qBound(-2.0, frame.value("bezierY2").toDouble(1.0), 2.0);
            clip.opacityKeyframes.append(keyframe);
        }
        std::sort(clip.opacityKeyframes.begin(), clip.opacityKeyframes.end(), [](const Keyframe &a, const Keyframe &b) { return a.timeMs < b.timeMs; });
        const QJsonArray transformKeyframes = item.value("transformKeyframes").toArray();
        for (const QJsonValue &frameValue : transformKeyframes) {
            if (!frameValue.isObject()) continue;
            const QJsonObject frame = frameValue.toObject();
            Clip::TransformKeyframe keyframe;
            keyframe.timeMs = qBound<qint64>(0,
                m_timebase.snapMilliseconds(static_cast<qint64>(frame.value("timeMs").toDouble())),
                clip.durationMs);
            keyframe.scale = qBound(10.0, frame.value("scale").toDouble(100.0), 300.0);
            keyframe.x = qBound(-100.0, frame.value("x").toDouble(0.0), 100.0);
            keyframe.y = qBound(-100.0, frame.value("y").toDouble(0.0), 100.0);
            keyframe.interpolation = static_cast<KeyframeInterpolation>(
                qBound(0, frame.value("interpolation").toInt(0), 4));
            keyframe.bezierX1 = qBound(0.0, frame.value("bezierX1").toDouble(0.25), 1.0);
            keyframe.bezierY1 = qBound(-2.0, frame.value("bezierY1").toDouble(0.1), 2.0);
            keyframe.bezierX2 = qBound(0.0, frame.value("bezierX2").toDouble(0.25), 1.0);
            keyframe.bezierY2 = qBound(-2.0, frame.value("bezierY2").toDouble(1.0), 2.0);
            clip.transformKeyframes.append(keyframe);
        }
        std::sort(clip.transformKeyframes.begin(), clip.transformKeyframes.end(),
            [](const Clip::TransformKeyframe &a, const Clip::TransformKeyframe &b) {
                return a.timeMs < b.timeMs;
            });



        legacyTrackEnd[track] = qMax(legacyTrackEnd[track],
            saturatingAdd(clip.timelineStartMs, clip.durationMs));
        m_clips.append(clip);
    }

    if (!m_clips.isEmpty()) m_selectedClip = 0;
    updateCanvasSize();
    update();
}

QRect TimelineWidget::clipRect(int index) const
{
    if (index < 0 || index >= m_clips.size()) return {};

    const Clip &clip = m_clips.at(index);
    const int x = kTimelineStartX
        + qRound(static_cast<double>(clip.timelineStartMs) * m_pixelsPerSecond / 1000.0);
    const int y = kTrackTop + clip.track * (kTrackHeight + kTrackGap);
    const int width = qMax(kClipMinimumWidth,
        qRound(static_cast<double>(clip.durationMs) * m_pixelsPerSecond / 1000.0));
    return QRect(x, y, width, kTrackHeight);
}

int TimelineWidget::clipIndexAt(const QPoint &position) const
{
    for (int i = m_clips.size() - 1; i >= 0; --i) {
        if (clipRect(i).contains(position)) return i;
    }
    return -1;
}

int TimelineWidget::trackAt(int y) const
{
    const int track = (y - kTrackTop + kTrackHeight / 2)
        / (kTrackHeight + kTrackGap);
    return qBound(0, track, kTrackCount - 1);
}

qint64 TimelineWidget::snapDropTime(qint64 timeMs, int track) const
{
    const qint64 frame = qMax<qint64>(1, frameDurationMs());
    qint64 snapped = qMax<qint64>(0,
        qRound64(static_cast<double>(timeMs) / frame) * frame);
    const qint64 toleranceMs = qMax<qint64>(frame,
        qRound64(8.0 * 1000.0 / qMax(1, m_pixelsPerSecond)));
    qint64 bestDistance = toleranceMs + 1;

    auto consider = [&](qint64 candidate) {
        if (candidate < 0) return;
        const qint64 distance = absoluteTimeDifference(candidate, snapped);
        if (distance <= toleranceMs && distance < bestDistance) {
            bestDistance = distance;
            snapped = candidate;
        }
    };

    if (m_snappingEnabled) {
        for (const Marker &marker : m_markers)
            consider(marker.timeMs);

        Q_UNUSED(track);
        for (const Clip &clip : m_clips) {
            consider(clip.timelineStartMs);
            consider(saturatingAdd(clip.timelineStartMs, clip.durationMs));
        }
    }
    return m_timebase.snapMilliseconds(qMax<qint64>(0, snapped));
}

qint64 TimelineWidget::timeAt(int x) const
{
    const int relativeX = qMax(0, x - kTimelineStartX);
    return qMax<qint64>(0, qRound64(
        static_cast<double>(relativeX) * 1000.0 / m_pixelsPerSecond));
}

void TimelineWidget::updateCanvasSize()
{
    qint64 furthestEnd = 0;
    for (const Clip &clip : m_clips) {
        furthestEnd = qMax(furthestEnd,
            saturatingAdd(clip.timelineStartMs, clip.durationMs));
    }

    const int contentWidth = kTimelineStartX
        + qRound(static_cast<double>(furthestEnd + 3000)
                 * m_pixelsPerSecond / 1000.0);
    setMinimumWidth(qMax(760, contentWidth));
    updateGeometry();
}

QString TimelineWidget::formatTime(qint64 milliseconds) const
{
    const qint64 totalSeconds = qMax<qint64>(0, milliseconds) / 1000;
    return QString("%1:%2")
        .arg(totalSeconds / 60, 2, 10, QChar('0'))
        .arg(totalSeconds % 60, 2, 10, QChar('0'));
}

void TimelineWidget::dragEnterEvent(QDragEnterEvent *event)
{
    dragMoveEvent(event);
}

void TimelineWidget::dragMoveEvent(QDragMoveEvent *event)
{
    const QPoint position = event->position().toPoint();
    const int targetTrack = trackAtDropY(position.y(), height());

    bool hasValidFile = false;
    if (event->mimeData()->hasUrls()) {
        for (const QUrl &url : event->mimeData()->urls()) {
            if (url.isLocalFile() && QFileInfo::exists(url.toLocalFile())) {
                hasValidFile = true;
                break;
            }
        }
    }

    const int previewTrack = targetTrack;
    // Accept drops on the track label as well as the ruler area; a label drop
    // places the clip at the start of that track instead of silently rejecting it.
    const bool validTarget = hasValidFile
        && previewTrack >= 0 && previewTrack < kTrackCount
        && !isTrackLocked(previewTrack);
    if (!validTarget) {
        setProperty("dropPreviewValid", false);
        update();
        event->ignore();
        return;
    }

    const qint64 rawStartMs = qMax<qint64>(0, qRound64(
        static_cast<double>(position.x() - kTimelineStartX) * 1000.0
        / m_pixelsPerSecond));
    const qint64 startMs = snapDropTime(rawStartMs, previewTrack);
    const qint64 frame = qMax<qint64>(1, frameDurationMs());
    const qint64 frameAlignedRaw = qMax<qint64>(0,
        qRound64(static_cast<double>(rawStartMs) / frame) * frame);
    setProperty("dropPreviewSnapped", startMs != frameAlignedRaw);
    setProperty("dropPreviewValid", true);
    setProperty("dropPreviewTrack", previewTrack);
    setProperty("dropPreviewStartMs", QVariant::fromValue(startMs));
    update();
    event->setDropAction(Qt::CopyAction);
    event->accept();
}

void TimelineWidget::dropEvent(QDropEvent *event)
{
    if (!event->mimeData()->hasUrls()) {
        event->ignore();
        return;
    }

    const QPoint dropPosition = event->position().toPoint();
    const int targetTrack = trackAtDropY(dropPosition.y(), height());

    qint64 startMs = 0;
    if (dropPosition.x() > kTimelineStartX) {
        const int relativeX = dropPosition.x() - kTimelineStartX;
        startMs = qRound64(static_cast<double>(relativeX) * 1000.0
                           / m_pixelsPerSecond);
    }

    startMs = snapDropTime(startMs, targetTrack);
    QStringList paths;
    const QStringList audioExtensions = {
        "mp3", "wav", "aac", "flac", "ogg", "m4a", "aiff", "wma"
    };
    for (const QUrl &url : event->mimeData()->urls()) {
        if (!url.isLocalFile()) continue;
        const QString path = url.toLocalFile();
        if (!QFileInfo::exists(path)) continue;
        const QString suffix = QFileInfo(path).suffix().toLower();
        const int fileTrack = targetTrack >= 0
            ? targetTrack : (audioExtensions.contains(suffix) ? 3 : 0);
        if (fileTrack < 0 || fileTrack >= kTrackCount || isTrackLocked(fileTrack))
            continue;
        paths.append(path);
    }

    if (paths.isEmpty()) {
        event->ignore();
        return;
    }

    setProperty("dropPreviewValid", false);
    update();
    addDroppedFilesSequentially(paths, targetTrack, startMs);
    event->setDropAction(Qt::CopyAction);
    event->accept();
}

void TimelineWidget::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), QColor("#10151b"));
    p.fillRect(QRect(0, 0, width(), kHeaderHeight), QColor("#171e26"));
    p.fillRect(QRect(0, kHeaderHeight - 1, width(), 1), QColor("#303b47"));
    p.fillRect(QRect(kTimelineStartX - 1, 0, 1, height()), QColor("#303b47"));

    p.setPen(QColor("#81909e"));
    p.setFont(QFont(p.font().family(), 7, QFont::DemiBold));
    p.drawText(QRect(12, 2, 108, 13), Qt::AlignVCenter | Qt::AlignLeft,
               timelineText("TRACKS"));
    const QString playheadTimecode = QString::fromStdString(
        m_timebase.timecode(m_timebase.millisecondsToFrame(m_playheadMs)));
    p.setPen(QPen(QColor("#59436f"), 1));
    p.setBrush(QColor("#241d2e"));
    p.drawRoundedRect(QRect(9, 14, 111, 19), 4, 4);
    p.setFont(QFont(p.font().family(), 9, QFont::DemiBold));
    p.setPen(QColor("#e2caff"));
    p.drawText(QRect(15, 15, 101, 17), Qt::AlignVCenter | Qt::AlignLeft,
               playheadTimecode);
    p.setFont(QFont(p.font().family(), 8));

    for (const Marker &marker : m_markers) {
        const int markerX = kTimelineStartX
            + qRound(static_cast<double>(marker.timeMs) * m_pixelsPerSecond / 1000.0);
        p.setPen(QPen(QColor("#d78cff"), 1, Qt::DashLine));
        p.drawLine(markerX, kHeaderHeight, markerX, height() - 8);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor("#d78cff"));
        p.drawPolygon(QPolygon({QPoint(markerX - 5, kHeaderHeight),
                                QPoint(markerX + 5, kHeaderHeight),
                                QPoint(markerX, kHeaderHeight + 9)}));
        p.setPen(QColor("#f1d8ff"));
        p.drawText(markerX + 7, kHeaderHeight + 14, marker.label);
    }

    const qint64 visibleEndMs = qMax<qint64>(60000,
        static_cast<qint64>(width() - kTimelineStartX) * 1000 / m_pixelsPerSecond);
    // Keep ruler marks readable at every zoom level: dense when zoomed in,
    // progressively sparser when the user is looking at a longer sequence.
    const qint64 minorStepSeconds = m_pixelsPerSecond >= 60 ? 1
        : m_pixelsPerSecond >= 24 ? 2
        : m_pixelsPerSecond >= 10 ? 5 : 10;
    const qint64 majorStepSeconds = m_pixelsPerSecond >= 120 ? 1
        : m_pixelsPerSecond >= 60 ? 5
        : m_pixelsPerSecond >= 24 ? 10
        : m_pixelsPerSecond >= 10 ? 30 : 60;
    for (qint64 seconds = 0; seconds <= visibleEndMs / 1000;
         seconds += minorStepSeconds) {
        const int x = kTimelineStartX + static_cast<int>(seconds * m_pixelsPerSecond);
        const bool major = (seconds % majorStepSeconds == 0);
        p.setPen(QPen(major ? QColor("#46545f") : QColor("#26313b"),
                      major ? 1.4 : 1.0));
        p.drawLine(x, kHeaderHeight, x, height() - 8);
        if (major) {
            p.setPen(QColor("#a8b5bf"));
            p.drawText(x + 5, 22, QString::fromStdString(
                m_timebase.timecode(m_timebase.millisecondsToFrame(seconds * 1000))));
        }
    }

    const QStringList tracks = {
        timelineText("VIDEO 1"), timelineText("VIDEO 2"), timelineText("VIDEO 3"),
        timelineText("AUDIO 1"), timelineText("AUDIO 2")
    };
    for (int track = 0; track < tracks.size(); ++track) {
        const int y = kTrackTop + track * (kTrackHeight + kTrackGap);
        const bool activeTrack = std::any_of(m_clips.cbegin(), m_clips.cend(),
            [this, track](const Clip &clip) {
                return clip.track == track && m_selectedClipIds.contains(clip.id);
            }) || (m_selectedClipIds.isEmpty() && m_selectedClip >= 0
                   && m_selectedClip < m_clips.size()
                   && m_clips.at(m_selectedClip).track == track);
        const QColor labelBackground = activeTrack
            ? QColor("#30243f") : QColor("#1b242e");
        const QColor laneBackground = activeTrack
            ? QColor("#1c202c") : QColor("#151c24");
        p.fillRect(QRect(8, y, kTrackLabelWidth - 8, kTrackHeight),
                   labelBackground);
        p.fillRect(QRect(kTrackLabelWidth, y, width() - kTrackLabelWidth - 8,
                         kTrackHeight), laneBackground);
        if (activeTrack) {
            p.fillRect(QRect(8, y, 3, kTrackHeight), QColor("#b58bea"));
            p.setPen(QPen(QColor("#514064"), 1));
            p.drawLine(kTrackLabelWidth, y, width() - 8, y);
            p.drawLine(kTrackLabelWidth, y + kTrackHeight - 1,
                       width() - 8, y + kTrackHeight - 1);
        }
        const QColor trackNameColor = track < 3
            ? (activeTrack ? QColor("#e3d1ff") : QColor("#b8a2d4"))
            : (activeTrack ? QColor("#f0d39a") : QColor("#c4ad7e"));
        p.setPen(trackNameColor);
        p.setFont(QFont(p.font().family(), 8,
                        activeTrack ? QFont::DemiBold : QFont::Medium));
        const QString shortName = track < 3
            ? QString("V%1").arg(track + 1) : QString("A%1").arg(track - 2);
        p.drawText(QRect(11, y, 34, kTrackHeight),
                   Qt::AlignVCenter | Qt::AlignLeft, shortName);
        p.setFont(QFont(p.font().family(), 8));
        if (!m_trackGroups[track].isEmpty()) {
            p.setPen(QColor("#d4b5ef"));
            p.setFont(QFont(p.font().family(), 7));
            p.drawText(QRect(10, y + 22, 36, 12), Qt::AlignLeft | Qt::AlignVCenter,
                       m_trackGroups[track].left(5));
            p.setFont(QFont(p.font().family(), 8));
        }
        const QRect targetRect(46, y + 6, 18, 22);
        const QRect lockRect(65, y + 6, 18, 22);
        const QRect syncRect(84, y + 6, 18, 22);
        const QRect muteRect(103, y + 6, 18, 22);
        p.setPen(QPen(m_trackTargeted[track] ? QColor("#c6a5f5") : QColor("#596875"), 1));
        p.setBrush(m_trackTargeted[track] ? QColor("#49305f") : QColor("#202a34"));
        p.drawRoundedRect(targetRect, 3, 3);
        p.setPen(m_trackTargeted[track] ? QColor("#ffffff") : QColor("#aab7c2"));
        p.drawText(targetRect, Qt::AlignCenter, m_trackTargeted[track] ? "T" : "t");
        p.setPen(QPen(m_trackLocked[track] ? QColor("#d78cff") : QColor("#596875"), 1));
        p.setBrush(m_trackLocked[track] ? QColor("#49305f") : QColor("#202a34"));
        p.drawRoundedRect(lockRect, 3, 3);
        p.setPen(m_trackLocked[track] ? QColor("#ffffff") : QColor("#aab7c2"));
        p.drawText(lockRect, Qt::AlignCenter, m_trackLocked[track] ? "L" : "l");
        p.setPen(QPen(m_trackSyncLocked[track] ? QColor("#a8dc8b") : QColor("#596875"), 1));
        p.setBrush(m_trackSyncLocked[track] ? QColor("#354d2d") : QColor("#202a34"));
        p.drawRoundedRect(syncRect, 3, 3);
        p.setPen(m_trackSyncLocked[track] ? QColor("#ffffff") : QColor("#aab7c2"));
        p.drawText(syncRect, Qt::AlignCenter, m_trackSyncLocked[track] ? "S" : "s");
        p.setPen(QPen(m_trackMuted[track] ? QColor("#e6a36f") : QColor("#596875"), 1));
        p.setBrush(m_trackMuted[track] ? QColor("#59402d") : QColor("#202a34"));
        p.drawRoundedRect(muteRect, 3, 3);
        p.setPen(m_trackMuted[track] ? QColor("#ffffff") : QColor("#aab7c2"));
        p.drawText(muteRect, Qt::AlignCenter, m_trackMuted[track] ? "M" : "m");
    }

    for (int i = 0; i < m_clips.size(); ++i) {
        const QRect bounds = clipRect(i);
        const Clip &clip = m_clips.at(i);
        const bool selected = m_selectedClipIds.contains(clip.id)
            || (m_selectedClipIds.isEmpty() && i == m_selectedClip);
        const bool audio = clip.track >= 3;
        const QColor fill = audio
            ? (selected ? QColor("#6a512b") : QColor("#47391f"))
            : (selected ? QColor("#65419b") : QColor("#35264d"));
        const QColor outline = audio ? QColor("#d7ad62") : QColor("#a77be8");

        p.setPen(QPen(selected
            ? (audio ? QColor("#ffe0a0") : QColor("#eadcff")) : outline,
            selected ? 2 : 1));
        p.setBrush(fill);
        p.drawRoundedRect(bounds, 4, 4);
        p.fillRect(QRect(bounds.left() + 2, bounds.top() + 3, 3,
                         bounds.height() - 6), outline);
        if (selected && bounds.width() > 10) {
            // A slim inner highlight makes the active clip easy to spot without
            // obscuring its thumbnail, filename, waveform, or keyframe lanes.
            p.setPen(Qt::NoPen);
            p.setBrush(audio ? QColor("#ffe0a0") : QColor("#eadcff"));
            p.drawRoundedRect(QRect(bounds.left() + 5, bounds.top() + 2,
                                    bounds.width() - 10, 2), 1, 1);
        }

        const QString name = clip.nestedSequence
            ? QString("[%1] %2 (%3 %4)").arg(timelineText("NEST"), clip.nestedName,
                QString::number(clip.nestedClips.size()), timelineText("clips"))
            : QFileInfo(clip.path).fileName();
        const QString durationLabel = clip.durationKnown
            ? formatTime(clip.durationMs)
            : QString("~%1").arg(formatTime(clip.durationMs));
        // Keep clip text strictly inside its rounded rectangle.  A local clip
        // region prevents long filenames or high-DPI font metrics from painting
        // over adjacent clips and track borders.
        p.save();
        p.setClipRect(bounds.adjusted(5, 2, -4, -2));
        p.setPen(QColor("#f2f6f7"));
        const QFont timelineLabelFont = p.font();
        QFont compactLabelFont = timelineLabelFont;
        compactLabelFont.setPointSizeF(8.0);
        p.setFont(compactLabelFont);
        QRect labelRect = bounds.adjusted(10, 2, -8, -2);
        if (!audio && !clip.nestedSequence && bounds.width() > 90) {
            const QPixmap thumb = ThumbnailCache::instance().thumbnail(clip.path);
            if (!thumb.isNull()) {
                const QSize size = thumb.size().scaled(52, bounds.height() - 4, Qt::KeepAspectRatio);
                p.drawPixmap(QRect(QPoint(bounds.left() + 7, bounds.top() + 2), size), thumb);
                labelRect.setLeft(bounds.left() + 13 + size.width());
            }
        }
        const int labelWidth = qMax(0, labelRect.width());
        const QString clipLabel = name + "  [" + durationLabel + "]";
        const QString visibleLabel = p.fontMetrics().elidedText(
            clipLabel, Qt::ElideRight, labelWidth);
        p.drawText(labelRect, Qt::AlignVCenter | Qt::AlignLeft, visibleLabel);
        p.restore();

        if (!audio && !clip.nestedSequence && clip.durationMs > 0 && bounds.width() > 12) {
            // Video keyframes are shown directly on their clip, with a compact
            // lane per animated property so editors can see animation timing.
            const int leftX = bounds.left() + 4;
            const int usableWidth = qMax(1, bounds.width() - 8);
            auto drawKeyframeLane = [&](const auto &keyframes, int lane, const QColor &color) {
                if (keyframes.isEmpty()) return;
                const int y = bounds.bottom() - 7 - lane * 7;
                p.setPen(Qt::NoPen);
                p.setBrush(color);
                for (const auto &keyframe : keyframes) {
                    const double relative = qBound(0.0,
                        static_cast<double>(keyframe.timeMs) / clip.durationMs, 1.0);
                    const int x = leftX + qRound(relative * usableWidth);
                    p.drawPolygon(QPolygon({QPoint(x, y - 3), QPoint(x + 3, y),
                                            QPoint(x, y + 3), QPoint(x - 3, y)}));
                }
            };
            drawKeyframeLane(clip.brightnessKeyframes, 0, QColor("#f4d06f"));
            drawKeyframeLane(clip.contrastKeyframes, 1, QColor("#83d6c5"));
            drawKeyframeLane(clip.saturationKeyframes, 2, QColor("#a9a0ff"));
            drawKeyframeLane(clip.opacityKeyframes, 3, QColor("#f29ac2"));
            if (!clip.transformKeyframes.isEmpty()) {
                const int y = bounds.bottom() - 7 - 4 * 7;
                p.setPen(Qt::NoPen);
                p.setBrush(QColor("#f3a66b"));
                for (const auto &keyframe : clip.transformKeyframes) {
                    const double relative = qBound(0.0,
                        static_cast<double>(keyframe.timeMs) / clip.durationMs, 1.0);
                    const int x = leftX + qRound(relative * usableWidth);
                    p.drawPolygon(QPolygon({QPoint(x, y - 3), QPoint(x + 3, y),
                                            QPoint(x, y + 3), QPoint(x - 3, y)}));
                }
            }
        }

        if (audio && !clip.waveformPeaks.isEmpty() && bounds.width() > 8) {
            const int centerY = bounds.top() + 25;
            const int amplitude = qMax(2, (bounds.height() - 22) / 2);
            p.setPen(QPen(selected ? QColor("#ffe0a0") : QColor("#d7ad62"), 1));
            const int peakCount = static_cast<int>(clip.waveformPeaks.size());
            for (int x = bounds.left() + 4; x < bounds.right() - 3; ++x) {
                const double relative = static_cast<double>(x - bounds.left() - 4)
                    / qMax(1, bounds.width() - 8);
                const int sampleIndex = std::clamp(
                    static_cast<int>(relative * peakCount), 0, peakCount - 1);
                const int peakHeight = std::max(1,
                    qRound(clip.waveformPeaks.at(sampleIndex) * amplitude));
                p.drawLine(x, centerY - peakHeight, x, centerY + peakHeight);
            }
        }

        if (audio && (clip.fadeInMs > 0 || clip.fadeOutMs > 0)) {
            const int fadeInWidth = qBound(0,
                qRound(static_cast<double>(clip.fadeInMs) * m_pixelsPerSecond / 1000.0),
                qMax(0, bounds.width() - 8));
            const int fadeOutWidth = qBound(0,
                qRound(static_cast<double>(clip.fadeOutMs) * m_pixelsPerSecond / 1000.0),
                qMax(0, bounds.width() - 8));
            const int centerY = bounds.top() + 25;
            const int amplitude = qMax(2, (bounds.height() - 22) / 2);
            p.setPen(QPen(QColor("#eadcff"), 2, Qt::DashLine));
            if (fadeInWidth > 0) {
                p.drawLine(bounds.left() + 4, centerY + amplitude,
                           bounds.left() + 4 + fadeInWidth, centerY);
            }
            if (fadeOutWidth > 0) {
                p.drawLine(bounds.right() - 4, centerY + amplitude,
                           bounds.right() - 4 - fadeOutWidth, centerY);
            }
        }

        if (audio && !clip.audioVolumeKeyframes.isEmpty()
            && clip.durationMs > 0 && bounds.width() > 12) {
            const int centerY = bounds.top() + 25;
            const int amplitude = qMax(2, (bounds.height() - 22) / 2);
            const int leftX = bounds.left() + 4;
            const int usableWidth = qMax(1, bounds.width() - 8);
            auto automationPoint = [&](qint64 timeMs, double volume) {
                const double position = qBound(0.0,
                    static_cast<double>(timeMs) / clip.durationMs, 1.0);
                const int x = leftX + qRound(position * usableWidth);
                const int y = centerY + amplitude
                    - qRound(qBound(0.0, volume, 100.0) * amplitude * 2.0 / 100.0);
                return QPoint(x, y);
            };
            p.setPen(QPen(QColor("#b99aff"), 2));
            QPoint previous = automationPoint(0, clip.audioVolume);
            const Keyframe &firstFrame = clip.audioVolumeKeyframes.first();
            const QPoint firstPoint = automationPoint(firstFrame.timeMs, firstFrame.value);
            p.drawLine(previous, firstPoint);
            previous = firstPoint;
            for (int frameIndex = 1; frameIndex < clip.audioVolumeKeyframes.size(); ++frameIndex) {
                const Keyframe &left = clip.audioVolumeKeyframes.at(frameIndex - 1);
                const Keyframe &right = clip.audioVolumeKeyframes.at(frameIndex);
                for (int sample = 1; sample <= 32; ++sample) {
                    const double amount = sample / 32.0;
                    const double eased = applyKeyframeInterpolation(amount,
                        static_cast<int>(left.interpolation), left.bezierX1, left.bezierY1,
                        left.bezierX2, left.bezierY2);
                    const qint64 timeMs = left.timeMs
                        + qRound64((static_cast<double>(right.timeMs) - static_cast<double>(left.timeMs)) * amount);
                    const double volume = left.value + (right.value - left.value) * eased;
                    const QPoint current = automationPoint(timeMs, volume);
                    p.drawLine(previous, current);
                    previous = current;
                }
            }
            // Keep the final automation value visible through the end of the clip.
            const QPoint clipEnd = automationPoint(clip.durationMs,
                clip.audioVolumeKeyframes.last().value);
            p.drawLine(previous, clipEnd);
            p.setBrush(QColor("#d8c5ff"));
            for (const Keyframe &keyframe : clip.audioVolumeKeyframes) {
                const QPoint point = automationPoint(keyframe.timeMs, keyframe.value);
                p.drawPolygon(QPolygon({QPoint(point.x(), point.y() - 4),
                                        QPoint(point.x() + 4, point.y()),
                                        QPoint(point.x(), point.y() + 4),
                                        QPoint(point.x() - 4, point.y())}));
            }
        }

        if (selected) {
            p.setPen(QPen(QColor("#f4d18c"), 2));
            p.drawLine(bounds.left() + kTrimHandleWidth, bounds.top() + 5,
                       bounds.left() + kTrimHandleWidth, bounds.bottom() - 5);
            p.drawLine(bounds.right() - kTrimHandleWidth, bounds.top() + 5,
                       bounds.right() - kTrimHandleWidth, bounds.bottom() - 5);
        }
    }

    const int playheadX = kTimelineStartX
        + qRound(static_cast<double>(m_playheadMs) * m_pixelsPerSecond / 1000.0);
    // Give the playhead a soft visibility rail and a crisp center line so it
    // remains easy to track over both dark video clips and amber audio clips.
    p.setPen(QPen(QColor(240, 200, 121, 55), 6));
    p.drawLine(playheadX, kHeaderHeight, playheadX, height() - 6);
    p.setPen(QPen(QColor("#ffe0a0"), 2));
    p.drawLine(playheadX, 0, playheadX, height() - 6);
    p.setBrush(QColor("#f0c879"));
    p.setPen(QPen(QColor("#fff0c8"), 1));
    p.drawPolygon(QPolygon({QPoint(playheadX - 7, 0),
                            QPoint(playheadX + 7, 0),
                            QPoint(playheadX, 11)}));
    p.setPen(Qt::NoPen);
    p.setBrush(QColor("#fff0c8"));
    p.drawEllipse(QPoint(playheadX, kHeaderHeight + 1), 2, 2);

    if (property("dropPreviewValid").toBool()) {
        const int previewTrack = property("dropPreviewTrack").toInt();
        const qint64 previewStartMs = property("dropPreviewStartMs").toLongLong();
        if (previewTrack >= 0 && previewTrack < kTrackCount
            && !isTrackLocked(previewTrack)) {
            const int laneTop = kTrackTop + previewTrack * (kTrackHeight + kTrackGap);
            const int previewX = kTimelineStartX + qRound(
                static_cast<double>(previewStartMs) * m_pixelsPerSecond / 1000.0);
            p.fillRect(QRect(kTrackLabelWidth, laneTop, width() - kTrackLabelWidth - 8,
                             kTrackHeight), QColor(181, 139, 234, 38));
            const bool snapped = property("dropPreviewSnapped").toBool();
            const QColor guideColor = snapped ? QColor("#f0c879") : QColor("#d8b5ff");
            p.setPen(QPen(guideColor, snapped ? 2.5 : 2.0, Qt::DashLine));
            p.drawLine(previewX, laneTop - 2, previewX, laneTop + kTrackHeight + 2);
            p.setPen(Qt::NoPen);
            p.setBrush(guideColor);
            p.drawPolygon(QPolygon({QPoint(previewX - 5, laneTop - 2),
                                    QPoint(previewX + 5, laneTop - 2),
                                    QPoint(previewX, laneTop + 5)}));
            p.setPen(snapped ? QColor("#ffe5a8") : QColor("#f0ddff"));
            p.drawText(QRect(previewX + 8, laneTop, 130, kTrackHeight),
                       Qt::AlignVCenter,
                       QString("%1 · %2").arg(timelineText(snapped ? "SNAP" : "DROP"),
                                               formatTime(previewStartMs)));
        }
    }

    if (property("editSnapGuideValid").toBool()) {
        const qint64 guideTimeMs = property("editSnapGuideTimeMs").toLongLong();
        const int guideX = kTimelineStartX + qRound(
            static_cast<double>(guideTimeMs) * m_pixelsPerSecond / 1000.0);
        p.setPen(QPen(QColor("#f0c879"), 2, Qt::DashLine));
        p.drawLine(guideX, kHeaderHeight, guideX, height() - 8);
        p.setPen(QColor("#ffe5a8"));
        p.drawText(QRect(guideX + 7, kHeaderHeight + 3, 110, 18),
                   Qt::AlignLeft | Qt::AlignVCenter,
                   QString("%1 · %2").arg(timelineText("SNAP"), formatTime(guideTimeMs)));
    }

    if (m_clips.isEmpty()) {
        p.setPen(QColor("#667481"));
        p.drawText(QRect(kTimelineStartX, kTrackTop,
                         width() - kTimelineStartX - 20, 32),
                   Qt::AlignVCenter,
                   "Import media, then add a clip. Drag clips to move; drag their edges to trim.");
    }
}

void TimelineWidget::mousePressEvent(QMouseEvent *event)
{
    setFocus(Qt::MouseFocusReason);

    if (event->button() == Qt::RightButton) {
        const QPoint pos = event->position().toPoint();
        const int index = clipIndexAt(pos);
        if (index >= 0 && !isTrackLocked(m_clips.at(index).track)
            && !m_clips.at(index).nestedSequence && m_clips.at(index).durationMs > 0) {
            const Clip &clip = m_clips.at(index);
            const QRect bounds = clipRect(index);
            const int laneY[] = { bounds.bottom() - 7, bounds.bottom() - 14,
                                  bounds.bottom() - 21, bounds.bottom() - 28,
                                  bounds.bottom() - 35 };
            const int usableWidth = qMax(1, bounds.width() - 8);
            auto hitKeyframe = [&](const auto &frames, int lane) -> qint64 {
                if (qAbs(pos.y() - laneY[lane]) > 6) return -1;
                for (const auto &frame : frames) {
                    const double relative = qBound(0.0,
                        static_cast<double>(frame.timeMs) / clip.durationMs, 1.0);
                    const int x = bounds.left() + 4 + qRound(relative * usableWidth);
                    if (qAbs(pos.x() - x) <= 7) return frame.timeMs;
                }
                return -1;
            };
            const qint64 timelineTime = clip.timelineStartMs;
            bool removed = false;
            qint64 localTime = hitKeyframe(clip.brightnessKeyframes, 0);
            if (localTime >= 0) removed = removeBrightnessKeyframeAt(clip.id, timelineTime + localTime);
            else if ((localTime = hitKeyframe(clip.contrastKeyframes, 1)) >= 0)
                removed = removeContrastKeyframeAt(clip.id, timelineTime + localTime);
            else if ((localTime = hitKeyframe(clip.saturationKeyframes, 2)) >= 0)
                removed = removeSaturationKeyframeAt(clip.id, timelineTime + localTime);
            else if ((localTime = hitKeyframe(clip.opacityKeyframes, 3)) >= 0)
                removed = removeOpacityKeyframeAt(clip.id, timelineTime + localTime);
            else if ((localTime = hitKeyframe(clip.transformKeyframes, 4)) >= 0)
                removed = removeTransformKeyframeAt(clip.id, timelineTime + localTime);
            else if (clip.track >= 3) {
                const int centerY = bounds.top() + 25;
                const int amplitude = qMax(2, (bounds.height() - 22) / 2);
                const int leftX = bounds.left() + 4;
                const int usableWidth = qMax(1, bounds.width() - 8);
                qint64 audioLocalTime = -1;
                for (const Keyframe &frame : clip.audioVolumeKeyframes) {
                    const double relative = qBound(0.0,
                        static_cast<double>(frame.timeMs) / clip.durationMs, 1.0);
                    const int x = leftX + qRound(relative * usableWidth);
                    const int y = centerY + amplitude
                        - qRound(qBound(0.0, frame.value, 100.0) * amplitude * 2.0 / 100.0);
                    if (qAbs(pos.x() - x) <= 8 && qAbs(pos.y() - y) <= 8) {
                        audioLocalTime = frame.timeMs;
                        break;
                    }
                }
                if (audioLocalTime >= 0)
                    removed = removeAudioVolumeKeyframeAt(
                        clip.id, timelineTime + audioLocalTime);
            }
            if (removed) {
                m_selectedClip = indexForClipId(clip.id);
                update();
                event->accept();
                return;
            }
        }
    }

    if (event->button() == Qt::LeftButton) {
        const QPoint pos = event->position().toPoint();
        const int controlTrack = (pos.y() - kTrackTop) / (kTrackHeight + kTrackGap);
        if (pos.x() >= 46 && pos.x() < 124 && pos.y() >= kTrackTop
            && controlTrack >= 0 && controlTrack < kTrackCount
            && (pos.y() - kTrackTop) % (kTrackHeight + kTrackGap) < kTrackHeight) {
            const bool groupedToggle = event->modifiers().testFlag(Qt::ShiftModifier)
                && !m_trackGroups[controlTrack].isEmpty();
            const QString groupName = m_trackGroups[controlTrack];
            const bool newValue = pos.x() < 65 ? !m_trackTargeted[controlTrack]
                : (pos.x() < 84 ? !m_trackLocked[controlTrack]
                : (pos.x() < 103 ? !m_trackSyncLocked[controlTrack]
                                 : !m_trackMuted[controlTrack]));
            for (int track = 0; track < kTrackCount; ++track) {
                if (track != controlTrack
                    && (!groupedToggle || m_trackGroups[track] != groupName))
                    continue;
                if (pos.x() < 65) m_trackTargeted[track] = newValue;
                else if (pos.x() < 84) m_trackLocked[track] = newValue;
                else if (pos.x() < 103) m_trackSyncLocked[track] = newValue;
                else m_trackMuted[track] = newValue;
                emit trackStateChanged(track);
            }
            update();
            emit timelineEdited();
            event->accept();
            return;
        }
        const int index = clipIndexAt(pos);
        if (index >= 0 && !isTrackLocked(m_clips.at(index).track)
            && !m_clips.at(index).nestedSequence && m_clips.at(index).durationMs > 0) {
            const Clip &candidate = m_clips.at(index);
            const QRect bounds = clipRect(index);
            const int laneY[] = { bounds.bottom() - 7, bounds.bottom() - 14,
                                  bounds.bottom() - 21, bounds.bottom() - 28,
                                  bounds.bottom() - 35 };
            const int usableWidth = qMax(1, bounds.width() - 8);
            auto hitKeyframe = [&](const auto &frames, int lane) -> qint64 {
                if (qAbs(pos.y() - laneY[lane]) > 6) return -1;
                for (const auto &frame : frames) {
                    const double relative = qBound(0.0,
                        static_cast<double>(frame.timeMs) / candidate.durationMs, 1.0);
                    const int x = bounds.left() + 4 + qRound(relative * usableWidth);
                    if (qAbs(pos.x() - x) <= 7) return frame.timeMs;
                }
                return -1;
            };
            KeyframeProperty property = KeyframeProperty::None;
            qint64 keyframeTime = -1;
            if ((keyframeTime = hitKeyframe(candidate.brightnessKeyframes, 0)) >= 0)
                property = KeyframeProperty::Brightness;
            else if ((keyframeTime = hitKeyframe(candidate.contrastKeyframes, 1)) >= 0)
                property = KeyframeProperty::Contrast;
            else if ((keyframeTime = hitKeyframe(candidate.saturationKeyframes, 2)) >= 0)
                property = KeyframeProperty::Saturation;
            else if ((keyframeTime = hitKeyframe(candidate.opacityKeyframes, 3)) >= 0)
                property = KeyframeProperty::Opacity;
            else if ((keyframeTime = hitKeyframe(candidate.transformKeyframes, 4)) >= 0)
                property = KeyframeProperty::Transform;
            if (candidate.track >= 3 && candidate.durationMs > 0) {
                const int centerY = bounds.top() + 25;
                const int amplitude = qMax(2, (bounds.height() - 22) / 2);
                const int leftX = bounds.left() + 4;
                const int usableWidth = qMax(1, bounds.width() - 8);
                for (const Keyframe &frame : candidate.audioVolumeKeyframes) {
                    const double relative = qBound(0.0,
                        static_cast<double>(frame.timeMs) / candidate.durationMs, 1.0);
                    const int x = leftX + qRound(relative * usableWidth);
                    const int y = centerY + amplitude
                        - qRound(qBound(0.0, frame.value, 100.0) * amplitude * 2.0 / 100.0);
                    if (qAbs(pos.x() - x) <= 8 && qAbs(pos.y() - y) <= 8) {
                        keyframeTime = frame.timeMs;
                        property = KeyframeProperty::AudioVolume;
                        break;
                    }
                }
            }
            if (property != KeyframeProperty::None) {
                m_selectedClip = index;
                m_selectedClipIds.clear();
                m_selectedClipIds.insert(candidate.id);
                m_dragSnapshot = candidate;
                m_dragOrigin = pos;
                m_dragMode = DragMode::MoveKeyframe;
                m_dragKeyframeProperty = property;
                m_dragKeyframeTimeMs = keyframeTime;
                emit clipActivated(candidate.path);
                emit clipSelectionChanged(candidate.id, candidate.path, candidate.track);
                update();
                event->accept();
                return;
            }
        }
        // Razor: cut the clicked clip at the pointer; the playhead stays put.
        if (m_tool == Tool::Razor) {
            if (index >= 0 && !isTrackLocked(m_clips.at(index).track)) {
                const qint64 previousPlayhead = m_playheadMs;
                setPlayheadMs(timeAt(pos.x()), false);
                m_selectedClip = index;
                if (splitSelectedClipAtPlayhead()) {
                    const Clip &right = m_clips.at(m_selectedClip);
                    emit clipSelectionChanged(right.id, right.path, right.track);
                }
                setPlayheadMs(previousPlayhead, false);
            }
            m_dragMode = DragMode::None;
            update();
            event->accept();
            return;
        }

        // Mouse positioning must use the same frame-accurate snapping path
        // as keyboard navigation and external playhead updates.
        setPlayheadMs(timeAt(pos.x()), true);

        if (index >= 0) {
            const int clickedId = m_clips.at(index).id;
            const bool slipGesture = m_tool == Tool::Slip
                || (event->modifiers().testFlag(Qt::ControlModifier)
                    && event->modifiers().testFlag(Qt::AltModifier));
            const bool slideGesture = m_tool == Tool::Slide
                || (event->modifiers().testFlag(Qt::ShiftModifier)
                    && event->modifiers().testFlag(Qt::AltModifier));
            const bool rateStretchGesture = m_tool == Tool::RateStretch
                || (event->modifiers().testFlag(Qt::ControlModifier)
                    && event->modifiers().testFlag(Qt::ShiftModifier)
                    && !event->modifiers().testFlag(Qt::AltModifier));
            const bool multiSelect = event->modifiers().testFlag(Qt::ControlModifier)
                && !event->modifiers().testFlag(Qt::AltModifier)
                && !event->modifiers().testFlag(Qt::ShiftModifier);
            const bool removingFromSelection =
                multiSelect && m_selectedClipIds.contains(clickedId);

            if (multiSelect) {
                if (removingFromSelection)
                    m_selectedClipIds.remove(clickedId);
                else
                    m_selectedClipIds.insert(clickedId);
                if (m_selectedClipIds.isEmpty())
                    m_selectedClipIds.insert(clickedId);
            } else if (!m_selectedClipIds.contains(clickedId)) {
                m_selectedClipIds.clear();
                m_selectedClipIds.insert(clickedId);
            }

            // Keep the Inspector focused on a clip that is still selected.
            // Ctrl-clicking a selected clip only changes selection; it must
            // not accidentally start dragging the clip that was removed.
            int activeIndex = index;
            if (removingFromSelection && m_selectedClipIds.size() > 0
                && m_selectedClipIds.contains(clickedId)) {
                activeIndex = index;
            } else if (removingFromSelection) {
                m_dragMode = DragMode::None;
                for (int i = m_clips.size() - 1; i >= 0; --i) {
                    if (m_selectedClipIds.contains(m_clips.at(i).id)) {
                        activeIndex = i;
                        break;
                    }
                }
            }

            m_selectedClip = activeIndex;
            m_dragOrigin = pos;
            m_dragSnapshot = m_clips.at(activeIndex);
            m_rollPartnerSnapshot = Clip{};
            m_rollPartnerSnapshot.id = -1;
            m_slidePreviousSnapshot = Clip{};
            m_slidePreviousSnapshot.id = -1;
            m_slideNextSnapshot = Clip{};
            m_slideNextSnapshot.id = -1;
            m_dragGroupSnapshot.clear();
            for (const Clip &candidate : m_clips) {
                if (m_selectedClipIds.contains(candidate.id))
                    m_dragGroupSnapshot.append(candidate);
            }

            if (!removingFromSelection) {
                const QRect bounds = clipRect(activeIndex);
                const bool insideClipBody = pos.x() - bounds.left() > kTrimHandleWidth
                    && bounds.right() - pos.x() > kTrimHandleWidth;
                const bool groupMove = m_selectedClipIds.size() > 1 && insideClipBody;
                if (slipGesture && (insideClipBody || m_tool == Tool::Slip)) {
                    m_dragMode = DragMode::Slip;
                } else if (slideGesture && (insideClipBody || m_tool == Tool::Slide)) {
                    const qint64 clipStart = m_dragSnapshot.timelineStartMs;
                    const qint64 clipEnd = clipStart + m_dragSnapshot.durationMs;
                    for (const Clip &candidate : m_clips) {
                        if (candidate.id == m_dragSnapshot.id
                            || candidate.track != m_dragSnapshot.track) continue;
                        if (saturatingAdd(candidate.timelineStartMs, candidate.durationMs) == clipStart)
                            m_slidePreviousSnapshot = candidate;
                        if (candidate.timelineStartMs == clipEnd)
                            m_slideNextSnapshot = candidate;
                    }
                    if (m_slidePreviousSnapshot.id >= 0 && m_slideNextSnapshot.id >= 0)
                        m_dragMode = DragMode::Slide;
                    else
                        m_dragMode = DragMode::None;
                } else if (groupMove) {
                    m_dragMode = DragMode::Move;
                } else if (pos.x() - bounds.left() <= kTrimHandleWidth) {
                    if (m_tool == Tool::Rolling || event->modifiers().testFlag(Qt::AltModifier)) {
                        const qint64 editPoint = m_dragSnapshot.timelineStartMs;
                        for (const Clip &candidate : m_clips) {
                            if (candidate.id != m_dragSnapshot.id
                                && candidate.track == m_dragSnapshot.track
                                && saturatingAdd(candidate.timelineStartMs, candidate.durationMs) == editPoint) {
                                m_rollPartnerSnapshot = candidate;
                                break;
                            }
                        }
                    }
                    m_dragMode = m_rollPartnerSnapshot.id >= 0
                        ? DragMode::RollTrimLeft : DragMode::TrimLeft;
                } else if (bounds.right() - pos.x() <= kTrimHandleWidth) {
                    if (rateStretchGesture) {
                        m_dragMode = DragMode::RateStretchRight;
                    } else {
                        if (m_tool == Tool::Rolling || event->modifiers().testFlag(Qt::AltModifier)) {
                            const qint64 editPoint = saturatingAdd(m_dragSnapshot.timelineStartMs, m_dragSnapshot.durationMs);
                            for (const Clip &candidate : m_clips) {
                                if (candidate.id != m_dragSnapshot.id
                                    && candidate.track == m_dragSnapshot.track
                                    && candidate.timelineStartMs == editPoint) {
                                    m_rollPartnerSnapshot = candidate;
                                    break;
                                }
                            }
                        }
                        m_dragMode = m_rollPartnerSnapshot.id >= 0
                            ? DragMode::RollTrimRight
                            : (event->modifiers().testFlag(Qt::ShiftModifier)
                                ? DragMode::RippleTrimRight : DragMode::TrimRight);
                    }
                } else {
                    m_dragMode = DragMode::Move;
                }

                // A dedicated tool never falls back to moving or plain trimming.
                if ((m_tool == Tool::Ripple && m_dragMode == DragMode::TrimRight))
                    m_dragMode = DragMode::RippleTrimRight;
                const bool allowed = m_tool == Tool::Select
                    || (m_tool == Tool::Ripple && m_dragMode == DragMode::RippleTrimRight)
                    || (m_tool == Tool::Rolling && (m_dragMode == DragMode::RollTrimLeft
                                                    || m_dragMode == DragMode::RollTrimRight))
                    || (m_tool == Tool::RateStretch && m_dragMode == DragMode::RateStretchRight)
                    || (m_tool == Tool::Slip && m_dragMode == DragMode::Slip)
                    || (m_tool == Tool::Slide && m_dragMode == DragMode::Slide);
                if (!allowed) m_dragMode = DragMode::None;
            }

            const Clip &activeClip = m_clips.at(activeIndex);
            emit clipActivated(activeClip.path);
            emit clipSelectionChanged(activeClip.id, activeClip.path, activeClip.track);
        } else {
            m_selectedClip = -1;
            m_selectedClipIds.clear();
            m_dragGroupSnapshot.clear();
            m_dragMode = DragMode::None;
            emit clipSelectionChanged(-1, QString(), -1);
        }

        update();
        event->accept();
        return;
    }

    QWidget::mousePressEvent(event);
}


void TimelineWidget::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        const QPoint pos = event->position().toPoint();

        // Double-click a marker flag to give the edit point a meaningful name.
        if (pos.y() <= kHeaderHeight + 20) {
            int nearestMarker = -1;
            int nearestDistance = 9;
            for (int i = 0; i < m_markers.size(); ++i) {
                const int markerX = kTimelineStartX
                    + qRound(static_cast<double>(m_markers.at(i).timeMs)
                        * m_pixelsPerSecond / 1000.0);
                const int distance = qAbs(pos.x() - markerX);
                if (distance < nearestDistance) {
                    nearestDistance = distance;
                    nearestMarker = i;
                }
            }
            if (nearestMarker >= 0) {
                bool accepted = false;
                const QString name = QInputDialog::getText(
                    this, timelineText("Rename marker"),
                    timelineText("Marker name"), QLineEdit::Normal,
                    m_markers.at(nearestMarker).label, &accepted).trimmed();
                if (accepted && !name.isEmpty()
                    && name != m_markers.at(nearestMarker).label) {
                    m_markers[nearestMarker].label = name;
                    update();
                    emit markersChanged();
                    emit timelineEdited();
                }
                event->accept();
                return;
            }
        }
        const int clipIndex = clipIndexAt(pos);
        if (clipIndex >= 0) {
            const Clip &candidate = m_clips.at(clipIndex);
            if (candidate.track >= 3 && !candidate.nestedSequence
                && candidate.durationMs > 0 && !isTrackLocked(candidate.track)) {
                const QRect bounds = clipRect(clipIndex);
                const int centerY = bounds.top() + 25;
                const int amplitude = qMax(2, (bounds.height() - 22) / 2);
                const int leftX = bounds.left() + 4;
                const int usableWidth = qMax(1, bounds.width() - 8);
                if (pos.x() >= leftX && pos.x() <= leftX + usableWidth
                    && qAbs(pos.y() - centerY) <= amplitude + 3) {
                    const double relative = qBound(0.0,
                        static_cast<double>(pos.x() - leftX) / usableWidth, 1.0);
                    const qint64 localTime = m_timebase.snapMilliseconds(
                        qBound<qint64>(0,
                            qRound64(relative * candidate.durationMs),
                            candidate.durationMs));
                    const double volume = qBound(0.0,
                        (centerY + amplitude - pos.y()) * 100.0
                            / (amplitude * 2.0), 100.0);
                    const int clipId = candidate.id;
                    const QString clipPath = candidate.path;
                    const int track = candidate.track;
                    const qint64 timelineTime = saturatingAdd(candidate.timelineStartMs, localTime);
                    m_selectedClip = clipIndex;
                    m_selectedClipIds.clear();
                    m_selectedClipIds.insert(clipId);
                    if (addAudioVolumeKeyframe(clipId, timelineTime, qRound(volume))) {
                        emit clipActivated(clipPath);
                        emit clipSelectionChanged(clipId, clipPath, track);
                        event->accept();
                        return;
                    }
                }
            }
        }
        if (clipIndex >= 0 && m_clips.at(clipIndex).nestedSequence) {
            const Clip &nested = m_clips.at(clipIndex);
            m_selectedClip = clipIndex;
            m_selectedClipIds.clear();
            m_selectedClipIds.insert(nested.id);
            m_dragGroupSnapshot.clear();
            m_dragMode = DragMode::None;
            emit clipSelectionChanged(nested.id, nested.path, nested.track);
            emit nestedSequenceDoubleClicked(nested.id);
            update();
            event->accept();
            return;
        }
        const int groupTrack = (pos.y() - kTrackTop) / (kTrackHeight + kTrackGap);
        if (pos.x() < 45 && pos.y() >= kTrackTop
            && groupTrack >= 0 && groupTrack < kTrackCount
            && (pos.y() - kTrackTop) % (kTrackHeight + kTrackGap) < kTrackHeight) {
            bool accepted = false;
            const QString name = QInputDialog::getText(
                this, "Track Group", "Group name (same name joins tracks):",
                QLineEdit::Normal, m_trackGroups[groupTrack], &accepted);
            if (accepted)
                setTrackGroup(groupTrack, name);
            event->accept();
            return;
        }
        if (pos.y() >= kHeaderHeight && pos.y() <= kHeaderHeight + 34) {
            int nearestIndex = -1;
            int nearestDistance = 13;
            for (int i = 0; i < m_markers.size(); ++i) {
                const int markerX = kTimelineStartX
                    + qRound(static_cast<double>(m_markers.at(i).timeMs)
                             * m_pixelsPerSecond / 1000.0);
                const int distance = qAbs(markerX - pos.x());
                if (distance < nearestDistance) {
                    nearestDistance = distance;
                    nearestIndex = i;
                }
            }
            if (nearestIndex >= 0) {
                bool accepted = false;
                const QString label = QInputDialog::getText(
                    this, "Rename Timeline Marker", "Marker name:",
                    QLineEdit::Normal, m_markers.at(nearestIndex).label, &accepted);
                if (accepted) {
                    const QString trimmedLabel = label.trimmed();
                    if (!trimmedLabel.isEmpty()) {
                        m_markers[nearestIndex].label = trimmedLabel;
                        update();
                        emit markersChanged();
                        emit timelineEdited();
                    }
                }
                event->accept();
                return;
            }
        }
    }
    QWidget::mouseDoubleClickEvent(event);
}

void TimelineWidget::mouseMoveEvent(QMouseEvent *event)
{
    const QPoint pos = event->position().toPoint();
    const int hoverTrack = (pos.y() - kTrackTop) / (kTrackHeight + kTrackGap);
    const bool overTrackControl = pos.y() >= kTrackTop
        && hoverTrack >= 0 && hoverTrack < kTrackCount
        && (pos.y() - kTrackTop) % (kTrackHeight + kTrackGap) < kTrackHeight
        && pos.x() >= 46 && pos.x() < 124;
    if (m_dragMode == DragMode::None) {
        if (overTrackControl) {
            const QString control = pos.x() < 65 ? "Target track (T)"
                : (pos.x() < 84 ? "Lock track (L)"
                : (pos.x() < 103 ? "Sync lock (S)" : "Mute track (M)"));
            const QString groupHint = m_trackGroups[hoverTrack].isEmpty()
                ? QString() : " · Shift-click applies to group '" + m_trackGroups[hoverTrack] + "'";
            setToolTip(control + " — " + QString("Track %1").arg(hoverTrack + 1)
                       + groupHint);
            setCursor(Qt::PointingHandCursor);
        } else if (m_tool != Tool::Select) {
            setToolTip(QString());
            if (clipIndexAt(pos) < 0) unsetCursor();
            else if (m_tool == Tool::Razor) setCursor(Qt::CrossCursor);
            else if (m_tool == Tool::Slip || m_tool == Tool::Slide) setCursor(Qt::OpenHandCursor);
            else setCursor(Qt::SizeHorCursor);
        } else {
            const int hoveredClip = clipIndexAt(pos);
            if (hoveredClip >= 0) {
                const Clip &clip = m_clips.at(hoveredClip);
                const QString clipName = clip.nestedSequence
                    ? clip.nestedName : QFileInfo(clip.path).fileName();
                const QString trackName = clip.track < 3
                    ? QString("Video %1").arg(clip.track + 1)
                    : QString("Audio %1").arg(clip.track - 2);
                const QString duration = clip.durationKnown
                    ? formatTime(clip.durationMs)
                    : QString("ongeveer %1").arg(formatTime(clip.durationMs));
                const QRect clipBounds = clipRect(hoveredClip);
                const bool nearLeftEdge = pos.x() - clipBounds.left() <= kTrimHandleWidth;
                const bool nearRightEdge = clipBounds.right() - pos.x() <= kTrimHandleWidth;
                if (nearLeftEdge || nearRightEdge) {
                    bool hasAdjacentNextClip = false;
                    bool hasAdjacentPreviousClip = false;
                    if (nearRightEdge) {
                        const qint64 editPoint = saturatingAdd(clip.timelineStartMs, clip.durationMs);
                        hasAdjacentNextClip = std::any_of(
                            m_clips.cbegin(), m_clips.cend(),
                            [&clip, editPoint](const Clip &candidate) {
                                return candidate.id != clip.id
                                    && candidate.track == clip.track
                                    && candidate.timelineStartMs == editPoint;
                            });
                    }
                    if (nearLeftEdge) {
                        hasAdjacentPreviousClip = std::any_of(
                            m_clips.cbegin(), m_clips.cend(),
                            [&clip](const Clip &candidate) {
                                return candidate.id != clip.id
                                    && candidate.track == clip.track
                                    && saturatingAdd(candidate.timelineStartMs, candidate.durationMs)
                                        == clip.timelineStartMs;
                            });
                    }
                    const bool rollingEditHint = event->modifiers().testFlag(Qt::AltModifier)
                        && ((nearRightEdge && hasAdjacentNextClip)
                            || (nearLeftEdge && hasAdjacentPreviousClip));
                    const QString trimHint = rollingEditHint
                        ? "Alt + slepen: Rolling Edit — verschuif de overgang zonder de totale montagelengte te wijzigen"
                        : (nearLeftEdge
                            ? (hasAdjacentPreviousClip
                                ? "Linkerrand: trimmen · Alt ingedrukt houden voor Rolling Edit"
                                : "Linkerrand: beginpunt trimmen")
                            : (hasAdjacentNextClip
                                ? "Rechterrand: trimmen · Shift + slepen voor Ripple Trim · Alt voor Rolling Edit"
                                : "Rechterrand: eindpunt trimmen"));
                    setToolTip(QString("%1 — %2\\nDuur: %3\\n%4\\nCtrl-klik: meer clips selecteren.")
                        .arg(clipName, trackName, duration, trimHint));
                    setCursor(Qt::SizeHorCursor);
                } else {
                    const QString audioAutomationHint = clip.track >= 3
                        ? "\\nDubbelklik op de volumelijn: volumepunt toevoegen. "
                          "Sleep punten horizontaal voor tijd en verticaal voor volume."
                        : QString();
                    setToolTip(QString("%1 — %2\\nDuur: %3\\nSleep: verplaatsen.\\nCtrl+Alt + slepen: Slip Edit — verschuif de broninhoud binnen deze clip.\\nAlt+Shift + slepen: Slide Edit (met aangrenzende clips).\\nCtrl-klik: meer clips selecteren.%4")
                        .arg(clipName, trackName, duration, audioAutomationHint));
                    setCursor(Qt::OpenHandCursor);
                }
            } else {
                setToolTip("Timeline: drag clips to move; drag clip edges to trim. "
                           "Ctrl-click selects multiple clips; Alt and Shift modify edit gestures.");
                unsetCursor();
            }
        }
    }
    if (m_dragMode == DragMode::None || m_selectedClip < 0
        || !(event->buttons() & Qt::LeftButton)) {
        QWidget::mouseMoveEvent(event);
        return;
    }

    if (m_dragMode == DragMode::MoveKeyframe) {
        const int clipIndex = indexForClipId(m_dragSnapshot.id);
        if (clipIndex < 0 || isTrackLocked(m_dragSnapshot.track)) return;
        Clip &keyframeClip = m_clips[clipIndex];
        const QRect bounds = clipRect(clipIndex);
        const int usableWidth = qMax(1, bounds.width() - 8);
        const double relative = qBound(0.0,
            static_cast<double>(pos.x() - (bounds.left() + 4)) / usableWidth, 1.0);
        const qint64 requestedTime = qBound<qint64>(
            0, qRound64(relative * keyframeClip.durationMs),
            keyframeClip.durationMs);
        // Keep dragged keyframes on a real frame boundary without allowing
        // rounding to push the final keyframe beyond the clip's duration.
        qint64 lastFrame = m_timebase.millisecondsToFrame(keyframeClip.durationMs);
        qint64 lastFrameTime = m_timebase.frameToMilliseconds(lastFrame);
        if (lastFrameTime > keyframeClip.durationMs && lastFrame > 0) {
            --lastFrame;
            lastFrameTime = m_timebase.frameToMilliseconds(lastFrame);
        }
        const qint64 nextTime = qMin(
            m_timebase.snapMilliseconds(requestedTime), lastFrameTime);
        auto moveFrame = [&](auto &frames) {
            const qint64 frameStep = qMax<qint64>(1, frameDurationMs());
            for (int frameIndex = 0; frameIndex < frames.size(); ++frameIndex) {
                auto &frame = frames[frameIndex];
                if (frame.timeMs != m_dragKeyframeTimeMs) continue;

                // Preserve a one-frame gap so dragging cannot stack two
                // animation points at the same time or reverse their order.
                qint64 earliestTime = 0;
                qint64 latestTime = keyframeClip.durationMs;
                if (frameIndex > 0)
                    earliestTime = frames.at(frameIndex - 1).timeMs + frameStep;
                if (frameIndex + 1 < frames.size())
                    latestTime = frames.at(frameIndex + 1).timeMs - frameStep;
                const qint64 safeTime = earliestTime <= latestTime
                    ? qBound(earliestTime, nextTime, latestTime)
                    : frame.timeMs;

                frame.timeMs = safeTime;
                m_dragKeyframeTimeMs = safeTime;
                std::sort(frames.begin(), frames.end(),
                    [](const auto &a, const auto &b) { return a.timeMs < b.timeMs; });
                return true;
            }
            return false;
        };
        bool moved = false;
        switch (m_dragKeyframeProperty) {
        case KeyframeProperty::Brightness: moved = moveFrame(keyframeClip.brightnessKeyframes); break;
        case KeyframeProperty::Contrast: moved = moveFrame(keyframeClip.contrastKeyframes); break;
        case KeyframeProperty::Saturation: moved = moveFrame(keyframeClip.saturationKeyframes); break;
        case KeyframeProperty::Opacity: moved = moveFrame(keyframeClip.opacityKeyframes); break;
        case KeyframeProperty::Transform: moved = moveFrame(keyframeClip.transformKeyframes); break;
        case KeyframeProperty::AudioVolume: {
            const int centerY = bounds.top() + 25;
            const int amplitude = qMax(2, (bounds.height() - 22) / 2);
            const double nextVolume = qBound(0.0,
                (centerY + amplitude - pos.y()) * 100.0 / (amplitude * 2.0), 100.0);
            const qint64 frameStep = qMax<qint64>(1, frameDurationMs());
            for (int frameIndex = 0;
                 frameIndex < keyframeClip.audioVolumeKeyframes.size(); ++frameIndex) {
                Keyframe &frame = keyframeClip.audioVolumeKeyframes[frameIndex];
                if (frame.timeMs != m_dragKeyframeTimeMs) continue;

                // Keep a minimum one-frame gap so automation points never cross
                // or collapse onto one another during a mouse drag.
                qint64 earliestTime = 0;
                qint64 latestTime = keyframeClip.durationMs;
                if (frameIndex > 0) {
                    earliestTime = keyframeClip.audioVolumeKeyframes.at(frameIndex - 1).timeMs
                        + frameStep;
                }
                if (frameIndex + 1 < keyframeClip.audioVolumeKeyframes.size()) {
                    latestTime = keyframeClip.audioVolumeKeyframes.at(frameIndex + 1).timeMs
                        - frameStep;
                }
                const qint64 safeTime = earliestTime <= latestTime
                    ? qBound(earliestTime, nextTime, latestTime)
                    : frame.timeMs;

                frame.timeMs = safeTime;
                frame.value = nextVolume;
                m_dragKeyframeTimeMs = safeTime;
                std::sort(keyframeClip.audioVolumeKeyframes.begin(),
                    keyframeClip.audioVolumeKeyframes.end(),
                    [](const Keyframe &a, const Keyframe &b) { return a.timeMs < b.timeMs; });
                moved = true;
                break;
            }
            break;
        }
        case KeyframeProperty::None: break;
        }
        if (moved) {
            update();
            emit timelineEdited();
        }
        return;
    }

    const int deltaPixels = pos.x() - m_dragOrigin.x();
    qint64 deltaMs = qRound64(
        static_cast<double>(deltaPixels) * 1000.0 / m_pixelsPerSecond);
    deltaMs = qRound64(static_cast<double>(deltaMs) / frameDurationMs())
        * frameDurationMs();

    Clip &clip = m_clips[m_selectedClip];
    if (isTrackLocked(clip.track)) return;
    const qint64 snapToleranceMs = qMax<qint64>(
        frameDurationMs(), qRound64(8.0 * 1000.0 / m_pixelsPerSecond));

    // Move a Ctrl-selected group together while preserving each clip's
    // relative timing and track. Group movement is horizontal for safety.
    if (m_dragMode == DragMode::Move && m_dragGroupSnapshot.size() > 1) {
        qint64 groupStart = std::numeric_limits<qint64>::max();
        qint64 groupEnd = 0;
        for (const Clip &item : m_dragGroupSnapshot) {
            if (isTrackLocked(item.track)) return;
            groupStart = qMin(groupStart, item.timelineStartMs);
            groupEnd = qMax(groupEnd, saturatingAdd(item.timelineStartMs, item.durationMs));
        }
        qint64 proposedStart = qMax<qint64>(0, saturatingAdd(groupStart, deltaMs));
        const qint64 groupDelta = proposedStart >= groupStart
            ? nonNegativeTimeDifference(proposedStart, groupStart)
            : -nonNegativeTimeDifference(groupStart, proposedStart);
        qint64 proposedEnd = saturatingAdd(groupEnd, groupDelta);
        qint64 bestDelta = groupDelta;
        qint64 bestDistance = snapToleranceMs + 1;
        auto considerSnap = [&](qint64 edge) {
            if (!m_snappingEnabled) return;
            const qint64 distance = absoluteTimeDifference(edge, proposedStart);
            if (distance <= snapToleranceMs && distance < bestDistance) {
                bestDistance = distance;
                bestDelta = edge >= groupStart
                    ? nonNegativeTimeDifference(edge, groupStart)
                    : -nonNegativeTimeDifference(groupStart, edge);
            }
            const qint64 endDistance = absoluteTimeDifference(edge, proposedEnd);
            if (endDistance <= snapToleranceMs && endDistance < bestDistance) {
                bestDistance = endDistance;
                bestDelta = edge >= groupEnd
                    ? nonNegativeTimeDifference(edge, groupEnd)
                    : -nonNegativeTimeDifference(groupEnd, edge);
            }
        };
        for (const Clip &other : m_clips) {
            if (m_selectedClipIds.contains(other.id)) continue;
            considerSnap(other.timelineStartMs);
            considerSnap(saturatingAdd(other.timelineStartMs, other.durationMs));
        }
        for (const Marker &marker : m_markers)
            considerSnap(marker.timeMs);
        bestDelta = qMax<qint64>(-groupStart, bestDelta);
        setProperty("editSnapGuideValid", bestDistance <= snapToleranceMs);
        setProperty("editSnapGuideTimeMs", QVariant::fromValue(saturatingAdd(groupStart, bestDelta)));

        // A grouped drag may also change tracks. Preserve each clip's
        // relative track offset and reject the entire move if any destination
        // is outside the timeline or locked.
        const int trackDelta = trackAt(pos.y()) - m_dragSnapshot.track;
        bool canMoveGroup = true;
        for (const Clip &snapshot : m_dragGroupSnapshot) {
            const int destinationTrack = snapshot.track + trackDelta;
            if (destinationTrack < 0 || destinationTrack >= kTrackCount
                || isTrackLocked(destinationTrack)) {
                canMoveGroup = false;
                break;
            }
        }
        if (!canMoveGroup) return;

        for (const Clip &snapshot : m_dragGroupSnapshot) {
            const int targetIndex = indexForClipId(snapshot.id);
            if (targetIndex >= 0) {
                m_clips[targetIndex].timelineStartMs = saturatingAdd(snapshot.timelineStartMs, bestDelta);
                m_clips[targetIndex].track = snapshot.track + trackDelta;
            }
        }
        updateCanvasSize();
        update();
        return;
    }

    // Snap the moving edge to nearby edges of other clips. The selected
    // clip is excluded so it can never snap to itself.
    const auto snapToClipEdges = [this, snapToleranceMs](qint64 movingTime,
                                                         int excludedIndex) {
        if (!m_snappingEnabled) return movingTime;
        qint64 bestTime = movingTime;
        qint64 bestDistance = snapToleranceMs + 1;
        for (int i = 0; i < m_clips.size(); ++i) {
            if (i == excludedIndex) continue;
            const Clip &other = m_clips.at(i);
            const qint64 edges[] = {
                other.timelineStartMs,
                saturatingAdd(other.timelineStartMs, other.durationMs)
            };
            for (qint64 edge : edges) {
                const qint64 distance = absoluteTimeDifference(edge, movingTime);
                if (distance <= snapToleranceMs && distance < bestDistance) {
                    bestDistance = distance;
                    bestTime = edge;
                }
            }
        }
        // Timeline markers are useful alignment targets when arranging clips.
        for (const Marker &marker : m_markers) {
            const qint64 distance = absoluteTimeDifference(marker.timeMs, movingTime);
            if (distance <= snapToleranceMs && distance < bestDistance) {
                bestDistance = distance;
                bestTime = marker.timeMs;
            }
        }
        return bestTime;
    };

    if (m_dragMode == DragMode::Move) {
        qint64 proposedStart = qMax<qint64>(
            0, saturatingAdd(m_dragSnapshot.timelineStartMs, deltaMs));
        const qint64 proposedEnd = saturatingAdd(proposedStart, m_dragSnapshot.durationMs);
        const qint64 snappedStart = snapToClipEdges(proposedStart, m_selectedClip);
        const qint64 snappedEnd = snapToClipEdges(proposedEnd, m_selectedClip);

        const qint64 startDistance = absoluteTimeDifference(snappedStart, proposedStart);
        const qint64 endDistance = absoluteTimeDifference(snappedEnd, proposedEnd);
        if (startDistance <= endDistance && snappedStart != proposedStart) {
            proposedStart = snappedStart;
        } else if (snappedEnd != proposedEnd) {
            proposedStart = snappedEnd - m_dragSnapshot.durationMs;
        }

        clip.timelineStartMs = qMax<qint64>(0, proposedStart);
        const qint64 guideTime = (startDistance <= endDistance)
            ? clip.timelineStartMs : saturatingAdd(clip.timelineStartMs, clip.durationMs);
        setProperty("editSnapGuideValid",
                    startDistance <= snapToleranceMs || endDistance <= snapToleranceMs);
        setProperty("editSnapGuideTimeMs", QVariant::fromValue(guideTime));
        const int destinationTrack = trackAt(pos.y());
        if (!isTrackLocked(destinationTrack)) clip.track = destinationTrack;
    } else if (m_dragMode == DragMode::RollTrimLeft) {
        const int partnerIndex = indexForClipId(m_rollPartnerSnapshot.id);
        if (partnerIndex < 0 || isTrackLocked(m_rollPartnerSnapshot.track)
            || m_rollPartnerSnapshot.track != m_dragSnapshot.track) return;
        // Move the shared cut at the incoming clip's left edge. The previous
        // clip gains exactly what the active clip loses; the sequence end stays fixed.
        if (m_dragSnapshot.playbackRate <= 0.0
            || m_rollPartnerSnapshot.playbackRate <= 0.0) return;
        const qint64 minimumDelta = std::max<qint64>({
            kMinimumClipDurationMs - m_dragSnapshot.durationMs,
            kMinimumClipDurationMs - m_rollPartnerSnapshot.durationMs,
            -qFloor(static_cast<double>(m_dragSnapshot.sourceInMs)
                    / m_dragSnapshot.playbackRate)
        });
        qint64 maximumDelta = m_dragSnapshot.durationMs - kMinimumClipDurationMs;
        if (m_rollPartnerSnapshot.durationKnown
            && m_rollPartnerSnapshot.sourceDurationMs > 0) {
            const qint64 previousSourceRemaining = saturatingTimeDifference(
                saturatingTimeDifference(m_rollPartnerSnapshot.sourceDurationMs,
                                         m_rollPartnerSnapshot.sourceInMs),
                saturatingRoundedScale(m_rollPartnerSnapshot.durationMs,
                                       m_rollPartnerSnapshot.playbackRate));
            maximumDelta = qMin(maximumDelta, qFloor(
                static_cast<double>(previousSourceRemaining)
                / m_rollPartnerSnapshot.playbackRate));
        }
        if (minimumDelta > maximumDelta) return;
        deltaMs = qBound(minimumDelta, deltaMs, maximumDelta);
        const qint64 rolledDelta = deltaMs < 0
            ? -m_timebase.snapMilliseconds(-deltaMs)
            : m_timebase.snapMilliseconds(deltaMs);
        const qint64 safeDelta = qBound(minimumDelta, rolledDelta, maximumDelta);
        clip.timelineStartMs = saturatingAdd(m_dragSnapshot.timelineStartMs, safeDelta);
        clip.sourceInMs = saturatingAdd(m_dragSnapshot.sourceInMs,
            saturatingRoundedScale(safeDelta, m_dragSnapshot.playbackRate));
        clip.durationMs = saturatingTimeDifference(m_dragSnapshot.durationMs, safeDelta);
        m_clips[partnerIndex].durationMs =
            saturatingAdd(m_rollPartnerSnapshot.durationMs, safeDelta);
    } else if (m_dragMode == DragMode::TrimLeft) {
        if (m_dragSnapshot.playbackRate <= 0.0) return;
        const qint64 minimumDelta = -qFloor(
            static_cast<double>(m_dragSnapshot.sourceInMs)
            / m_dragSnapshot.playbackRate);
        const qint64 maximumDelta =
            m_dragSnapshot.durationMs - kMinimumClipDurationMs;
        deltaMs = qBound(minimumDelta, deltaMs, maximumDelta);
        qint64 proposedStart = saturatingAdd(m_dragSnapshot.timelineStartMs, deltaMs);
        const qint64 snappedStart = snapToClipEdges(proposedStart, m_selectedClip);
        const bool snapApplied = snappedStart != proposedStart
            && absoluteTimeDifference(snappedStart, proposedStart) <= snapToleranceMs;
        if (snapApplied) {
            proposedStart = snappedStart;
        }
        deltaMs = qBound(minimumDelta,
            saturatingTimeDifference(proposedStart, m_dragSnapshot.timelineStartMs), maximumDelta);
        clip.timelineStartMs = saturatingAdd(m_dragSnapshot.timelineStartMs, deltaMs);
        setProperty("editSnapGuideValid", snapApplied);
        setProperty("editSnapGuideTimeMs", QVariant::fromValue(clip.timelineStartMs));
        clip.sourceInMs = saturatingAdd(m_dragSnapshot.sourceInMs,
            saturatingRoundedScale(deltaMs, m_dragSnapshot.playbackRate));
        clip.durationMs = saturatingTimeDifference(m_dragSnapshot.durationMs, deltaMs);
    } else if (m_dragMode == DragMode::Slide) {
        const int previousIndex = indexForClipId(m_slidePreviousSnapshot.id);
        const int nextIndex = indexForClipId(m_slideNextSnapshot.id);
        if (previousIndex < 0 || nextIndex < 0
            || isTrackLocked(m_slidePreviousSnapshot.track)
            || isTrackLocked(m_slideNextSnapshot.track)) return;
        if (!m_slidePreviousSnapshot.durationKnown
            || m_slidePreviousSnapshot.sourceDurationMs <= 0
            || m_slidePreviousSnapshot.playbackRate <= 0.0
            || m_slideNextSnapshot.playbackRate <= 0.0) return;
        const qint64 minimumDelta = std::max<qint64>({
            -m_dragSnapshot.timelineStartMs,
            kMinimumClipDurationMs - m_slidePreviousSnapshot.durationMs,
            -qFloor(static_cast<double>(m_slideNextSnapshot.sourceInMs)
                    / m_slideNextSnapshot.playbackRate)
        });
        qint64 maximumDelta = m_slideNextSnapshot.durationMs - kMinimumClipDurationMs;
        const qint64 previousSourceRemaining = saturatingTimeDifference(
            saturatingTimeDifference(m_slidePreviousSnapshot.sourceDurationMs,
                                     m_slidePreviousSnapshot.sourceInMs),
            saturatingRoundedScale(m_slidePreviousSnapshot.durationMs,
                                   m_slidePreviousSnapshot.playbackRate));
        maximumDelta = qMin(maximumDelta, qFloor(
            static_cast<double>(previousSourceRemaining)
            / m_slidePreviousSnapshot.playbackRate));
        // Slide Edit keeps the selected clip's duration fixed while moving
        // both neighbouring cuts. When snapping is enabled, align the moved
        // clip start to nearby clip edges or sequence markers before applying
        // the source-boundary limits.
        qint64 proposedStart = saturatingAdd(m_dragSnapshot.timelineStartMs, deltaMs);
        const qint64 snappedStart = snapToClipEdges(proposedStart, m_selectedClip);
        const bool snapApplied = m_snappingEnabled
            && snappedStart != proposedStart
            && absoluteTimeDifference(snappedStart, proposedStart) <= snapToleranceMs;
        if (snapApplied)
            proposedStart = snappedStart;
        const qint64 snappedDelta = saturatingTimeDifference(proposedStart, m_dragSnapshot.timelineStartMs);
        const qint64 safeDelta = qBound(minimumDelta, snappedDelta, maximumDelta);
        setProperty("editSnapGuideValid", snapApplied && safeDelta == snappedDelta);
        setProperty("editSnapGuideTimeMs",
            QVariant::fromValue(saturatingAdd(m_dragSnapshot.timelineStartMs, safeDelta)));
        m_clips[previousIndex].durationMs = saturatingAdd(m_slidePreviousSnapshot.durationMs, safeDelta);
        clip.timelineStartMs = saturatingAdd(m_dragSnapshot.timelineStartMs, safeDelta);
        m_clips[nextIndex].timelineStartMs = saturatingAdd(m_slideNextSnapshot.timelineStartMs, safeDelta);
        m_clips[nextIndex].sourceInMs = saturatingAdd(m_slideNextSnapshot.sourceInMs,
            saturatingRoundedScale(safeDelta, m_slideNextSnapshot.playbackRate));
        m_clips[nextIndex].durationMs = saturatingTimeDifference(
            m_slideNextSnapshot.durationMs, safeDelta);
    } else if (m_dragMode == DragMode::Slip) {
        if (!m_dragSnapshot.durationKnown || m_dragSnapshot.sourceDurationMs <= 0) return;
        const qint64 sourceSpan = saturatingRoundedScale(
            m_dragSnapshot.durationMs, m_dragSnapshot.playbackRate);
        const qint64 maximumSourceIn = qMax<qint64>(
            0, saturatingTimeDifference(m_dragSnapshot.sourceDurationMs, sourceSpan));
        const qint64 sourceDelta = saturatingRoundedScale(deltaMs, m_dragSnapshot.playbackRate);
        clip.sourceInMs = qBound<qint64>(0,
            saturatingAdd(m_dragSnapshot.sourceInMs, sourceDelta), maximumSourceIn);
    } else if (m_dragMode == DragMode::RollTrimRight) {
        const int partnerIndex = indexForClipId(m_rollPartnerSnapshot.id);
        if (partnerIndex < 0 || isTrackLocked(m_rollPartnerSnapshot.track)
            || m_rollPartnerSnapshot.track != m_dragSnapshot.track) return;
        // A roll edit moves one shared cut: the outgoing clip gains exactly
        // the duration that the incoming clip loses, preserving the sequence end.
        if (m_dragSnapshot.playbackRate <= 0.0
            || m_rollPartnerSnapshot.playbackRate <= 0.0) return;
        const qint64 minimumDelta = std::max<qint64>({
            kMinimumClipDurationMs - m_dragSnapshot.durationMs,
            -qFloor(static_cast<double>(m_rollPartnerSnapshot.sourceInMs)
                    / m_rollPartnerSnapshot.playbackRate)
        });
        qint64 maximumDelta =
            m_rollPartnerSnapshot.durationMs - kMinimumClipDurationMs;
        if (m_dragSnapshot.durationKnown && m_dragSnapshot.sourceDurationMs > 0) {
            const qint64 outgoingSourceRemaining = saturatingTimeDifference(
                saturatingTimeDifference(m_dragSnapshot.sourceDurationMs,
                                         m_dragSnapshot.sourceInMs),
                saturatingRoundedScale(m_dragSnapshot.durationMs,
                                       m_dragSnapshot.playbackRate));
            maximumDelta = qMin(maximumDelta, qFloor(
                static_cast<double>(outgoingSourceRemaining)
                / m_dragSnapshot.playbackRate));
        }
        if (minimumDelta > maximumDelta) return;
        deltaMs = qBound(minimumDelta, deltaMs, maximumDelta);
        const qint64 rolledDelta = deltaMs < 0
            ? -m_timebase.snapMilliseconds(-deltaMs)
            : m_timebase.snapMilliseconds(deltaMs);
        const qint64 safeDelta = qBound(minimumDelta, rolledDelta, maximumDelta);
        clip.durationMs = saturatingAdd(m_dragSnapshot.durationMs, safeDelta);
        Clip &partner = m_clips[partnerIndex];
        partner.timelineStartMs = saturatingAdd(m_rollPartnerSnapshot.timelineStartMs, safeDelta);
        partner.sourceInMs = saturatingAdd(m_rollPartnerSnapshot.sourceInMs,
            saturatingRoundedScale(safeDelta, m_rollPartnerSnapshot.playbackRate));
        partner.durationMs = saturatingTimeDifference(m_rollPartnerSnapshot.durationMs, safeDelta);
    } else if (m_dragMode == DragMode::RateStretchRight) {
        const qint64 sourceSpanMs = saturatingRoundedScale(
            m_dragSnapshot.durationMs, m_dragSnapshot.playbackRate);
        qint64 proposedEnd = saturatingAdd(
            saturatingAdd(m_dragSnapshot.timelineStartMs, m_dragSnapshot.durationMs), deltaMs);
        const qint64 snappedEnd = snapToClipEdges(proposedEnd, m_selectedClip);
        const bool snapRequested = snappedEnd != proposedEnd
            && absoluteTimeDifference(snappedEnd, proposedEnd) <= snapToleranceMs;
        if (snapRequested)
            proposedEnd = snappedEnd;
        const qint64 proposedDuration = qMax<qint64>(kMinimumClipDurationMs,
            nonNegativeTimeDifference(proposedEnd, m_dragSnapshot.timelineStartMs));
        const qint64 newDuration = qMax<qint64>(kMinimumClipDurationMs,
            m_timebase.snapMilliseconds(proposedDuration));
        const double nextRate = static_cast<double>(sourceSpanMs) / newDuration;
        const qint64 finalEnd = saturatingAdd(m_dragSnapshot.timelineStartMs, newDuration);
        const bool snapApplied = snapRequested && finalEnd == snappedEnd;
        setProperty("editSnapGuideValid", snapApplied);
        setProperty("editSnapGuideTimeMs", QVariant::fromValue(finalEnd));
        if (nextRate >= 0.25 && nextRate <= 4.0
            && (!m_dragSnapshot.durationKnown || m_dragSnapshot.sourceDurationMs <= 0
                || (m_dragSnapshot.sourceInMs <= m_dragSnapshot.sourceDurationMs
                    && sourceSpanMs <= saturatingTimeDifference(
                        m_dragSnapshot.sourceDurationMs, m_dragSnapshot.sourceInMs)))) {
            clip.durationMs = newDuration;
            clip.playbackRate = nextRate;
        }
    } else if (m_dragMode == DragMode::TrimRight
               || m_dragMode == DragMode::RippleTrimRight) {
        qint64 proposedEnd = saturatingAdd(
            saturatingAdd(m_dragSnapshot.timelineStartMs, m_dragSnapshot.durationMs), deltaMs);
        const qint64 snappedEnd = snapToClipEdges(proposedEnd, m_selectedClip);
        const bool snapRequested = snappedEnd != proposedEnd
            && absoluteTimeDifference(snappedEnd, proposedEnd) <= snapToleranceMs;
        if (snapRequested)
            proposedEnd = snappedEnd;
        qint64 newDuration = qMax<qint64>(kMinimumClipDurationMs,
            nonNegativeTimeDifference(proposedEnd, m_dragSnapshot.timelineStartMs));
        if (m_dragSnapshot.playbackRate <= 0.0) return;
        if (m_dragSnapshot.durationKnown && m_dragSnapshot.sourceDurationMs > 0) {
            if (m_dragSnapshot.sourceInMs < 0
                || m_dragSnapshot.sourceInMs > m_dragSnapshot.sourceDurationMs) return;
            const qint64 availableSource = saturatingTimeDifference(
                m_dragSnapshot.sourceDurationMs, m_dragSnapshot.sourceInMs);
            const qint64 maximumDuration = qFloor(
                static_cast<double>(availableSource) / m_dragSnapshot.playbackRate);
            newDuration = qMin(newDuration, maximumDuration);
        }
        if (newDuration < kMinimumClipDurationMs) return;
        const qint64 finalEnd = saturatingAdd(m_dragSnapshot.timelineStartMs, newDuration);
        const bool snapApplied = snapRequested && finalEnd == snappedEnd;
        setProperty("editSnapGuideValid", snapApplied);
        setProperty("editSnapGuideTimeMs", QVariant::fromValue(finalEnd));
        const qint64 durationDelta = saturatingTimeDifference(newDuration, m_dragSnapshot.durationMs);
        if (m_dragMode == DragMode::RippleTrimRight && durationDelta != 0) {
            const qint64 oldEnd = saturatingAdd(m_dragSnapshot.timelineStartMs, m_dragSnapshot.durationMs);
            // The edited track always ripples. Additional sync-locked tracks
            // follow the same delta; validate all of them before changing any clip.
            for (const Clip &other : m_clips) {
                const bool followsRipple = other.track == m_dragSnapshot.track
                    || isTrackSyncLocked(other.track);
                if (other.id == m_dragSnapshot.id || !followsRipple
                    || other.timelineStartMs < oldEnd) continue;
                if (isTrackLocked(other.track)) return;
            }
            for (Clip &other : m_clips) {
                const bool followsRipple = other.track == m_dragSnapshot.track
                    || isTrackSyncLocked(other.track);
                if (other.id == m_dragSnapshot.id || !followsRipple
                    || other.timelineStartMs < oldEnd) continue;
                other.timelineStartMs = m_timebase.snapMilliseconds(
                    qMax<qint64>(0, saturatingAdd(other.timelineStartMs, durationDelta)));
            }
        }
        clip.durationMs = newDuration;
    }

    updateCanvasSize();
    update();
}

void TimelineWidget::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && m_dragMode != DragMode::None) {
        m_dragMode = DragMode::None;
        setProperty("editSnapGuideValid", false);
        m_dragKeyframeProperty = KeyframeProperty::None;
        m_dragKeyframeTimeMs = -1;
        emit timelineEdited();
        update();
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void TimelineWidget::wheelEvent(QWheelEvent *event)
{
    if (!event || !(event->modifiers() & Qt::ControlModifier)
        || event->angleDelta().y() == 0) {
        QWidget::wheelEvent(event);
        return;
    }

    const int oldScale = m_pixelsPerSecond;
    const QPointF pointer = event->position();
    const int pointerX = qRound(pointer.x());

    QScrollArea *scrollArea = nullptr;
    for (QWidget *ancestor = parentWidget(); ancestor; ancestor = ancestor->parentWidget()) {
        if ((scrollArea = qobject_cast<QScrollArea *>(ancestor))) break;
    }

    int horizontalOffset = 0;
    if (scrollArea) horizontalOffset = scrollArea->horizontalScrollBar()->value();
    const double anchoredTimeMs = qMax(0.0,
        (static_cast<double>(horizontalOffset + pointerX - kTimelineStartX)
            * 1000.0) / qMax(1, oldScale));

    const double wheelSteps = static_cast<double>(event->angleDelta().y()) / 120.0;
    const int nextScale = qBound(20,
        qRound(static_cast<double>(oldScale) * std::pow(1.15, wheelSteps)), 240);
    if (nextScale != oldScale) {
        m_pixelsPerSecond = nextScale;
        updateCanvasSize();
        if (scrollArea) {
            const int nextOffset = qRound(
                kTimelineStartX + anchoredTimeMs * nextScale / 1000.0 - pointerX);
            scrollArea->horizontalScrollBar()->setValue(nextOffset);
        }
        update();
    }

    event->accept();
}

void TimelineWidget::keyPressEvent(QKeyEvent *event)
{
    // Timeline zoom shortcuts, matching common non-linear editor workflows.
    if (event->modifiers() == Qt::ControlModifier
        && (event->key() == Qt::Key_Equal || event->key() == Qt::Key_Plus)) {
        zoomIn();
        event->accept();
        return;
    }
    if (event->modifiers() == Qt::ControlModifier
        && event->key() == Qt::Key_Minus) {
        zoomOut();
        event->accept();
        return;
    }
    if (event->modifiers() == Qt::ControlModifier
        && event->key() == Qt::Key_0) {
        resetZoom();
        event->accept();
        return;
    }
    if (event->modifiers() == Qt::ControlModifier
        && event->key() == Qt::Key_D) {
        // Duplicate the current clip selection as a group, preserving relative timing.
        if (duplicateSelectedClip()) {
            event->accept();
            return;
        }
    }

    // Premiere-style selection commands: select all editable clips, or clear selection.
    if (event->modifiers() == Qt::ControlModifier
        && event->key() == Qt::Key_A) {
        m_selectedClipIds.clear();
        for (const Clip &clip : m_clips) {
            if (!isTrackLocked(clip.track))
                m_selectedClipIds.insert(clip.id);
        }
        m_selectedClip = -1;
        if (!m_selectedClipIds.isEmpty()) {
            for (int i = m_clips.size() - 1; i >= 0; --i) {
                if (m_selectedClipIds.contains(m_clips.at(i).id)) {
                    m_selectedClip = i;
                    break;
                }
            }
            const Clip &selected = m_clips.at(m_selectedClip);
            emit clipActivated(selected.path);
            emit clipSelectionChanged(selected.id, selected.path, selected.track);
        }
        update();
        event->accept();
        return;
    }

    if (event->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier)
        && event->key() == Qt::Key_A) {
        m_selectedClipIds.clear();
        m_selectedClip = -1;
        update();
        event->accept();
        return;
    }
    if (event->modifiers() == Qt::ControlModifier
        && event->key() == Qt::Key_K) {
        // Premiere-style Add Edit: split every unlocked, targeted track at the playhead.
        splitAllClipsAtPlayhead();
        event->accept();
        return;
    }

    if (event->modifiers().testFlag(Qt::ControlModifier)
        && (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right)) {
        if (event->key() == Qt::Key_Left)
            goToPreviousMarker();
        else
            goToNextMarker();
        event->accept();
        return;
    }

    if (event->modifiers().testFlag(Qt::AltModifier)
        && (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right)) {
        const int direction = event->key() == Qt::Key_Left ? -1 : 1;
        nudgeSelectedClip(direction);
        event->accept();
        return;
    }

    const qint64 stepMs = event->modifiers().testFlag(Qt::ShiftModifier)
        ? 1000 : frameDurationMs();

    if (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right) {
        const qint64 direction = event->key() == Qt::Key_Left ? -1 : 1;
        setPlayheadMs(m_playheadMs + direction * stepMs, true);
        event->accept();
        return;
    }

    if (event->key() == Qt::Key_M) {
        if (event->modifiers().testFlag(Qt::ShiftModifier))
            removeNearestMarker();
        else
            addMarker();
        event->accept();
        return;
    }

    if (event->key() == Qt::Key_Home) {
        setPlayheadMs(0, true);
        event->accept();
        return;
    }

    if (event->key() == Qt::Key_End) {
        setPlayheadMs(sequenceDurationMs(), true);
        event->accept();
        return;
    }

    // Page Up/Down jump between edit points across all timeline tracks.
    if (event->key() == Qt::Key_PageUp || event->key() == Qt::Key_PageDown) {
        const bool forward = event->key() == Qt::Key_PageDown;
        qint64 target = forward
            ? std::numeric_limits<qint64>::max() : -1;
        for (const Clip &clip : m_clips) {
            const qint64 editPoints[] = {
                clip.timelineStartMs,
                saturatingAdd(clip.timelineStartMs, clip.durationMs)
            };
            for (qint64 point : editPoints) {
                if (forward && point > m_playheadMs && point < target)
                    target = point;
                else if (!forward && point < m_playheadMs && point > target)
                    target = point;
            }
        }
        if ((forward && target != std::numeric_limits<qint64>::max())
            || (!forward && target >= 0)) {
            setPlayheadMs(target, true);
        }
        event->accept();
        return;
    }

    if (event->key() == Qt::Key_Delete
        && event->modifiers() == Qt::ShiftModifier) {
        // Ripple delete closes the gap on the selected track and sync-locked tracks.
        if (rippleDeleteSelectedClip()) {
            event->accept();
            return;
        }
    }

    if ((event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace)
        && event->modifiers() == Qt::NoModifier) {
        if (deleteSelectedClip()) {
            event->accept();
            return;
        }
    }
    QWidget::keyPressEvent(event);
}