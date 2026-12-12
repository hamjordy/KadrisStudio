#include "audio_sync.h"

#include <cassert>
#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>

int main()
{
    constexpr int sampleRate = 8000;
    constexpr int delaySamples = 2000; // 250 ms
    std::vector<float> reference(16000);
    unsigned int state = 0x12345678u;
    for (float &sample : reference) {
        state = state * 1664525u + 1013904223u;
        sample = static_cast<float>((state >> 8) & 0xffffu) / 32768.0f - 1.0f;
    }

    std::vector<float> delayed(reference.size(), 0.0f);
    for (std::size_t i = 0; i + delaySamples < reference.size(); ++i)
        delayed[i + delaySamples] = reference[i];

    const auto positive = KadrisAudioSync::estimateOffset(
        reference, delayed, sampleRate, 1000);
    assert(positive.valid);
    assert(std::abs(positive.offsetMs - 250) <= 1);
    assert(positive.confidence > 0.99);
    assert(positive.comparedSamples >= 1000);

    std::vector<float> advanced(reference.size(), 0.0f);
    for (std::size_t i = 0; i + delaySamples < reference.size(); ++i)
        advanced[i] = reference[i + delaySamples];
    const auto negative = KadrisAudioSync::estimateOffset(
        reference, advanced, sampleRate, 1000);
    assert(negative.valid);
    assert(std::abs(negative.offsetMs + 250) <= 1);
    assert(negative.confidence > 0.99);

    std::vector<float> inverted = delayed;
    for (float &sample : inverted) sample = -sample;
    const auto phaseInverted = KadrisAudioSync::estimateOffset(
        reference, inverted, sampleRate, 1000);
    assert(phaseInverted.valid);
    assert(std::abs(phaseInverted.offsetMs - 250) <= 1);
    assert(phaseInverted.confidence > 0.99);

    // A constant recording offset must not distort normalized correlation.
    std::vector<float> dcShifted = delayed;
    for (float &sample : dcShifted) sample += 0.65f;
    const auto dcOffset = KadrisAudioSync::estimateOffset(
        reference, dcShifted, sampleRate, 1000);
    assert(dcOffset.valid);
    assert(std::abs(dcOffset.offsetMs - 250) <= 1);
    assert(dcOffset.confidence > 0.99);

    // Camera microphones can have substantially different recording gains.
    // Correlation should still find the same offset after gain reduction.
    std::vector<float> gainShifted = delayed;
    for (float &sample : gainShifted) sample = sample * 0.18f + 0.12f;
    const auto gainOffset = KadrisAudioSync::estimateOffset(
        reference, gainShifted, sampleRate, 1000);
    assert(gainOffset.valid);
    assert(std::abs(gainOffset.offsetMs - 250) <= 1);
    assert(gainOffset.confidence > 0.99);

    // Unrelated audio must not be assigned a confident synchronization offset.
    std::vector<float> unrelated(reference.size());
    unsigned int unrelatedState = 0x9e3779b9u;
    for (float &sample : unrelated) {
        unrelatedState = unrelatedState * 1103515245u + 12345u;
        sample = static_cast<float>((unrelatedState >> 8) & 0xffffu) / 32768.0f - 1.0f;
    }
    const auto unrelatedResult = KadrisAudioSync::estimateOffset(
        reference, unrelated, sampleRate, 1000);
    assert(!unrelatedResult.valid);

    // Timeline placement matters when audio is found in a later fallback clip.
    assert(KadrisAudioSync::timelineAdjustment(0, 0, 250) == -250);
    assert(KadrisAudioSync::timelineAdjustment(0, 5000, 250) == -5250);
    assert(KadrisAudioSync::timelineAdjustment(3000, 1000, -125) == 2125);
    assert(KadrisAudioSync::timelineAdjustment(1000, 1000, 0) == 0);

    constexpr long long minimum = std::numeric_limits<long long>::min();
    constexpr long long maximum = std::numeric_limits<long long>::max();
    assert(KadrisAudioSync::saturatingSubtract(minimum, 1) == minimum);
    assert(KadrisAudioSync::saturatingSubtract(maximum, -1) == maximum);
    assert(KadrisAudioSync::timelineAdjustment(minimum, maximum, 0) == minimum);
    assert(KadrisAudioSync::timelineAdjustment(maximum, minimum, 0) == maximum);
    assert(KadrisAudioSync::timelineAdjustment(0, 0, minimum) == maximum);
    assert(KadrisAudioSync::timelineAdjustment(0, 0, maximum) == -maximum);

    const std::vector<float> silence(4000, 0.0f);
    assert(!KadrisAudioSync::estimateOffset(
        silence, silence, sampleRate).valid);
    assert(!KadrisAudioSync::estimateOffset(
        reference, delayed, 0).valid);
    assert(!KadrisAudioSync::estimateOffset(
        std::vector<float>(100, 0.5f), std::vector<float>(100, 0.5f),
        sampleRate).valid);

    const auto outOfRange = KadrisAudioSync::estimateOffset(
        reference, delayed, sampleRate, 100);
    assert(!outOfRange.valid);

    // Non-integral sample-rate decimation must retain millisecond accuracy.
    constexpr int fractionalSampleRate = 44100;
    constexpr int fractionalDelaySamples = 11000; // 250 decimated samples at 44-sample stride
    std::vector<float> fractionalReference(44100);
    state = 0x87654321u;
    for (float &sample : fractionalReference) {
        state = state * 1664525u + 1013904223u;
        sample = static_cast<float>((state >> 8) & 0xffffu) / 32768.0f - 1.0f;
    }
    std::vector<float> fractionalDelayed(fractionalReference.size(), 0.0f);
    for (std::size_t i = 0; i + fractionalDelaySamples < fractionalReference.size(); ++i)
        fractionalDelayed[i + fractionalDelaySamples] = fractionalReference[i];
    const auto fractional = KadrisAudioSync::estimateOffset(
        fractionalReference, fractionalDelayed, fractionalSampleRate, 1000);
    assert(fractional.valid);
    assert(std::abs(fractional.offsetMs - 249) <= 2);

    // High-frequency energy must not dominate the reduced-rate signal.
    // Hold each deterministic timing value for one decimation block so the
    // low-frequency reference remains well-defined after block averaging.
    constexpr int filteredDelaySamples = 4400; // 100 decimated blocks
    std::vector<float> mixedTone(132300);
    unsigned int filterState = 0xabcdef01u;
    for (std::size_t i = 0; i < mixedTone.size(); ++i) {
        if (i % 44 == 0)
            filterState = filterState * 1664525u + 1013904223u;
        const double timingSignal =
            static_cast<double>((filterState >> 8) & 0xffffu) / 32768.0 - 1.0;
        const double t = static_cast<double>(i) / fractionalSampleRate;
        mixedTone[i] = static_cast<float>(
            0.8 * timingSignal
            + 0.4 * std::sin(2.0 * 3.141592653589793 * 11025.0 * t));
    }
    std::vector<float> delayedMixedTone(mixedTone.size(), 0.0f);
    for (std::size_t i = 0; i + filteredDelaySamples < mixedTone.size(); ++i)
        delayedMixedTone[i + filteredDelaySamples] = mixedTone[i];
    const auto filteredTone = KadrisAudioSync::estimateOffset(
        mixedTone, delayedMixedTone, fractionalSampleRate, 500);
    assert(filteredTone.valid);
    assert(std::abs(filteredTone.offsetMs - 99) <= 2);

    // The search range at 500 ms maps to 501 analysis samples at 44.1 kHz.
    // Verify that the exact positive and negative boundaries are both tested,
    // even though they do not lie on the zero-anchored 2-sample coarse grid.
    constexpr int boundaryDelaySamples = 501 * 44;
    std::vector<float> boundaryDelayed(mixedTone.size(), 0.0f);
    std::vector<float> boundaryAdvanced(mixedTone.size(), 0.0f);
    for (std::size_t i = 0; i + boundaryDelaySamples < mixedTone.size(); ++i) {
        boundaryDelayed[i + boundaryDelaySamples] = mixedTone[i];
        boundaryAdvanced[i] = mixedTone[i + boundaryDelaySamples];
    }
    const auto positiveBoundary = KadrisAudioSync::estimateOffset(
        mixedTone, boundaryDelayed, fractionalSampleRate, 500);
    assert(positiveBoundary.valid);
    assert(std::abs(positiveBoundary.offsetMs - 500) <= 1);
    const auto negativeBoundary = KadrisAudioSync::estimateOffset(
        mixedTone, boundaryAdvanced, fractionalSampleRate, 500);
    assert(negativeBoundary.valid);
    assert(std::abs(negativeBoundary.offsetMs + 500) <= 1);

    // Reject non-finite PCM instead of producing a misleading correlation.
    auto invalidPcm = reference;
    invalidPcm[invalidPcm.size() / 2] = std::numeric_limits<float>::quiet_NaN();
    assert(!KadrisAudioSync::estimateOffset(
        invalidPcm, delayed, sampleRate).valid);
    invalidPcm = reference;
    invalidPcm[invalidPcm.size() / 2] = std::numeric_limits<float>::infinity();
    assert(!KadrisAudioSync::estimateOffset(
        reference, invalidPcm, sampleRate).valid);

    assert(!KadrisAudioSync::estimateOffset(
        reference, delayed, sampleRate, 1000,
        std::numeric_limits<double>::quiet_NaN()).valid);
    return 0;
}
