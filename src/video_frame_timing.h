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
    // Some multimedia backends do not provide a presentation timestamp.
    if (frameTimestampUs < 0 || playerPositionMs < 0)
        return true;
    if (toleranceMs < 0)
        return false;

    const long double framePositionMs =
        static_cast<long double>(frameTimestampUs) / 1000.0L;
    const long double difference = std::fabs(
        framePositionMs - static_cast<long double>(playerPositionMs));
    return difference <= static_cast<long double>(toleranceMs);
}
