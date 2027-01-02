#include "source_range.h"

#include <cassert>

int main()
{
    SourceRange range;
    assert(!range.isMarked());
    assert(range.lengthMs(10000) == 10000);

    range.markIn(2500);
    assert(range.isMarked());
    assert(range.startMs() == 2500);
    assert(range.lengthMs(10000) == 7500);

    range.markOut(7000);
    assert(range.inMs == 2500);
    assert(range.outMs == 7000);
    assert(range.lengthMs(10000) == 4500);

    // Reversed marks are invalidated instead of producing a negative range.
    range.markOut(2000);
    assert(range.inMs == -1);
    assert(range.outMs == 2000);
    assert(range.lengthMs(10000) == 2000);

    range.markIn(3000);
    assert(range.inMs == 3000);
    assert(range.outMs == -1);
    assert(range.lengthMs(10000) == 7000);

    // Marks are clamped to non-negative positions and source duration.
    range.markIn(-50);
    assert(range.inMs == 0);
    range.markOut(15000);
    assert(range.lengthMs(10000) == 10000);

    // An in-point beyond the source end yields an empty usable range.
    range.markIn(12000);
    assert(range.lengthMs(10000) == 0);

    range = SourceRange{};
    range.markOut(0);
    assert(range.isMarked());
    assert(range.lengthMs(10000) == 0);
}
