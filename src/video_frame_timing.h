#pragma once

#include <cmath>
#include <cstdint>

 // Reject delayed decoder frames after a seek when their presentation
 // timestamp is clearly unrelated to the current player position. A quarter-second
// window rejects stale post-seek frames without assuming every backend reports
// the player's clock at exactly the same instant as its decoded frame.
inline bool kadrisVideoFrameMatchesPlaybackPosition(
    std::int64_t frameTimestampUs,
    std::int64_t playerPositionMs,
    std::int64_t toleranceMs = 250) noexcept
{
    // A negative tolerance is always invalid, even when timestamps are unknown.
    if (toleranceMs < 0)
        return false;
    // Some multimedia backends do not provide a presentation timestamp.
    if (frameTimestampUs < 0 || playerPositionMs < 0)
        return true;

    const long double framePositionMs =
        static_cast<long double>(frameTimestampUs) / 1000.0L;
    const long double difference = std::fabs(
        framePositionMs - static_cast<long double>(playerPositionMs));
    return difference <= static_cast<long double>(toleranceMs);
}


// Shared drift gate for audio/video playback clocks. Invalid positions are
// ignored because some media backends briefly report an unknown position.
inline bool kadrisPlaybackPositionNeedsCorrection(
    std::int64_t actualPositionMs,
    std::int64_t targetPositionMs,
    std::int64_t toleranceMs) noexcept
{
    if (actualPositionMs < 0 || targetPositionMs < 0 || toleranceMs < 0)
        return false;
    const long double difference = std::fabs(
        static_cast<long double>(actualPositionMs)
        - static_cast<long double>(targetPositionMs));
    return difference > static_cast<long double>(toleranceMs);
}
