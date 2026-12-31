#pragma once
#include "engine/Signals.h"
#include "engine/SoundMonitor.h"
#include "engine/TemperatureMonitor.h"

#include <functional>

namespace tidal {

// The music and the temperatures of this PC. Does nothing until somebody asks for something.
class SystemSignals final : public Signals {
public:
    // `sensorsChanged` is called from a thread of this class, when the list of sensors has changed.
    explicit SystemSignals(std::function<void()> sensorsChanged);

    // After this, nothing is measured any more and `sensorsChanged` is not called.
    void Stop();

    SoundLevels Sound() override { return sound_.Levels(); }
    std::optional<double> Temperature(std::string_view sensor) override { return temperatures_.Temperature(sensor); }
    std::vector<SensorInfo> Sensors() override { return temperatures_.Sensors(); }
    SignalReadings Readings() const override;

private:
    SoundMonitor sound_;
    TemperatureMonitor temperatures_;
};

} // namespace tidal
