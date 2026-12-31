#include "FakeDevice.h"
#include "Test.h"
#include "engine/SoundAnalyzer.h"
#include "engine/SoundMonitor.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <numbers>

using namespace tidal;
using namespace std::chrono_literals;

namespace {

std::vector<float> Sine(double frequency, double amplitude, double seconds)
{
    std::vector<float> samples(static_cast<size_t>(seconds * SoundAnalyzer::kSampleRate));
    for (size_t i = 0; i < samples.size(); ++i) {
        const double time = static_cast<double>(i) / SoundAnalyzer::kSampleRate;
        samples[i] = static_cast<float>(amplitude * std::sin(2 * std::numbers::pi * frequency * time));
    }
    return samples;
}

// A drum that beats twice a second, over a steady chord.
std::vector<float> Beats(double amplitude, double seconds)
{
    std::vector<float> samples = Sine(330, 0.2 * amplitude, seconds);
    for (size_t i = 0; i < samples.size(); ++i) {
        const double time = std::fmod(static_cast<double>(i) / SoundAnalyzer::kSampleRate, 0.5);
        samples[i] += static_cast<float>(amplitude * std::exp(-20 * time) * std::sin(2 * std::numbers::pi * 60 * time));
    }
    return samples;
}

SoundLevels After(std::span<const float> samples)
{
    SoundAnalyzer analyzer;
    analyzer.Add(samples);
    return analyzer.Levels();
}

double Highest(const SoundLevels& levels)
{
    return std::ranges::max(levels.tones);
}

constexpr SoundMonitor::Times kTestTimes{.stillWanted = 500ms, .retry = 200ms};

// Plays the same tone for ever, in real time.
class FakeSource final : public SoundSource {
public:
    struct Log {
        std::atomic<int> opened = 0;
        std::atomic<int> closed = 0;
        std::atomic<bool> broken = false;
        std::atomic<bool> gone = false;
        std::atomic<bool> silent = false;
    };
    explicit FakeSource(std::shared_ptr<Log> log) : log_(std::move(log)) {}

    bool Open(std::string& error) override
    {
        ++log_->opened;
        if (log_->broken) error = "broken";
        return !log_->broken;
    }
    void Close() override { ++log_->closed; }
    bool Read(std::vector<float>& samples) override
    {
        std::this_thread::sleep_for(10ms);
        if (log_->gone.exchange(false)) return false;
        if (!log_->silent) samples = sound_;
        return true;
    }

private:
    std::shared_ptr<Log> log_;
    std::vector<float> sound_ = Sine(1000, 0.3, 0.01);
};

} // namespace

TEST(Sound_tones_show_up_at_their_place)
{
    const double step = std::pow(12800.0 / 40, 1.0 / 23);
    for (const int place : {0, 4, 9, 14, 19, 23}) {
        const SoundLevels levels = After(Sine(40 * std::pow(step, place), 0.5, 1));
        for (int i = 0; i < 24; ++i) {
            const double level = levels.tones[static_cast<size_t>(i)];
            if (i == place) CHECK(level > 0.9);
            if (std::abs(i - place) >= 3) CHECK(level < 0.55);
            if (std::abs(i - place) >= 6) CHECK(level < 0.1);
        }
    }
}

TEST(Sound_quiet_and_loud_music_look_the_same)
{
    const SoundLevels loud = After(Beats(0.5, 2.1));
    const SoundLevels quiet = After(Beats(0.01, 2.1));
    CHECK(Highest(loud) > 0.9);
    CHECK(std::abs(loud.bass - quiet.bass) < 0.02);
    CHECK(std::abs(loud.loudness - quiet.loudness) < 0.02);
    for (size_t i = 0; i < loud.tones.size(); ++i) CHECK(std::abs(loud.tones[i] - quiet.tones[i]) < 0.02);
}

TEST(Sound_levels_adapt_to_a_quieter_part)
{
    SoundAnalyzer analyzer;
    analyzer.Add(Sine(1000, 0.5, 2));
    analyzer.Add(Sine(1000, 0.05, 1)); // 20 dB less
    CHECK(Highest(analyzer.Levels()) < 0.5);
    analyzer.Add(Sine(1000, 0.05, 13));
    CHECK(Highest(analyzer.Levels()) > 0.9);
}

