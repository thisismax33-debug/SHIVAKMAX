#pragma once
// SHIVAKMAX - sound separation engine.
// No JUCE code in here on purpose, so it can be tested on its own.

#include <array>
#include <atomic>
#include <functional>
#include <vector>

namespace chop
{
    using Audio = std::vector<std::vector<float>>;   // [channel][sample]

    enum StemIndex { kKick = 0, kSnare = 1, kHats = 2, kMelody = 3, kNumStems = 4 };

    using ProgressFn = std::function<void (float fraction, const char* text)>;

    // Splits a loop into kick / snare / hats / melody+other.
    // The four stems always add back up to the input.
    // Returns false if it was cancelled.
    bool separate (const Audio& input, double sampleRate,
                   std::array<Audio, kNumStems>& stems,
                   const ProgressFn& progress,
                   const std::atomic<bool>* cancel);

    // Finds single hits inside one stem and returns up to maxHits of them,
    // each one loudness-matched and with tiny fades so they do not click.
    std::vector<Audio> extractOneShots (const Audio& stem, double sampleRate, int maxHits);
}
