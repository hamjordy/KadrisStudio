#pragma once

#include <QtGlobal>

#include <cmath>

namespace KadrisAudio {

// Return the distance between ordered signed timestamps without performing
// a potentially overflowing signed subtraction.
inline quint64 timestampDistance(qint64 later, qint64 earlier)
{
    return static_cast<quint64>(later) - static_cast<quint64>(earlier);
}

// Convert a timestamp inside an ordered interval to a clamped progress value.
inline double intervalProgress(qint64 positionMs, qint64 startMs, qint64 endMs)
{
    if (positionMs <= startMs) return 0.0;
    if (positionMs >= endMs) return 1.0;
    const quint64 elapsed = timestampDistance(positionMs, startMs);
    const quint64 duration = timestampDistance(endMs, startMs);
    return static_cast<double>(elapsed) / static_cast<double>(duration);
}

// Equal-power envelope for a two-clip overlap. The outgoing and incoming
// gains are cosine/sine complements, so their squared gains sum to one.
inline double equalPowerCrossfadeGain(qint64 positionMs,
                                      qint64 overlapStartMs,
                                      qint64 overlapEndMs,
                                      bool incoming)
{
    if (overlapEndMs <= overlapStartMs)
        return 1.0;

    const double progress = intervalProgress(
        positionMs, overlapStartMs, overlapEndMs);
    constexpr double halfPi = 1.5707963267948966;
    const double angle = progress * halfPi;
    return incoming ? std::sin(angle) : std::cos(angle);
}

// Linear video fade envelope based on clip-local timeline position.
inline double videoFadeOpacity(qint64 elapsedMs, qint64 durationMs,
                               qint64 fadeInMs, qint64 fadeOutMs)
{
    if (durationMs <= 0) return 1.0;
    const qint64 elapsed = qMax<qint64>(0, elapsedMs);
    double gain = 1.0;
    if (fadeInMs > 0 && elapsed < fadeInMs)
        gain = qMin(gain, static_cast<double>(elapsed) / fadeInMs);
    const qint64 remaining = qMax<qint64>(0, durationMs - elapsed);
    if (fadeOutMs > 0 && remaining < fadeOutMs)
        gain = qMin(gain, static_cast<double>(remaining) / fadeOutMs);
    return qBound(0.0, gain, 1.0);
}


// Linear opacity envelope for a true two-image Cross Dissolve.
// The outgoing image fades from 100% to 0%; the incoming image
// fades from 0% to 100% over the same transition interval.
inline double videoCrossDissolveOpacity(qint64 positionMs,
                                        qint64 transitionStartMs,
                                        qint64 transitionEndMs,
                                        bool incoming)
{
    if (transitionEndMs <= transitionStartMs)
        return incoming ? 1.0 : 0.0;

    const double progress = intervalProgress(
        positionMs, transitionStartMs, transitionEndMs);
    return incoming ? progress : 1.0 - progress;
}


// Validate the paired metadata used by a two-layer video Cross Dissolve.
inline bool validVideoCrossDissolve(qint64 outgoingStartMs,
                                    qint64 outgoingDurationMs,
                                    int outgoingTrack,
                                    qint64 outgoingTransitionMs,
                                    qint64 incomingStartMs,
                                    qint64 incomingDurationMs,
                                    int incomingTrack,
                                    qint64 incomingTransitionMs)
{
    if (outgoingTransitionMs <= 0 || incomingTransitionMs <= 0
        || outgoingTransitionMs != incomingTransitionMs
        || incomingTrack <= outgoingTrack
        || outgoingDurationMs <= 0 || incomingDurationMs <= 0
        || incomingStartMs < outgoingStartMs)
        return false;

    // Measure the overlap relative to the incoming clip instead of adding
    // absolute timestamps, which could overflow near qint64's upper limit.
    const quint64 incomingOffset = timestampDistance(
        incomingStartMs, outgoingStartMs);
    const quint64 outgoingLength = static_cast<quint64>(outgoingDurationMs);
    if (incomingOffset >= outgoingLength)
        return false;

    const quint64 outgoingRemaining = outgoingLength - incomingOffset;
    const quint64 overlapMs = qMin(
        outgoingRemaining, static_cast<quint64>(incomingDurationMs));
    return overlapMs == static_cast<quint64>(outgoingTransitionMs);
}

// Update a track's peak hold and latch clipping at digital full scale.
// Returns the level to display; a latched clip keeps its peak until reset.
inline float updatePeakHold(float outputPeak, float &peakHold, bool &clipped)
{
    if (!std::isfinite(outputPeak))
        outputPeak = 0.0f;
    outputPeak = qBound(0.0f, outputPeak, 1.0f);
    if (outputPeak >= 0.999f)
        clipped = true;

    if (outputPeak >= peakHold)
        peakHold = outputPeak;
    else if (!clipped)
        peakHold *= 0.94f;

    return qMax(outputPeak, peakHold);
}

inline void resetPeakHold(float &peakHold, bool &clipped)
{
    peakHold = 0.0f;
    clipped = false;
}

} // namespace KadrisAudio
