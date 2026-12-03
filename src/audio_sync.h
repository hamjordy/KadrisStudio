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

// Finds the delay of candidate relative to reference. Positive offsets mean
// the candidate audio starts later. Inputs must be mono float PCM at the same
// sample rate. Correlation is evaluated at up to 1 kHz for predictable cost.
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

    const int stride = std::max(1, sampleRate / 1000);
    const int analysisRate = sampleRate / stride;
    if (analysisRate <= 0) return result;

    std::vector<double> a;
    std::vector<double> b;
    a.reserve((reference.size() + static_cast<std::size_t>(stride) - 1) / stride);
    b.reserve((candidate.size() + static_cast<std::size_t>(stride) - 1) / stride);
    for (std::size_t i = 0; i < reference.size(); i += static_cast<std::size_t>(stride)) {
        const double value = reference[i];
        if (!std::isfinite(value)) return result;
        a.push_back(value);
    }
    for (std::size_t i = 0; i < candidate.size(); i += static_cast<std::size_t>(stride)) {
        const double value = candidate[i];
        if (!std::isfinite(value)) return result;
        b.push_back(value);
    }

    const std::size_t minimumOverlap = static_cast<std::size_t>(
        std::max(100, analysisRate / 4));
    if (a.size() < minimumOverlap || b.size() < minimumOverlap) return result;

    const long long maxLag = static_cast<long long>(
        (static_cast<long long>(maxOffsetMs) * analysisRate) / 1000);
    double bestMagnitude = -1.0;
    long long bestLag = 0;
    std::size_t bestCount = 0;

    for (long long lag = -maxLag; lag <= maxLag; ++lag) {
        const std::size_t refStart = lag < 0 ? static_cast<std::size_t>(-lag) : 0;
        const std::size_t candidateStart = lag > 0 ? static_cast<std::size_t>(lag) : 0;
        if (refStart >= a.size() || candidateStart >= b.size()) continue;
        const std::size_t count = std::min(a.size() - refStart, b.size() - candidateStart);
        if (count < minimumOverlap) continue;

        double sumA = 0.0, sumB = 0.0;
        for (std::size_t i = 0; i < count; ++i) {
            sumA += a[refStart + i];
            sumB += b[candidateStart + i];
        }
        const double meanA = sumA / static_cast<double>(count);
        const double meanB = sumB / static_cast<double>(count);
        double covariance = 0.0, varianceA = 0.0, varianceB = 0.0;
        for (std::size_t i = 0; i < count; ++i) {
            const double da = a[refStart + i] - meanA;
            const double db = b[candidateStart + i] - meanB;
            covariance += da * db;
            varianceA += da * da;
            varianceB += db * db;
        }
        if (varianceA <= 1e-12 || varianceB <= 1e-12) continue;
        const double correlation = covariance / std::sqrt(varianceA * varianceB);
        const double magnitude = std::abs(correlation);
        if (magnitude > bestMagnitude) {
            bestMagnitude = magnitude;
            bestLag = lag;
            bestCount = count;
        }
    }

    if (bestMagnitude < minimumConfidence) return result;
    result.valid = true;
    result.offsetMs = (bestLag * 1000) / analysisRate;
    result.confidence = bestMagnitude;
    result.comparedSamples = bestCount;
    return result;
}

} // namespace KadrisAudioSync
