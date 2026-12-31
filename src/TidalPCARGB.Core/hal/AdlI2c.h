#pragma once
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace tidal {

struct GpuInfo {
    int adapterIndex = 0;
    uint16_t vendorId = 0;
    uint16_t deviceId = 0;
    uint16_t subVendorId = 0;
    uint16_t subDeviceId = 0;
    std::string name;
};

// Raw I2C to one chip on a graphics card.
class I2cPort {
public:
    virtual ~I2cPort() = default;
    virtual bool Write(std::span<const uint8_t> data) = 0;
    virtual bool Read(std::span<uint8_t> data) = 0;
};

// I2C on AMD graphics cards, through the ADL library that ships with the AMD driver.
// Needs no kernel driver of our own and no administrator rights.
//
// The same I2C lines can reach voltage controllers, so callers must match the exact card first
// and may open only the known LED address.
class AdlLibrary : public std::enable_shared_from_this<AdlLibrary> {
public:
    // Null when there is no AMD driver.
    static std::shared_ptr<AdlLibrary> Load();
    ~AdlLibrary();

    // The addresses of LED controllers. Nothing else on a graphics card is ever talked to.
    static constexpr bool IsAllowedAddress(uint8_t address) { return address == 0x62; }

    std::vector<GpuInfo> Gpus() const;

    // Null when the address is not allowed.
    std::unique_ptr<I2cPort> OpenPort(int adapterIndex, uint8_t address);

private:
    class Port;
    struct Functions;

    AdlLibrary();

    std::unique_ptr<Functions> functions_;
};

} // namespace tidal
