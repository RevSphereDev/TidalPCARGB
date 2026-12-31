#include "engine/SystemSignals.h"

#include "devices/TemperatureSensors.h"
#include "hal/SystemInfo.h"

namespace tidal {

SystemSignals::SystemSignals(std::function<void()> sensorsChanged, ScreenMonitor::Start startScreen)
    : sound_(CreatePlayedSound(), {}),
      temperatures_([] { return FindTemperatureSensors(ReadSystemInfo().boardName); }, std::move(sensorsChanged), {}),
      screen_(std::move(startScreen), {})
{
}

void SystemSignals::Stop()
{
    sound_.Stop();
    temperatures_.Stop();
    screen_.Stop();
}

SignalReadings SystemSignals::Readings() const
{
    return {.temperatures = temperatures_.Readings(), .loudness = sound_.Loudness(), .screen = screen_.Works()};
}

} // namespace tidal
