#include "export_progress.h"

#include <cassert>
#include <cstdint>
#include <limits>

int main()
{
    using KadrisExportProgress::toPermille;
    assert(toPermille(0, 1000) == 0);
    assert(toPermille(-1, 1000) == 0);
    assert(toPermille(500000, 1000) == 500);
    assert(toPermille(1000000, 1000) == 999);
    assert(toPermille(2000000, 1000) == 999);
    assert(toPermille(1000000, 0) == 999);
    assert(toPermille(1, -1) == 1); // invalid duration falls back to 1 ms
    assert(toPermille(std::numeric_limits<std::int64_t>::max(),
                      std::numeric_limits<std::int64_t>::max()) == 1);
    assert(toPermille(std::numeric_limits<std::int64_t>::max(), 1) == 999);
    assert(toPermille(1, std::numeric_limits<std::int64_t>::max()) == 0);
    return 0;
}
