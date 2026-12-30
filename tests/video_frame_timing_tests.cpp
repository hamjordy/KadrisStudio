#include "video_frame_timing.h"

#include <cassert>
#include <cstdint>
#include <limits>

int main()
{
    assert(kadrisVideoFrameMatchesPlaybackPosition(1000000, 1000));
    assert(kadrisVideoFrameMatchesPlaybackPosition(1250000, 1000));
    assert(!kadrisVideoFrameMatchesPlaybackPosition(1251001, 1000));
    // Explicit tolerances remain available for backends with different clock jitter.
    assert(kadrisVideoFrameMatchesPlaybackPosition(1750000, 1000, 750));
    assert(!kadrisVideoFrameMatchesPlaybackPosition(1751000, 1000, 750));
    assert(!kadrisVideoFrameMatchesPlaybackPosition(0, 2000, 500));

    // Unknown timestamps are common on some platform multimedia backends.
    assert(kadrisVideoFrameMatchesPlaybackPosition(-1, 2000));
    assert(kadrisVideoFrameMatchesPlaybackPosition(1000000, -1));
    // Invalid tolerances must be rejected even when a backend omits timestamps.
    assert(!kadrisVideoFrameMatchesPlaybackPosition(-1, 1000, -1));
    assert(!kadrisVideoFrameMatchesPlaybackPosition(1000, -1, -1));

    // Boundary and very large values must not overflow during comparison.
    // Frame timestamps are microseconds while player positions are milliseconds.
    // Even the largest timestamp therefore does not equal the largest millisecond value.
    assert(!kadrisVideoFrameMatchesPlaybackPosition(
        std::numeric_limits<std::int64_t>::max(),
        std::numeric_limits<std::int64_t>::max(), 0));
    assert(!kadrisVideoFrameMatchesPlaybackPosition(
        std::numeric_limits<std::int64_t>::max(), 0, 1000));
    assert(!kadrisVideoFrameMatchesPlaybackPosition(1000, 1000, -1));
    // Invalid tolerances must be rejected even when a backend omits timestamps.
    assert(!kadrisVideoFrameMatchesPlaybackPosition(-1, 1000, -1));
    assert(!kadrisVideoFrameMatchesPlaybackPosition(1000, -1, -1));
    // Playback drift correction is strict: the tolerance itself is accepted,
    // and correction starts only once the measured drift exceeds it.
    assert(!kadrisPlaybackPositionNeedsCorrection(1100, 1000, 100));
    assert(kadrisPlaybackPositionNeedsCorrection(1101, 1000, 100));
    assert(!kadrisPlaybackPositionNeedsCorrection(900, 1000, 100));
    assert(kadrisPlaybackPositionNeedsCorrection(899, 1000, 100));
    assert(!kadrisPlaybackPositionNeedsCorrection(-1, 1000, 0));
    assert(!kadrisPlaybackPositionNeedsCorrection(1000, 1000, -1));
    assert(kadrisPlaybackPositionNeedsCorrection(
        std::numeric_limits<std::int64_t>::max(), 0, 1000));
    return 0;
}
