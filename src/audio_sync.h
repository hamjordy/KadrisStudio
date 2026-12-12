#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>

namespace KadrisAudioSync {

struct CorrelationResult {
    bool valid = false;
    long long offsetMs = 0;
    double confidence = 0.0;
    std::size_t comparedSamples = 0;
};

// Saturating subtraction keeps timeline placement deterministic at signed limits.
inline long long saturatingSubtract(long long left, long long right)
{
    constexpr long long minimum = std::numeric_limits<long long>::min();
    constexpr long long maximum = std::numeric_limits<long long>::max();
    if (right > 0 && left < minimum + right) return minimum;
    if (right < 0 && left > maximum + right) return maximum;
    return left - right;
}

// Convert a source-audio correlation delay into a timeline adjustment.
// The adjustment is applied to every clip on the candidate camera angle.
inline long long timelineAdjustment(
    long long referenceTimelineStartMs,
    long long candidateTimelineStartMs,
    long long correlationOffsetMs)
{
    return saturatingSubtract(
        saturatingSubtract(referenceTimelineStartMs, candidateTimelineStartMs),
        correlationOffsetMs);
}

// Finds the delay of candidate relative to reference. Positive offsets mean
// the candidate audio starts later. Inputs must be mono float PCM at the same
// sample rate. Analysis is decimated to at most 1 kHz.
inline CorrelationResult estimateOffset(
    const std::vector<float> &reference,
    const std::vector<float> &candidate,
    int sampleRate,
    int maxOffsetMs = 15000,
    double minimumConfidence = 0.20)
{
    CorrelationResult result;
    if (sampleRate <= 0 || maxOffsetMs < 0
        || reference.empty() || candidate.empty()
        || !std::isfinite(minimumConfidence)
        || minimumConfidence < 0.0 || minimumConfidence > 1.0)
        return result;

    // Ceiling division guarantees the reduced rate never exceeds 1 kHz.
    const int stride = 1 + (sampleRate - 1) / 1000;
    const int analysisRate = sampleRate / stride;
    if (analysisRate <= 0) return result;

    std::vector<double> a;
    std::vector<double> b;
    const auto decimate = [stride](const std::vector<float> &input,
                                   std::vector<double> &output) {
        const std::size_t blockSize = static_cast<std::size_t>(stride);
        output.reserve(input.size() / blockSize
                       + (input.size() % blockSize == 0 ? 0 : 1));
        for (std::size_t i = 0; i < input.size();) {
            const std::size_t count = std::min(blockSize, input.size() - i);
            double sum = 0.0;
            for (std::size_t j = 0; j < count; ++j) {
                const double value = input[i + j];
                if (!std::isfinite(value)) return false;
                sum += value;
            }
            output.push_back(sum / static_cast<double>(count));
            i += count;
        }
        return true;
    };
    // Average each source block before reducing the sample rate. This simple
    // box filter attenuates frequencies that would otherwise alias into the
    // 1 kHz correlation signal.
    if (!decimate(reference, a) || !decimate(candidate, b)) return result;

    const std::size_t minimumOverlap = static_cast<std::size_t>(
        std::max(100, analysisRate / 4));
    if (a.size() < minimumOverlap || b.size() < minimumOverlap) return result;

    const long long maxLag = (static_cast<long long>(maxOffsetMs) * analysisRate) / 1000;
    const long long coarseStep = std::max(1, analysisRate / 500); // about 2 ms
    double bestMagnitude = -1.0;
    long long bestLag = 0;
    std::size_t bestCount = 0;

    const auto evaluateLag = [&](long long lag, double *magnitude,
                                 std::size_t *compared) {
        const std::size_t refStart = lag < 0 ? static_cast<std::size_t>(-lag) : 0;
        const std::size_t candidateStart = lag > 0 ? static_cast<std::size_t>(lag) : 0;
        if (refStart >= a.size() || candidateStart >= b.size()) return false;
        const std::size_t overlap = std::min(a.size() - refStart, b.size() - candidateStart);
        if (overlap < minimumOverlap) return false;

        // Bound work for long recordings while spreading samples across the
        // complete overlap, avoiding a duration-dependent quadratic cost.
        const std::size_t sampleStep = std::max<std::size_t>(1, overlap / 4000);
        double sumA = 0.0, sumB = 0.0;
        std::size_t count = 0;
        for (std::size_t i = 0; i < overlap; i += sampleStep) {
            sumA += a[refStart + i];
            sumB += b[candidateStart + i];
            ++count;
        }
        if (count < minimumOverlap / 2) return false;
        const double meanA = sumA / static_cast<double>(count);
        const double meanB = sumB / static_cast<double>(count);
        double covariance = 0.0, varianceA = 0.0, varianceB = 0.0;
        for (std::size_t i = 0; i < overlap; i += sampleStep) {
            const double da = a[refStart + i] - meanA;
            const double db = b[candidateStart + i] - meanB;
            covariance += da * db;
            varianceA += da * da;
            varianceB += db * db;
        }
        if (varianceA <= 1e-12 || varianceB <= 1e-12) return false;
        *magnitude = std::abs(covariance / std::sqrt(varianceA * varianceB));
        *compared = count;
        return true;
    };

    const auto considerLag = [&](long long lag) {
        double magnitude = 0.0;
        std::size_t compared = 0;
        if (evaluateLag(lag, &magnitude, &compared) && magnitude > bestMagnitude) {
            bestMagnitude = magnitude;
            bestLag = lag;
            bestCount = compared;
        }
    };

    // Anchor the coarse search grid at zero so even/odd maxLag values do
    // not cause valid integer lags to be skipped (e.g. a 100-sample delay
    // when maxLag is odd and coarseStep is 2).
    const long long firstCoarseLag = -(maxLag / coarseStep) * coarseStep;
    for (long long lag = firstCoarseLag; lag <= maxLag; lag += coarseStep)
        considerLag(lag);
    considerLag(-maxLag);
    considerLag(maxLag);

    if (bestMagnitude < 0.0) return result;
    const long long coarseBest = bestLag;
    const long long refineStart = std::max(-maxLag, coarseBest - coarseStep);
    const long long refineEnd = std::min(maxLag, coarseBest + coarseStep);
    for (long long lag = refineStart; lag <= refineEnd; ++lag)
        considerLag(lag);

    if (bestMagnitude < minimumConfidence) return result;
    result.valid = true;
    result.offsetMs = (bestLag * 1000) / analysisRate;
    result.confidence = bestMagnitude;
    result.comparedSamples = bestCount;
    return result;
}

} // namespace KadrisAudioSync
