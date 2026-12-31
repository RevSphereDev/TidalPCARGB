#pragma once
#include "engine/Signals.h"

#include <array>
#include <chrono>
#include <span>

namespace tidal {

// Turns sound into light levels. Pure math: it keeps no sound and touches no hardware.
//
// The levels are relative to how loud the music was lately, so quiet music moves the lights as much as loud music.
class SoundAnalyzer {
public:
    static constexpr int kSampleRate = 48000;

    SoundAnalyzer();

    // Sound with one channel. Full scale is -1 to 1. Any number of samples is fine.
    void Add(std::span<const float> samples);

    // For the time in which nothing plays: lets the levels fall.
    void AddSilence(std::chrono::duration<double> time);

    const SoundLevels& Levels() const { return levels_; }

private:
    // Lets one range of tones through and dampens all others.
    struct Filter {
        double b = 0, a1 = 0, a2 = 0;
        std::array<double, 4> state{}; // Two identical filters in a row, for steeper edges

        Filter() = default;
        Filter(double frequency, double q);
        double Pass(double sample);
        void Clear() { state = {}; }
    };

    // The loudest that something was lately. Falls slowly, so that the lights adapt when quieter music follows.
    struct Reference {
        double decibels;
        void Update(double now, double fall);
    };

    void AnalyzeBlock(double seconds);

    std::array<Filter, std::tuple_size_v<decltype(SoundLevels::tones)>> tones_;
    std::array<double, std::tuple_size_v<decltype(SoundLevels::tones)>> toneBoost_{}; // In decibels
    Filter bass_;

    // Sums of the squared samples in the current block
    std::array<double, std::tuple_size_v<decltype(SoundLevels::tones)>> toneSums_{};
    double bassSum_ = 0;
    int samplesInBlock_ = 0;

    Reference loudestTone_;
    Reference loudestBass_;
    Reference loudestMusic_;
    double silentSeconds_ = 0;
    SoundLevels levels_;
};

} // namespace tidal
