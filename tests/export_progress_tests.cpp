#include "export_progress.h"

#include <cassert>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

int main()
{
    using KadrisExportProgress::toPermille;
    using KadrisExportProgress::toPermilleForMicroseconds;
    using KadrisExportProgress::parseTimestampMicroseconds;
    using KadrisExportProgress::parseProgressTimeMicroseconds;
    assert(toPermille(0, 1000) == 0);
    assert(toPermille(-1, 1000) == 0);
    assert(toPermille(500000, 1000) == 500);
    assert(toPermille(1000000, 1000) == 999);
    assert(toPermille(2000000, 1000) == 999);
    assert(toPermille(1000000, 0) == 999);
    assert(toPermille(1, -1) == 1);
    assert(toPermille(std::numeric_limits<std::int64_t>::max(),
                      std::numeric_limits<std::int64_t>::max()) == 1);
    assert(toPermille(std::numeric_limits<std::int64_t>::max(), 1) == 999);
    assert(toPermille(1, std::numeric_limits<std::int64_t>::max()) == 0);

    // Both export paths share the same microsecond-based progress calculation.
    assert(toPermilleForMicroseconds(0, 1000000) == 0);
    assert(toPermilleForMicroseconds(-1, 1000000) == 0);
    assert(toPermilleForMicroseconds(500000, 1000000) == 500);
    assert(toPermilleForMicroseconds(1000000, 1000000) == 999);
    assert(toPermilleForMicroseconds(1, 0) == 0);
    assert(toPermilleForMicroseconds(
        std::numeric_limits<std::int64_t>::max(),
        std::numeric_limits<std::int64_t>::max()) == 999);

    assert(parseTimestampMicroseconds("00:00:01.5") == 1500000);
    assert(parseTimestampMicroseconds("01:02:03.123456") == 3723123456LL);
    assert(parseTimestampMicroseconds("00:00:00.000001") == 1);
    assert(parseTimestampMicroseconds("00:00:00.123456789") == 123456);
    assert(parseTimestampMicroseconds("00:60:00.000000") == -1);
    assert(parseTimestampMicroseconds("00:00:60.000000") == -1);
    assert(parseTimestampMicroseconds("bad") == -1);
    assert(parseTimestampMicroseconds("00:00:00.") == -1);
    assert(parseTimestampMicroseconds("00:00:0x.000000") == -1);
    assert(parseTimestampMicroseconds("00:0x:00.000000") == -1);
    assert(parseTimestampMicroseconds("-1:00:00.000000") == -1);
    assert(parseTimestampMicroseconds("00:00:00.12x") == -1);
    assert(parseTimestampMicroseconds("00:00:00.123456x") == -1);
    assert(parseTimestampMicroseconds("00:00:00.123456789") == 123456);
    assert(parseTimestampMicroseconds("2562047788015215:00:00.0")
           == std::numeric_limits<std::int64_t>::max());
    assert(parseTimestampMicroseconds("999999999999999999999:00:00.0")
           == -1); // unrepresentable hour field is rejected

    // The queue renderer accepts both modern and legacy FFmpeg progress keys.
    assert(parseProgressTimeMicroseconds("out_time_us=1500000") == 1500000);
    assert(parseProgressTimeMicroseconds("out_time_ms=1500000") == 1500000);
    assert(parseProgressTimeMicroseconds("out_time=00:00:01.500000") == 1500000);
    assert(parseProgressTimeMicroseconds("out_time_us=0") == 0);
    assert(parseProgressTimeMicroseconds("out_time_us=-1") == -1);
    assert(parseProgressTimeMicroseconds("out_time_ms=12x") == -1);
    assert(parseProgressTimeMicroseconds("out_time=bad") == -1);
    assert(parseProgressTimeMicroseconds("progress=end") == -1);

    // FFmpeg output can arrive in arbitrary chunks, including inside a key or value.
    std::string partialBuffer;
    std::vector<std::int64_t> streamedTimes;
    KadrisExportProgress::appendProgressChunk(
        partialBuffer, "out_time_us=15", streamedTimes);
    assert(streamedTimes.empty());
    assert(partialBuffer == "out_time_us=15");
    KadrisExportProgress::appendProgressChunk(
        partialBuffer, "00000\\r\\nout_time=00:00:02.", streamedTimes);
    assert((streamedTimes == std::vector<std::int64_t>{1500000}));
    assert(partialBuffer == "out_time=00:00:02.");
    KadrisExportProgress::appendProgressChunk(
        partialBuffer, "250000\\nprogress=end\\n", streamedTimes);
    assert((streamedTimes == std::vector<std::int64_t>{1500000, 2250000}));
    assert(partialBuffer.empty());

    // An unterminated corrupt record must not grow the buffer indefinitely.
    KadrisExportProgress::appendProgressChunk(
        partialBuffer, std::string(4097, 'x'), streamedTimes);
    assert(partialBuffer.empty());
    return 0;
}
