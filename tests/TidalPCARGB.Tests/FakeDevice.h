#pragma once
#include "devices/LightingDevice.h"

#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

// What the engine did with a FakeDevice. Shared, because the engine owns the device itself.
struct DeviceLog {
    std::mutex mutex;
    int begins = 0;
    int ends = 0;
    std::vector<tidal::Frame> frames;
    std::vector<bool> everything;
    std::vector<size_t> ledCounts;
    std::vector<std::thread::id> threads;
    bool broken = false;
    bool deleted = false;

    template <class T>
    T Read(T DeviceLog::* member)
    {
        const std::scoped_lock lock(mutex);
        return this->*member;
    }
    tidal::Frame LastFrame()
    {
        const std::scoped_lock lock(mutex);
        return frames.empty() ? tidal::Frame{} : frames.back();
    }
    void Break(bool value)
    {
        const std::scoped_lock lock(mutex);
        broken = value;
    }
};

// Two zones: a strip whose length the user sets, and a single light.
class FakeDevice final : public tidal::LightingDevice {
public:
    explicit FakeDevice(std::shared_ptr<DeviceLog> log, std::string id = "fake") : log_(std::move(log))
    {
        info_ = {.id = std::move(id), .name = "Fake", .vendor = "Test", .framesPerSecond = 100, .refresh = std::chrono::seconds(1)};
        info_.zones.push_back({.id = "strip", .name = "Strip", .leds = tidal::MakeStrip(10), .maxLeds = 100});
        info_.zones.push_back({.id = "light", .name = "Light", .leds = tidal::MakeStrip(1)});
    }
    ~FakeDevice() override
    {
        const std::scoped_lock lock(log_->mutex);
        log_->deleted = true;
    }

    const tidal::DeviceInfo& Info() const override { return info_; }
    bool Begin() override
    {
        const std::scoped_lock lock(log_->mutex);
        ++log_->begins;
        return !log_->broken;
    }
    bool Show(const tidal::Frame& frame, bool everything) override
    {
        const std::scoped_lock lock(log_->mutex);
        if (log_->broken) return false;
        log_->frames.push_back(frame);
        log_->everything.push_back(everything);
        log_->threads.push_back(std::this_thread::get_id());
        return true;
    }
    void End() override
    {
        const std::scoped_lock lock(log_->mutex);
        ++log_->ends;
    }
    void SetLedCount(size_t zone, size_t count) override
    {
        const std::scoped_lock lock(log_->mutex);
        if (zone == 0) log_->ledCounts.push_back(count);
    }

private:
    std::shared_ptr<DeviceLog> log_;
    tidal::DeviceInfo info_;
};

inline bool WaitFor(const std::function<bool()>& condition, std::chrono::milliseconds limit = std::chrono::seconds(5))
{
    const auto end = std::chrono::steady_clock::now() + limit;
    while (!condition()) {
        if (std::chrono::steady_clock::now() > end) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return true;
}
