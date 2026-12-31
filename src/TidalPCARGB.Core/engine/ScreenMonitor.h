#pragma once
#include "engine/Signals.h"

#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <thread>

namespace tidal {

// The average colors of the screen. A Windows service cannot see the screen, so TidalPCARGB.Screen.exe reads it and
// sends the colors here. It is started when somebody asks for them, and ends when nobody does any more.
class ScreenMonitor {
public:
    // Tests use shorter times.
    struct Times {
        std::chrono::milliseconds stillWanted{5000}; // Effects ask many times per second.
        std::chrono::milliseconds missing{3000};     // Without news for this long, the program is started again.
        std::chrono::milliseconds smooth{80};        // Hard cuts in a movie should not flash.
    };
    using Start = std::function<bool(std::string& error)>;

    ScreenMonitor(Start start, const Times& times);
    ~ScreenMonitor();
    ScreenMonitor(const ScreenMonitor&) = delete;
    ScreenMonitor& operator=(const ScreenMonitor&) = delete;

    // Asks for the colors and returns at once. Black until the first ones arrive.
    ScreenColors Colors();

    // From the program. Without colors, it cannot read the screen right now. False when it should end.
    bool Receive(std::span<const Rgb> colors);

    // Whether colors arrive. Empty while nobody asks for them.
    std::optional<bool> Works() const;

    void Stop();

private:
    using Clock = std::chrono::steady_clock;

    void Run(std::stop_token stop);
    bool IsWanted() const; // These two with the mutex held
    bool HasNews() const;

    const Start start_;
    const Times times_;

    mutable std::mutex mutex_; // Guards everything below, except the thread
    std::condition_variable_any changed_;
    std::optional<Clock::time_point> asked_;
    std::optional<Clock::time_point> heard_;
    bool readable_ = false;
    bool asksAgain_ = false; // Somebody asks after a time when nobody did.
    ScreenColors target_;
    std::array<std::array<double, 3>, ScreenColors::kCount> shown_{};
    Clock::time_point shownAt_{};
    std::jthread thread_; // Last, so that it stops before the rest goes away.
};

} // namespace tidal