TEST(Sound_levels_go_to_zero_in_silence)
{
    for (const bool samples : {false, true}) {
        SoundAnalyzer analyzer;
        analyzer.Add(Beats(0.5, 2));
        CHECK(analyzer.Levels().loudness > 0.5);
        if (samples) {
            analyzer.Add(std::vector<float>(SoundAnalyzer::kSampleRate));
        } else {
            for (int i = 0; i < 50; ++i) analyzer.AddSilence(20ms);
        }
        CHECK_EQUAL(Highest(analyzer.Levels()), 0.0);
        CHECK_EQUAL(analyzer.Levels().bass, 0.0);
        CHECK_EQUAL(analyzer.Levels().loudness, 0.0);
    }
    CHECK_EQUAL(After(Sine(1000, 1e-6, 1)).loudness, 0.0); // Faint noise counts as silence.
}

TEST(Sound_bass_goes_up_with_every_beat)
{
    SoundAnalyzer analyzer;
    analyzer.Add(Beats(0.3, 2));
    for (int beat = 0; beat < 4; ++beat) {
        const auto sound = Beats(0.3, 0.5);
        analyzer.Add(std::span(sound).first(SoundAnalyzer::kSampleRate / 20)); // 50 ms after the start
        CHECK(analyzer.Levels().bass > 0.9);
        analyzer.Add(std::span(sound).subspan(SoundAnalyzer::kSampleRate / 20));
        CHECK(analyzer.Levels().bass < 0.2);
    }
}

TEST(Sound_without_bass_does_not_move_the_bass)
{
    CHECK_EQUAL(After(Sine(4000, 0.5, 2)).bass, 0.0);
}

TEST(Sound_can_come_in_pieces_of_any_size)
{
    const auto sound = Beats(0.3, 1);
    SoundAnalyzer pieces;
    for (size_t i = 0, size = 1; i < sound.size(); i += size, size = size * 7 % 1009) {
        size = std::min(size, sound.size() - i);
        pieces.Add(std::span(sound).subspan(i, size));
    }
    const SoundLevels whole = After(sound);
    CHECK(pieces.Levels().tones == whole.tones);
    CHECK_EQUAL(pieces.Levels().bass, whole.bass);
}

TEST(Sound_is_only_listened_to_while_somebody_asks)
{
    const auto log = std::make_shared<FakeSource::Log>();
    SoundMonitor monitor(std::make_unique<FakeSource>(log), kTestTimes);
    std::this_thread::sleep_for(100ms);
    CHECK_EQUAL(log->opened.load(), 0);
    CHECK(!monitor.Loudness());

    CHECK(WaitFor([&] { return Highest(monitor.Levels()) > 0.5; }));
    CHECK(monitor.Loudness().value_or(0) > 0.5);
    CHECK_EQUAL(log->opened.load(), 1);
    CHECK(WaitFor([&] { return log->closed == 1; }));
    CHECK(!monitor.Loudness());
    CHECK_EQUAL(log->opened.load(), 1);
}

TEST(Sound_levels_fall_when_the_music_stops)
{
    const auto log = std::make_shared<FakeSource::Log>();
    SoundMonitor monitor(std::make_unique<FakeSource>(log), kTestTimes);
    CHECK(WaitFor([&] { return Highest(monitor.Levels()) > 0.5; }));
    log->silent = true;
    CHECK(WaitFor([&] { return Highest(monitor.Levels()) == 0; }));
    log->silent = false;
    CHECK(WaitFor([&] { return Highest(monitor.Levels()) > 0.5; }));
}

TEST(Sound_comes_back_after_a_failure)
{
    const auto log = std::make_shared<FakeSource::Log>();
    log->broken = true;
    SoundMonitor monitor(std::make_unique<FakeSource>(log), kTestTimes);
    CHECK_EQUAL(Highest(monitor.Levels()), 0.0);
    CHECK(WaitFor([&] { return log->opened == 1; }));
    log->broken = false; // For example, speakers were plugged in.
    CHECK(WaitFor([&] { return Highest(monitor.Levels()) > 0.5; }));

    log->gone = true; // The sound goes to other speakers now.
    CHECK(WaitFor([&] { return log->closed == 1; }));
    CHECK(WaitFor([&] { return Highest(monitor.Levels()) > 0.5; }));
    CHECK_EQUAL(log->opened.load(), 3);
}
