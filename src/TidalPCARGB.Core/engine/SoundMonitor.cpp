#include "engine/SoundMonitor.h"

#include "common/Log.h"
#include "engine/SoundAnalyzer.h"

#include <string>
#include <vector>

namespace tidal {

namespace {

using namespace std::chrono_literals;

constexpr auto kReopenDelay = 100ms;
constexpr auto kSilentAfter = 60ms; // Shorter gaps are normal while music plays.

static_assert(SoundSource::kSampleRate == SoundAnalyzer::kSampleRate);

} // namespace

SoundMonitor::SoundMonitor(std::unique_ptr<SoundSource> source, const Times& times)
    : source_(std::move(source)), times_(times), thread_([this](std::stop_token stop) { Run(stop); })
{
}

SoundMonitor::~SoundMonitor() = default;

bool SoundMonitor::IsWanted() const
{
    return asked_ && Clock::now() - *asked_ < times_.stillWanted;
}

SoundLevels SoundMonitor::Levels()
{
    const std::scoped_lock lock(mutex_);
    const bool wasWanted = IsWanted();
    asked_ = Clock::now();
    if (!wasWanted) changed_.notify_all();
    return levels_;
}

std::optional<double> SoundMonitor::Loudness() const
{
    const std::scoped_lock lock(mutex_);
    return IsWanted() ? std::optional(levels_.loudness) : std::nullopt;
}

void SoundMonitor::Publish(const SoundLevels& levels)
{
    const std::scoped_lock lock(mutex_);
    levels_ = levels;
}

void SoundMonitor::Stop()
{
    thread_.request_stop();
    if (thread_.joinable()) thread_.join();
}

void SoundMonitor::Run(std::stop_token stop)
{
    std::string lastError;
    for (;;) {
        {
            std::unique_lock lock(mutex_);
            if (!changed_.wait(lock, stop, [this] { return IsWanted(); })) return;
        }
        std::string error;
        const bool opened = source_->Open(error);
        if (opened) {
            Listen(stop);
            source_->Close();
            Publish({});
        } else if (error != lastError) {
            LogWarning("Cannot listen to the music: {}", error);
        }
        lastError = error;
        // Once it was open, it closes because the sound goes to other speakers now. These should work at once.
        std::unique_lock lock(mutex_);
        changed_.wait_for(lock, stop, opened ? kReopenDelay : times_.retry, [] { return false; });
    }
}

void SoundMonitor::Listen(const std::stop_token& stop)
{
    SoundAnalyzer analyzer;
    std::vector<float> samples;
    auto last = Clock::now(); // The end of what was analyzed so far
    while (!stop.stop_requested()) {
        {
            const std::scoped_lock lock(mutex_);
            if (!IsWanted()) return;
        }
        samples.clear();
        if (!source_->Read(samples)) return;

        const auto now = Clock::now();
        if (!samples.empty()) {
            analyzer.Add(samples);
        } else if (now - last > kSilentAfter) {
            analyzer.AddSilence(now - last);
        } else {
            continue;
        }
        last = now;
        Publish(analyzer.Levels());
    }
}

} // namespace tidal
