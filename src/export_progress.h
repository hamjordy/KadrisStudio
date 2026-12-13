#pragma once

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace KadrisExportProgress {

// Returns progress in tenths of a percent, reserving 1000 for FFmpeg's
// explicit progress=end event. Wide arithmetic avoids qint64 multiplication
// overflow for long timelines and large FFmpeg timestamps.
inline int toPermilleForMicroseconds(std::int64_t renderedMicroseconds,
                                      std::int64_t totalDurationMicroseconds) noexcept
{
    if (renderedMicroseconds <= 0 || totalDurationMicroseconds <= 0) return 0;
    const long double ratio =
        static_cast<long double>(renderedMicroseconds) * 1000.0L
        / static_cast<long double>(totalDurationMicroseconds);
    return static_cast<int>(std::clamp(ratio, 0.0L, 999.0L));
}

// Millisecond-facing wrapper used by the single-export progress dialog.
inline int toPermille(std::int64_t renderedMicroseconds,
                      std::int64_t totalDurationMilliseconds) noexcept
{
    const long double totalMicroseconds =
        static_cast<long double>(totalDurationMilliseconds > 0
            ? totalDurationMilliseconds : 1) * 1000.0L;
    if (renderedMicroseconds <= 0) return 0;
    const long double ratio =
        static_cast<long double>(renderedMicroseconds) * 1000.0L
        / totalMicroseconds;
    return static_cast<int>(std::clamp(ratio, 0.0L, 999.0L));
}

// Parses FFmpeg's HH:MM:SS.fraction timestamp without overflowing when
// unusually large or malformed timestamps are received.
inline std::int64_t parseTimestampMicroseconds(std::string_view value) noexcept
{
    constexpr auto maximum = std::numeric_limits<std::int64_t>::max();
    const auto firstColon = value.find(':');
    if (firstColon == std::string_view::npos) return -1;
    const auto secondColon = value.find(':', firstColon + 1);
    if (secondColon == std::string_view::npos) return -1;
    const auto dot = value.find('.', secondColon + 1);
    if (dot == std::string_view::npos || dot + 1 >= value.size()) return -1;

    const auto hoursText = value.substr(0, firstColon);
    if (hoursText.empty()
        || !std::all_of(hoursText.begin(), hoursText.end(),
                        [](char c) { return c >= '0' && c <= '9'; }))
        return -1;

    std::int64_t hours = 0;
    const auto hoursResult = std::from_chars(
        hoursText.data(), hoursText.data() + hoursText.size(), hours);
    if (hoursResult.ec != std::errc{} || hoursResult.ptr != value.data() + firstColon
        || firstColon == 0) return -1;

    const auto minutesText = value.substr(firstColon + 1, secondColon - firstColon - 1);
    const auto secondsText = value.substr(secondColon + 1, dot - secondColon - 1);
    if (minutesText.size() != 2 || secondsText.size() != 2) return -1;
    int minutes = 0;
    int seconds = 0;
    const auto minutesResult = std::from_chars(
        minutesText.data(), minutesText.data() + minutesText.size(), minutes);
    const auto secondsResult = std::from_chars(
        secondsText.data(), secondsText.data() + secondsText.size(), seconds);
    if (minutesResult.ec != std::errc{} || secondsResult.ec != std::errc{}
        || minutesResult.ptr != minutesText.data() + minutesText.size()
        || secondsResult.ptr != secondsText.data() + secondsText.size()
        || minutes < 0 || minutes > 59 || seconds < 0 || seconds > 59) return -1;

    const auto fraction = value.substr(dot + 1);
    std::int64_t micros = 0;
    for (std::size_t i = 0; i < 6; ++i) {
        if (i < fraction.size()) {
            if (fraction[i] < '0' || fraction[i] > '9') return -1;
            micros = micros * 10 + (fraction[i] - '0');
        } else {
            micros *= 10;
        }
    }
    for (std::size_t i = 6; i < fraction.size(); ++i)
        if (fraction[i] < '0' || fraction[i] > '9') return -1;

    const std::int64_t secondsFromHours = hours > maximum / 3600
        ? maximum : hours * 3600;
    if (secondsFromHours == maximum) return maximum;
    const std::int64_t extraSeconds = minutes * 60 + seconds;
    if (secondsFromHours > (maximum - extraSeconds) / 1000000)
        return maximum;
    const std::int64_t wholeSeconds = secondsFromHours + extraSeconds;
    if (wholeSeconds > (maximum - micros) / 1000000)
        return maximum;
    return wholeSeconds * 1000000 + micros;
}


 // Accept the timestamp keys emitted by different FFmpeg builds. The legacy
 // out_time_ms field is also expressed in microseconds despite its name.
 inline std::int64_t parseProgressTimeMicroseconds(std::string_view line) noexcept
 {
     constexpr std::string_view microsecondsPrefix = "out_time_us=";
     constexpr std::string_view legacyPrefix = "out_time_ms=";
     constexpr std::string_view timestampPrefix = "out_time=";
     for (const std::string_view prefix : {microsecondsPrefix, legacyPrefix}) {
         if (line.substr(0, prefix.size()) != prefix) continue;
         const auto value = line.substr(prefix.size());
         if (value.empty()) return -1;
         std::int64_t parsed = -1;
         const auto result = std::from_chars(
             value.data(), value.data() + value.size(), parsed);
         return result.ec == std::errc{} && result.ptr == value.data() + value.size()
             && parsed >= 0 ? parsed : -1;
     }
     if (line.substr(0, timestampPrefix.size()) == timestampPrefix)
         return parseTimestampMicroseconds(line.substr(timestampPrefix.size()));
     return -1;
 }


 // Consume arbitrarily split QProcess/stdout chunks without parsing a partial
 // key or value. A malformed oversized line is discarded to bound memory use.
 inline void appendProgressChunk(std::string &buffer, std::string_view chunk,
                                 std::vector<std::int64_t> &timestamps)
 {
     buffer.append(chunk.data(), chunk.size());
     std::size_t newline = std::string::npos;
     while ((newline = buffer.find('\\n')) != std::string::npos) {
         std::string_view line(buffer.data(), newline);
         if (!line.empty() && line.back() == '\\r') line.remove_suffix(1);
         const auto timestamp = parseProgressTimeMicroseconds(line);
         if (timestamp >= 0) timestamps.push_back(timestamp);
         buffer.erase(0, newline + 1);
     }
     constexpr std::size_t maximumPartialLine = 4096;
     if (buffer.size() > maximumPartialLine) buffer.clear();
 }

} // namespace KadrisExportProgress
