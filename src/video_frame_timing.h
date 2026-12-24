#pragma once

#include <cmath>
#include <cstdint>

 // Reject delayed decoder frames after a seek when their presentation
 // timestamp is clearly unrelated to the current player position.
inline bool kadrisVideoFrameMatchesPlaybackPosition(
    std::int64_t frameTimestampUs,
    std::int64_t playerPositionMs,
    std::int64_t toleranceMs = 750) noexcept
{
    // A negative tolerance is always invalid, including for unknown timestamps.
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
