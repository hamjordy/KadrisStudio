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

    // Boundary and very large values must not overflow during comparison.
    // Frame timestamps are microseconds while player positions are milliseconds.
    // Even the largest timestamp therefore does not equal the largest millisecond value.
    assert(!kadrisVideoFrameMatchesPlaybackPosition(
        std::numeric_limits<std::int64_t>::max(),
        std::numeric_limits<std::int64_t>::max(), 0));
    assert(!kadrisVideoFrameMatchesPlaybackPosition(
        std::numeric_limits<std::int64_t>::max(), 0, 1000));
    assert(!kadrisVideoFrameMatchesPlaybackPosition(1000, 1000, -1));
    return 0;
}
