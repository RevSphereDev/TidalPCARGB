#include "engine/SoundAnalyzer.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace tidal {

namespace {

constexpr int kBlockSize = SoundAnalyzer::kSampleRate / 100; // The levels change 100 times per second.
constexpr double kBlockSeconds = static_cast<double>(kBlockSize) / SoundAnalyzer::kSampleRate;

constexpr double kLowestTone = 40; // Hertz
constexpr double kHighestTone = 12800;
constexpr double kToneQ = 2.9; // With 24 ranges of tones, neighbors overlap a little.
constexpr double kBassTone = 70;
constexpr double kBassQ = 0.7; // Wide, because narrow filters are slow and the light must be there with the beat.

// Music has less power the higher the tone. This evens it out, in decibels for each octave above 1000 Hz (and
// the other way round below).
constexpr double kBoostPerOctave = 2.5;

// How a loudness becomes a level: `range` decibels below the reference is 0.
struct Meter {
    double range;
    double referenceFall; // Decibels per second
    double levelFall;     // Seconds from 1 to 0
};
constexpr Meter kToneMeter{.range = 30, .referenceFall = 1.5, .levelFall = 0.45};
constexpr Meter kBassMeter{.range = 14, .referenceFall = 2, .levelFall = 0.35};
constexpr Meter kMusicMeter{.range = 20, .referenceFall = 0.5, .levelFall = 0.8};

constexpr double kQuietest = -70;    // The references stop here, so that faint noise does not dance.
constexpr double kWeakestBass = 25;  // Bass that is further below the music does not count, in decibels.
constexpr double kNewMusicAfter = 3; // After so many seconds of silence, the references start anew.
constexpr double kNothing = 1e-12;   // Power below this is silence.

double Decibels(double power)
{
    return 10 * std::log10(power + kNothing);
}

// Levels jump up at once and fall slowly. That looks calm, and no beat is missed between two pictures.
void Follow(double& level, double target, double seconds, const Meter& meter)
{
    target = std::clamp(target, 0.0, 1.0);
    level = std::max(target, level - seconds / meter.levelFall);
}

double Relative(double decibels, double reference, const Meter& meter)
{
    return 1 + (decibels - reference) / meter.range;
}

} // namespace

SoundAnalyzer::Filter::Filter(double frequency, double q)
{
    const double angle = 2 * std::numbers::pi * frequency / kSampleRate;
    const double alpha = std::sin(angle) / (2 * q);
    b = alpha / (1 + alpha);
    a1 = -2 * std::cos(angle) / (1 + alpha);
    a2 = (1 - alpha) / (1 + alpha);
}

double SoundAnalyzer::Filter::Pass(double sample)
{
    for (size_t i = 0; i < state.size(); i += 2) {
        const double result = b * sample + state[i];
        state[i] = state[i + 1] - a1 * result;
        state[i + 1] = -b * sample - a2 * result;
        sample = result;
    }
    return sample;
}

void SoundAnalyzer::Reference::Update(double now, double fall)
{
    decibels = std::max({now, decibels - fall, kQuietest});
}

SoundAnalyzer::SoundAnalyzer()
    : bass_(kBassTone, kBassQ), loudestTone_{kQuietest}, loudestBass_{kQuietest}, loudestMusic_{kQuietest}
{
    const double step = std::pow(kHighestTone / kLowestTone, 1.0 / static_cast<double>(tones_.size() - 1));
    double frequency = kLowestTone;
    for (size_t i = 0; i < tones_.size(); ++i, frequency *= step) {
        tones_[i] = Filter(frequency, kToneQ);
        toneBoost_[i] = kBoostPerOctave * std::log2(frequency / 1000);
    }
}

void SoundAnalyzer::Add(std::span<const float> samples)
{
    while (!samples.empty()) {
        const size_t count = std::min(samples.size(), static_cast<size_t>(kBlockSize - samplesInBlock_));
        const auto part = samples.first(count);
        const auto add = [&](Filter& filter, double& sum) {
            for (const float sample : part) {
                const double passed = filter.Pass(sample);
                sum += passed * passed;
            }
        };
        for (size_t i = 0; i < tones_.size(); ++i) add(tones_[i], toneSums_[i]);
        add(bass_, bassSum_);

        samples = samples.subspan(count);
        samplesInBlock_ += static_cast<int>(count);
        if (samplesInBlock_ == kBlockSize) AnalyzeBlock(kBlockSeconds);
    }
}

void SoundAnalyzer::AddSilence(std::chrono::duration<double> time)
{
    // What is still in the filters belongs to sound that is over.
    for (Filter& filter : tones_) filter.Clear();
    bass_.Clear();
    toneSums_ = {};
    bassSum_ = 0;
    AnalyzeBlock(time.count());
}

void SoundAnalyzer::AnalyzeBlock(double seconds)
{
    std::array<double, std::tuple_size_v<decltype(SoundLevels::tones)>> tones{};
    double power = 0;
    for (size_t i = 0; i < tones.size(); ++i) {
        tones[i] = Decibels(toneSums_[i] / kBlockSize) + toneBoost_[i];
        power += std::pow(10, tones[i] / 10);
        // Numbers that shrink forever become very slow to calculate with at some point.
        if (toneSums_[i] < kNothing) tones_[i].Clear();
    }
    const double loudest = std::ranges::max(tones);
    const double bass = Decibels(bassSum_ / kBlockSize);
    const double music = Decibels(power);
    if (bassSum_ < kNothing) bass_.Clear();
    toneSums_ = {};
    bassSum_ = 0;
    samplesInBlock_ = 0;

    silentSeconds_ = music > kQuietest - kMusicMeter.range ? 0 : silentSeconds_ + seconds;
    if (silentSeconds_ > kNewMusicAfter) loudestTone_ = loudestBass_ = loudestMusic_ = {kQuietest};

    loudestTone_.Update(loudest, kToneMeter.referenceFall * seconds);
    loudestBass_.Update(bass, kBassMeter.referenceFall * seconds);
    loudestMusic_.Update(music, kMusicMeter.referenceFall * seconds);

    for (size_t i = 0; i < tones.size(); ++i) {
        Follow(levels_.tones[i], Relative(tones[i], loudestTone_.decibels, kToneMeter), seconds, kToneMeter);
    }
    const double bassReference = std::max(loudestBass_.decibels, loudestMusic_.decibels - kWeakestBass);
    Follow(levels_.bass, Relative(bass, bassReference, kBassMeter), seconds, kBassMeter);
    Follow(levels_.loudness, Relative(music, loudestMusic_.decibels, kMusicMeter), seconds, kMusicMeter);
}

} // namespace tidal
