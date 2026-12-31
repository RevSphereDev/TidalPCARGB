#include "hal/GigabyteSensors.h"

namespace tidal {

namespace {

enum Function : uint32_t { kReadPort = 110, kWritePort = 111 };

constexpr uint8_t kMakerRegister = 0x58;
constexpr uint32_t kIte = 0x90;

using PortInput = std::array<uint8_t, BiosFunctions::kShortestInput>;

PortInput ForPort(uint16_t port, uint8_t value = 0)
{
    return {static_cast<uint8_t>(port & 0xFF), static_cast<uint8_t>(port >> 8), value};
}

} // namespace

std::unique_ptr<GigabyteSensors> GigabyteSensors::Open(const SensorChip& chip, std::string& error)
{
    auto bios = BiosFunctions::Open(error);
    if (!bios) return nullptr;
    UniqueHandle mutex = OpenSharedLock(L"Global\\Access_ISABUS.HTP.Method", error);
    if (!mutex) return nullptr;
    return std::make_unique<GigabyteSensors>(chip, std::move(bios), std::move(mutex));
}

GigabyteSensors::GigabyteSensors(const SensorChip& chip, std::unique_ptr<BiosFunctions> bios, UniqueHandle mutex)
    : chip_(chip), bios_(std::move(bios)), mutex_(std::move(mutex))
{
}

std::optional<uint32_t> GigabyteSensors::ReadRegister(uint8_t number)
{
    bios_->Call(kWritePort, ForPort(chip_.selectPort, number)); // Never answers.
    return bios_->Call(kReadPort, ForPort(chip_.selectPort + 1));
}

std::optional<double> GigabyteSensors::ReadTemperature(uint8_t number)
{
    if (!TakeSharedLock(mutex_.get())) return std::nullopt;
    // Asking for the maker each time proves that this is the right chip and that it takes register numbers.
    // If it stopped taking them, the second answer would be the maker again, which is no valid temperature.
    const bool rightChip = ReadRegister(kMakerRegister) == kIte;
    const std::optional<uint32_t> value = rightChip ? ReadRegister(number) : std::nullopt;
    ::ReleaseMutex(mutex_.get());

    // The chip counts in whole degrees. 0 and 127 mean that no sensor is connected, and higher values that it
    // is below zero.
    if (!value || *value < 1 || *value > 126) return std::nullopt;
    return static_cast<double>(*value);
}

} // namespace tidal
