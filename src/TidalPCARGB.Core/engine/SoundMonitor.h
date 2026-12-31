#pragma once
#include "engine/Signals.h"
#include "hal/SoundSource.h"

#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <thread>

namespace tidal {

// Listens to the music, but only while somebody wants to know the levels. The sound itself is thrown away at once.
class SoundMonitor {
public:
    // Tests use shorter times.
    struct Times {
        std::chrono::milliseconds stillWanted{5000}; // Effects ask many times per second.
        std::chrono::milliseconds retry{2000};
    };

    SoundMonitor(std::unique_ptr<SoundSource> source, const Times& times);
    ~SoundMonitor();
    SoundMonitor(const SoundMonitor&) = delete;
    SoundMonitor& operator=(const SoundMonitor&) = delete;

    // Starts to listen if necessary, and returns at once.
    SoundLevels Levels();

    // Empty while nobody asks for the levels.
    std::optional<double> Loudness() const;

    void Stop();

private:
    using Clock = std::chrono::steady_clock;

    void Run(std::stop_token stop);
    void Listen(const std::stop_token& stop);
    bool IsWanted() const; // With the mutex held
    void Publish(const SoundLevels& levels);

    const std::unique_ptr<SoundSource> source_; // Used only by `thread_`
    const Times times_;

    mutable std::mutex mutex_;
    std::condition_variable_any changed_;
    std::optional<Clock::time_point> asked_; // Guarded by mutex_
    SoundLevels levels_;                     // Guarded by mutex_
    std::jthread thread_;                    // Last, so that it stops before the rest goes away.
};

} // namespace tidal
