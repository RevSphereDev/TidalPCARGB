#include "engine/SystemSignals.h"

#include "devices/TemperatureSensors.h"
#include "hal/SystemInfo.h"

namespace tidal {

SystemSignals::SystemSignals(std::function<void()> sensorsChanged)
    : sound_(CreatePlayedSound(), {}),
      temperatures_([] { return FindTemperatureSensors(ReadSystemInfo().boardName); }, std::move(sensorsChanged), {})
{
}

void SystemSignals::Stop()
{
    sound_.Stop();
    temperatures_.Stop();
}

SignalReadings SystemSignals::Readings() const
{
    return {.temperatures = temperatures_.Readings(), .loudness = sound_.Loudness()};
}

} // namespace tidal
