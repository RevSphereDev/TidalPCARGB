#include "engine/ScreenMonitor.h"

#include "common/Log.h"

#include <algorithm>
#include <cmath>

namespace tidal {

ScreenMonitor::ScreenMonitor(Start start, const Times& times)
    : start_(std::move(start)), times_(times), thread_([this](std::stop_token stop) { Run(stop); })
{
}

ScreenMonitor::~ScreenMonitor() = default;

bool ScreenMonitor::IsWanted() const
{
    return asked_ && Clock::now() - *asked_ < times_.stillWanted;
}

bool ScreenMonitor::HasNews() const
{
    return heard_ && Clock::now() - *heard_ < times_.missing;
}

ScreenColors ScreenMonitor::Colors()
{
    const std::scoped_lock lock(mutex_);
    const auto now = Clock::now();
    if (!IsWanted()) {
        asksAgain_ = true;
        changed_.notify_all();
    }
    asked_ = now;

    const double part = 1 - std::exp(-std::chrono::duration<double>(now - shownAt_) / times_.smooth);
    shownAt_ = now;
    ScreenColors colors;
    for (size_t i = 0; i < ScreenColors::kCount; ++i) {
        const Rgb target = target_.cells[i];
        const std::array<double, 3> wanted{static_cast<double>(target.r), static_cast<double>(target.g), static_cast<double>(target.b)};
        for (size_t c = 0; c < 3; ++c) shown_[i][c] += (wanted[c] - shown_[i][c]) * part;
        const auto level = [&](size_t c) { return static_cast<uint8_t>(std::lround(std::clamp(shown_[i][c], 0.0, 255.0))); };
        colors.cells[i] = {level(0), level(1), level(2)};
    }
    return colors;
}

bool ScreenMonitor::Receive(std::span<const Rgb> colors)
{
    const std::scoped_lock lock(mutex_);
    if (!IsWanted()) {
        heard_.reset(); // It ends now.
        target_ = {};   // Old colors would be wrong next time.
        shown_ = {};
        return false;
    }
    heard_ = Clock::now();
    readable_ = colors.size() == ScreenColors::kCount;
    if (readable_) std::ranges::copy(colors, target_.cells.begin()); // Otherwise the last ones stay.
    return true;
}

std::optional<bool> ScreenMonitor::Works() const
{
    const std::scoped_lock lock(mutex_);
    return IsWanted() ? std::optional(HasNews() && readable_) : std::nullopt;
}

void ScreenMonitor::Stop()
{
    thread_.request_stop();
    if (thread_.joinable()) thread_.join();
    const std::scoped_lock lock(mutex_);
    asked_.reset(); // So that the program ends too.
}

void ScreenMonitor::Run(std::stop_token stop)
{
    std::string lastError;
    std::unique_lock lock(mutex_);
    while (changed_.wait(lock, stop, [this] { return IsWanted(); })) {
        asksAgain_ = false;
        if (!HasNews()) {
            lock.unlock();
            std::string error;
            if (!start_ || !start_(error)) {
                if (error != lastError) LogWarning("Cannot read the screen: {}", error);
            }
            lastError = error;
            lock.lock();
        }
        changed_.wait_for(lock, stop, times_.missing, [this] { return asksAgain_; });
    }
}

} // namespace tidal
