#include "frame_timebase.h"

#include <cassert>
#include <cstdint>
#include <limits>

int main()
{
    const FrameTimebase film(24, 1);
    assert(film.frameToMilliseconds(24) == 1000);
    assert(film.millisecondsToFrame(1000) == 24);
    assert(film.snapMilliseconds(1040) == 1042);
    assert(film.timecode(86400) == "01:00:00:00");

    const FrameTimebase pal(25, 1);
    assert(pal.frameToMilliseconds(25) == 1000);
    assert(pal.millisecondsToFrame(1234) == 31);
    assert(pal.snapMilliseconds(1234) == 1240);
    assert(pal.timecode(90061) == "01:00:02:11");

    const FrameTimebase ntsc(30000, 1001);
    assert(ntsc.frameToMilliseconds(30) == 1001);
    assert(ntsc.millisecondsToFrame(1001) == 30);

    const FrameTimebase ntscFilm(60000, 1001);
    assert(ntscFilm.frameToMilliseconds(60) == 1001);
    assert(ntscFilm.millisecondsToFrame(1001) == 60);

    // Playback correction windows must cover two frames at every supported rate.
    assert(film.frameWindowMilliseconds(2) == 84);
    assert(pal.frameWindowMilliseconds(2) == 80);
    assert(ntsc.frameWindowMilliseconds(2) == 67);
    assert(ntscFilm.frameWindowMilliseconds(2) == 34);
    assert(pal.frameWindowMilliseconds(0) == 0);
    assert(pal.frameWindowMilliseconds(-1) == 0);
    assert(extreme.frameWindowMilliseconds(
        std::numeric_limits<std::int64_t>::max())
        == std::numeric_limits<std::int64_t>::max());

    // Verify frame-to-time-to-frame round trips over long ranges, including
    // fractional NTSC rates where rounded millisecond values alternate.
    for (const FrameTimebase *timebase : {&film, &pal, &ntsc, &ntscFilm}) {
        for (std::int64_t frame = 0; frame <= 100000; ++frame) {
            const auto milliseconds = timebase->frameToMilliseconds(frame);
            assert(timebase->millisecondsToFrame(milliseconds) == frame);
        }
    }
    assert(film.frameToMilliseconds(-1) == 0);
    assert(film.millisecondsToFrame(-1) == 0);
    assert(ntsc.snapMilliseconds(-1) == 0);

    const FrameTimebase extreme(1, 1);
    assert(extreme.frameToMilliseconds(
        std::numeric_limits<std::int64_t>::max())
        == std::numeric_limits<std::int64_t>::max());
    const auto extremeFrame = extreme.millisecondsToFrame(
        std::numeric_limits<std::int64_t>::max());
    assert(extremeFrame > 0);
    assert(extremeFrame < std::numeric_limits<std::int64_t>::max());
    assert(extreme.snapMilliseconds(
        std::numeric_limits<std::int64_t>::max())
        == std::numeric_limits<std::int64_t>::max());
    assert(extreme.timecode(std::numeric_limits<std::int64_t>::max()).size() == 11);

    const FrameTimebase fallback(0, 0);
    assert(fallback.fpsNumerator() == 25);
    assert(fallback.fpsDenominator() == 1);
    return 0;
}
