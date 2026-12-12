#pragma once

#include <algorithm>
#include <cstdint>

namespace KadrisExportProgress {

// Returns progress in tenths of a percent, reserving 1000 for FFmpeg's
// explicit progress=end event. Wide arithmetic avoids qint64 multiplication
// overflow for long timelines and large FFmpeg timestamps.
inline int toPermille(std::int64_t renderedMicroseconds,
                      std::int64_t totalDurationMilliseconds) noexcept
{
    if (renderedMicroseconds <= 0) return 0;
    const long double totalMicroseconds =
        static_cast<long double>(totalDurationMilliseconds > 0
            ? totalDurationMilliseconds : 1) * 1000.0L;
    const long double ratio =
        static_cast<long double>(renderedMicroseconds) * 1000.0L
        / totalMicroseconds;
    return static_cast<int>(std::clamp(ratio, 0.0L, 999.0L));
}

} // namespace KadrisExportProgress
