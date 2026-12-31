#pragma once
#include "hal/GigabyteBios.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace tidal {

// Temperatures from the sensor chip (ITE IT8688E) of a Gigabyte motherboard, through its BIOS.
//
// The same chip runs the fans, so nothing is ever written to its registers. To read one, its number goes to the
// "select" port. The numbers that can get there are fixed: the maker of the chip and the temperatures below.
class GigabyteSensors {
public:
    // Needs administrator rights. Returns null and fills `error` on failure.
    static std::unique_ptr<GigabyteSensors> Open(const SensorChip& chip, std::string& error);

    // `mutex` is the lock that hardware tools share.
    GigabyteSensors(const SensorChip& chip, std::unique_ptr<BiosFunctions> bios, UniqueHandle mutex);

    // In degrees Celsius. Empty when the chip does not answer as expected.
    std::optional<double> Cpu() { return ReadTemperature(chip_.cpu); }
    std::optional<double> Chipset() { return ReadTemperature(chip_.chipset); }
    std::optional<double> Board() { return ReadTemperature(chip_.board); }

private:
    std::optional<double> ReadTemperature(uint8_t number);
    std::optional<uint32_t> ReadRegister(uint8_t number);

    const SensorChip chip_;
    std::unique_ptr<BiosFunctions> bios_;
    UniqueHandle mutex_;
};

} // namespace tidal
