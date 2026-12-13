#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

// Convert sequence-relative elapsed time into a source timestamp without
// overflowing when projects contain very long clips or unusual playback rates.
inline std::int64_t kadrisSourcePositionMilliseconds(
    std::int64_t sourceInMs,
    std::int64_t sequencePositionMs,
    std::int64_t timelineStartMs,
    double playbackRate) noexcept
{
    const long double elapsedMs = sequencePositionMs > timelineStartMs
        ? static_cast<long double>(sequencePositionMs)
            - static_cast<long double>(timelineStartMs)
        : 0.0L;
    if (!std::isfinite(playbackRate) || playbackRate <= 0.0)
        return std::max<std::int64_t>(0, sourceInMs);

    const long double sourcePosition = static_cast<long double>(sourceInMs)
        + elapsedMs * static_cast<long double>(playbackRate);
    if (!std::isfinite(sourcePosition)
        || sourcePosition >= static_cast<long double>(
            std::numeric_limits<std::int64_t>::max()))
        return std::numeric_limits<std::int64_t>::max();
    if (sourcePosition <= 0.0L) return 0;
    return static_cast<std::int64_t>(sourcePosition);
}
