#include "playback_time.h"

#include <cassert>
#include <cstdint>
#include <limits>

int main()
{
    assert(kadrisSourcePositionMilliseconds(1000, 2500, 500, 1.0) == 3000);
    assert(kadrisSourcePositionMilliseconds(1000, 250, 500, 1.0) == 1000);
    assert(kadrisSourcePositionMilliseconds(250, 1250, 250, 0.5) == 750);
    assert(kadrisSourcePositionMilliseconds(-100, 0, 0, 1.0) == 0);

    // Invalid playback rates must not propagate NaN or infinity into seeks.
    assert(kadrisSourcePositionMilliseconds(120, 1000, 0, 0.0) == 120);
    assert(kadrisSourcePositionMilliseconds(120, 1000, 0, -1.0) == 120);
    assert(kadrisSourcePositionMilliseconds(120, 1000, 0,
        std::numeric_limits<double>::infinity()) == 120);

    // Long projects saturate instead of overflowing into negative timestamps.
    assert(kadrisSourcePositionMilliseconds(0,
        std::numeric_limits<std::int64_t>::max(), 0, 4.0)
        == std::numeric_limits<std::int64_t>::max());
    assert(kadrisSourcePositionMilliseconds(0,
        std::numeric_limits<std::int64_t>::max(),
        std::numeric_limits<std::int64_t>::min(), 1.0)
        == std::numeric_limits<std::int64_t>::max());
    return 0;
}
