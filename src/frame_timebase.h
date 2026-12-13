#pragma once

#include <cstdint>
#include <string>
#include <cmath>
#include <algorithm>
#include <limits>

class FrameTimebase final
{
public:
    FrameTimebase(std::int64_t fpsNumerator = 25,
                  std::int64_t fpsDenominator = 1) noexcept
        : m_numerator(fpsNumerator > 0 ? fpsNumerator : 25),
          m_denominator(fpsDenominator > 0 ? fpsDenominator : 1) {}

    std::int64_t fpsNumerator() const noexcept { return m_numerator; }
    std::int64_t fpsDenominator() const noexcept { return m_denominator; }

    // Return a conservative millisecond window covering the requested number
    // of sequence frames. Ceiling avoids a threshold shorter than the frame span.
    std::int64_t frameWindowMilliseconds(std::int64_t frames) const noexcept
    {
        if (frames <= 0) return 0;
        const long double milliseconds =
            (static_cast<long double>(frames) * 1000.0L * m_denominator)
            / m_numerator;
        if (!std::isfinite(milliseconds)
            || milliseconds >= static_cast<long double>(
                std::numeric_limits<std::int64_t>::max()))
            return std::numeric_limits<std::int64_t>::max();
        return static_cast<std::int64_t>(std::ceil(milliseconds));
    }

    std::int64_t frameToMilliseconds(std::int64_t frame) const noexcept
    {
        if (frame <= 0) return 0;
        return roundedSaturatedRatio(frame, 1000.0L * m_denominator, m_numerator);
    }

    std::int64_t millisecondsToFrame(std::int64_t milliseconds) const noexcept
    {
        if (milliseconds <= 0) return 0;
        return roundedSaturatedRatio(milliseconds,
            static_cast<long double>(m_numerator),
            1000.0L * m_denominator);
    }

    std::int64_t snapMilliseconds(std::int64_t milliseconds) const noexcept
    {
        return frameToMilliseconds(millisecondsToFrame(milliseconds));
    }

    std::string timecode(std::int64_t frame) const
    {
        if (frame < 0) frame = 0;
        const long double nominalValue =
            (static_cast<long double>(m_numerator) + m_denominator / 2.0L)
            / m_denominator;
        const std::int64_t nominalFps = static_cast<std::int64_t>(
            std::clamp(nominalValue, 1.0L, 1000000.0L));
        const std::int64_t framesPerDay = nominalFps * 60 * 60 * 24;
        frame %= framesPerDay;
        const auto frames = frame % nominalFps;
        const auto totalSeconds = frame / nominalFps;
        const auto seconds = totalSeconds % 60;
        const auto minutes = (totalSeconds / 60) % 60;
        const auto hours = totalSeconds / 3600;
        auto two = [](std::int64_t value) {
            return value < 10 ? std::string("0") + std::to_string(value)
                              : std::to_string(value);
        };
        return two(hours) + ":" + two(minutes) + ":"
            + two(seconds) + ":" + two(frames);
    }

private:
    static std::int64_t roundedSaturatedRatio(std::int64_t value,
        long double multiplier, long double divisor) noexcept
    {
        const long double result =
            (static_cast<long double>(value) * multiplier) / divisor;
        if (!std::isfinite(result)
            || result >= static_cast<long double>(
                std::numeric_limits<std::int64_t>::max()))
            return std::numeric_limits<std::int64_t>::max();
        return static_cast<std::int64_t>(std::floor(result + 0.5L));
    }

    std::int64_t m_numerator;
    std::int64_t m_denominator;
};
